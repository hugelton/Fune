/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* Kreisel's GRANULAR (shown "Granular"): the track's sample (the Sampler's: src/sample/k_smp.h, the same files, recording and
 * list) played as a cloud of short grains. Linux and macOS only (K_WITH_SAMPLES), never the FM-1. Each voice starts a grain every
 * SIZE / overlap (DENS), up to KGRN_GRAINS at once, each SIZE long under a smooth window (a squared parabola: Hann's shape without
 * a table), read from POS within STRT .. END, scattered by SPRY, moving along at SPD (0: frozen at POS; 100: as fast as the
 * file plays; negative: backwards), at the key's pitch over ROOT (KEY off: ROOT's), TUNE, and JIT cents of chance each; REV is
 * the chance a grain plays backwards. Then the SVF of RETRO (its three taps), the host's ENV 1, LEVEL and VEL as the Sampler.
 * Its parameters, on P_E0 .. (k_smp.h KGRN_*):
 *   SOUND  POS, SIZE (ms), DENS (overlap), SPRY | SPD (%), JIT (cents), ROOT, TUNE (cents)
 *   EDIT   STRT, END, KEY, REV | CUT, RES, TYPE (LP BP HP), ENV | LEVEL, VEL
 * The voice: s[0] samples to the next grain, s[1] its random state (xorshift), s[2] s[3] the filter, s[5] the scan (frames from
 * POS, << 8). The grains: kgrn_g, a part's voices' own (the audio thread's). Read with a Hermite cubic (k_interp.h); SPRY
 * scatters the grains' times too; the level follows the overlap's square root (grains add as noise does). Integer only. */
#define KGRN_GRAINS 8
typedef struct { int64_t p, step; uint32_t wph, winc; uint8_t on; } kgrn_t;   /* wph: the window's place, Q15 << 16 */
static kgrn_t kgrn_g[NPART][NVOICE][KGRN_GRAINS];

static inline uint32_t kgrn_rnd(voice_t *v)   /* xorshift32 on s[1] */
{
    uint32_t x = (uint32_t)v->s[1];
    if (!x) x = 0x9E3779B9u;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    v->s[1] = (int32_t)x;
    return x;
}

static void kgrn_note_on(track_t *t, voice_t *v)
{
    kgrn_t *g = kgrn_g[t - trk][v - t->v];
    int k;
    for (k = 0; k < KGRN_GRAINS; k++) g[k].on = 0;
    v->s[0] = 0;   /* (a grain at once) */
    v->s[1] = (int32_t)(0x2545F491u ^ ((uint32_t)v->note * 2654435761u) ^ (uint32_t)(t - trk) * 40503u ^ (uint32_t)v->age);
    v->s[2] = v->s[3] = 0;
    v->s[5] = 0;
}

static void kgrn_render(track_t *t, voice_t *v, int32_t *out, uint32_t n, const vmod_t *m)
{
    const int16_t *p = t->p + P_E0;
    const ksmp_bind_t *b = &ksmp_b[t - trk];
    kgrn_t *g = kgrn_g[t - trk][v - t->v];
    const int32_t root16 = clamp(p[KGRN_ROOT], 0, 127) * 16, tune = clamp(p[KGRN_TUNE], -99, 99), res = clamp(p[KGRN_RES], 0, 127);
    const uint32_t ft = (uint32_t)clamp(p[KGRN_TYPE], 0, 2);
    const int32_t fk = 8192 - res * 7600 / 127, lev = clamp(p[KGRN_LEVEL], 0, 127) * 258, vs = clamp(p[KGRN_VEL], 0, 127);
    const int32_t cut = (clamp(p[KGRN_CUT], 0, 127) << 8) + m->cutoff;
    const int32_t velc = v->vel ? (int32_t)((((127 - vs) * 127 + vs * (int32_t)v->vel) << 12) / (127 * (int32_t)v->vel)) : 4096;
    const int32_t ov8 = 4 + clamp(p[KGRN_DENS], 0, 127) * 60 / 127;   /* the overlap, eighths: 0.5 .. 8 */
    const uint32_t len = (uint32_t)clamp(p[KGRN_SIZE], 5, 500) * FS / 1000, every = (uint32_t)(len * 8u / (uint32_t)ov8) > 0 ? len * 8u / (uint32_t)ov8 : 1;
    /* the level: 1 / (the window's mean, 8/15, x the overlap's square root): grains from different places add as noise does, by
     * power (1 / the overlap fell ~9 dB from the lowest DENS to the highest); scaled to the default DENS' (overlap 27/8) as before;
     * under an overlap of 1 as at 1 */
    static const int32_t ISQ[61] = {   /* 32768 sqrt(27 / o) for o = 4 .. 64 eighths */
        85134, 76146, 69511, 64355, 60199, 56756, 53843, 51338, 49152, 47224, 45506, 43963, 42567, 41296, 40132, 39062, 38073, 37155, 36301, 35503,
        34756, 34054, 33392, 32768, 32178, 31618, 31086, 30581, 30099, 29640, 29201, 28780, 28378, 27992, 27621, 27265, 26922, 26591, 26273, 25966,
        25669, 25382, 25105, 24836, 24576, 24324, 24079, 23842, 23612, 23388, 23170, 22959, 22753, 22552, 22357, 22167, 21981, 21801, 21624, 21452,
        21283};
    const int32_t gain = (int32_t)(((int64_t)(32768 * 15 / 27) * ISQ[(ov8 < 8 ? 8 : ov8) - 4]) >> 15);
    int64_t rs, re, rl, span, base, scan;
    int64_t step0;
    int32_t ic1 = v->s[2], ic2 = v->s[3], left = v->s[0];
    uint32_t i;
    tsvf_t flt;
    if (!b->f || !k_smp_span(b->n, p[KGRN_STRT], p[KGRN_END], 0, 0, 0, &rs, &re, &rl)) return;
    span = re - rs;
    base = rs + span * clamp(p[KGRN_POS], 0, 127) / 127;
    {   /* the grains' step at no chance: the note over ROOT (KEY off: ROOT's own), TUNE, the file's rate */
        const int32_t p16 = p[KGRN_KEY] ? m->pitch16 : m->pitch16 - (int32_t)v->note * 16 + root16;
        uint32_t inc = cents_inc(p16, tune, 0), inc0 = pitch_inc((uint32_t)root16);
        if (m->fine) inc += (uint32_t)((int32_t)(inc >> 12) * m->fine);
        step0 = (int64_t)((((uint64_t)inc << 16) / (inc0 ? inc0 : 1u)) * b->rate / FS);
        if (step0 > (16 << 16)) step0 = 16 << 16;
    }
    {   /* the scan: SPD % of the file's own speed, frames << 8, round START .. END */
        const int64_t adv = (int64_t)clamp(p[KGRN_SPD], -100, 100) * 256 * (int64_t)b->rate / FS * n / 100;
        scan = (int64_t)v->s[5] + adv;
        if (span > 0) { const int64_t w = span << 8; scan %= w; if (scan < 0) scan += w; }
        v->s[5] = (int32_t)scan;
    }
    tsvf_coef(&flt, cut, res);
    for (i = 0; i < n; i++) {
        int32_t s = 0;
        int k;
        if (--left <= 0) {   /* a grain: where, how fast, which way; when the next (every; SPRY scatters it in time too, up to +-1/2) */
            const int32_t sp = clamp(p[KGRN_SPRY], 0, 127);
            left = (int32_t)every;
            if (sp) { left += (int32_t)(((int64_t)((int32_t)(kgrn_rnd(v) >> 16) - 32768) * (int32_t)every * sp) >> 24); if (left < 1) left = 1; }
            for (k = 0; k < KGRN_GRAINS && g[k].on; k++) {}
            if (k < KGRN_GRAINS) {
                const int32_t spr = clamp(p[KGRN_SPRY], 0, 127), jit = clamp(p[KGRN_JIT], 0, 100), rev = clamp(p[KGRN_REV], 0, 127);
                int64_t at = base + (scan >> 8), st = step0;
                if (spr) at += (int64_t)((int32_t)(kgrn_rnd(v) >> 16) - 32768) * span * spr / 127 / 65536;
                if (span > 0) { at = (at - rs) % span; if (at < 0) at += span; at += rs; }
                if (jit) {
                    const int32_t c = (int32_t)(kgrn_rnd(v) % (uint32_t)(2 * jit + 1)) - jit;
                    st = st * (int64_t)cents_inc(1024, c, 0) / (int64_t)(pitch_inc(1024) ? pitch_inc(1024) : 1);
                }
                if (rev && (int32_t)(kgrn_rnd(v) % 127u) < rev) st = -st;
                g[k].p = at << 16; g[k].step = st; g[k].wph = 0; g[k].winc = (uint32_t)((32768u << 16) / len); g[k].on = 1;
            }
        }
        for (k = 0; k < KGRN_GRAINS; k++) {
            kgrn_t *q = &g[k];
            if (!q->on) continue;
            {
                const int32_t x = (int32_t)(q->wph >> 16), w0 = (int32_t)(((int64_t)4 * x * (32768 - x)) >> 15);   /* 4x(1-x), Q15 */
                const int32_t w = (int32_t)(((int64_t)w0 * w0) >> 15);
                const int32_t a = ksmp_read(b, q->p);
                s += (int32_t)(((int64_t)a * w) >> 15);
            }
            q->p += q->step;
            q->wph += q->winc;
            if (q->wph >= (32768u << 16)) q->on = 0;   /* (a grain past the file's end reads its last point under the window: cut
                                                          * there, it clicked) */
        }
        s = (int32_t)(((int64_t)s * gain) >> 15);
        s = kanalog_tap(&flt, fk, mulq15(s, lev), &ic1, &ic2, ft);
        if (velc != 4096) s = vel_mul(s, velc);
        out[i] += voice_amp(s, m, i);
    }
    v->s[0] = left;
    v->s[2] = ic1; v->s[3] = ic2;
}

static const engine_t ENG_KGRANULAR = {
    .name = "Granular",
    .page_title = {"GRAIN", "PLAY"},
    .note_on = kgrn_note_on,
    .render = kgrn_render,
    .sampled = 1,
};

/* where the grains of track t's voices are, frames (the screen's playheads): how many, at most max */
int k_audio_granular_heads(int t, uint32_t *at, int max)
{
    int k, j, n = 0;
    if (t < 0 || t >= NPART || !ksmp_b[t].f) return 0;
    for (k = 0; k < NVOICE; k++) {
        if (!trk[t].v[k].active) continue;
        for (j = 0; j < KGRN_GRAINS && n < max; j++) {
            const kgrn_t *q = &kgrn_g[t][k][j];
            if (q->on && q->p >= 0 && (q->p >> 16) < (int64_t)ksmp_b[t].n) at[n++] = (uint32_t)(q->p >> 16);
        }
    }
    return n;
}
