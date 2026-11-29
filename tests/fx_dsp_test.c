/* SPDX-License-Identifier: MPL-2.0
 * The effects' and the mix's behaviour after the DSP brush-up (area A), pinned:
 *  - a knob turned while a low sine plays adds no steps (the delay's TIME and FDBK, the room's SIZE, the depths of CHO, TREMOLO,
 *    WOBBLE, PITCH's FDBK, FILTER's MODE): the high-passed output stays near the still one's;
 *  - the room: its tail falls monotonically longer with DCY, its two sides apart (a mono send made wide), and ends in exact zeros;
 *  - DIST and FUZZ alias under their limits on a high note (ADAA), DIST's drive is heard across its whole range;
 *  - CRUSH's DWN even in octaves, WOBBLE's depth on its square curve, FILTER's cutoff open to the top;
 *  - (with the core) the mix at its defaults: one voice neither thin nor clipped, four tracks without the limiter working hard,
 *    the reverb bus stereo and quiet again after its tail.
 * Built twice: with the core (every check), and from Pendel's sources alone at the FM-1's settings (PD_ROOM_DECIM 2,
 * PD_DLY_DECIM 2: FX_DSP_PENDEL_ONLY, the effects' checks). */
#include "pd_dsp.h"
#include "pd_modules.h"
#include "pd_effects.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#ifndef FX_DSP_PENDEL_ONLY
#include "kreisel.h"
#include "kreisel_audio.h"
#endif

#define SR 44100
#define N (SR * 4 / 32 * 32)   /* (whole blocks of 32) */
#define BLK 32

static int32_t IN[N], OUT[N], OR[N];
static uint8_t ST[2048] __attribute__((aligned(8)));
static int16_t MEM[1 << 16];

static int32_t hv(int v) { return (v * 32767 + 50) / 100; }   /* the host's 0..100 (kreisel_fx.c) */
static void start(const PendelDSP *d, const int *v)
{
    memset(ST, 0, sizeof ST); memset(MEM, 0, sizeof MEM);
    assert(d->state_size <= sizeof ST && (!d->mem_size || d->mem_size(SR) <= sizeof MEM));
    d->init(ST, MEM, SR);
    for (unsigned k = 0; k < d->num_params; k++) d->set_param(ST, k, hv(v[k]));
    d->set_param(ST, PD_HOST_TEMPO, 120);
}
static void sine(double hz, double amp) { for (int i = 0; i < N; i++) IN[i] = (int32_t)lrint(amp * sin(2 * M_PI * hz * i / SR)); }
static double db(double x) { return 10 * log10(x + 1e-30); }

/* the energy of the second difference (a steep high-pass) over the signal's, dB, from `from` on: a smooth low sine has almost
 * none (110 Hz: -72 dB), a step or a corner raises it */
static double rough(const int32_t *x, int from, int to)
{
    double e = 0, s = 0;
    for (int i = from + 2; i < to; i++) { const double d = (double)x[i] - 2.0 * x[i - 1] + x[i - 2]; e += d * d; s += (double)x[i] * x[i]; }
    return db(e / (s + 1));
}
/* a value moved from -> to over 2 s on a 110 Hz sine, a step a UI frame; how rough it is against the roughest of it held at
 * either end or the middle (what the value itself does to the sound) */
static double moved(const PendelDSP *d, int *v, int k, int from, int to)
{
    double still = -300, mv;
    sine(110, 8192);
    for (int w = 0; w < 3; w++) {
        double r;
        v[k] = w == 0 ? from : w == 1 ? (from + to) / 2 : to; start(d, v);
        memcpy(OUT, IN, sizeof OUT);
        for (int i = 0; i < N; i += BLK) d->process(ST, OUT + i, OUT + i, BLK);
        r = rough(OUT, SR, N);
        if (r > still) still = r;
    }
    v[k] = from; start(d, v);
    memcpy(OUT, IN, sizeof OUT);
    for (int i = 0; i < N; i += BLK) {
        if (i % 735 < BLK) d->set_param(ST, (unsigned)k, hv(from + (int)((double)(to - from) * (i < SR ? 0 : i > 3 * SR ? 2 * SR : i - SR) / (2 * SR))));
        d->process(ST, OUT + i, OUT + i, BLK);
    }
    mv = rough(OUT, SR, N);
    printf("  %-8s %d %3d->%3d  still %6.1f  moving %6.1f dB\n", d->name, k, from, to, still, mv);
    return mv - still;
}

