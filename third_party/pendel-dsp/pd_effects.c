/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
 * From Pendel (the author's own), relicensed MPL-2.0 for Kreisel, 2026-11-07. */
/* More effects for the rack (pd_effects.h). Q15, no floating point, no 64-bit multiplies; every product is kept
 * below 2^31 by clamping what goes into it (the notes give the bounds). */
#include "pd_effects.h"
#include "pd_osc.h"
#include "pd_modules.h"   /* (PD_FX_DELAY, pd_dly_idle: pd_fx_idle) */

#define LIM 65535                       /* what a stage takes in: +-2.0 */

static inline int32_t lim(int32_t x) { return pd_clamp(x, -LIM, LIM); }

#define soft pd_soft

/* A tone tilt, a value centred: at the middle nothing (the sound bit for bit), below it a one-pole low-pass closing to ~430 Hz,
 * above it the highs over ~860 Hz raised up to 2x. In and out +-65535 (the products stay below 2^31). */
typedef struct {
    int32_t c, amt, lp;         /* the low-pass's coefficient (Q15), the highs' boost (Q14), its state */
    uint8_t mode;               /* 0 flat, 1 darker, 2 brighter */
} tilt_t;

static void tilt_set(tilt_t *t, int32_t v)
{
    v = pd_clamp(v, 0, PD_PARAM_MAX);
    t->mode = (uint8_t)(v == PD_PARAM_MID ? 0 : v < PD_PARAM_MID ? 1 : 2);
    t->c = t->mode == 1 ? 2000 + ((v * 30767) >> 14) : 4000;   /* 2000 .. 32765 */
    t->amt = t->mode == 2 ? (v - PD_PARAM_MID) * 2 : 0;          /* .. 32766 */
}

static inline int32_t tilt(tilt_t *t, int32_t x)
{
    int32_t lp = t->lp;
    if (!t->mode)
        return x;
    x = lim(x);
    lp += (((x - lp) >> 1) * t->c) >> 14;                    /* |x - lp| / 2 < 2^16, c < 2^15 */
    t->lp = lp;
    return t->mode == 1 ? lp : lim(x + ((((x - lp) >> 1) * t->amt) >> 14));
}

static uint32_t rng_next(uint32_t *s)
{
    uint32_t x = *s;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return *s = x;
}

/* a delay line of int16, size a power of two; read d (Q8 samples) behind the write index w, interpolated */
static inline int32_t tap(const int16_t *b, uint32_t mask, uint32_t w, uint32_t d_q8)
{
    uint32_t r = (w << 8) - d_q8, i = (r >> 8) & mask;
    int32_t a = b[i], c = b[(i + 1u) & mask];
    return a + (((c - a) * (int32_t)(r & 255u)) >> 8);
}

/* a rate parameter as a phase increment a sample (pd_effects.h) */
static uint32_t rate_inc(int32_t v) { return pd_lut32(PD_LFO_INC, pd_clamp(v, 0, PD_PARAM_MAX)); }

/* ----------------------------------------------------------------- fuzz --- */

static const char *const FUZZ_NAMES[PD_FUZZ_PARAMS] = { "Fuzz", "Bias", "Tone" };

typedef struct {
    int32_t gain, xmax;         /* Q8: 4x .. 1024x; the input that still fits gain * x in 32 bits */
    int32_t bias, neg;          /* Q15 */
    int32_t x1, y1;             /* the DC blocker */
    int32_t u1;                 /* the last sample into the clip (unclipped: the ADAA) */
    tilt_t tone;
} fuzz_t;

static void fuzz_set(void *st, unsigned id, int32_t v)
{
    fuzz_t *f = st;
    v = pd_clamp(v, 0, PD_PARAM_MAX);
    if (id == PD_FUZZ_FUZZ) {                               /* 4x * 2^(8 v): +12 .. +60 dB */
        uint32_t e = (uint32_t)v * 8u, oct = e / 32767u, fr = e % 32767u * 2u, base = (4u << 8) << oct;
        f->gain = (int32_t)(base + (((base >> 8) * fr) >> 8));   /* 2^frac ~ 1 + frac (fr Q16) */
        f->xmax = 0x7FFFFFFF / f->gain;
    } else if (id == PD_FUZZ_BIAS) {
        f->bias = (v * 19661) >> 15;                        /* 0 .. 0.6 */
        f->neg = 32767 - ((f->bias * 26214) >> 15);         /* the negative limit: 1 .. 0.52 */
    } else if (id == PD_FUZZ_TONE) {
        tilt_set(&f->tone, v);
    }
}

static void fuzz_reset(void *st) { ((fuzz_t *)st)->x1 = ((fuzz_t *)st)->y1 = ((fuzz_t *)st)->u1 = ((fuzz_t *)st)->tone.lp = 0; }

static void fuzz_init(void *st, void *mem, uint32_t sr)
{
    (void)mem;
    (void)sr;
    fuzz_set(st, PD_FUZZ_FUZZ, 16000);
    fuzz_set(st, PD_FUZZ_BIAS, 6000);
    fuzz_set(st, PD_FUZZ_TONE, PD_PARAM_MID);
}

static void fuzz_process(void *st, const pd_sample *in, pd_sample *out, unsigned frames)
{
    fuzz_t *f = st;
    int32_t x1 = f->x1, y1 = f->y1, g = f->gain, b = f->bias, neg = -f->neg, xm = f->xmax, u1 = f->u1;
    for (unsigned i = 0; i < frames; i++) {
        /* the hard clip by its mean over the step from the last sample (pd_adaa_mean; 2026-11-25: the corners aliased) */
        const int32_t u = ((pd_clamp(in[i], -xm, xm) * g) >> 8) + b;   /* (|u| < 2^24) */
        int32_t y;
        if (u >= neg && u <= 32767 && u1 >= neg && u1 <= 32767)
            y = (u + u1) >> 1;
        else if (u >= 32767 && u1 >= 32767)
            y = 32767;
        else if (u <= neg && u1 <= neg)
            y = neg;
        else
            y = pd_adaa_mean(u1, u, neg, 32767, neg, 32767, 0);
        u1 = u;
        int32_t o = y - x1 + ((y1 * 32735) >> 15);          /* DC blocker, 0.999 */
        /* Q15 feedback can settle at a small nonzero integer indefinitely:
         * flush an inaudible residual after the input and DC history vanish. */
        if (!y && !x1 && o >= -128 && o <= 128) {
            /* Truncation can stall the feedback around a few dozen LSBs.
             * Remove one LSB of low-level residue per sample, without a divider. */
            if (o > 0) --o;
            else if (o < 0) ++o;
        }
        x1 = y;
        y1 = lim(o);
        out[i] = tilt(&f->tone, (y1 * 22938) >> 15);        /* 0.7 */
    }
    f->x1 = x1;
    f->y1 = y1;
    f->u1 = u1;
}

const PendelDSP PD_FX_FUZZ = {
    "Fuzz", sizeof(fuzz_t), NULL, PD_FUZZ_PARAMS, FUZZ_NAMES,
    fuzz_init, fuzz_process, fuzz_reset, fuzz_set,
};

/* ------------------------------------------------------------- auto-wah --- */

static const char *const WAH_NAMES[PD_WAH_PARAMS] = { "Sensitivity", "Resonance", "LFO" };

typedef struct {
    int32_t sens, damp;         /* Q15 */
    int32_t env, low, band;
    uint32_t ph, inc;           /* the LFO (MODE on): SENS its rate */
    uint8_t lfo;
} wah_t;

static void wah_set(void *st, unsigned id, int32_t v)
{
    wah_t *w = st;
    v = pd_clamp(v, 0, PD_PARAM_MAX);
    if (id == PD_WAH_SENS) {
        w->sens = v;
        w->inc = rate_inc(v);
    } else if (id == PD_WAH_MODE)
        w->lfo = (uint8_t)pd_on(v);
    else if (id == PD_WAH_RESO)
        w->damp = 32767 - ((v * 29491) >> 15);              /* damping 1.0 .. 0.1 */
}

static void wah_reset(void *st)
{
    wah_t *w = st;
    w->env = w->low = w->band = 0;
}

static void wah_init(void *st, void *mem, uint32_t sr)
{
    (void)mem;
    (void)sr;
    wah_set(st, PD_WAH_SENS, 20000);
    wah_set(st, PD_WAH_RESO, 20000);
}

static void wah_process(void *st, const pd_sample *in, pd_sample *out, unsigned frames)
{
    wah_t *w = st;
    int32_t env = w->env, low = w->low, band = w->band, sens = w->sens, q = w->damp;
    uint32_t ph = w->ph;
    for (unsigned i = 0; i < frames; i++) {
        int32_t x = lim(in[i]), a = pd_clamp(x < 0 ? -x : x, 0, 32767);
        env += a > env ? (a - env) >> 7 : (a - env) >> 12;  /* ~3 ms up, ~90 ms down */
        /* 2 sin(pi fc / fs) ~ 2 pi fc / fs, Q15: 200 Hz + env * sens * 12 kHz, held at 3.5 kHz; the LFO: 200 Hz .. 3.5 kHz */
        int32_t f = w->lfo ? 933 + ((((pd_sine(ph) + 32768) >> 1) * 482) >> 10) : 933 + ((((env * sens) >> 15) * 1750) >> 10);
        f = f > 16334 ? 16334 : f;
        ph += w->inc;
        low = lim(low + ((f * band) >> 15));
        int32_t high = lim(x - low - ((q * band) >> 15));
        band = lim(band + ((f * high) >> 15));
        /* Integer state-variable filters otherwise retain low-level limit cycles
         * on silence. Leak one LSB when the envelope has completely settled. */
        if (!x && !env) {
            if (low > 0) --low;
            else if (low < 0) ++low;
            if (band > 0) --band;
            else if (band < 0) ++band;
        }
        out[i] = ((band * 26214) >> 14) + (x >> 2);         /* 1.6 x the band, a quarter of the dry */
    }
    w->env = env;
    w->low = low;
    w->band = band;
    if (w->lfo)
        w->ph = ph;
}

const PendelDSP PD_FX_WAH = {
    "Auto Wah", sizeof(wah_t), NULL, PD_WAH_PARAMS, WAH_NAMES,
    wah_init, wah_process, wah_reset, wah_set,
};

/* ---------------------------------------------------------------- crush --- */

static const char *const CRUSH_NAMES[PD_CRUSH_PARAMS] = { "Bits", "Downsample", "Tone" };

typedef struct {
    uint32_t shift;             /* bits taken off a 16-bit sample: 0 .. 14 */
    uint32_t inc, ph;           /* the hold's clock, Q16 */
    int32_t hold;
    tilt_t tone;
} crush_t;

static void crush_set(void *st, unsigned id, int32_t v)
{
    crush_t *c = st;
    v = pd_clamp(v, 0, PD_PARAM_MAX);
    if (id == PD_CRUSH_BITS)
        c->shift = (uint32_t)(v * 14 + 16383) >> 15;
    else if (id == PD_CRUSH_DOWN) {                         /* one sample in 1 .. 50, even in octaves (2026-11-25: it was even in
                                                             * samples, the top half within the last octave) */
        const uint32_t e = (uint32_t)v * 5779u >> 10, base = 65536u << (e >> 15);   /* 5.64 octaves, Q15 */
        c->inc = 0xFFFFFFFFu / (base + (((base >> 8) * (e & 32767u)) >> 7));   /* (2^frac ~ 1 + frac) */
    }
    else if (id == PD_CRUSH_TONE)
        tilt_set(&c->tone, v);
}

static void crush_reset(void *st) { ((crush_t *)st)->ph = 65536u; ((crush_t *)st)->tone.lp = 0; }

static void crush_init(void *st, void *mem, uint32_t sr)
{
    (void)mem;
    (void)sr;
    crush_set(st, PD_CRUSH_BITS, 16384);
    crush_set(st, PD_CRUSH_DOWN, 6000);
    crush_set(st, PD_CRUSH_TONE, PD_PARAM_MID);
    crush_reset(st);
}

static void crush_process(void *st, const pd_sample *in, pd_sample *out, unsigned frames)
{
    crush_t *c = st;
    uint32_t ph = c->ph, inc = c->inc, s = c->shift;
    int32_t h = c->hold, half = s ? 1 << (s - 1u) : 0;
    for (unsigned i = 0; i < frames; i++) {
        ph += inc;
        if (ph >= 65536u) {
            ph -= 65536u;
            h = pd_sat16(in[i]);
            h = (int32_t)((uint32_t)(h + half + 32768) >> s << s) - 32768;   /* rounded to the step */
        }
        out[i] = tilt(&c->tone, h);
    }
    c->ph = ph;
    c->hold = h;
}

const PendelDSP PD_FX_CRUSH = {
    "Crush", sizeof(crush_t), NULL, PD_CRUSH_PARAMS, CRUSH_NAMES,
    crush_init, crush_process, crush_reset, crush_set,
};

/* -------------------------------------------------------------- flanger --- */

static const char *const FLG_NAMES[PD_FLG_PARAMS] = { "Rate", "Feedback", "Depth" };

#define FLG_LEN 512u            /* 11.6 ms: the sweep reaches 6.6 */

typedef struct {
    int16_t *buf;
    uint32_t w, ph, inc;
    int32_t fb;                 /* Q15, at most 0.85 */
    uint32_t depth, dcur;       /* Q14: the sweep 0 .. 1.5x (1x at the middle: as before DEPTH); the one in use (ramped) */
    uint8_t ran;
} flanger_t;

static size_t flg_mem(uint32_t sr) { (void)sr; return FLG_LEN * sizeof(int16_t); }

static void flg_set(void *st, unsigned id, int32_t v)
{
    flanger_t *f = st;
    if (id == PD_FLG_RATE)
        f->inc = rate_inc(v);
    else if (id == PD_FLG_FEEDBACK)
        f->fb = (pd_clamp(v, 0, PD_PARAM_MAX) * 27853) >> 15;
    else if (id == PD_FLG_DEPTH) {
        v = pd_clamp(v, 0, PD_PARAM_MAX);
        f->depth = (uint32_t)(v <= PD_PARAM_MID ? v : PD_PARAM_MID + ((v - PD_PARAM_MID) >> 1));
        if (!f->ran) f->dcur = f->depth;
    }
}

static void flg_reset(void *st)
{
    flanger_t *f = st;
    for (uint32_t i = 0; i < FLG_LEN; i++)
        f->buf[i] = 0;
}

static void flg_init(void *st, void *mem, uint32_t sr)
{
    flanger_t *f = st;
    (void)sr;
    f->buf = mem;
    flg_set(f, PD_FLG_RATE, 9000);
    flg_set(f, PD_FLG_FEEDBACK, 16000);
    flg_set(f, PD_FLG_DEPTH, PD_PARAM_MID);
}

static void flg_process(void *st, const pd_sample *in, pd_sample *out, unsigned frames)
{
    flanger_t *f = st;
    uint32_t w = f->w, ph = f->ph, inc = f->inc, dp = f->dcur;
    int32_t fb = f->fb, dstep = f->depth != dp ? pd_step_per_frame((int32_t)f->depth - (int32_t)dp, frames) : 0;
    f->ran = 1;
    for (unsigned i = 0; i < frames; i++, dp += (uint32_t)dstep) {   /* (DEPTH moved: across the block, no step) */
        /* 0.6 ms + 6 ms * (0.5 + 0.5 sin) * depth, in Q8 samples: 26.5 .. 291 (1.5x: 424) */
        uint32_t d = 6777u + (((uint32_t)((pd_sine(ph) + 32768) * 1059 >> 10) * dp) >> 14);   /* < 67776 * 24576 */
        int32_t x = lim(in[i]), wet = tap(f->buf, FLG_LEN - 1u, w, d);
        f->buf[w] = (int16_t)pd_sat16(x + ((wet * fb) >> 15));
        out[i] = ((x + wet) * 21299) >> 15;                 /* 0.65 */
        w = (w + 1u) & (FLG_LEN - 1u);
        ph += inc;
    }
    f->w = w;
    f->ph = ph;
    f->dcur = f->depth;
}

static int flg_idle(void *st, unsigned frames, int known)   /* (pd_fx_idle) */
{
    flanger_t *f = st;
    if (!known)
        for (uint32_t i = 0; i < FLG_LEN; i++)
            if (f->buf[i]) return 0;
    f->w = (f->w + frames) & (FLG_LEN - 1u);
    f->ph += f->inc * frames;
    f->dcur = f->depth;
    f->ran = 1;
    return 1;
}

const PendelDSP PD_FX_FLANGER = {
    "Flanger", sizeof(flanger_t), flg_mem, PD_FLG_PARAMS, FLG_NAMES,
    flg_init, flg_process, flg_reset, flg_set,
};

/* --------------------------------------------------------------- phaser --- */

static const char *const PHS_NAMES[PD_PHS_PARAMS] = { "Rate", "Depth", "Feedback" };

/* the stages' centres on the cutoff scale (20 Hz * 2^(10 v / 32767)): 260, 480, 880, 1600 Hz */
static const int32_t PHS_CENTRE[4] = { 12126, 15025, 17890, 20717 };

typedef struct {
    uint32_t ph, inc;
    int32_t span;               /* the sweep, +- octaves on the cutoff scale (3277 an octave): 0.2 .. 1.55 */
    int32_t z[4], fb;
    int32_t fbk;                /* Q15: 0 .. 0.8, 0.34 at the middle (as before FDBK) */
} phaser_t;

static void phs_set(void *st, unsigned id, int32_t v)
{
    phaser_t *p = st;
    if (id == PD_PHS_RATE)
        p->inc = rate_inc(v);
    else if (id == PD_PHS_DEPTH)
        p->span = 655 + ((pd_clamp(v, 0, PD_PARAM_MAX) * 4424) >> 15);
    else if (id == PD_PHS_FEEDBACK) {
        v = pd_clamp(v, 0, PD_PARAM_MAX);
        p->fbk = v < PD_PARAM_MID ? (v * 11141) >> 14 : 11141 + (((v - PD_PARAM_MID) * 15073) >> 14);
    }
}

static void phs_reset(void *st)
{
    phaser_t *p = st;
    p->z[0] = p->z[1] = p->z[2] = p->z[3] = p->fb = 0;
}

static void phs_init(void *st, void *mem, uint32_t sr)
{
    (void)mem;
    (void)sr;
    phs_set(st, PD_PHS_RATE, 9000);
    phs_set(st, PD_PHS_DEPTH, 20000);
    phs_set(st, PD_PHS_FEEDBACK, PD_PARAM_MID);
}

static void phs_process(void *st, const pd_sample *in, pd_sample *out, unsigned frames)
{
    phaser_t *p = st;
    int32_t a[4], z0 = p->z[0], z1 = p->z[1], z2 = p->z[2], z3 = p->z[3], fb = p->fb, fbk = p->fbk;
    int32_t off = (pd_sine(p->ph) * p->span) >> 15;         /* the coefficients once a block (<= 0.7 ms) */
    for (unsigned s = 0; s < 4u; s++)
        a[s] = pd_lut16(PD_AP_A, pd_clamp(PHS_CENTRE[s] + off, 0, PD_PARAM_MAX));
    for (unsigned i = 0; i < frames; i++) {
        int32_t x = lim(in[i]), y;
        /* first-order all-pass: y = -a x + z, z = x + a y; |a| < 1, |x| <= 2 */
        y = lim(x + ((fb * fbk) >> 15));                    /* some of the last output back in */
#define AP(z, k) { int32_t o = lim(z - ((a[k] * y) >> 15)); z = lim(y + ((a[k] * o) >> 15)); y = o; }
        AP(z0, 0) AP(z1, 1) AP(z2, 2) AP(z3, 3)
#undef AP
        fb = y;
        out[i] = (((x + y) >> 1) * 19005) >> 14;            /* 0.58 */
    }
    p->z[0] = z0;
    p->z[1] = z1;
    p->z[2] = z2;
    p->z[3] = z3;
    p->fb = fb;
    p->ph += p->inc * frames;
}

static int phs_idle(void *st, unsigned frames, int known)   /* (pd_fx_idle: its state is a few values, always looked at) */
{
    phaser_t *p = st;
    (void)known;
    if (p->z[0] | p->z[1] | p->z[2] | p->z[3] | p->fb) return 0;
    p->ph += p->inc * frames;
    return 1;
}

const PendelDSP PD_FX_PHASER = {
    "Phaser", sizeof(phaser_t), NULL, PD_PHS_PARAMS, PHS_NAMES,
    phs_init, phs_process, phs_reset, phs_set,
};

/* -------------------------------------------------------------- tremolo --- */

static const char *const TRM_NAMES[PD_TRM_PARAMS] = { "Rate", "Depth", "Square" };

typedef struct {
    uint32_t ph, inc;
    int32_t depth, dcur;        /* Q15; the one in use (ramped across a block when DEPTH moves) */
    uint8_t square, ran;
} tremolo_t;

static void trm_set(void *st, unsigned id, int32_t v)
{
    tremolo_t *t = st;
    if (id == PD_TRM_RATE)
        t->inc = rate_inc(v);
    else if (id == PD_TRM_DEPTH) {
        t->depth = pd_clamp(v, 0, PD_PARAM_MAX);
        if (!t->ran) t->dcur = t->depth;
    }
    else if (id == PD_TRM_WAVE)
        t->square = (uint8_t)pd_on(v);
}

static void trm_reset(void *st) { (void)st; }

static void trm_init(void *st, void *mem, uint32_t sr)
{
    (void)mem;
    (void)sr;
    trm_set(st, PD_TRM_RATE, 19000);
    trm_set(st, PD_TRM_DEPTH, 20000);
}

static void trm_process(void *st, const pd_sample *in, pd_sample *out, unsigned frames)
{
    tremolo_t *t = st;
    uint32_t ph = t->ph, inc = t->inc;
    int32_t dp = t->dcur, dstep = t->depth != dp ? pd_step_per_frame(t->depth - dp, frames) : 0;
    t->ran = 1;
    for (unsigned i = 0; i < frames; i++, dp += dstep) {
        int32_t s = pd_sine(ph), g;
        if (t->square)                                      /* the sine x 4, clipped: a square, its edges ~8 % of the cycle */
            s = pd_clamp(s * 4, -32768, 32767);
        g = 32767 - ((dp * ((s + 32768) >> 1)) >> 15);   /* 1 - depth (0.5 + 0.5 sin) */
        out[i] = (lim(in[i]) * g) >> 15;
        ph += inc;
    }
    t->ph = ph;
    t->dcur = t->depth;
}

static int trm_idle(void *st, unsigned frames, int known)   /* (pd_fx_idle: no memory, its LFO on) */
{
    tremolo_t *t = st;
    (void)known;
    t->ph += t->inc * frames;
    t->dcur = t->depth;
    t->ran = 1;
    return 1;
}

const PendelDSP PD_FX_TREMOLO = {
    "Tremolo", sizeof(tremolo_t), NULL, PD_TRM_PARAMS, TRM_NAMES,
    trm_init, trm_process, trm_reset, trm_set,
};

/* --------------------------------------------------------------- wobble --- */

static const char *const WOB_NAMES[PD_WOB_PARAMS] = { "Rate", "Depth", "Sync" };

#define WOB_LEN 1024u           /* 23 ms: 12 ms + 8 ms * 1.33 at most */

typedef struct {
    int16_t *buf;
    uint32_t w, ph, ph2, inc;
    int32_t depth, dcur;        /* Q8 samples: 0 .. 8 ms; the one in use (ramped across a block when DEPTH moves) */
    uint8_t ran;
    int32_t rate;               /* RATE as set */
    uint32_t fs;
    uint8_t sync, bpm;          /* SYNC on: a wow a division of the tempo (PD_HOST_TEMPO) */
} wobble_t;

static size_t wob_mem(uint32_t sr) { (void)sr; return WOB_LEN * sizeof(int16_t); }

static void wob_set(void *st, unsigned id, int32_t v)
{
    wobble_t *o = st;
    if (id == PD_WOB_RATE)
        o->rate = pd_clamp(v, 0, PD_PARAM_MAX);
    else if (id == PD_WOB_DEPTH) {   /* on a square curve (2026-11-25: straight, the middle swung the pitch +-1.2 semitones and the
                                      * top half sounded all alike): +-0.6 at the middle, a quarter: +-0.15, the top as before */
        v = pd_clamp(v, 0, PD_PARAM_MAX);
        o->depth = (((v * v) >> 15) * 22) >> 3;   /* 8 ms = 353 samples = 90368 Q8 */
        if (!o->ran) o->dcur = o->depth;
    }
    else if (id == PD_WOB_SYNC)
        o->sync = (uint8_t)pd_on(v);
    else if (id == PD_HOST_TEMPO)
        o->bpm = (uint8_t)pd_clamp(v, 20, 255);
    else
        return;
    if (id != PD_WOB_DEPTH)
        o->inc = o->sync ? 0xFFFFFFFFu / pd_div_samples(pd_div_index(o->rate), o->bpm, o->fs) : rate_inc(o->rate);
}

static void wob_reset(void *st)
{
    wobble_t *o = st;
    for (uint32_t i = 0; i < WOB_LEN; i++)
        o->buf[i] = 0;
}

static void wob_init(void *st, void *mem, uint32_t sr)
{
    wobble_t *o = st;
    o->buf = mem;
    o->fs = sr;
    o->bpm = 120;
    wob_set(o, PD_WOB_RATE, 12000);
    wob_set(o, PD_WOB_DEPTH, 8000);
}

static void wob_process(void *st, const pd_sample *in, pd_sample *out, unsigned frames)
{
    wobble_t *o = st;
    uint32_t w = o->w, ph = o->ph, ph2 = o->ph2, inc = o->inc, inc2 = (inc >> 3) * 58u;   /* flutter: 7.25x */
    int32_t depth = o->dcur, dstep = o->depth != depth ? pd_step_per_frame(o->depth - depth, frames) : 0;
    o->ran = 1;
    for (unsigned i = 0; i < frames; i++, depth += dstep) {
        int32_t m = pd_sine(ph) + ((pd_sine(ph2) * 10813) >> 15);   /* wow + 0.33 flutter: +-1.33 */
        o->buf[w] = (int16_t)pd_sat16(in[i]);
        out[i] = tap(o->buf, WOB_LEN - 1u, w, (uint32_t)(135518 + ((m * (depth >> 2)) >> 13)));   /* 12 ms base */
        w = (w + 1u) & (WOB_LEN - 1u);
        ph += inc;
        ph2 += inc2;
    }
    o->w = w;
    o->ph = ph;
    o->ph2 = ph2;
    o->dcur = o->depth;
}

const PendelDSP PD_FX_WOBBLE = {
    "Wobble", sizeof(wobble_t), wob_mem, PD_WOB_PARAMS, WOB_NAMES,
    wob_init, wob_process, wob_reset, wob_set,
};

/* ---------------------------------------------------------------- noise --- */

static const char *const NOISE_NAMES[PD_NOISE_PARAMS] = { "Hiss", "Crackle", "Tone" };

typedef struct {
    uint32_t rng, thr;          /* a click's chance a sample, of 2^32 */
    int32_t hiss, amp, click;   /* Q15 */
    tilt_t tone;                /* the noise's, not the sound's */
} noise_t;

static void noise_set(void *st, unsigned id, int32_t v)
{
    noise_t *n = st;
    v = pd_clamp(v, 0, PD_PARAM_MAX);
    if (id == PD_NOISE_HISS) {
        n->hiss = (((v * v) >> 15) * 1638) >> 15;           /* v^2 * 0.05: -26 dBFS at the top */
    } else if (id == PD_NOISE_CRACKLE) {
        uint32_t d2 = (uint32_t)((v * v) >> 15);
        n->thr = d2 * 524u;                                 /* d^2 * 0.004 */
        n->amp = 8192 + ((v * 14746) >> 15);                /* 0.25 .. 0.7 */
    } else if (id == PD_NOISE_TONE) {
        tilt_set(&n->tone, v);
    }
}

static void noise_reset(void *st) { ((noise_t *)st)->click = ((noise_t *)st)->tone.lp = 0; }

static void noise_init(void *st, void *mem, uint32_t sr)
{
    noise_t *n = st;
    (void)mem;
    (void)sr;
    n->rng = 0x1234567u;
    noise_set(n, PD_NOISE_HISS, 12000);
    noise_set(n, PD_NOISE_CRACKLE, 12000);
    noise_set(n, PD_NOISE_TONE, PD_PARAM_MID);
}

static void noise_process(void *st, const pd_sample *in, pd_sample *out, unsigned frames)
{
    noise_t *n = st;
    uint32_t rng = n->rng, thr = n->thr;
    int32_t c = n->click, hiss = n->hiss, amp = n->amp;
    for (unsigned i = 0; i < frames; i++) {
        if (rng_next(&rng) < thr)
            c = ((int32_t)(rng_next(&rng) >> 16) - 32768) * amp >> 15;
        c = (c * 23593) >> 15;                              /* 0.72 a sample: a tick, not one sample */
        out[i] = in[i] + tilt(&n->tone, ((((int32_t)(rng_next(&rng) >> 16) - 32768) * hiss) >> 15) + c);
    }
    n->rng = rng;
    n->click = c;
}

const PendelDSP PD_FX_NOISE = {
    "Noise", sizeof(noise_t), NULL, PD_NOISE_PARAMS, NOISE_NAMES,
    noise_init, noise_process, noise_reset, noise_set,
};

/* ---------------------------------------------------------------- pitch --- */

static const char *const PIT_NAMES[PD_PIT_PARAMS] = { "Semitones", "Feedback", "Fine" };

#define PIT_LEN 4096u           /* the window (2048) and the base (128) behind the write index */

/* 2^(s / 12) for s = -12 .. 12, Q16 */
static const uint32_t PIT_RATIO[25] = {
    32768, 34716, 36781, 38968, 41285, 43740, 46341, 49097, 52016, 55109, 58386, 61858, 65536,
    69433, 73562, 77936, 82570, 87480, 92682, 98193, 104032, 110218, 116772, 123715, 131072,
};

typedef struct {
    int16_t *buf;
    uint32_t w, ph;             /* ph: the first tap's place in the window, 2^32 = 2048 samples */
    int32_t step;               /* (1 - ratio) a sample, in that scale */
    int32_t fb, fb_cur;         /* Q15, at most 0.82; the one in use (ramped across a block when FDBK moves) */
    int8_t semi, cents;
    uint8_t ran;
} pitch_t;

static size_t pit_mem(uint32_t sr) { (void)sr; return PIT_LEN * sizeof(int16_t); }

static void pit_set(void *st, unsigned id, int32_t v)
{
    pitch_t *p = st;
    uint32_t ratio;
    if (id == PD_PIT_SEMI)
        p->semi = (int8_t)pd_pitch_semis(v);
    else if (id == PD_PIT_FINE)
        p->cents = (int8_t)pd_pitch_cents(v);
    else if (id == PD_PIT_FEEDBACK) {
        p->fb = (pd_clamp(v, 0, PD_PARAM_MAX) * 26870) >> 15;
        if (!p->ran) p->fb_cur = p->fb;
    }
    if (id != PD_PIT_SEMI && id != PD_PIT_FINE)
        return;
    ratio = PIT_RATIO[p->semi + 12];
    if (p->cents) {   /* x 2^(c / 1200) ~ 1 + y + y^2 / 2, y = c ln 2 / 1200 (Q16: 37.85 a cent); 32-bit, the ratio split */
        const int32_t y = (p->cents * 9691) >> 8;
        const uint32_t f = (uint32_t)(65536 + y + ((y * y) >> 17));
        ratio = (ratio >> 16) * f + ((((ratio & 0xFFFFu) >> 1) * f) >> 15);
    }
    p->step = (int32_t)(65536u - ratio) * 32;   /* 2^32 / 2048 = 2^21 = 2^16 * 32 */
}

static void pit_reset(void *st)
{
    pitch_t *p = st;
    for (uint32_t i = 0; i < PIT_LEN; i++)
        p->buf[i] = 0;
}

static void pit_init(void *st, void *mem, uint32_t sr)
{
    pitch_t *p = st;
    (void)sr;
    p->buf = mem;
    pit_set(p, PD_PIT_SEMI, 24576);                         /* +6 .. (the middle is 0: no shift) */
    pit_set(p, PD_PIT_FEEDBACK, 0);
}

static void pit_process(void *st, const pd_sample *in, pd_sample *out, unsigned frames)
{
    pitch_t *p = st;
    uint32_t w = p->w, ph = p->ph, step = (uint32_t)p->step;
    int32_t fb = p->fb_cur, fstep = p->fb != fb ? pd_step_per_frame(p->fb - fb, frames) : 0;
    p->ran = 1;
    for (unsigned i = 0; i < frames; i++, fb += fstep) {
        uint32_t pb = ph + 0x80000000u;
        int32_t wa = (32768 - pd_sine(ph + 0x40000000u)) >> 1;   /* 0.5 - 0.5 cos: the taps fade at the window's ends */
        int32_t a = tap(p->buf, PIT_LEN - 1u, w, (128u << 8) + (ph >> 13));
        int32_t b = tap(p->buf, PIT_LEN - 1u, w, (128u << 8) + (pb >> 13));
        int32_t sh = (a * wa + b * (32768 - wa)) >> 15;     /* |a| < 2^15 */
        int32_t x = lim(in[i]);
        p->buf[w] = (int16_t)pd_sat16((soft(x + ((sh * fb) >> 15)) * 39322) >> 15);   /* 1.2 */
        out[i] = ((x * 18022) >> 15) + ((sh * 22938) >> 15);   /* 0.55 dry, 0.7 shifted */
        w = (w + 1u) & (PIT_LEN - 1u);
        ph += step;
    }
    p->w = w;
    p->ph = ph;
    p->fb_cur = p->fb;
}

const PendelDSP PD_FX_PITCH = {
    "Pitch", sizeof(pitch_t), pit_mem, PD_PIT_PARAMS, PIT_NAMES,
    pit_init, pit_process, pit_reset, pit_set,
};

/* ----------------------------------------------------------------- room --- */

static const char *const ROOM_NAMES[PD_ROOM_PARAMS] = { "Size", "Decay", "Tone" };

/* A room (2026-11-25; it was one comb and an early tap, mono, its SIZE jumping): four combs in parallel, each with a low-pass in
 * its loop (TONE), their feedback set so the tail falls 60 dB in the time DCY asks (0.2 .. 4 s, whatever the size), then two
 * all-passes a side. The sides take the combs through all-passes of different lengths (the sum of all four, and 3/4 of an orthogonal sum one way and the other: wide, yet whole in mono). SIZE scales the combs (their spacing: 0.4 .. 1.3 x the base, 0.85 at the middle),
 * gliding there (no jump). The insert (mono) keeps the room's direct sound with it, as before; the bus takes the tail alone
 * (pd_room_stereo). The arithmetic rounds toward zero in every loop, so the tail falls to exact zeros (no limit cycle: the
 * idle step can take over). PD_ROOM_DECIM 2 (the FM-1's): the network at half rate, the pair's mean in, interpolated out, the
 * lines half as long; the times the same, the top darker (~11 kHz). */
#ifndef PD_ROOM_DECIM
#define PD_ROOM_DECIM 1
#endif
#if PD_ROOM_DECIM != 1 && PD_ROOM_DECIM != 2
#error "PD_ROOM_DECIM is 1 or 2"
#endif
/* PD_ROOM_LITE 1 (the FM-1's, the SMK-37's: their CPU): three combs and one all-pass a side, ~60 % of the work */
#ifndef PD_ROOM_LITE
#define PD_ROOM_LITE 0
#endif
#if PD_ROOM_LITE
#define ROOM_COMBS 3
#define ROOM_APS 2               /* L1 R1 */
#define ROOM_OUT 6352            /* (the sides' gain: three combs' tail as loud as four's, x sqrt(4/3)) */
#else
#define ROOM_COMBS 4
#define ROOM_APS 4               /* L1 L2 R1 R2 */
#define ROOM_OUT 5500
#endif
#define ROOM_S_LO 102            /* the size's scale, Q8: 0.4 .. 1.3 */
#define ROOM_S_HI 333
#if PD_ROOM_LITE
static const uint16_t ROOM_COMB[ROOM_COMBS] = { 1116, 1277, 1356 };
static const uint16_t ROOM_AP[ROOM_APS] = { 556, 579 };
#else
static const uint16_t ROOM_COMB[ROOM_COMBS] = { 1116, 1188, 1277, 1356 };   /* samples at 44.1 kHz, x the scale (Freeverb's) */
static const uint16_t ROOM_AP[ROOM_APS] = { 556, 441, 579, 464 };
#endif
#define ROOM_LINE(base) ((uint32_t)(base) * ROOM_S_HI / 256u / PD_ROOM_DECIM + 3u)   /* a comb's ring: its longest + room to read */
#define ROOM_APLINE(base) ((uint32_t)(base) / PD_ROOM_DECIM)

typedef struct {
    int16_t *line[ROOM_COMBS], *ap[ROOM_APS];
    uint16_t len[ROOM_COMBS], aplen[ROOM_APS], w[ROOM_COMBS], apw[ROOM_APS];
    uint32_t cur[ROOM_COMBS], tgt[ROOM_COMBS];   /* the combs' delays, Q8 at the line's rate */
    int32_t lp[ROOM_COMBS], g[ROOM_COMBS];       /* the loops' low-passes; their feedback, Q15 */
    int32_t damp;                                /* the low-pass's hold (Q15): 0 open .. 26000 dark */
    int32_t size, rt;                            /* SIZE's scale (Q8), DCY's time (ms) */
#if PD_ROOM_DECIM == 2
    int32_t acc, pl, pr, ql, qr;                 /* the pair's first input; the last two steps' outputs (the interpolation) */
    uint8_t ph;
#endif
    uint8_t ran;
} room_t;

static size_t room_mem(uint32_t sr)
{
    size_t n = 0;
    (void)sr;
    for (unsigned i = 0; i < ROOM_COMBS; i++) n += ROOM_LINE(ROOM_COMB[i]);
    for (unsigned i = 0; i < ROOM_APS; i++) n += ROOM_APLINE(ROOM_AP[i]);
    return n * sizeof(int16_t);
}

/* a * b >> 15 rounded toward zero (|a| < 2^16, |b| < 2^15): a value it scales down never sticks above zero */
static inline int32_t mulz(int32_t a, int32_t b)
{
    const int32_t p = a * b;
    return (p + ((p >> 31) & 32767)) >> 15;   /* (no branch: a negative product's floor moved up to its ceiling) */
}

/* 2^-x, x in Q16 (0 .. 16), Q15: the feedback for a fall of x octaves of level a pass */
static int32_t exp2_neg(uint32_t x)
{
    static const uint16_t F[17] = { 32768, 31379, 30048, 28774, 27554, 26386, 25268, 24196, 23170, 22188, 21247, 20347,
                                    19484, 18658, 17867, 17110, 16384 };   /* 2^(-k/16), Q15 */
    uint32_t i = x >> 16, f = x & 0xFFFFu, k = f >> 12, r = f & 4095u;
    int32_t v;
    if (i > 15) return 0;
    v = F[k] - (int32_t)(((uint32_t)(F[k] - F[k + 1]) * r) >> 12);
    return v >> i;
}

/* each comb's feedback for the time asked: a pass of L samples falls by 60 dB L / (fs RT), 2^-(L 9.966 / (fs RT)) */
static void room_gains(room_t *r)
{
    for (unsigned i = 0; i < ROOM_COMBS; i++) {
        const uint32_t ls = (uint32_t)ROOM_COMB[i] * (uint32_t)r->size >> 8;   /* samples at 44.1 kHz */
        /* x = 9.966 ls / (44.1 rt) octaves, Q16: ls * 14810 / rt (14810 = 9.966 * 65536 / 44.1) */
        const uint32_t x = ls * 14810u / (uint32_t)r->rt;
        int32_t g = exp2_neg(x);
        r->g[i] = g > 32112 ? 32112 : g;   /* (0.98 at most) */
    }
}

static void room_set(void *st, unsigned id, int32_t v)
{
    room_t *r = st;
    v = pd_clamp(v, 0, PD_PARAM_MAX);
    if (id == PD_ROOM_SIZE) {
        r->size = ROOM_S_LO + ((v * (ROOM_S_HI - ROOM_S_LO)) >> 15);
        for (unsigned i = 0; i < ROOM_COMBS; i++) {
            r->tgt[i] = ((uint32_t)ROOM_COMB[i] * (uint32_t)r->size) / PD_ROOM_DECIM;   /* Q8 */
            if (!r->ran) r->cur[i] = r->tgt[i];
        }
    } else if (id == PD_ROOM_DECAY) {   /* 0.2 .. 4 s, exponential: 200 ms x 20^v (0.9 s at the middle) */
        static const uint16_t RT[17] = { 200, 241, 290, 349, 420, 505, 608, 732, 894, 1060, 1276, 1536, 1849, 2226, 2680,
                                         3227, 4000 };
        const int32_t i = v >> 11, f = v & 2047;
        r->rt = RT[i] + (((RT[i + 1 > 16 ? 16 : i + 1] - RT[i]) * f) >> 11);
    } else if (id == PD_ROOM_TONE) {   /* the loop's low-pass: dark below the middle, open above */
        r->damp = v < PD_PARAM_MID ? 26000 - ((v * 13000) >> 14) : 13000 - (((v - PD_PARAM_MID) * 12000) >> 14);
        return;
    } else
        return;
    if (r->rt && r->size) room_gains(r);
}

static void room_reset(void *st)
{
    room_t *r = st;
    for (unsigned i = 0; i < ROOM_COMBS; i++) {
        for (unsigned k = 0; k < r->len[i]; k++) r->line[i][k] = 0;
        r->lp[i] = 0;
        r->cur[i] = r->tgt[i];
    }
    for (unsigned i = 0; i < ROOM_APS; i++)
        for (unsigned k = 0; k < r->aplen[i]; k++) r->ap[i][k] = 0;
#if PD_ROOM_DECIM == 2
    r->acc = r->pl = r->pr = r->ql = r->qr = 0;
    r->ph = 0;
#endif
}

static void room_init(void *st, void *mem, uint32_t sr)
{
    room_t *r = st;
    int16_t *m = mem;
    (void)sr;
    for (unsigned i = 0; i < ROOM_COMBS; i++) { r->line[i] = m; r->len[i] = (uint16_t)ROOM_LINE(ROOM_COMB[i]); m += r->len[i]; }
    for (unsigned i = 0; i < ROOM_APS; i++) { r->ap[i] = m; r->aplen[i] = (uint16_t)ROOM_APLINE(ROOM_AP[i]); m += r->aplen[i]; }
    room_set(r, PD_ROOM_SIZE, PD_PARAM_MID);
    room_set(r, PD_ROOM_DECAY, PD_PARAM_MID);
    room_set(r, PD_ROOM_TONE, PD_PARAM_MID);
    room_reset(r);
}

/* n steps of the network at its rate: x[] in (the send, +-65535), the two sides' tails out. Comb by comb over the steps (each
 * comb's state held while it runs: the same arithmetic as a step at a time, half the cost) */
static void room_net(room_t *r, const int32_t *x, unsigned n, int32_t *ol, int32_t *orr)
{
    int32_t E[PD_BLOCK], O[PD_BLOCK], M[PD_BLOCK], q[PD_BLOCK];   /* the even combs' sum and the odd ones' (three: the first, the
                                                                * last, and the middle one apart, in both sides alike) */
    const int32_t dk = r->damp;
    unsigned k;
    for (k = 0; k < n; k++) { E[k] = 0; O[k] = 0; M[k] = 0; q[k] = lim(x[k]) >> 2; }   /* (the input a quarter: the lines rarely reach the rail) */
    for (unsigned i = 0; i < ROOM_COMBS; i++) {
        int16_t *b = r->line[i];
        const uint32_t len = r->len[i], tg = r->tgt[i];
        const int32_t g = r->g[i];
        int32_t *const sum = PD_ROOM_LITE ? (i == 0 ? E : i == 1u ? M : O) : (i & 1u) ? O : E;
        uint32_t w = r->w[i], cur = r->cur[i];
        int32_t lp = r->lp[i];
        if (cur == tg && !(cur & 255u)) {   /* (still, a whole delay: the read place a ring index of its own; in runs that
                                              * reach neither end of the ring, no wrap tested inside) */
            uint32_t at = w >= (cur >> 8) ? w - (cur >> 8) : w + len - (cur >> 8);
            for (k = 0; k < n;) {
                const uint32_t ra = len - at, rw = len - w, left = n - k;
                uint32_t run = ra < rw ? ra : rw, j;
                const int16_t *pr = b + at;
                int16_t *pw = b + w;
                int32_t *ps = sum + k;
                if (run > left) run = left;
                for (j = 0; j < run; j++) {
                    const int32_t y = pr[j];
                    lp = y + mulz(lp - y, dk);   /* (toward y: never stuck off it) */
                    pw[j] = (int16_t)pd_sat16(q[k + j] + mulz(lp, g));
                    ps[j] += y;
                }
                k += run;
                at += run; if (at == len) at = 0;
                w += run; if (w == len) w = 0;
            }
        } else
            for (k = 0; k < n; k++) {
                uint32_t d, at;
                int32_t y;
                if (cur != tg) {   /* SIZE moved: the delay glides (1/1024 of the way a step, at most 1/8 sample), read between */
                    int32_t dd = (int32_t)(tg - cur), sp = dd >> 10;
                    if (!sp) sp = dd > 0 ? 1 : -1;
                    else if (sp > 32) sp = 32;
                    else if (sp < -32) sp = -32;
                    cur = (uint32_t)((int32_t)cur + sp);
                }
                d = cur >> 8;
                at = w >= d ? w - d : w + len - d;
                y = b[at];
                if (cur & 255u)
                    y += ((b[at ? at - 1u : len - 1u] - y) * (int32_t)(cur & 255u)) >> 8;
                lp = y + mulz(lp - y, dk);
                b[w] = (int16_t)pd_sat16(q[k] + mulz(lp, g));
                w = w + 1u == len ? 0u : w + 1u;
                sum[k] += y;
            }
        r->w[i] = (uint16_t)w; r->cur[i] = cur; r->lp[i] = lp;
    }
    for (k = 0; k < n; k++) {
        /* the sides: all four combs (S) and, for the width, 3/4 of an orthogonal sum (D) one way and the other. Their mono sum is
         * 2 S, every comb in phase: a held chord's tail cannot cancel in mono (two orthogonal sums, tried first, put a C3 saw's
         * tail at -0.87 between the sides). 0.34: about the old room's tail and direct sound together on a held note */
        const int32_t S = E[k] + O[k] + M[k], W = ((E[k] - O[k]) * (PD_ROOM_LITE ? 4 : 3)) >> 2;   /* (three combs: the whole difference) */   /* |S| < 2^17 */
        ol[k] = ((S + W) * ROOM_OUT) >> 14;
        orr[k] = ((S - W) * ROOM_OUT) >> 14;
    }
    for (unsigned a = 0; a < ROOM_APS; a++) {   /* the all-passes, each over the steps (L1 L2 on the left, R1 R2 on the right) */
        int32_t *v = a < ROOM_APS / 2u ? ol : orr;
        int16_t *const bb = r->ap[a];
        const uint32_t alen = r->aplen[a];
        uint32_t aw = r->apw[a];
        for (k = 0; k < n;) {
            uint32_t run = alen - aw, j;
            int16_t *p = bb + aw;
            if (run > n - k) run = n - k;
            for (j = 0; j < run; j++) {
                const int32_t o = p[j], x0 = v[k + j];
                p[j] = (int16_t)pd_sat16(x0 + ((o + (o < 0)) >> 1));
                v[k + j] = o - x0;
            }
            k += run;
            aw += run; if (aw == alen) aw = 0;
        }
        r->apw[a] = (uint16_t)aw;
    }
}

/* the tail alone, both sides (the bus's reverb); in may be l */
void pd_room_stereo(void *st, const pd_sample *in, pd_sample *l, pd_sample *rr, unsigned frames)
{
    room_t *r = st;
    r->ran = 1;
    if (frames > PD_BLOCK) frames = PD_BLOCK;
#if PD_ROOM_DECIM == 2
    {   /* a step for each pair, from the pair's mean, at its second sample; the outputs a pair late: the step before last and
         * the last, halfway between, then the last */
        int32_t xs[PD_BLOCK / 2 + 1], yl[PD_BLOCK / 2 + 1], yr[PD_BLOCK / 2 + 1];
        unsigned i, m = 0, ph = r->ph;
        int32_t acc = r->acc;
        for (i = 0; i < frames; i++) {
            if (!ph) { acc = in[i]; ph = 1; }
            else { xs[m++] = (acc + in[i]) >> 1; ph = 0; }
        }
        room_net(r, xs, m, yl, yr);
        {
            int32_t ql = r->ql, qr = r->qr, pl = r->pl, pr = r->pr;
            for (i = 0, m = 0, ph = r->ph; i < frames; i++) {
                if (!ph) {
                    l[i] = (ql + pl) >> 1;
                    rr[i] = (qr + pr) >> 1;
                    ph = 1;
                } else {
                    l[i] = pl;
                    rr[i] = pr;
                    ql = pl; qr = pr;
                    pl = yl[m]; pr = yr[m]; m++;
                    ph = 0;
                }
            }
            r->ql = ql; r->qr = qr; r->pl = pl; r->pr = pr;
            r->ph = (uint8_t)ph;
            r->acc = acc;
        }
    }
#else
    room_net(r, in, frames, l, rr);
#endif
}

static void room_process(void *st, const pd_sample *in, pd_sample *out, unsigned frames)
{
    int32_t dry[PD_BLOCK], rr[PD_BLOCK];
    for (unsigned i = 0; i < frames; i++) dry[i] = lim(in[i]);
    pd_room_stereo(st, dry, out, rr, frames);
    for (unsigned i = 0; i < frames; i++)   /* the insert: the direct sound (0.78, as before), and the tail's two sides */
        out[i] = ((dry[i] * 25559) >> 15) + ((out[i] + rr[i]) >> 1);
}

static int room_idle(void *st, unsigned frames, int known)   /* (pd_fx_idle) */
{
    room_t *r = st;
    for (unsigned i = 0; i < ROOM_COMBS; i++) if (r->lp[i]) return 0;
#if PD_ROOM_DECIM == 2
    if (r->acc || r->pl || r->pr || r->ql || r->qr) return 0;
#endif
    if (!known) {
        for (unsigned i = 0; i < ROOM_COMBS; i++)
            for (unsigned k = 0; k < r->len[i]; k++) if (r->line[i][k]) return 0;
        for (unsigned i = 0; i < ROOM_APS; i++)
            for (unsigned k = 0; k < r->aplen[i]; k++) if (r->ap[i][k]) return 0;
    }
    r->ran = 1;
    for (unsigned f = 0; f < frames; f++) {   /* (the write places on; the sizes glide on) */
#if PD_ROOM_DECIM == 2
        const unsigned second = r->ph;   /* (a pair's second sample takes the step) */
        r->ph ^= 1u;
        if (!second) continue;
#endif
        for (unsigned i = 0; i < ROOM_COMBS; i++) {
            if (r->cur[i] != r->tgt[i]) {
                int32_t dd = (int32_t)(r->tgt[i] - r->cur[i]), sp = dd >> 10;
                if (!sp) sp = dd > 0 ? 1 : -1;
                else if (sp > 32) sp = 32;
                else if (sp < -32) sp = -32;
                r->cur[i] = (uint32_t)((int32_t)r->cur[i] + sp);
            }
            r->w[i] = (uint16_t)(r->w[i] + 1u == r->len[i] ? 0u : r->w[i] + 1u);
        }
        for (unsigned i = 0; i < ROOM_APS; i++) r->apw[i] = (uint16_t)(r->apw[i] + 1u == r->aplen[i] ? 0u : r->apw[i] + 1u);
    }
    return 1;
}

/* a silent block (its input all zero) of an effect whose last block's output was silent too, without running it: what its
 * process would leave (the output zeros, its LFO's phase and write place on) when its memory is all zero. Returns 0 when it
 * is not (or the effect has no such step): the host runs process. known: the host knows its lines are zero (this returned 1
 * since it last ran process), so they need no scan */
int pd_fx_idle(const PendelDSP *fx, void *st, unsigned frames, int known)
{
    if (fx == &PD_FX_TREMOLO) return trm_idle(st, frames, known);
    if (fx == &PD_FX_PHASER) return phs_idle(st, frames, known);
    if (fx == &PD_FX_FLANGER) return flg_idle(st, frames, known);
    if (fx == &PD_FX_ROOM) return room_idle(st, frames, known);
    if (fx == &PD_FX_DELAY) return pd_dly_idle(st, frames, known);
    return 0;
}

const PendelDSP PD_FX_ROOM = {
    "Room", sizeof(room_t), room_mem, PD_ROOM_PARAMS, ROOM_NAMES,
    room_init, room_process, room_reset, room_set,
};

/* ------------------------------------------------------------------ amp --- */

static const char *const AMP_NAMES[PD_AMP_PARAMS] = { "Model", "Gain", "Bass", "Mid", "Treble", "Level", "Cab" };

/* per model: the first stage's gain (Q8, low .. high), the second's (0 = none), the input's high-pass
 * (one-pole, 2 pi fc / fs Q15: tighter for more gain), the plate's low-pass (Miller, 1 - e^-w Q15), the tone stack's
 * centre (the cutoff scale), the power stage's drive (Q8) */
static const struct {
    int32_t g_lo, g_hi, g2, hp, miller, tone, power;
} AMP_MODEL[PD_AMP_MODELS] = {
    { 0, 0, 0, 0, 0, 0, 0 },
    { 256, 2560, 0, 187, 20680, 14162, 256 },             /* CLEAN: 1 .. 10x, one stage, 40 Hz, 7 kHz, 400 Hz */
    { 512, 10240, 1536, 327, 17790, 16454, 384 },         /* CRUNCH: 2 .. 40x then 6x, 70 Hz, 5.5 kHz, 650 Hz */
    { 1024, 20480, 3072, 560, 17790, 17134, 512 },        /* LEAD: 4 .. 80x then 12x, 120 Hz, 5.5 kHz, 750 Hz */
};

typedef struct {
    int32_t g, xm;              /* Q8; the input that keeps x * g in 32 bits */
    int32_t lp, dx, dy;         /* the plate's low-pass, the coupling capacitor (a DC blocker) */
} tube_stage;

typedef struct {
    uint8_t model, cab;
    int32_t gain_v;
    int32_t hp_c, hp_lp;        /* the input's high-pass */
    tube_stage st[2];
    int32_t tf, tlow, tband;    /* the tone stack: SVF coefficient, states */
    int32_t wb, wm, wt;         /* its bands' weights, Q15 */
    pd_svf cab_hp, cab_lp1, cab_lp2;
    int32_t level, cur;         /* Q16: 0 .. 0.5x (the power stage's full swing to -6 dBFS) */
} amp_t;

#define TONE_Q 39322            /* the stack's damping, 1.2 (Q15): broad bands */

/* lo .. hi along v^2: most of the knob in the low gains, as an audio taper */
static int32_t gain_q8(int32_t lo, int32_t hi, int32_t v) { return lo + (((hi - lo) * ((v * v) >> 15)) >> 15); }

static void amp_stage_gain(amp_t *a)
{
    const int32_t *m = &AMP_MODEL[a->model].g_lo;
    a->st[0].g = gain_q8(m[0], m[1], a->gain_v);
    a->st[1].g = AMP_MODEL[a->model].g2;
    for (unsigned i = 0; i < 2u; i++)
        a->st[i].xm = a->st[i].g ? 0x7FFFFFFF / a->st[i].g : 0;
}

static void amp_set(void *st, unsigned id, int32_t v)
{
    amp_t *a = st;
    v = pd_clamp(v, 0, PD_PARAM_MAX);
    switch (id) {
    case PD_AMP_MODEL:
        a->model = (uint8_t)((v * PD_AMP_MODELS) >> 15);
        a->hp_c = AMP_MODEL[a->model].hp;
        a->tf = pd_lut16(PD_SVF_F, AMP_MODEL[a->model].tone);
        amp_stage_gain(a);
        break;
    case PD_AMP_GAIN:
        a->gain_v = v;
        amp_stage_gain(a);
        break;
    case PD_AMP_BASS: a->wb = v; break;
    case PD_AMP_MID: a->wm = v; break;
    case PD_AMP_TREBLE: a->wt = v; break;
    case PD_AMP_LEVEL: a->level = v; break;
    case PD_AMP_CAB: a->cab = (uint8_t)(v >= 16384); break;
    default: break;
    }
}

static void amp_reset(void *st)
{
    amp_t *a = st;
    a->hp_lp = a->tlow = a->tband = 0;
    for (unsigned i = 0; i < 2u; i++)
        a->st[i].lp = a->st[i].dx = a->st[i].dy = 0;
    a->cab_hp.low = a->cab_hp.band = a->cab_lp1.low = a->cab_lp1.band = a->cab_lp2.low = a->cab_lp2.band = 0;
    a->cur = a->level;
}

static void amp_init(void *st, void *mem, uint32_t sr)
{
    amp_t *a = st;
    (void)mem;
    (void)sr;
    a->cab_hp.mode = PD_SVF_HP;
    a->cab_lp1.mode = a->cab_lp2.mode = PD_SVF_LP;
    pd_svf_set(&a->cab_hp, 6553, 22420);                   /* 80 Hz, damping 0.7: the cabinet's low bump */
    pd_svf_set(&a->cab_lp1, 25602, 10103);                 /* 4.5 kHz, damping 1.41, twice: the speaker's top */
    pd_svf_set(&a->cab_lp2, 25602, 10103);
    amp_set(a, PD_AMP_MODEL, 16384 + 4096);                 /* CRUNCH */
    amp_set(a, PD_AMP_GAIN, 16384);
    amp_set(a, PD_AMP_BASS, 16384);
    amp_set(a, PD_AMP_MID, 16384);
    amp_set(a, PD_AMP_TREBLE, 16384);
    amp_set(a, PD_AMP_LEVEL, 16384);
    amp_set(a, PD_AMP_CAB, 32767);
    amp_reset(a);
}

/* a 12AX7 stage: gain, the curve (PD_TUBE: -2 .. 2 in, halved), the plate's low-pass, the coupling capacitor */
static inline int32_t tube(tube_stage *t, int32_t x, int32_t miller)
{
    int32_t v = pd_clamp((pd_clamp(x, -t->xm, t->xm) * t->g) >> 8, -65535, 65535) + 65536;
    int32_t i = v >> 9, a = PD_TUBE[i], y = (a + (((PD_TUBE[i + 1] - a) * (v & 511)) >> 9)) * 2;
    int32_t o;
    t->lp += ((y - t->lp) * miller) >> 15;                  /* |y - lp| < 2^17, miller < 2^15 */
    o = t->lp - t->dx + ((t->dy * 32604) >> 15);           /* 0.995: ~35 Hz */
    t->dx = t->lp;
    t->dy = lim(o);
    return t->dy;
}

static void amp_process(void *st, const pd_sample *in, pd_sample *out, unsigned frames)
{
    amp_t *a = st;
    int32_t hp = a->hp_lp, hc = a->hp_c, mil = AMP_MODEL[a->model].miller, pw = AMP_MODEL[a->model].power;
    int32_t low = a->tlow, band = a->tband, f = a->tf, wb = a->wb, wm = a->wm, wt = a->wt;
    if (a->model == PD_AMP_OFF) {
        for (unsigned i = 0; i < frames; i++)
            out[i] = in[i];
        return;
    }
    for (unsigned i = 0; i < frames; i++) {
        int32_t x = lim(in[i]), y, high;
        hp += ((x - hp) * hc) >> 15;                        /* the input's coupling: lows out before the gain */
        y = tube(&a->st[0], x - hp, mil);
        if (a->st[1].g)
            y = tube(&a->st[1], y, mil);
        /* the tone stack: low, band and high of one SVF, weighted (all at full: the input back) */
        low = lim(low + ((f * band) >> 15));
        high = lim(y - low - ((TONE_Q * (band >> 1)) >> 14));
        band = lim(band + ((f * high) >> 15));
        y = ((low * wb) >> 15) + ((high * wt) >> 15) + ((((TONE_Q * (band >> 1)) >> 14) * wm) >> 15);
        out[i] = soft((pd_clamp(y, -0x7FFFFF, 0x7FFFFF) * pw) >> 8);   /* the power stage */
    }
    a->hp_lp = hp;
    a->tlow = low;
    a->tband = band;
    if (a->cab) {
        pd_svf_process(&a->cab_hp, out, out, frames);
        pd_svf_process(&a->cab_lp1, out, out, frames);
        pd_svf_process(&a->cab_lp2, out, out, frames);
    }
    {   /* the level, 0 .. 0.5x, ramped across the block */
        int32_t g = a->cur, step = pd_step_per_frame(a->level - g, frames);
        for (unsigned i = 0; i < frames; i++, g += step)
            out[i] = (lim(out[i]) * g) >> 16;
        a->cur = a->level;
    }
}

const PendelDSP PD_FX_AMP = {
    "Amp", sizeof(amp_t), NULL, PD_AMP_PARAMS, AMP_NAMES,
    amp_init, amp_process, amp_reset, amp_set,
};
