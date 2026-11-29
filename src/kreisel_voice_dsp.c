/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
 * From Felucca-Engines' dsp.c (the author's own, relicensed MPL-2.0 for Kreisel, 2026-11-07). */
/* Shared DSP building blocks for the Felucca engines (all fixed point).
 * Voice output convention: add sample * amp to out[], where a full-scale
 * oscillator at amp = 1.0 (Q15 32767) contributes VOICE_FS. */
#define VOICE_FS 24000           /* per-voice level: one voice peaks near -6 dBFS before the master */

/* ---------------------------------------------------------- the rate --- */
/* FS is a build-time choice: the tables header (tools/gen_engine_tables.py --fs RATE) defines it, 44100 by
 * default. The engines were designed at 44.1 kHz; what they time in samples or blocks is moved to FS here,
 * at compile time (no cost a sample). At 44100 every macro below is the constant it replaced: the output
 * is bit for bit what it always was. */
#if !defined(FS) || !defined(CTL)
#error "dsp.c: the tables header (FS, CTL, ...) comes first"
#endif
#if FS < 32000 || FS > 192000
#error "dsp.c: FS is supported from 32000 to 192000"
#endif
#if FS != 44100 && !defined(FE_RATE_CONSTS)
#error "dsp.c: FS is not 44100: make the tables header with tools/gen_engine_tables.py --fs FS (the rate constants)"
#endif
/* FE_OCT: octaves from 44.1 kHz to FS, rounded (0 at 32 .. 62.3 kHz, 1 to 124.7 kHz, 2 above): a one-pole
 * or a block-rate smoother written as a shift (x += (y - x) >> s) keeps its corner with s + FE_OCT */
#if FS < 62367
#define FE_OCT 0
#elif FS < 124734
#define FE_OCT 1
#else
#define FE_OCT 2
#endif
#if FS == 44100
#define FE_T(n) (n)              /* a count of samples (or blocks) at 44.1 kHz -> the same time at FS */
#define FE_HOLD(n) (n)           /* the same for a sample hold, 1 (none) stays 1 */
#else
#define FE_RATE_Q16 ((uint32_t)((65536ull * FS + 22050u) / 44100u))   /* FS / 44100, Q16 */
#define FE_T(n) ((int32_t)(((uint32_t)(n) * FE_RATE_Q16 + 32768u) >> 16))
#define FE_HOLD(n) ((n) <= 1 ? (n) : FE_T(n))
#endif
/* the per-sample / per-block constants that need more than a shift: their 44.1 kHz values (the generator
 * writes them for any other rate; `gen_engine_tables.py --check src/dsp.c` checks these against it) */
#ifndef FE_RATE_CONSTS
#define FE_NOISE_PINK0_P 32690   /* NOISE: the pink poles (Kellet), Q15, and their input gains */
#define FE_NOISE_PINK0_G 3245
#define FE_NOISE_PINK1_P 31555
#define FE_NOISE_PINK1_G 9716
#define FE_NOISE_PINK2_P 18678
#define FE_NOISE_PINK2_G 17247
#define FE_NOISE_BROWN_P 32580   /* the brown pole, its gain */
#define FE_NOISE_BROWN_G 3480
#define FE_WHEEL_PDEC_SLOW 65457 /* WHEEL percussion decay a block, Q16: tau 0.6 s */
#define FE_WHEEL_PDEC_FAST 65219 /* tau 0.15 s */
#define FE_WHEEL_CLKDEC 24576    /* WHEEL key click decay a block, Q15: tau ~2.5 ms */
#define fe_pole(a) (a)           /* a one-pole coefficient (Q15) designed at 44.1 kHz, at FS */
#else
static inline int32_t fe_pole(int32_t a)                /* a: 0..32767 */
{
    int32_t i = a >> 8;
    return FE_POLE[i] + (((FE_POLE[i + 1] - FE_POLE[i]) * (a & 255)) >> 8);
}
#endif