/* a small FFT: the energy off a note's harmonics, over the whole (Blackman-Harris), dB */
#define NF 16384
static double RE[NF], IM[NF];
static double alias_db(const int32_t *x, double f0)
{
    double tot = 0, off = 0;
    for (int i = 0; i < NF; i++) {
        const double t = 2 * M_PI * i / (NF - 1);
        RE[i] = x[i] * (0.35875 - 0.48829 * cos(t) + 0.14128 * cos(2 * t) - 0.01168 * cos(3 * t)); IM[i] = 0;
    }
    for (int i = 1, j = 0; i < NF; i++) {
        int b = NF >> 1;
        for (; j & b; b >>= 1) j ^= b;
        j ^= b;
        if (i < j) { double q = RE[i]; RE[i] = RE[j]; RE[j] = q; q = IM[i]; IM[i] = IM[j]; IM[j] = q; }
    }
    for (int m = 2; m <= NF; m <<= 1)
        for (int k = 0; k < m / 2; k++) {
            const double wr = cos(-2 * M_PI * k / m), wi = sin(-2 * M_PI * k / m);
            for (int i = k; i < NF; i += m) {
                const int q = i + m / 2;
                const double tr = RE[q] * wr - IM[q] * wi, ti = RE[q] * wi + IM[q] * wr;
                RE[q] = RE[i] - tr; IM[q] = IM[i] - ti; RE[i] += tr; IM[i] += ti;
            }
        }
    for (int i = (int)(20.0 * NF / SR); i < NF / 2; i++) {
        const double p = RE[i] * RE[i] + IM[i] * IM[i], f = (double)i * SR / NF;
        int at = 0;
        for (int h = 1; h * f0 < SR / 2; h++) if (fabs(f - h * f0) < 12) { at = 1; break; }
        tot += p;
        if (!at) off += p;
    }
    return db(off / tot);
}
static double alias_of(const PendelDSP *d, const int *v)
{
    sine(2637.02, 8192);
    start(d, v);
    memcpy(OUT, IN, sizeof OUT);
    for (int i = 0; i < N; i += BLK) d->process(ST, OUT + i, OUT + i, BLK);
    return alias_db(OUT + SR, 2637.02);
}

/* the room's tail: an impulse in, the sides out; its time to fall 60 dB (Schroeder, -5 .. -25 dB x 3), ms, and their likeness */
static double room_tail(const int *v, double *corr, int *ends_at)
{
    static double S[N];
    double acc = 0, t5 = -1, t25 = -1, lr = 0, ll = 0, rr = 0;
    int32_t x[BLK];
    start(&PD_FX_ROOM, v);
    for (int i = 0; i < N; i += BLK) {
        for (int j = 0; j < BLK; j++) x[j] = i + j < SR / 10 ? (int32_t)((((uint32_t)(i + j) * 2654435761u) >> 18) & 16383) - 8192 : 0;   /* (a burst) */
        pd_room_stereo(ST, x, OUT + i, OR + i, BLK);
    }
    *ends_at = 0;
    for (int i = N - 1; i >= 0; i--) if (OUT[i] || OR[i]) { *ends_at = i; break; }
    for (int i = N - 1; i >= SR / 10; i--) { acc += (double)OUT[i] * OUT[i] + (double)OR[i] * OR[i]; S[i] = acc; }
    for (int i = SR / 10; i < N && acc > 0; i++) {
        const double d = db(S[i] / acc);
        if (t5 < 0 && d <= -5) t5 = i;
        if (t25 < 0 && d <= -25) { t25 = i; break; }
    }
    for (int i = SR / 10; i < SR / 2; i++) { lr += (double)OUT[i] * OR[i]; ll += (double)OUT[i] * OUT[i]; rr += (double)OR[i] * OR[i]; }
    *corr = lr / sqrt(ll * rr + 1);
    return (t25 - t5) * 3 * 1000.0 / SR;
}

