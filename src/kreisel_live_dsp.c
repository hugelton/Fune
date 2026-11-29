/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* Live FX, the sound's effects (kreisel_live_dsp.h): on the tracks acted on, summed apart, then into the master before its limiter.
 * Integers only (the FM-1 has no FPU): Q24 samples (full scale 32767 << 9), Q15 gains, 64-bit products where a filter needs them.
 * Each effect's amount glides over ~20 ms, so a key down or up never clicks; a block with nothing playing and nothing ringing is
 * never routed here (kreisel_audio.c mixes as before). Fune's own. */
#include "kreisel_live_dsp.h"
#include "kreisel_mul.h"
#include <string.h>

#define Q15 32768
#define GLIDE 1100   /* an amount's glide a block (32 samples): ~30 blocks, ~22 ms */
#define FX_SOUND_MASK ((1u << LFX_LOW) | (1u << LFX_HIGH) | (1u << LFX_SWEEP) | (1u << LFX_GATE) | (1u << LFX_CRUSH) | (1u << LFX_THROW) | \
                       (1u << LFX_ECHO) | (1u << LFX_WIDE) | (1u << LFX_DUCK) | (1u << LFX_STOP))

/* tan(pi fc / 44100) in Q16 for fc = 20 Hz * 1000^(i / 64) (the filters' cutoff, i 0 .. 64: 20 Hz .. 19 kHz) */
static const int32_t TANQ16[65] = {
    93, 104, 116, 129, 144, 160, 178, 199, 221, 247, 275, 306, 341, 380, 423, 471, 525, 585, 652, 726, 809, 901, 1003, 1118, 1245,
    1387, 1545, 1722, 1918, 2137, 2380, 2652, 2955, 3292, 3668, 4087, 4554, 5075, 5656, 6305, 7029, 7837, 8740, 9750, 10881, 12148,
    13570, 15168, 16969, 19004, 21312, 23940, 26951, 30424, 34466, 39226, 44914, 51846, 60514, 71739, 87003, 109297, 145709, 218174, 296865};
static int32_t tan_at(int32_t i8)   /* i in Q8 (0 .. 64 << 8): between the table's points */
{
    const int32_t i = i8 < 0 ? 0 : i8 > (64 << 8) ? 64 << 8 : i8, k = i >> 8, f = i & 255;
    return k >= 64 ? TANQ16[64] : TANQ16[k] + (((TANQ16[k + 1] - TANQ16[k]) * f) >> 8);
}
/* (64-bit products through kreisel_mul.h: out of line on the FM-1, its CPU's erratum) */
static inline int32_t mul16(int32_t a, int32_t b) { return k_mulsh(a, b, 16); }
static inline int32_t mul15(int32_t a, int32_t b) { return k_mulsh(a, b, 15); }
static inline int32_t sat(int32_t x, int32_t m) { return x > m ? m : x < -m ? -m : x; }

/* a state-variable filter, trapezoidal (stable at any cutoff): g = tan(pi fc / fs), k = 1 / Q (Q16); hp 0 the low-pass, 1 the high */
static void svf_run(KLiveSvf *s, int32_t *x, int side, uint32_t n, int32_t g, int32_t k, int hp, int32_t amt)
{
    const int32_t a1 = (int32_t)(((int64_t)1 << 32) / (65536 + k_mulsh(g, g + k, 16))), a2 = mul16(g, a1), a3 = mul16(g, a2);
    int32_t ic1 = s->ic1[side], ic2 = s->ic2[side];
    uint32_t i;
    for (i = 0; i < n; i++) {
        const int32_t v3 = x[i] - ic2, v1 = mul16(a1, ic1) + mul16(a2, v3), v2 = ic2 + mul16(a2, ic1) + mul16(a3, v3);
        const int32_t y = hp ? x[i] - mul16(k, v1) - v2 : v2;
        ic1 = 2 * v1 - ic1; ic2 = 2 * v2 - ic2;
        x[i] += mul15(y - x[i], amt);
    }
    s->ic1[side] = ic1; s->ic2[side] = ic2;
}
static int32_t damp(int color) { return 92000 - color * 750; }   /* k = 1 / Q: colour 0 soft (Q 0.7) .. 100 sharp (Q ~3.6) */