static inline int32_t mulq15(int32_t a, int32_t b) { return (a * b) >> 15; }
/* a * k / 65536 without 64-bit: a up to 2^31, k Q16 */
static inline int32_t mulq16(int32_t a, uint32_t k)
{
    return (int32_t)(((a >> 16) * (int32_t)k) + (int32_t)(((uint32_t)(a & 0xFFFF) * k) >> 16));
}
static inline int32_t clamp(int32_t v, int32_t lo, int32_t hi) { return v < lo ? lo : v > hi ? hi : v; }
/* a * b and x << n wrapped to 32 bits in unsigned arithmetic (defined in C; a signed overflow or a left shift
 * of a negative value is not), back to int32_t modulo 2^32 (GCC, Clang): the bits a two's-complement multiply
 * or shift gives */
static inline int32_t mul_wrap(int32_t a, int32_t b) { return (int32_t)((uint32_t)a * (uint32_t)b); }
static inline int32_t shl(int32_t x, uint32_t n) { return (int32_t)((uint32_t)x << n); }
/* (x g) >> sh for g >= 0, exactly as the 64-bit product shifted, in 32-bit pieces (no 64-bit multiply: on the FM-1 each is a
 * call of its own, kreisel_mul.h): x = q 2^sh + r, r in [0, 2^sh), so (x g) >> sh = q g + (r g >> sh). It holds while
 * |x >> sh| g < 2^31 and (2^sh - 1) g < 2^32: the caller's bound */
static inline int32_t mulsh_32(int32_t x, uint32_t g, int sh)
{
    return (x >> sh) * (int32_t)g + (int32_t)(((uint32_t)x & ((1u << sh) - 1u)) * g >> sh);
}
/* the velocity's scale (velc Q12, at most 127 x 4096 at velocity 1): |s| up to 2^24 */
static inline int32_t vel_mul(int32_t s, int32_t velc) { return mulsh_32(s, (uint32_t)velc, 12); }

/* sine, linearly interpolated between the 1024 table points (plain lookup: THD -55 dB) */
static inline int32_t sine_i(uint32_t ph)
{
    uint32_t i = ph >> 22;
    int32_t a = SINE[i], b = SINE[i + 1u];   /* (1025 points: the last is the first again) */
    return a + (((b - a) * (int32_t)((ph >> 7) & 0x7FFFu)) >> 15);
}
static inline int32_t osc_sine(uint32_t ph) { return sine_i(ph); }

/* polyBLEP residual (Q15) around a wrap of a phase accumulator */
static inline int32_t blep(uint32_t ph, uint32_t inc)
{
    uint32_t d = inc >> 15;
    int32_t x;
    if (!d)
        return 0;
    if (ph < inc) {
        x = (int32_t)(ph / d);                       /* 0..32767 */
        return x + x - ((x * x) >> 15) - 32768;
    }
    if (ph > 0xFFFFFFFFu - inc) {
        x = -(int32_t)((0xFFFFFFFFu - ph) / d);       /* -32767..0 */
        return ((x * x) >> 15) + x + x + 32768;
    }
    return 0;
}

static inline int32_t osc_saw(uint32_t ph, uint32_t inc)
{
    return ((int32_t)(ph >> 16) - 32768) - blep(ph, inc);
}

static inline int32_t osc_pulse(uint32_t ph, uint32_t inc, uint32_t pw)
{
    return (osc_saw(ph, inc) - osc_saw(ph + pw, inc)) >> 1;
}

/* a hard sync's jump, band-limited (polyBLEP with any height). The master wrapped between this sample and the next, u (Q15) of a
 * sample before the next: the slave's value jumps by h (its wave at phase 0 minus where it was, Q15 units). This sample takes pre,
 * the next takes post (the slave's plain value there plus post, in place of its own edge correction). Sum of products in 32 bits:
 * |h| <= 65536 */
static inline void sync_blep(int32_t h, int32_t u, int32_t *pre, int32_t *post)
{
    const int32_t a = (u * u) >> 15, t = 32768 - u, b = (t * t) >> 15;   /* (1 - tau)^2, tau^2: tau the time to the jump */
    *pre = (h * (a >> 1)) >> 15;
    *post = -((h * (b >> 1)) >> 15);
}
/* u for sync_blep: how far past the master's wrap its next phase nx is, in samples (Q15, 0 .. 32767); 0 when inc is tiny */
static inline int32_t sync_frac(uint32_t nx, uint32_t inc)
{
    const uint32_t d = inc >> 15;
    uint32_t u;
    if (!d) return 0;
    u = nx / d;
    return u > 32767u ? 32767 : (int32_t)u;
}