static void effects(void)
{
    int v[8], k;
    double rt, last = 0, corr;
    int ends;
    puts("steps when a value moves (moving - still, dB):");
#define V(a, b, c) (v[0] = (a), v[1] = (b), v[2] = (c), v)
    assert(moved(&PD_FX_DELAY, V(40, 60, 0), 0, 40, 20) < 10);     /* (was +20: the read a sample a sample at 0 or 2x) */
    assert(moved(&PD_FX_DELAY, V(5, 0, 0), 1, 0, 100) < 6);
    assert(moved(&PD_FX_ROOM, V(0, 70, 50), 0, 0, 100) < 6);
    assert(moved(&PD_FX_FLANGER, V(50, 50, 0), 2, 0, 100) < 8);
    assert(moved(&PD_FX_TREMOLO, V(70, 0, 0), 1, 0, 100) < 3);
    assert(moved(&PD_FX_WOBBLE, V(50, 0, 0), 1, 0, 100) < 6);
    assert(moved(&PD_FX_PITCH, V(70, 0, 50), 1, 0, 100) < 3);
    assert(moved(&PD_FX_FILTER, V(60, 50, 0), 2, 0, 100) < 6);

    puts("the room: its time by DCY, its sides, its end");
    for (k = 0; k <= 100; k += 10) {
        rt = room_tail(V(50, k, 50), &corr, &ends);
        printf("  DCY %3d: %6.0f ms  corr %5.2f  silent from %.2f s\n", k, rt, corr, (double)ends / SR);
        assert(rt > last * 1.05);                 /* longer at every step, none flat */
#if PD_ROOM_LITE
        assert(fabs(corr) < 0.6);   /* the two sides apart (a mono send: 1.0 before; three combs: narrower, a burst's
                                                        * tail ~0.5) */
#else
        assert(fabs(corr) < 0.45);                /* the two sides apart (a mono send: 1.0 before) */
#endif
        assert(ends < N - SR / 2);                /* exact zeros before the end (the idle step can take it) */
        last = rt;
    }
    assert(room_tail(V(50, 0, 50), &corr, &ends) < 350 && room_tail(V(50, 100, 50), &corr, &ends) > 1500);
    assert(room_tail(V(50, 50, 50), &corr, &ends) > 400 && room_tail(V(50, 50, 50), &corr, &ends) < 900);   /* (the middle ~0.6 s) */
    {   /* the idle step after the tail: what process would leave (zeros out, nothing written) */
        int32_t z[BLK] = {0};
        room_tail(V(100, 100, 100), &corr, &ends);
        assert(pd_fx_idle(&PD_FX_ROOM, ST, BLK, 0));
        pd_room_stereo(ST, z, OUT, OR, BLK);
        for (k = 0; k < BLK; k++) assert(!OUT[k] && !OR[k]);
    }

    puts("aliasing on E7 (dB off the harmonics)");
    {
        const double d50 = alias_of(&PD_FX_DRIVE, V(50, 100, 50)), d100 = alias_of(&PD_FX_DRIVE, V(100, 100, 50));
        const double f50 = alias_of(&PD_FX_FUZZ, V(50, 50, 50)), f100 = alias_of(&PD_FX_FUZZ, V(100, 50, 50));
        printf("  DIST 50 %.1f  100 %.1f   FUZZ 50 %.1f  100 %.1f\n", d50, d100, f50, f100);
        assert(d50 < -45 && d100 < -22);
        assert(f50 < -20 && f100 < -19);          /* (before: -15 and -13) */
    }

    puts("curves");
    {   /* DIST's drive: the distortion grows over the whole knob (it was full by a quarter) */
        double prev = -1e9, first = 0;
        for (k = 0; k <= 100; k += 10) {
            double e = 0, h = 0;
            sine(220, 8192); start(&PD_FX_DRIVE, V(k, 100, 50));
            memcpy(OUT, IN, sizeof OUT);
            for (int i = 0; i < N; i += BLK) PD_FX_DRIVE.process(ST, OUT + i, OUT + i, BLK);
            {   /* the fundamental's share by a projection onto the sine and cosine at 220 Hz */
                double c = 0, s = 0;
                for (int i = SR; i < 3 * SR; i++) { c += OUT[i] * cos(2 * M_PI * 220 * i / SR); s += OUT[i] * sin(2 * M_PI * 220 * i / SR); e += (double)OUT[i] * OUT[i]; }
                h = 2 * (c * c + s * s) / (2 * SR);
            }
            {
                const double thd = db((e - h) / e);
                printf("  DIST DRIV %3d: thd %6.1f dB\n", k, thd);
                if (!k) first = thd;
                assert(thd > prev + 0.25 || k == 0);   /* rising at every step */
                if (k == 30) assert(thd < first + 25 && thd < -18);   /* (a third of the way: still well short of the top) */
                prev = thd;
            }
        }
    }
    {   /* CRUSH's DWN: the hold's length even in octaves, 1 .. 50 samples */
        double hold[11];
        for (k = 0; k <= 10; k++) {
            int changes = 0;
            sine(997, 8192); start(&PD_FX_CRUSH, V(0, k * 10, 50));
            memcpy(OUT, IN, sizeof OUT);
            for (int i = 0; i < N; i += BLK) PD_FX_CRUSH.process(ST, OUT + i, OUT + i, BLK);
            for (int i = SR + 1; i < 3 * SR; i++) changes += OUT[i] != OUT[i - 1];
            hold[k] = 2.0 * SR / changes;
        }
        printf("  CRUSH DWN hold: 0 %.2f  50 %.2f  100 %.2f samples\n", hold[0], hold[5], hold[10]);
        assert(hold[0] < 1.05 && hold[10] > 45 && hold[10] < 55);
        assert(hold[5] > 5.5 && hold[5] < 9);    /* sqrt(50) ~ 7 at the middle (it was 25) */
        for (k = 1; k <= 10; k++) assert(hold[k] / hold[k - 1] > 1.25 && hold[k] / hold[k - 1] < 1.8);   /* each tenth ~ the same ratio */
    }
    {   /* WOBBLE's depth: +-0.6 semitone at the middle (it was +-1.2), the top as before */
        double cents[3];
        for (k = 0; k < 3; k++) {
            int last2 = -1, lo = 1 << 30, hi = 0;
            sine(440, 8192); start(&PD_FX_WOBBLE, V(50, k * 50, 0));
            memcpy(OUT, IN, sizeof OUT);
            for (int i = 0; i < N; i += BLK) PD_FX_WOBBLE.process(ST, OUT + i, OUT + i, BLK);
            for (int i = SR / 2; i < N; i++) if (OUT[i - 1] < 0 && OUT[i] >= 0) {
                const int at = (int)(((double)i - (double)OUT[i] / (OUT[i] - OUT[i - 1])) * 256);
                if (last2 >= 0) { const int per = at - last2; if (per < lo) lo = per; if (per > hi) hi = per; }
                last2 = at;
            }
            cents[k] = 1200 * log2((double)hi / lo) / 2;
        }
        printf("  WOBBLE DPTH: 0 %.1f  50 %.1f  100 %.1f cents\n", cents[0], cents[1], cents[2]);
        assert(cents[0] < 2 && cents[1] > 40 && cents[1] < 80 && cents[2] > 200);
    }
    {   /* FILTER: a low-pass at CUT 100 passes 15 kHz within 3 dB (the Chamberlin form stopped at ~7 kHz) */
        double a = 0, b = 0;
        sine(15000, 8192); start(&PD_FX_FILTER, V(100, 0, 0));
        memcpy(OUT, IN, sizeof OUT);
        for (int i = 0; i < N; i += BLK) PD_FX_FILTER.process(ST, OUT + i, OUT + i, BLK);
        for (int i = SR; i < 2 * SR; i++) { a += (double)OUT[i] * OUT[i]; b += (double)IN[i] * IN[i]; }
        printf("  FILTER LP CUT 100 at 15 kHz: %.1f dB\n", db(a / b));
        assert(db(a / b) > -3);
    }
#undef V
}

