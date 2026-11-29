/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
 * From Pendel (the author's own), relicensed MPL-2.0 for Kreisel, 2026-11-07. */
#include "pd_modules.h"

#include "pd_osc.h"

/* a gain ramped across the block from *cur to target (both Q15, at most 4x): no zipper noise */
static void ramp_gain(pd_sample *buf, unsigned frames, int32_t *cur, int32_t target)
{
    int32_t g = *cur, step = (target - g) / (int32_t)frames;
    for (unsigned i = 0; i < frames; i++, g += step)
        buf[i] = (pd_clamp(buf[i], -65535, 65535) * (g >> 2)) >> 13;
    *cur = target;
}

/* ---------------------------------------------------------------- synth --- */

static const char *const SYN_NAMES[PD_SYN_PARAMS] = {
    "Wave", "Tune", "Cutoff", "Resonance", "Env Amount", "Attack", "Decay", "Sustain", "Release", "Level",
};

typedef struct {
    pd_osc osc;
    pd_env env;
    pd_svf svf;
    int32_t p[PD_SYN_PARAMS];
    int32_t note, vel, gain;
} synth_t;

static void syn_set(void *st, unsigned id, int32_t v)
{
    synth_t *s = st;
    if (id >= PD_SYN_PARAMS)
        return;
    s->p[id] = pd_clamp(v, 0, PD_PARAM_MAX);
    s->osc.wave = (uint8_t)((s->p[PD_SYN_WAVE] * PD_WAVE_COUNT) >> 15);
    pd_env_set(&s->env, s->p[PD_SYN_ATTACK], s->p[PD_SYN_DECAY], s->p[PD_SYN_SUSTAIN], s->p[PD_SYN_RELEASE]);
    /* tune: +-12 semitones around the middle */
    s->osc.inc = pd_pitch_inc((s->note << 8) + ((s->p[PD_SYN_TUNE] - 16384) * 3072 >> 14));
}

static void syn_reset(void *st)
{
    synth_t *s = st;
    s->env.stage = PD_ENV_IDLE;
    s->env.level = 0;
    s->svf.low = s->svf.band = 0;
    s->gain = 0;
}

static void syn_init(void *st, void *mem, uint32_t sr)
{
    static const int32_t DEF[PD_SYN_PARAMS] = { 0, 16384, 18000, 8000, 12000, 2000, 14000, 20000, 12000, 26000 };
    synth_t *s = st;
    (void)mem;
    (void)sr;
    s->note = 60;
    s->svf.mode = PD_SVF_LP;
    for (unsigned i = 0; i < PD_SYN_PARAMS; i++)
        syn_set(s, i, DEF[i]);
    syn_reset(s);
}

static void syn_process(void *st, const pd_sample *in, pd_sample *out, unsigned frames)
{
    synth_t *s = st;
    (void)in;
    if (s->env.stage == PD_ENV_IDLE && s->gain == 0) {
        for (unsigned i = 0; i < frames; i++)
            out[i] = 0;
        return;
    }
    int32_t amp = pd_env_block(&s->env, frames);
    pd_osc_render(&s->osc, out, frames);
    pd_svf_set(&s->svf, s->p[PD_SYN_CUTOFF] + pd_mulq15(amp, s->p[PD_SYN_ENV_AMOUNT]), s->p[PD_SYN_RESONANCE]);
    pd_svf_process(&s->svf, out, out, frames);
    /* amp * level * velocity, Q15 -> the ramp's Q15 (1x = 32768) */
    int32_t target = pd_mulq15(pd_mulq15(amp, s->p[PD_SYN_LEVEL]), s->vel << 8);
    ramp_gain(out, frames, &s->gain, target);
}

void pd_synth_note_on(void *st, int note, int velocity)
{
    synth_t *s = st;
    s->note = pd_clamp(note, 0, 127);
    s->vel = pd_clamp(velocity, 1, 127);
    syn_set(s, PD_SYN_TUNE, s->p[PD_SYN_TUNE]);
    pd_env_gate(&s->env, 1);
}

void pd_synth_note_off(void *st, int note)
{
    synth_t *s = st;
    if (note < 0 || note == s->note)
        pd_env_gate(&s->env, 0);
}

const PendelDSP PD_SYNTH = {
    "VA Synth", sizeof(synth_t), NULL, PD_SYN_PARAMS, SYN_NAMES,
    syn_init, syn_process, syn_reset, syn_set,
};

/* ----------------------------------------------------------------- gain --- */

static const char *const GAIN_NAMES[PD_GAIN_PARAMS] = { "Gain", "Pan", "Saturate" };

typedef struct {
    int32_t target, cur;
    uint8_t sat;
} gain_t;

static void gain_set(void *st, unsigned id, int32_t v)
{
    gain_t *g = st;
    if (id == PD_GAIN_GAIN)
        g->target = pd_clamp(v, 0, PD_PARAM_MAX) * 4;
    else if (id == PD_GAIN_SAT)
        g->sat = (uint8_t)pd_on(v);
}

static void gain_reset(void *st) { ((gain_t *)st)->cur = ((gain_t *)st)->target; }

static void gain_init(void *st, void *mem, uint32_t sr)
{
    (void)mem;
    (void)sr;
    gain_set(st, PD_GAIN_GAIN, 8192);
    gain_reset(st);
}

static void gain_process(void *st, const pd_sample *in, pd_sample *out, unsigned frames)
{
    gain_t *g = st;
    for (unsigned i = 0; i < frames; i++)
        out[i] = in[i];
    ramp_gain(out, frames, &g->cur, g->target);
    if (g->sat)   /* (up to 4x of +-2.0 in: pd_soft takes any) */
        for (unsigned i = 0; i < frames; i++)
            out[i] = pd_soft(out[i]);
}

const PendelDSP PD_FX_GAIN = {
    "Gain", sizeof(gain_t), NULL, PD_GAIN_PARAMS, GAIN_NAMES,
    gain_init, gain_process, gain_reset, gain_set,
};

/* ---------------------------------------------------------------- drive --- */

static const char *const DRV_NAMES[PD_DRV_PARAMS] = { "Drive", "Tone", "Level" };

typedef struct {
    int32_t pre;               /* Q8: 1x .. 32x */
    int32_t tone;              /* one-pole coefficient, Q15 */
    int32_t level, gain;       /* Q15 */
    int32_t lp;
    int32_t u1, q1;            /* the last sample into the curve (Q15, unclipped) and its square >> 15 (the ADAA) */
} drive_t;

static void drv_set(void *st, unsigned id, int32_t v)
{
    drive_t *d = st;
    v = pd_clamp(v, 0, PD_PARAM_MAX);
    if (id == PD_DRV_DRIVE) {   /* 1x .. 32x, even in dB (2026-11-25: it was even in x, the curve full by a quarter of the knob) */
        const int32_t e = v * 5, base = 256 << (e >> 15);
        d->pre = base + ((base * (e & 32767)) >> 15);   /* (2^frac ~ 1 + frac) */
    }
    else if (id == PD_DRV_TONE)
        d->tone = 1500 + ((v * 31267) >> 15);
    else if (id == PD_DRV_LEVEL)
        d->level = v;
}

static void drv_reset(void *st)
{
    drive_t *d = st;
    d->lp = 0;
    d->u1 = d->q1 = 0;
    d->gain = d->level;
}

static void drv_init(void *st, void *mem, uint32_t sr)
{
    (void)mem;
    (void)sr;
    drv_set(st, PD_DRV_DRIVE, 12000);
    drv_set(st, PD_DRV_TONE, 20000);
    drv_set(st, PD_DRV_LEVEL, 20000);
    drv_reset(st);
}

static void drv_process(void *st, const pd_sample *in, pd_sample *out, unsigned frames)
{
    drive_t *d = st;
    int32_t lp = d->lp, u1 = d->u1, q1 = d->q1;
    for (unsigned i = 0; i < frames; i++) {
        /* x - x^3/3 on x held to +-1 (peaks at 2/3), by its mean over the step from the last sample (pd_adaa_mean: the clip's
         * corners alias far less; 2026-11-25) */
        const int32_t u = (pd_clamp(in[i], -65535, 65535) * d->pre) >> 8;   /* (|u| < 2^21) */
        int32_t y, q = 0;
        if (u >= -32767 && u <= 32767 && u1 >= -32767 && u1 <= 32767) {
            const int32_t h = (u + u1) >> 1;
            q = (u * u) >> 15;
            y = h - ((((h * (q + q1)) >> 15) * 5461) >> 15);
        } else if (u >= 32767 && u1 >= 32767)
            y = 21845;
        else if (u <= -32767 && u1 <= -32767)
            y = -21845;
        else {
            y = pd_adaa_mean(u1, u, -32767, 32767, -21845, 21845, 1);
            if (u >= -32767 && u <= 32767) q = (u * u) >> 15;
        }
        u1 = u; q1 = q;
        lp += pd_mulq15(((y * 3) >> 1) - lp, d->tone);
        out[i] = lp;
    }
    d->lp = lp;
    d->u1 = u1; d->q1 = q1;
    ramp_gain(out, frames, &d->gain, d->level);
}

const PendelDSP PD_FX_DRIVE = {
    "Drive", sizeof(drive_t), NULL, PD_DRV_PARAMS, DRV_NAMES,
    drv_init, drv_process, drv_reset, drv_set,
};

/* --------------------------------------------------------------- filter --- */

static const char *const FLT_NAMES[PD_FLT_PARAMS] = { "Cutoff", "Resonance", "Mode" };

/* a trapezoidal state-variable filter (2026-11-25; it was the Chamberlin form, whose cutoff stops at fs / 6: the top 15 % of
 * CUT did nothing, an open low-pass still cut the top octave): g = tan(pi fc / fs) from PD_TPT_G, stable to the top. The cutoff
 * scale and the resonance (damping 2.0 .. 0.1) as before; LP BP HP. Its coefficients are made when a value is set (a divide
 * then), Q14 */
typedef struct {
    int32_t a1, a2, a3, k;     /* 1 / (1 + g (g + k)), g a1, g a2 (Q14); the damping (Q14) */
    int32_t s1, s2;            /* the integrators' states */
    int32_t cutoff, res;
    uint8_t mode, was;         /* LP BP HP; the last block's (a change crossfades across the block, no click) */
} filter_t;

static void flt_coef(filter_t *f)
{
    const int32_t k = 32768 - ((f->res * 31130) >> 15);   /* 2.0 .. 0.1, Q14 */
    {
        const int32_t i = f->cutoff >> 7, fr = f->cutoff & 127;
        const int32_t gg = PD_TPT_G[i] + ((((int32_t)PD_TPT_G[i + 1 > 256 ? 256 : i + 1] - (int32_t)PD_TPT_G[i]) * fr) >> 7);   /* Q12 */
        const uint32_t den = 4096u + (uint32_t)((gg * (gg + (k >> 2))) >> 12);   /* 1 + g (g + k), Q12 */
        f->k = k;
        f->a1 = (int32_t)((1u << 26) / den);   /* Q14 */
        f->a2 = (f->a1 * gg) >> 12;
        f->a3 = (f->a2 * gg) >> 12;
    }
}
static void flt_set(void *st, unsigned id, int32_t v)
{
    filter_t *f = st;
    v = pd_clamp(v, 0, PD_PARAM_MAX);
    if (id == PD_FLT_CUTOFF)
        f->cutoff = v;
    else if (id == PD_FLT_RESONANCE)
        f->res = v;
    else if (id == PD_FLT_MODE)
        f->mode = (uint8_t)((v * PD_SVF_MODES) >> 15);
    flt_coef(f);
}
static void flt_reset(void *st) { ((filter_t *)st)->s1 = ((filter_t *)st)->s2 = 0; ((filter_t *)st)->was = ((filter_t *)st)->mode; }
static void flt_init(void *st, void *mem, uint32_t sr)
{
    (void)mem;
    (void)sr;
    flt_set(st, PD_FLT_CUTOFF, 20000);
    flt_set(st, PD_FLT_RESONANCE, 6000);
    flt_set(st, PD_FLT_MODE, 0);
    ((filter_t *)st)->was = 0;
}
static inline int32_t flt_pick(int m, int32_t x, int32_t v1, int32_t v2, int32_t k)
{
    return pd_clamp(m == PD_SVF_LP ? v2 : m == PD_SVF_BP ? v1 : x - (((k >> 2) * v1) >> 12) - v2, -65535, 65535);
}
static void flt_process(void *st, const pd_sample *in, pd_sample *out, unsigned frames)
{
    filter_t *f = st;
    const int32_t a1 = f->a1, a2 = f->a2, a3 = f->a3, k = f->k;
    int32_t s1 = f->s1, s2 = f->s2;
    for (unsigned i = 0; i < frames; i++) {
        /* (Zavalishin / Simper) v3 = x - s2, v1 = a1 s1 + a2 v3, v2 = s2 + a2 s1 + a3 v3; the states 2 v - s. |x|, |s| <= 65535,
         * |v3| < 2^17 and the coefficients <= 2^14: the products stay below 2^31 */
        const int32_t x = pd_clamp(in[i], -65535, 65535), v3 = x - s2;
        const int32_t v1 = pd_clamp(((a1 * s1) >> 14) + ((a2 * v3) >> 14), -131071, 131071);
        const int32_t v2 = s2 + ((a2 * s1) >> 14) + ((a3 * v3) >> 14);
        s1 = pd_clamp(2 * v1 - s1, -65535, 65535);
        s2 = pd_clamp(2 * v2 - s2, -65535, 65535);
        out[i] = flt_pick(f->mode, x, v1, v2, k);
        if (f->was != f->mode) {   /* (MODE moved: from the old output to the new across the block) */
            const int32_t o = flt_pick(f->was, x, v1, v2, k), t = (int32_t)((i + 1u) * 1024u / frames);
            out[i] = o + (((out[i] - o) * t) >> 10);
        }
    }
    f->was = f->mode;
    f->s1 = s1;
    f->s2 = s2;
}
const PendelDSP PD_FX_FILTER = {
    "Filter", sizeof(filter_t), NULL, PD_FLT_PARAMS, FLT_NAMES,
    flt_init, flt_process, flt_reset, flt_set,
};

/* ---------------------------------------------------------------- input --- */

static const char *const IN_NAMES[PD_IN_PARAMS] = { "Input Gain", "Gate", "Low Cut" };

typedef struct {
    int32_t gain, cur;         /* Q15, PD_UNIT = 1x, up to 8x */
    int32_t thr;               /* gate threshold, 0 = off */
    int32_t env, gate;         /* follower; gate gain Q15 */
    int32_t hp_c, hp_lp;       /* low-cut coefficient Q15 (0 = off) and its low-pass state */
} input_t;

static void in_set(void *st, unsigned id, int32_t v)
{
    input_t *n = st;
    v = pd_clamp(v, 0, PD_PARAM_MAX);
    if (id == PD_IN_GAIN)
        n->gain = v * 8;
    else if (id == PD_IN_GATE)
        n->thr = (v * (v >> 2)) >> 15;          /* 0 .. 8191 (-12 dBFS), finer at the bottom */
    else if (id == PD_IN_LOWCUT)               /* 2 pi fc / fs, Q15, fc = 20 .. 400 Hz */
        n->hp_c = v ? (int32_t)((uint32_t)(20 + ((v * 380) >> 15)) * 205887u / PD_FS) : 0;
}

static void in_reset(void *st)
{
    input_t *n = st;
    n->cur = n->gain;
    n->env = n->hp_lp = 0;
    n->gate = PD_UNIT;
}

static void in_init(void *st, void *mem, uint32_t sr)
{
    (void)mem;
    (void)sr;
    in_set(st, PD_IN_GAIN, 4096);
    in_reset(st);
}

static void in_process(void *st, const pd_sample *in, pd_sample *out, unsigned frames)
{
    input_t *n = st;
    for (unsigned i = 0; i < frames; i++)
        out[i] = in[i];
    if (n->hp_c) {
        int32_t lp = n->hp_lp;
        for (unsigned i = 0; i < frames; i++) {
            int32_t x = pd_clamp(out[i], -65535, 65535);
            lp += pd_mulq15(x - lp, n->hp_c);
            out[i] = x - lp;
        }
        n->hp_lp = lp;
    }
    if (n->thr) {
        /* peak follower (tau ~23 ms); opens in ~1 ms above the threshold, closes in ~50 ms below half of it */
        int32_t env = n->env, g = n->gate;
        const int32_t open = 744, close = 15; /* precomputed Q15 rates */
        for (unsigned i = 0; i < frames; i++) {
            int32_t a = pd_clamp(out[i] < 0 ? -out[i] : out[i], 0, 65535);
            env -= env >> 10;
            if (a > env)
                env = a;
            if (env > n->thr)
                g = g + open > PD_UNIT ? PD_UNIT : g + open;
            else if (env < n->thr >> 1)
                g = g - close < 0 ? 0 : g - close;
            out[i] = pd_mulq15(pd_clamp(out[i], -65535, 65535) >> 1, g) * 2;
        }
        n->env = env;
        n->gate = g;
    }
    /* ramped like ramp_gain, with the room for 8x: exact at 1x (x * 4096 >> 12) */
    int32_t g = n->cur, step = pd_step_per_frame(n->gain - g, frames);
    for (unsigned i = 0; i < frames; i++, g += step)
        out[i] = (pd_clamp(out[i], -65535, 65535) * (g >> 3)) >> 12;
    n->cur = n->gain;
}

const PendelDSP PD_INPUT = {
    "Input", sizeof(input_t), NULL, PD_IN_PARAMS, IN_NAMES,
    in_init, in_process, in_reset, in_set,
};

/* ---------------------------------------------------------------- delay --- */

static const char *const DLY_NAMES[PD_DLY_PARAMS] = { "Time", "Feedback", "Sync" };

typedef struct {
    int16_t *buf;
    uint32_t len, w;
    uint32_t cur, target;      /* the delay in Q8 samples (DLY_Q); cur glides to target (dly_glide: tape-like, no steps) */
    int32_t fb, fb_cur;        /* Q15, at most 0.9; the feedback in use, ramped to fb across a block when it moves */
    int32_t time;              /* TIME as set */
    uint32_t fs;
    uint8_t sync, bpm;         /* SYNC on; the tempo (PD_HOST_TEMPO) */
    uint8_t ran;               /* it has processed a block: before that a new time is taken at once (no glide from its start) */
#if PD_DLY_DECIM == 2
    uint8_t ph;                /* the input sample of the pair in hand (0, 1) */
    int32_t acc;               /* the pair's first sample, kept until its second comes */
#endif
} delay_t;

/* the longest delay: a second, or less where RAM is short (Kreisel's FM-1 builds it with PD_DLY_MAX_SAMPLES 12000 and
 * PD_DLY_DECIM 2: 0.54 s in 24 KB) */
#ifndef PD_DLY_MAX_SAMPLES
#define PD_DLY_MAX_SAMPLES 0xFFFFFFFFu
#endif
/* the line's rate: 1 (every sample) or 2 (one entry for two samples, their average, read back with linear interpolation:
 * twice the reach in the same memory, a duller echo). Times stay in samples either way. */
#ifndef PD_DLY_DECIM
#define PD_DLY_DECIM 1
#endif
#if PD_DLY_DECIM != 1 && PD_DLY_DECIM != 2
#error "PD_DLY_DECIM is 1 or 2"
#endif
/* the delay's range in samples: at 2, the read needs two whole entries behind the one being filled */
#define DLY_MIN ((uint32_t)(PD_DLY_DECIM == 1 ? 1 : 2 * PD_DLY_DECIM))
#define DLY_MAXC(len) (((len) - 1u) * PD_DLY_DECIM)
#define DLY_Q 8                /* the time's fraction bits (2026-11-25: was whole samples) */

/* the time a sample moves toward its target: 1/4096 of the way (a time constant of ~93 ms), at most a sample a sample (the
 * read at 0 .. 2x speed: a tape's pitch bend, gliding back), at least 1/256 so it lands exactly. A time turned on the knob
 * bends the echoes smoothly instead of stepping a sample a sample at full speed (the octave jumps of before) */
static inline uint32_t dly_glide(uint32_t cur, uint32_t target)
{
    int32_t d = (int32_t)(target - cur), s;
    if (!d) return cur;
    s = d >> 12;
    if (!s) s = d > 0 ? 1 : -1;
    else if (s > 256) s = 256;
    else if (s < -256) s = -256;
    return (uint32_t)((int32_t)cur + s);
}

static uint32_t dly_len(uint32_t sr) { return sr < PD_DLY_MAX_SAMPLES ? sr : PD_DLY_MAX_SAMPLES; }
static size_t dly_mem(uint32_t sr) { return (size_t)dly_len(sr) * sizeof(int16_t); }
static void dly_target(delay_t *d)
{
    uint32_t n;
    if (!d->sync)
        n = 1u + (uint32_t)d->time * (DLY_MAXC(d->len) - 1u) / PD_PARAM_MAX;
    else {   /* a division of the beat; halved (still on the grid) while it is longer than the line */
        n = pd_div_samples(pd_div_index(d->time), d->bpm, d->fs);
        while (n > DLY_MAXC(d->len))
            n >>= 1;
        if (!n) n = 1u;
    }
    if (n < DLY_MIN)
        n = DLY_MIN;
    d->target = n << DLY_Q;
    if (!d->ran)
        d->cur = d->target;
}
static void dly_set(void *st, unsigned id, int32_t v)
{
    delay_t *d = st;
    v = pd_clamp(v, 0, PD_PARAM_MAX);
    if (id == PD_DLY_TIME)
        d->time = v;
    else if (id == PD_DLY_FEEDBACK) {
        d->fb = (v * 29491) >> 15;
        if (!d->ran) d->fb_cur = d->fb;
    } else if (id == PD_DLY_SYNC)
        d->sync = (uint8_t)pd_on(v);
    else if (id == PD_HOST_TEMPO)
        d->bpm = (uint8_t)(v < 20 ? 20 : v > 255 ? 255 : v);
    else
        return;
    if (id != PD_DLY_FEEDBACK)
        dly_target(d);
}
static void dly_reset(void *st)
{
    delay_t *d = st;
    for (uint32_t i = 0; i < d->len; i++)
        d->buf[i] = 0;
    d->cur = d->target;
    d->fb_cur = d->fb;
#if PD_DLY_DECIM == 2
    d->ph = 0;
    d->acc = 0;
#endif
}
static void dly_init(void *st, void *mem, uint32_t sr)
{
    delay_t *d = st;
    d->buf = mem;
    d->len = dly_len(sr);
    d->fs = sr;
    d->bpm = 120;
#if PD_DLY_DECIM == 2
    d->ph = 0;
    d->acc = 0;
#endif
    dly_set(d, PD_DLY_TIME, 12000);
    dly_set(d, PD_DLY_FEEDBACK, 12000);
    d->cur = d->target;
}
static void dly_process(void *st, const pd_sample *in, pd_sample *out, unsigned frames)
{
    delay_t *d = st;
    const uint32_t tg = d->target;
    int32_t fb = d->fb_cur, fstep = d->fb != fb ? pd_step_per_frame(d->fb - fb, frames) : 0;
    d->ran = 1;
#if PD_DLY_DECIM == 2
    /* the write place in samples is 2w + ph; entry k stands for samples 2k and 2k+1. The read place r (Q8 samples) is r / 2
     * entries back: between two entries, interpolated (an odd whole place: their mean, as before 2026-11-25). cur in
     * [4, 2(len-1)] keeps the two entries read written and not yet overwritten. */
    uint32_t w = d->w, len = d->len, cur = d->cur, ph = d->ph, span = (len * 2u) << DLY_Q;
    int32_t acc = d->acc;
    for (unsigned i = 0; i < frames; i++) {
        if (cur != tg) cur = dly_glide(cur, tg);
        uint32_t ws = (2u * w + ph) << DLY_Q, r = (ws >= cur ? ws - cur : ws + span - cur) >> 1, k = r >> DLY_Q, fr = r & 255u;
        int32_t echo = d->buf[k];
        if (fr)
            echo += ((d->buf[k + 1u == len ? 0u : k + 1u] - echo) * (int32_t)fr) >> 8;
        int32_t v = pd_sat16(in[i] + pd_mulq15(echo, fb));
        fb += fstep;
        if (!ph) {
            acc = v;
            ph = 1;
        } else {
            d->buf[w] = (int16_t)((acc + v) >> 1);
            ph = 0;
            if (++w == len)
                w = 0;
        }
        out[i] = echo;
    }
    d->w = w;
    d->cur = cur;
    d->ph = (uint8_t)ph;
    d->acc = acc;
#else
    /* the read place, Q8 samples behind the write place: the whole sample at it and the one before, interpolated (at a whole
     * time the fraction is 0: the sample itself, as before 2026-11-25) */
    uint32_t w = d->w, len = d->len, cur = d->cur;
    for (unsigned i = 0; i < frames; i++) {
        if (cur != tg) cur = dly_glide(cur, tg);
        uint32_t c = cur >> DLY_Q, fr = cur & 255u, r = w >= c ? w - c : w + len - c;
        int32_t echo = d->buf[r];
        if (fr)
            echo += ((d->buf[r ? r - 1u : len - 1u] - echo) * (int32_t)fr) >> 8;
        d->buf[w] = (int16_t)pd_sat16(in[i] + pd_mulq15(echo, fb));
        fb += fstep;
        out[i] = echo;
        if (++w == len)
            w = 0;
    }
    d->w = w;
    d->cur = cur;
#endif
    d->fb_cur = d->fb;
}

/* a silent block with no echo left (pd_fx_idle): what dly_process would do with zeros in, a line of zeros: zeros out, the
 * write place on, the delay gliding on to its time. known: the line is known to be zero (no scan) */
int pd_dly_idle(void *st, unsigned frames, int known)
{
    delay_t *d = st;
#if PD_DLY_DECIM == 2
    if (d->acc) return 0;   /* half a pair still to be written */
#endif
    if (!known)
        for (uint32_t i = 0; i < d->len; i++)
            if (d->buf[i]) return 0;
    d->ran = 1;
    for (unsigned i = 0; i < frames; i++) {
        d->cur = dly_glide(d->cur, d->target);
#if PD_DLY_DECIM == 2
        if (!(d->ph ^= 1u))
#endif
        if (++d->w == d->len) d->w = 0;
    }
    d->fb_cur = d->fb;
    return 1;
}

const PendelDSP PD_FX_DELAY = {
    "Delay", sizeof(delay_t), dly_mem, PD_DLY_PARAMS, DLY_NAMES,
    dly_init, dly_process, dly_reset, dly_set,
};