static inline int32_t osc_tri(uint32_t ph)
{
    int32_t s = (int32_t)(ph >> 15);                 /* 0..131071 */
    return s < 65536 ? s - 32768 : 98303 - s;
}

/* the triangle with its two corners band-limited (polyBLAMP, two samples each): near a corner, d samples from it (Q15), the
 * slope's change 2k (k the rise a sample) rounds it by 2k (1 - d)^3 / 6, up at the bottom, down at the top. inc 0: the plain one */
/* the corners are rounded only over ~690 Hz (inc 2^26): under it their alias is far down already and the FM-1 is spared the
 * tests (Trio's six voices cost +5.5 % with them on every note, 2026-11-21) */
#define TRI_BL_INC (1u << 26)
static inline int32_t osc_tri_bl(uint32_t ph, uint32_t inc)
{
    const uint32_t q = inc >> 15, h = ph ^ 0x80000000u;   /* (h: the phase from the top corner) */
    int32_t y = osc_tri(ph), d, e, sign;
    if (inc < TRI_BL_INC) return y;   /* (low notes: the plain triangle, as it was) */
    if (ph < inc) { d = (int32_t)(ph / q); sign = 1; }                          /* just after the bottom */
    else if (ph > 0xFFFFFFFFu - inc) { d = (int32_t)((0xFFFFFFFFu - ph) / q); sign = 1; }   /* just before it */
    else if (h < inc) { d = (int32_t)(h / q); sign = -1; }                      /* just after the top */
    else if (h > 0xFFFFFFFFu - inc) { d = (int32_t)((0xFFFFFFFFu - h) / q); sign = -1; }   /* just before it */
    else return y;
    e = 32768 - (d > 32767 ? 32767 : d);
    e = (((e * e) >> 15) * e) >> 15;                                            /* (1 - d)^3, Q15 */
    e = (int32_t)(((uint32_t)q * (uint32_t)e) >> 15);                           /* x k (q: the rise a sample) */
    return y + sign * ((e * 10923) >> 15);                                      /* / 3 */
}

/* tanh(x / 32768) * 32767, linearly interpolated (a plain lookup gives
 * 256-unit steps, audible on quiet signals) */
static inline int32_t softclip(int32_t x)
{
    int32_t a = x < 0 ? -x : x, i = a >> 8, y;
    if (i >= 256)
        y = TANH_Q15[256];                           /* continuous with the table */
    else
        y = TANH_Q15[i] + (((TANH_Q15[i + 1] - TANH_Q15[i]) * (a & 255)) >> 8);
    return x < 0 ? -y : y;
}

/* a drive's or a fold's first steps (1 .. DRV_IN - 1): the shaped signal at DRV_IN's strength, mixed in by drv / DRV_IN, so turning it
 * up from 0 moves the sound a little at a time (at 1 the whole curve came in at once: 1 .. 2 dB quieter and a sixth of the knob's
 * whole change in its first step, 2026-11-26). From DRV_IN on, as it was. |wet - dry| < 2^26 */
#define DRV_IN 16
static inline int32_t drv_amt(int32_t drv) { return drv < DRV_IN ? DRV_IN : drv; }
static inline int32_t drv_in(int32_t dry, int32_t wet, int32_t drv) { return drv < DRV_IN ? dry + (((wet - dry) * drv) >> 4) : wet; }

/* xorshift32 */
static inline uint32_t noise32(int32_t *st)
{
    uint32_t s = (uint32_t)*st;
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    *st = (int32_t)s;
    return s;
}

/* Trapezoidal SVF (A. Simper), unconditionally stable. Coefficients per
 * block in Q13; signals stay within +-150000 so products fit in 32 bits. */