#ifndef FX_DSP_PENDEL_ONLY
/* the mix at its defaults (k_audio_*): peaks, the limiter, the reverb bus */
static float MB[2 * N];
static void mix(int tracks, int notes, int send1, int release, double *peak, double *red, double *corr, int *silent_at)
{
    static KApp g;
    static KAudio a;
    static const int CH[6] = {48, 55, 60, 64, 67, 72};
    double lr = 0, ll = 0, rr = 0;
    int t, k, done = 0;
    uint32_t red_max = 0;
    k_init(&g);
    for (t = 0; t < K_TRACKS; t++) { k_track_engine(&g, t, t % 7); g.params[t][K_PAGE_MIXER][2] = (KVal)(t < tracks ? send1 : 0); }
    k_audio_init(&a, SR);
    k_audio_sync(&a, &g);
    for (t = 0; t < tracks; t++) for (k = 0; k < notes; k++) k_audio_note(&a, t, CH[k], 100, 1);
    while (done < N) {
        if (release && done == 22016) for (t = 0; t < tracks; t++) for (k = 0; k < notes; k++) k_audio_note(&a, t, CH[k], 0, 0);
        k_audio_render(&a, MB + 2 * done, BLK);
        if (a.lim_red > red_max) red_max = a.lim_red;
        done += BLK;
        if (done % 736 == 0) k_audio_sync(&a, &g);
    }
    *peak = 0; *silent_at = 0;
    for (k = 0; k < 2 * N; k++) { if (fabs(MB[k]) > *peak) *peak = fabs(MB[k]); if (MB[k] != 0.f) *silent_at = k / 2; }
    *peak = 20 * log10(*peak + 1e-12);
    *red = red_max ? -20 * log10(1 - red_max / 65536.0) : 0;
    for (k = SR * 6 / 10; k < SR * 12 / 10; k++) { lr += (double)MB[2 * k] * MB[2 * k + 1]; ll += (double)MB[2 * k] * MB[2 * k]; rr += (double)MB[2 * k + 1] * MB[2 * k + 1]; }
    *corr = lr / sqrt(ll * rr + 1e-30);
}
/* the limiter on a held six-note Retro chord at MASTER 100 (6 .. 8 dB into it): its gain over the held part, the spread */
static double held_chord_swing(double *transient_back)
{
    static KApp g;
    static KAudio a;
    static const int CH[6] = {48, 55, 60, 64, 67, 72};
    int k, done = 0;
    double lo = 1e9, hi = -1e9;
    k_init(&g);
    k_track_engine(&g, 0, 0);
    g.master = 100;
    k_audio_init(&a, SR);
    k_audio_sync(&a, &g);
    for (k = 0; k < 6; k++) k_audio_note(&a, 0, CH[k], 100, 1);
    while (done < N) {
        k_audio_render(&a, MB, BLK);
        if (done >= SR) { const double gd = -20 * log10(1 - a.lim_red / 65536.0); if (gd < lo) lo = gd; if (gd > hi) hi = gd; }
        done += BLK;
        if (done % 736 == 0) k_audio_sync(&a, &g);
    }
    {   /* a short over (a hit) comes back fast as before: one loud block, then quiet; the reduction ~0.3 s later */
        int32_t pk = 0;
        k_init(&g);
        g.master = 100;
        k_audio_init(&a, SR);
        k_audio_sync(&a, &g);
        k_audio_note(&a, 0, 72, 127, 1);
        for (k = 0; k < 6; k++) k_audio_note(&a, 0, CH[k], 127, 1);
        for (done = 0; done < BLK * 4; done += BLK) k_audio_render(&a, MB, BLK);
        for (k = 0; k < 6; k++) k_audio_note(&a, 0, CH[k], 0, 0);
        k_audio_note(&a, 0, 72, 0, 0);
        (void)pk;
        for (done = 0; done < SR * 3 / 10; done += BLK) k_audio_render(&a, MB, BLK);
        *transient_back = -20 * log10(1 - a.lim_red / 65536.0);
    }
    return hi - lo;
}
static void mixing(void)
{
    double pk, red, corr;
    int silent;
    puts("the mix at its defaults");
    mix(1, 1, 0, 0, &pk, &red, &corr, &silent);
    printf("  one voice: peak %.1f dBFS, limiter %.1f dB\n", pk, red);
    assert(pk > -20 && pk < -6 && red == 0);
    mix(4, 1, 0, 0, &pk, &red, &corr, &silent);
    printf("  four tracks, a voice each: peak %.1f dBFS, limiter %.1f dB\n", pk, red);
    assert(pk < -0.9 && red < 2.5);   /* (1.6 dB with the engines' levels of 2026-11-26) */
    mix(1, 1, 100, 1, &pk, &red, &corr, &silent);
    printf("  one voice into the reverb at 100, let go at 0.5 s: peak %.1f dBFS, limiter %.1f dB, its tail's sides %.2f, silent from %.2f s\n",
           pk, red, corr, (double)silent / SR);
    assert(pk < -0.9 && red < 3);
    assert(corr < 0.6);                   /* (it was one signal on both sides: 1.00) */
    assert(silent < N - SR / 2);          /* digital silence after the tail (the master's idle path) */
    {
        double back, sw = held_chord_swing(&back);
        printf("  a held six-note chord at MASTER 100: the limiter's gain moves %.1f dB (it was 6.2); a short over: %.2f dB left after 0.3 s\n", sw, back);
        assert(sw < 4);
        assert(back < 1);
    }
}
#endif

int main(void)
{
    effects();
#ifndef FX_DSP_PENDEL_ONLY
    mixing();
#endif
    puts("fx_dsp_test: ok");
    return 0;
}