void k_live_sound_init(KLiveSound *l)
{
    memset(l, 0, sizeof *l);
    l->gate_g = l->duck_g = l->stop_g = Q15;
    l->echo_quiet = 400;   /* (asleep) */
    l->rate = LFX_R16; l->bass = -1;
}
int32_t k_live_period(const KLiveSound *l, int32_t d)
{
    static const uint8_t NUM[LFX_RATES] = {4, 2, 1, 1, 2}, DEN[LFX_RATES] = {1, 1, 1, 2, 3};
    const int r = l->rate >= 0 && l->rate < LFX_RATES ? l->rate : LFX_R16;
    if (d <= 0) d = 5512;   /* (stopped: 120 BPM's) */
    return d * NUM[r] / DEN[r];
}
void k_live_begin(KLiveSound *l)
{
    int k, any = 0;
    for (k = 0; k < LFX_COUNT; k++) {
        const int32_t want = (FX_SOUND_MASK >> k & 1u) && (l->on >> k & 1) ? l->mix[k] * Q15 / 100 : 0;
        int32_t *m = &l->amt[k];
        if (*m < want) *m = *m + GLIDE > want ? want : *m + GLIDE;
        else if (*m > want) *m = *m - GLIDE < want ? want : *m - GLIDE;
        any |= *m != 0;
    }
    l->routed = (uint8_t)(any && l->tmask);
    if (!l->routed) {   /* (all off: the filters forget, so the next starts clean) */
        memset(l->svf, 0, sizeof l->svf);
        l->gate_g = l->duck_g = l->stop_g = Q15; l->hold_n = 0;
    }
}
void k_live_slice(KLiveSound *l)
{
    int t;
    for (t = 0; t < 4; t++) {
        int32_t v = (int32_t)l->pk[t], q = 0, b;   /* (a square root: the level as the ear has it, more or less) */
        for (b = 1 << 14; b; b >>= 1) if ((q + b) * (q + b) <= v) q += b;
        v = q * 100 / 181;
        l->scope.wave[l->scope.wave_w][t] = (uint8_t)(v > 100 ? 100 : v);
        l->pk[t] = 0;
    }
    l->scope.wave_w = (uint8_t)((l->scope.wave_w + 1) % LFX_BARS);
}

void k_live_tick(KLiveSound *l, uint64_t frame, int playing, uint32_t n)
{
    if (!playing && (l->idle_frames += n) >= 2756u) { l->idle_frames = 0; k_live_slice(l); }   /* (stopped: the waveform slides on) */
    else if (playing && l->half_due && l->step_dur > 0 && frame >= l->step_frame + (uint32_t)(l->step_dur / 2)) { l->half_due = 0; k_live_slice(l); }
}
/* the rate's phase at the block's first sample (Q24 of a period) and its step a sample */
static void phase(const KLiveSound *l, uint64_t frame, int playing, uint32_t *ph24, uint32_t *inc24)
{
    const int32_t P = k_live_period(l, l->step_dur);
    uint64_t e;
    if (playing && l->step_dur > 0) e = (uint64_t)(l->steps_n % 48u) * (uint32_t)l->step_dur + (frame - l->step_frame);
    else e = frame;
    *ph24 = (uint32_t)(((e % (uint32_t)P) << 24) / (uint32_t)P);
    *inc24 = (1u << 24) / (uint32_t)P;
}