typedef struct { int32_t a1, a2, a3; } tsvf_t;
static inline void tsvf_coef_k(tsvf_t *c, int32_t cut, int32_t k)   /* cut: 0..127 << 8, k: damping Q12 */
{
    int32_t i, g, den;
    cut = clamp(cut, 0, 127 << 8);
    i = cut >> 8;
    g = SVF_G[i];
    if (i < 127)                                       /* between table points: sweeps without 128 steps */
        g += ((SVF_G[i + 1] - g) * (cut & 255)) >> 8;
    den = 4096 + ((g * (g + k)) >> 12);
    c->a1 = (int32_t)((4096u << 13) / (uint32_t)den);
    c->a2 = (c->a1 * g) >> 12;
    c->a3 = (c->a2 * g) >> 12;
}
static inline void tsvf_coef(tsvf_t *c, int32_t cut, int32_t reso)   /* reso 0..127: damping 2.0 .. ~0.15 */
{
    tsvf_coef_k(c, cut, 8192 - reso * 7600 / 127);
}

/* RES (0 .. 127) as the damping k (Q12) of Retro's and Trio's filters. Up to 40 as tsvf_coef (k 2.0 .. 1.42: no peak yet, the
 * defaults, 30 and 40, bit for bit), then k falls exponentially to 0.145 at 127: the peak over the pass band rises evenly, about
 * 0.2 dB a step (k linear, as tsvf_coef, gave 1.4 dB at 64 and 13 at 120: half the knob did little, the last tenth most;
 * 2026-11-26). top: the table's index at RES 127, Q8 (87 << 8: k 0.145; Trio stops at 0.24, as its old cap of 120) */
static const uint16_t RES_K[88] = {   /* 5799 x (592 / 5799)^(i / 87) */
    5799, 5649, 5503, 5360, 5221, 5086, 4955, 4826, 4701, 4580, 4461, 4346, 4233, 4124, 4017, 3913,
    3811, 3713, 3617, 3523, 3432, 3343, 3256, 3172, 3090, 3010, 2932, 2856, 2782, 2710, 2640, 2572,
    2505, 2440, 2377, 2316, 2256, 2197, 2140, 2085, 2031, 1978, 1927, 1877, 1829, 1781, 1735, 1690,
    1647, 1604, 1562, 1522, 1483, 1444, 1407, 1370, 1335, 1300, 1267, 1234, 1202, 1171, 1141, 1111,
    1082, 1054, 1027, 1000, 974, 949, 925, 901, 877, 855, 833, 811, 790, 770, 750, 730,
    711, 693, 675, 657, 640, 624, 608, 592,
};
static inline int32_t res_k(int32_t res, int32_t top)
{
    int32_t x, i;
    res = clamp(res, 0, 127);
    if (res <= 40) return 8192 - res * 7600 / 127;
    x = (res - 40) * top / 87;   /* Q8 */
    i = x >> 8;
    return i >= 87 ? RES_K[87] : RES_K[i] + (((RES_K[i + 1] - RES_K[i]) * (x & 255)) >> 8);
}

/* key tracking (KTR 0 .. 127, the percent the screen shows) as the cutoff's offset (1/256 of a CUT step) from C4: at 127 the cutoff
 * follows the key an octave an octave (a CUT step is 1/14.02 of an octave: 18.69 a 1/16 semitone; 4855 / 32768 x 127 = 18.82). It
 * was KTR >> 4 a 1/16 semitone: 127 followed 42 %, "50 %" 21 % (2026-11-26); 27, the new default, gives exactly what 64 gave (4 a
 * 1/16 semitone: the excess, 13 |d| / 2^15, rounds away under 2520) */
static inline int32_t ktr_cut(int32_t ktr, int32_t pitch16)
{
    const int32_t d = pitch16 - 60 * 16, a = ((clamp(ktr, 0, 127) * (d < 0 ? -d : d)) * 4855) >> 15;
    return d < 0 ? -a : a;
}

/* the coefficients' ramp across a block (CTL = 32) when the cutoff moved since the last (an LFO or an envelope on it): a step at
 * the block's edge was a zipper (a fast LFO on the filter: -71 dB of the signal over 4 kHz, -80 at rest). *prev: the last block's
 * cutoff + 1 (0: none yet), kept by the engine; at rest it is the same filter, bit for bit. Returns 1 when it ramps (q, d set) */