void k_live_block(KLiveSound *l, int32_t *ll, int32_t *lr, int32_t *sl, int32_t *sr, int32_t *bus0, int bus0_on, uint64_t frame, int playing, uint32_t n)
{
    uint32_t i, ph, inc;
    int32_t *ch[2] = {ll, lr};
    int s;
    phase(l, frame, playing, &ph, &inc);
    if (l->routed) {
        int32_t a;
        if ((a = l->amt[LFX_CRUSH])) {   /* Crush: the bits (16 .. 4) and the rate (held 1 .. 12 samples) */
            const int d = l->depth[LFX_CRUSH], sh = 9 + d * 12 / 100, hold = 1 + (d * (l->color[LFX_CRUSH] + 20)) / 1100;
            for (i = 0; i < n; i++) {
                if (l->hold_n <= 0) { l->hold[0] = (ll[i] >> sh) * (1 << sh); l->hold[1] = (lr[i] >> sh) * (1 << sh); l->hold_n = hold; }
                l->hold_n--;
                ll[i] += mul15(l->hold[0] - ll[i], a); lr[i] += mul15(l->hold[1] - lr[i], a);
            }
        }
        if ((a = l->amt[LFX_LOW])) { const int32_t g = tan_at((64 << 8) - l->depth[LFX_LOW] * 46 * 256 / 100), k = damp(l->color[LFX_LOW]);
            for (s = 0; s < 2; s++) svf_run(&l->svf[0], ch[s], s, n, g, k, 0, a); }
        if ((a = l->amt[LFX_HIGH])) { const int32_t g = tan_at(l->depth[LFX_HIGH] * 48 * 256 / 100 + 256), k = damp(l->color[LFX_HIGH]);
            for (s = 0; s < 2; s++) svf_run(&l->svf[1], ch[s], s, n, g, k, 1, a); }
        if ((a = l->amt[LFX_SWEEP])) {   /* Sweep: a low-pass up and down over the rate (a triangle), the depth its range */
            const uint32_t m = ph + inc * (n / 2);
            const int32_t tri = (int32_t)((m & (1u << 23)) ? (1u << 24) - (m & 0xFFFFFFu) : (m & 0xFFFFFFu)) >> 8;   /* 0 .. 32768 */
            const int32_t g = tan_at((22 << 8) + mul15(l->depth[LFX_SWEEP] * 42 * 256 / 100, tri) * 2), k = damp(l->color[LFX_SWEEP] / 2 + 50);
            for (s = 0; s < 2; s++) svf_run(&l->svf[2], ch[s], s, n, g, k, 0, a);
        }
        if ((a = l->amt[LFX_GATE]) || l->gate_g != Q15) {   /* Gate: open for the colour's part of each period, shut down to the depth */
            const uint32_t duty = (uint32_t)(25 + l->color[LFX_GATE] / 2) * (1u << 24) / 100u;
            const int32_t low = Q15 - mul15(l->depth[LFX_GATE] * Q15 / 100, a);
            uint32_t p = ph;
            for (i = 0; i < n; i++, p += inc) {
                const int32_t tg = (p & 0xFFFFFFu) < duty ? Q15 : low;
                l->gate_g += (tg - l->gate_g) >> 5;   /* (~0.7 ms an edge) */
                ll[i] = mul15(ll[i], l->gate_g); lr[i] = mul15(lr[i], l->gate_g);
            }
            if (!a && l->gate_g > Q15 - 64) l->gate_g = Q15;
        }
        if ((a = l->amt[LFX_DUCK]) || l->duck_g != Q15) {   /* Duck: down at each period's start, back up along a curve */
            const int32_t dep = mul15(l->depth[LFX_DUCK] * Q15 / 100, a);
            uint32_t p = ph;
            for (i = 0; i < n; i++, p += inc) {
                const int32_t u = Q15 - (int32_t)((p & 0xFFFFFFu) >> 9), c = mul15(mul15(u, u), u), tg = Q15 - mul15(dep, c);
                l->duck_g += (tg - l->duck_g) >> 3;
                ll[i] = mul15(ll[i], l->duck_g); lr[i] = mul15(lr[i], l->duck_g);
            }
            if (!a && l->duck_g > Q15 - 64) l->duck_g = Q15;
        }
        if ((a = l->amt[LFX_WIDE])) {   /* Wide: the sides up, and the middle ~9 ms back put to them (a mono sound spreads too) */
            const int32_t sg = Q15 + mul15(l->depth[LFX_WIDE] * Q15 * 3 / 200, a), hg = mul15(l->depth[LFX_WIDE] * Q15 * 2 / 500, a);
            for (i = 0; i < n; i++) {
                const int32_t m = (ll[i] >> 1) + (lr[i] >> 1), d = mul15((ll[i] >> 1) - (lr[i] >> 1), sg);
                const int32_t old = (int32_t)l->wide[(l->wide_w - 384u) & (K_LIVE_WIDE_N - 1)] * (1 << 9), h = mul15(old, hg);
                l->wide[l->wide_w] = (int16_t)sat(m >> 9, 32767);
                l->wide_w = (uint16_t)((l->wide_w + 1u) & (K_LIVE_WIDE_N - 1));
                ll[i] = m + d + h; lr[i] = m - d - h;
            }
        }
        if (l->on >> LFX_STOP & 1 || l->stop_g != Q15) {   /* Stop: over its beat the level and a low-pass fall with the pitch */
            int32_t p16 = 65536;
            if (l->on >> LFX_STOP & 1) {
                const uint64_t beat = (uint64_t)(l->step_dur > 0 ? l->step_dur : 5512) * 4u, e = frame - l->stop_frame;
                p16 = e >= beat ? 0 : 65536 - (int32_t)((e << 16) / beat);
            }
            {   const int32_t tg = k_mulsh(p16, p16, 17), g = tan_at((20 << 8) + mul16(44 << 8, p16));
                for (s = 0; s < 2; s++) if (p16 < 65536) svf_run(&l->svf[3], ch[s], s, n, g, 80000, 0, Q15);
                for (i = 0; i < n; i++) { l->stop_g += (tg - l->stop_g) >> 6; ll[i] = mul15(ll[i], l->stop_g); lr[i] = mul15(lr[i], l->stop_g); }
                if (!(l->on >> LFX_STOP & 1) && l->stop_g > Q15 - 64) l->stop_g = Q15;
            }
        }
    }
    {   /* Throw: into the reverb, the dry let go (its tail rings on in the bus); Echo: into the line at the rate. No reverb on the
         * bus: Throw takes the line, longer */
        const int32_t at = l->routed ? l->amt[LFX_THROW] : 0, ae = l->routed ? l->amt[LFX_ECHO] : 0;
        const int thr_line = at && !bus0_on, line_on = ae || thr_line || l->echo_quiet < 400;
        if (at && bus0_on) for (i = 0; i < n; i++) {
            const int32_t m = (ll[i] >> 1) + (lr[i] >> 1);
            bus0[i] += mul15(m, at) >> 9;
            ll[i] -= mul15(ll[i], at); lr[i] -= mul15(lr[i], at);
        }
        if (line_on) {
            int32_t P = k_live_period(l, l->step_dur) / 4;
            const int32_t fb = thr_line ? 26000 : 9000 + l->color[LFX_ECHO] * 180, ain = ae > at ? ae : at;
            int32_t peak = 0;
            while (P >= K_LIVE_ECHO_N - 1) P /= 2;
            if (P < 8) P = 8;
            for (i = 0; i < n; i++) {
                int32_t out;
                l->echo_acc += ain ? mul15((ll[i] >> 1) + (lr[i] >> 1), ain) >> 2 : 0;
                if (++l->echo_ph >= 4) {   /* a quarter-rate sample: read the line P back, write the input and the feedback */
                    const int32_t rd = (int32_t)l->echo[(uint16_t)(l->echo_w - (uint32_t)P) % K_LIVE_ECHO_N] * (1 << 9);
                    const int32_t w = sat((l->echo_acc + mul15(rd, fb)) >> 9, 32767);
                    l->echo[l->echo_w] = (int16_t)w;
                    l->echo_w = (uint16_t)((l->echo_w + 1u) % K_LIVE_ECHO_N);
                    l->echo_y0 = l->echo_y1; l->echo_y1 = rd;
                    l->echo_acc = 0; l->echo_ph = 0;
                }
                out = l->echo_y0 + (((l->echo_y1 - l->echo_y0) * (int32_t)l->echo_ph) >> 2);   /* (between the last two: no steps heard) */
                if (thr_line) { ll[i] -= mul15(ll[i], at); lr[i] -= mul15(lr[i], at); }
                sl[i] += out; sr[i] += out;
                if (out > peak) peak = out; else if (-out > peak) peak = -out;
            }
            l->echo_quiet = ain || peak > (64 << 9) ? 0 : l->echo_quiet + 1;
            if (l->echo_quiet >= 400) { memset(l->echo, 0, sizeof l->echo); l->echo_y0 = l->echo_y1 = l->echo_acc = 0; }
        }
    }
    if (l->routed) for (i = 0; i < n; i++) { sl[i] += ll[i]; sr[i] += lr[i]; }
    l->busy = (uint8_t)(l->routed || l->echo_quiet < 400);
}

#if K_LIVE_SPEC
/* the spectrum: sixteen band-passes (the filters above, Q ~4) from 40 Hz to 16 kHz on the middle, each band's peak over ~23 ms a
 * column, on a log scale (6 dB a tenth) */
void k_live_spectrum(KLiveSound *l, const int32_t *bl, const int32_t *br, uint32_t n)
{
    int b;
    uint32_t i;
    if (!l->spec_req) return;
    for (b = 0; b < LFX_SPEC_BANDS; b++) {
        KLiveSvf *s = &l->band[b >> 1];
        const int side = b & 1, k = 16384;
        const int32_t g = tan_at((8 << 8) + b * (52 << 8) / (LFX_SPEC_BANDS - 1));
        const int32_t a1 = (int32_t)(((int64_t)1 << 32) / (65536 + k_mulsh(g, g + k, 16))), a2 = mul16(g, a1), a3 = mul16(g, a2);
        int32_t ic1 = s->ic1[side], ic2 = s->ic2[side], pk = l->band_pk[b];
        for (i = 0; i < n; i++) {
            const int32_t x = ((bl[i] >> 1) + (br[i] >> 1)) * 2, v3 = x - ic2, v1 = mul16(a1, ic1) + mul16(a2, v3), v2 = ic2 + mul16(a2, ic1) + mul16(a3, v3);
            const int32_t y = mul16(v1, k) < 0 ? -mul16(v1, k) : mul16(v1, k);
            ic1 = 2 * v1 - ic1; ic2 = 2 * v2 - ic2;
            if (y > pk) pk = y;
        }
        s->ic1[side] = ic1; s->ic2[side] = ic2; l->band_pk[b] = pk;
    }
    if ((l->band_n += n) < 1024u) return;
    l->band_n = 0;
    for (b = 0; b < LFX_SPEC_BANDS; b++) {   /* a column: log2 of the peak, 60 dB shown */
        const uint32_t p = (uint32_t)l->band_pk[b];
        int lg = 0, v;
        uint32_t q = p;
        while (q > 1) { q >>= 1; lg++; }
        v = p ? (lg * 16 + (int)((p >> (lg > 4 ? lg - 4 : 0)) & 15) - 12 * 16) * 100 / (10 * 16) : 0;   /* (2^12 .. 2^22: 0 .. 100) */
        l->scope.spec[l->scope.spec_w][b] = (uint8_t)(v < 0 ? 0 : v > 100 ? 100 : v);
        l->band_pk[b] = 0;
    }
    l->scope.spec_w = (uint8_t)((l->scope.spec_w + 1) % LFX_SPEC_COLS);
}
#else
void k_live_spectrum(KLiveSound *l, const int32_t *bl, const int32_t *br, uint32_t n) { (void)l; (void)bl; (void)br; (void)n; }
#endif