typedef struct { int32_t q1, q2, q3, d1, d2, d3; } tsvf_ramp_t;
static inline int tsvf_ramp(tsvf_ramp_t *r, const tsvf_t *c, int32_t cut, int32_t k, int32_t *prev)
{
    const int32_t was = *prev - 1;
    tsvf_t c0;
    cut = clamp(cut, 0, 127 << 8);
    *prev = cut + 1;
    if (was < 0 || was == cut) return 0;
    tsvf_coef_k(&c0, was, k);
    r->q1 = c0.a1 << 5; r->q2 = c0.a2 << 5; r->q3 = c0.a3 << 5;   /* (Q13 << 5: a 32nd of the way a sample, at the end exactly c) */
    r->d1 = c->a1 - c0.a1; r->d2 = c->a2 - c0.a2; r->d3 = c->a3 - c0.a3;
    return 1;
}
static inline void tsvf_ramp_step(tsvf_ramp_t *r, tsvf_t *c)
{
    r->q1 += r->d1; r->q2 += r->d2; r->q3 += r->d3;
    c->a1 = r->q1 >> 5; c->a2 = r->q2 >> 5; c->a3 = r->q3 >> 5;
}

static inline int32_t tsvf_lp(const tsvf_t *c, int32_t in, int32_t *ic1, int32_t *ic2)
{
    int32_t v3 = in - *ic2;
    int32_t v1 = (c->a1 * *ic1 + c->a2 * v3) >> 13;
    int32_t v2 = *ic2 + ((c->a2 * *ic1 + c->a3 * v3) >> 13);
    *ic1 = clamp(2 * v1 - *ic1, -150000, 150000);
    *ic2 = clamp(2 * v2 - *ic2, -150000, 150000);
    return v2;
}

/* amplitude ramp over the block. Blocks are always CTL long, so x / CTL is a
 * shift (rounded towards zero, as a division); the compiler at -Os keeps
 * even constant divisions as a hardware divide, once per sample and voice */
#define CTL_LOG2 5
#if (1 << CTL_LOG2) != CTL
#error "CTL_LOG2 does not match CTL"
#endif
static inline int32_t amp_at(const vmod_t *m, uint32_t i)
{
    int32_t x = (m->amp1 - m->amp0) * (int32_t)i;
    return m->amp0 + ((x + ((x >> 31) & (CTL - 1))) >> CTL_LOG2);
}

/* a voice's sample s (Q15) at the amplitude ramp's sample i, scaled to the voice level (VOICE_FS);
 * engines whose signal peaks near half scale add it << 1 */
static inline int32_t voice_amp(int32_t s, const vmod_t *m, uint32_t i)
{
    s = s > 65535 ? 65535 : s < -65535 ? -65535 : s;   /* (a louder engine's peak: kept, as the ramp's product must stay in 32 bits) */
    return mulq15(mulq15(s, amp_at(m, i)), VOICE_FS);
}

/* linear up to k, then a soft knee: only the peaks above k saturate (|y| - k must stay < 2^30) */
static inline int32_t soft_knee(int32_t y, int32_t k)
{
    int32_t a = y < 0 ? -y : y;
    if (a <= k)
        return y;
    a = k + (softclip((a - k) * 2) >> 1);
    return y < 0 ? -a : a;
}

/* phase increment of pitch16 (1/16 semitone) plus ct cents: whole 1/16 semitones from the table,
 * the rest (and fine, in 1/4096) as a factor (1 ct = 2.367 / 4096) */
static inline uint32_t cents_inc(int32_t pitch16, int32_t ct, int32_t fine)
{
    int32_t d16 = ct * 16 / 100, rem = ct * 16 - d16 * 100;          /* rem: 1/1600 semitone */
    uint32_t inc = pitch_inc(clamp(pitch16 + d16, 0, 2047));
    return inc + (uint32_t)((int32_t)(inc >> 12) * (rem * 2367 / 16000 + fine));
}
