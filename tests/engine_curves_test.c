/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* The engines' knobs, held where the 2026-11-26 brush-up brought them (area B): each turns the
 * sound along its whole range and none jumps. tools/engine_sweep.c's measures through the whole audio path; the figures before the
 * change in the comments. */
#define ENGINE_SWEEP_NO_MAIN
#include "../tools/engine_sweep.c"
#include <assert.h>
#include "kreisel_song.h"

static double peak_at(int e, int res) { return reso_peak(e, res, 70, 0); }

/* RES: the peak over the pass band rises evenly from 40 (at 64 it was 1.4 dB, at 120 13: the last tenth did most; Trio's 120 .. 127
 * did nothing) */
static void test_reso(void)
{
    static const int R[] = {40, 56, 72, 88, 104, 120, 127};
    int e, k;
    for (e = 0; e < 3; e += 2) {
        double last = peak_at(e, 0);
        assert(last < 1.0 && peak_at(e, 30) < 1.0);           /* (the defaults, 30 and 40, as they were: no peak yet) */
        for (k = 0; k < 7; k++) {
            const double p = peak_at(e, R[k]);
            if (k) assert(p > last + (k == 6 ? 0.5 : 1.0));   /* every stretch of the knob raises it */
            last = p;
        }
        assert(peak_at(e, 64) > (e == E_RETRO ? 3.5 : 2.5));
        assert(last > (e == E_RETRO ? 16.5 : 11.0));          /* the tops as they were */
    }
    puts("resonance: ok");
}

/* KTR: what it shows, the share of the keys' octaves the cutoff follows (127 followed 42 %, 50 % 21 %); 27, the default, 21 % */
static double follows(int k)
{
    double f[2];
    int j;
    Kt c = {k};
    for (j = 0; j < 2; j++) {
        Ev ev = {0, j ? 60 : 36, 100, 1};
        double pk = 0;
        int i, ip = 0;
        render(E_RETRO, set_ktr, &c, &ev, 1, SR * 2);
        spectrum(SR / 2, 24);
        for (i = 4; i < NFFT / 2 - 4; i++) { double s = 0; int q; for (q = -4; q <= 4; q++) s += P[i + q]; if (s > pk) { pk = s; ip = i; } }
        f[j] = (double)ip * SR / NFFT;
    }
    return 100 * log2(f[1] / f[0]) / 2;
}
static void test_ktr(void)
{
    double a = follows(127), b = follows(64), c = follows(27);
    printf("KTR 127 %.0f %%, 64 %.0f %%, 27 %.0f %%\n", a, b, c);
    assert(a > 90 && a < 110 && b > 42 && b < 58 && c > 15 && c < 27);
    assert(K_ENGINE[E_RETRO].edit[15].def == 27 && K_ENGINE[E_TRIO].edit[14].def == 27);
    puts("key tracking: ok");
}

/* Phase's DCW: the bent waves brighten evenly along it (a saw's log centroid at DCW 64 was 12 % of its way to 127) */
typedef struct { int wave, dcw; } Dc;
static void set_dcw(KApp *a, void *ctx)
{
    const Dc *d = ctx;
    KVal *E = a->params[0][K_PAGE_SOUND] + 4;
    E[4] = (KVal)d->wave; E[6] = (KVal)d->dcw; E[11] = 0; E[2] = 0; E[16] = 0;
    a->params[0][K_PAGE_ENV1][2] = 100;   /* (the DCW envelope held at its top) */
}
static double harm_centroid(int wave, int dcw)   /* log2 of the centroid in harmonics of C3 */
{
    Dc d = {wave, dcw};
    Ev ev = {0, 48, 100, 1};
    const double f0 = 440.0 * pow(2.0, (48 - 69) / 12.0);
    double s = 0, w = 0;
    int k, i;
    render(E_PHASE, set_dcw, &d, &ev, 1, SR);
    for (k = 1; k * f0 < 16000; k++) {
        double re = 0, im = 0;
        for (i = SR / 4; i < SR; i++) { const double a = 2 * M_PI * k * f0 * i / SR; re += L[i] * cos(a); im += L[i] * sin(a); }
        s += (re * re + im * im) * k; w += re * re + im * im;
    }
    return log2(s / w);
}
static void test_dcw(void)
{
    static const int WAVES[] = {0, 1, 3};   /* SAW SQR DSIN */
    int k;
    for (k = 0; k < 3; k++) {
        const double c0 = harm_centroid(WAVES[k], 0), c32 = harm_centroid(WAVES[k], 32), c64 = harm_centroid(WAVES[k], 64), c96 = harm_centroid(WAVES[k], 96),
                     c127 = harm_centroid(WAVES[k], 127), r = (c64 - c0) / (c127 - c0);
        printf("DCW wave %d: %.2f %.2f %.2f %.2f %.2f (half way: %.0f %%)\n", WAVES[k], c0, c32, c64, c96, c127, 100 * r);
        assert(c0 < c32 && c32 < c64 && c64 < c96 && c96 < c127);
        assert(r > 0.35 && r < 0.65);
    }
    assert(K_ENGINE[E_PHASE].edit[6].def == 27 && K_ENGINE[E_PHASE].edit[10].def == 19);
    puts("Phase DCW: ok");
}

/* the engines at their defaults about as loud as each other (Formant was 8 dB under) */
static void test_levels(void)
{
    static const Ev ONE[] = {{0, 60, 100, 1}};
    double r[NENG], lo = 0, hi = -300;
    int e;
    for (e = 0; e < NENG; e++) {
        render(e, 0, 0, ONE, 1, SR);
        r[e] = rms_db(SR / 4, SR);
        if (r[e] > hi) hi = r[e];
        if (e == 0 || r[e] < lo) lo = r[e];
        printf("%s %.1f dB  ", ENAME[e], r[e]);
    }
    printf("\n");
    assert(hi - lo < 4.5);
    puts("levels: ok");
}

/* DRV, DRIVE, FOLD: the first step moves the level by little (it was 1 .. 2 dB, the whole saturation at once) */
static void test_drive(void)
{
    static const struct { int e, idx; } D[] = {{E_RETRO, 14}, {E_TRIO, 15}, {E_PHASE, 15}, {E_PHASE, 13}, {E_DIGITAL, 9}, {E_ORGAN, 15}};
    static const Ev ONE[] = {{0, 48, 100, 1}};
    unsigned k;
    for (k = 0; k < sizeof D / sizeof D[0]; k++) {
        double r[3];
        int v;
        for (v = 0; v < 3; v++) {
            One o = {D[k].idx, v};
            render(D[k].e, set_one, &o, ONE, 1, SR * 7 / 10);
            r[v] = rms_db(SR / 3, SR * 7 / 10);
        }
        assert(fabs(r[1] - r[0]) < 0.15 && fabs(r[2] - r[1]) < 0.15);
    }
    puts("drive: ok");
}

/* the accent: the brightness grows with the velocity over 100, never in one step (111 jumped 0.19 octave) */
static void test_accent(void)
{
    double last = 0;
    int v;
    for (v = 100; v <= 127; v++) {
        Ev ev = {0, 48, v, 1};
        double c;
        render(E_RETRO, 0, 0, &ev, 1, SR / 2);
        spectrum(SR / 10, 1);
        c = centroid_oct();
        if (v > 100) assert(c >= last - 0.002 && c - last < 0.03);
        last = c;
    }
    puts("accent: ok");
}

/* the LFO's square on AMP: its edges eased (-30 dB over 3 kHz of the sine; ATK 0's own note-on is -42) */
static void test_lfo_amp(void)
{
    static const Ck SQR = {0, 20, 63, 3, 0}, SH = {0, 20, 63, 4, 0};
    static const Ev ONE[] = {{0, 45, 100, 1}};
    double ref, a, b;
    render(E_RETRO, set_ck, (void *)&SQR, ONE, 1, SR);
    ref = pow(10, peak_db(SR / 4, SR / 2 - 100) / 20);
    a = hp_peak(SR / 3, SR, ref);
    render(E_RETRO, set_ck, (void *)&SH, ONE, 1, SR);
    ref = pow(10, peak_db(0, SR) / 20);
    b = hp_peak(SR / 3, SR, ref);
    printf("LFO to AMP over 3 kHz: square %.1f dB, S&H %.1f dB\n", a, b);
    assert(a < -38 && b < -42);
    puts("LFO to AMP: ok");
}

/* a slow glide moves smoothly, not in 1/16 semitones (the rise from cycle to cycle scattered 1.7 cents around its mean) */
static void test_glide(void)
{
    static const Ab G = {"glide", E_RETRO, 4, {5, {{1, 110}, {2, 0}, {4, 3}, {7, 0}, {12, 127}}}, -1, 0, 0,
                         {{0, 48, 100, 1}, {SR, 60, 100, 1}, {SR + 100, 48, 0, 0}}, 3};
    double zc[400], ct[400], var = 0;
    int i, n = 0, k;
    render_ab(&G);
    for (i = SR * 13 / 10; i < SR * 22 / 10 && n < 400; i++)
        if (L[i - 1] < 0 && L[i] >= 0) zc[n++] = i - 1 + (-L[i - 1]) / (L[i] - L[i - 1]);
    for (k = 0; k + 2 < n; k++) ct[k] = 1200 * log2((zc[k + 1] - zc[k]) / (zc[k + 2] - zc[k + 1]));
    for (k = 4; k + 6 < n; k++) {
        double m = 0;
        int q;
        for (q = -4; q <= 4; q++) m += ct[k + q];
        var += (ct[k] - m / 9) * (ct[k] - m / 9);
    }
    var = sqrt(var / (n - 10));
    printf("glide: %.3f ct\n", var);
    assert(n > 100 && var < 0.5);
    puts("glide: ok");
}

/* Lofi's SRATE: its first steps hold already (1 .. 7 did nothing) */
static void test_srate(void)
{
    static const Ev ONE[] = {{0, 72, 100, 1}};
    float a[SR / 2];
    One o0 = {3, 0}, o1 = {3, 1};
    render(E_LOFI, set_one, &o0, ONE, 1, SR / 2);
    memcpy(a, L, sizeof a);
    render(E_LOFI, set_one, &o1, ONE, 1, SR / 2);
    assert(memcmp(a, L, sizeof a) != 0);
    puts("srate: ok");
}

/* a song saved before the new curves (its engines at version 1) plays as it did: its RES, KTR, DCW and SRATE moved on load; a song
 * of version 2 keeps them */
static uint16_t crc_ccitt(const uint8_t *p, size_t n)
{
    uint16_t c = 0xFFFF;
    size_t i;
    int k;
    for (i = 0; i < n; i++) { c ^= (uint16_t)((unsigned)p[i] << 8); for (k = 0; k < 8; k++) c = (uint16_t)((c & 0x8000u) ? (c << 1) ^ 0x1021u : c << 1); }
    return c;
}
static void test_song_v1(void)
{
    static KApp a, b;
    static uint8_t buf[1 << 17];
    size_t n, i;
    int marked = 0;
    uint16_t c;
    KVal *E;
    k_init(&a);
    k_track_engine(&a, 0, E_RETRO); E = a.params[0][K_PAGE_SOUND] + 4; E[13] = 60; E[15] = 64;
    k_track_engine(&a, 1, E_PHASE); E = a.params[1][K_PAGE_SOUND] + 4; E[4] = 0; E[6] = 80; E[8] = 5; E[10] = 60;   /* SAW 80, RSAW 60 */
    k_track_engine(&a, 2, E_TRIO); E = a.params[2][K_PAGE_SOUND] + 4; E[13] = 125; E[14] = 30;
    k_track_engine(&a, 3, E_LOFI); E = a.params[3][K_PAGE_SOUND] + 4; E[3] = 60;
    n = k_song_save(&a, buf, sizeof buf);
    assert(n > 0);
    k_init(&b); assert(k_song_load(&b, buf, n) == K_SONG_OK);   /* version 2: as saved */
    assert(b.params[0][K_PAGE_SOUND][4 + 13] == 60 && b.params[1][K_PAGE_SOUND][4 + 6] == 80 && b.params[3][K_PAGE_SOUND][4 + 3] == 60);
    for (i = 0; i + 12 < n; i++)   /* every TRAK's engine version (tag, length, as, uid, version) back to 1 */
        if (!memcmp(buf + i, "TRAK", 4) && buf[i + 11] == 2) { buf[i + 11] = 1; marked++; }
    assert(marked >= 4);   /* (four here; on 8 tracks the others too) */
    c = crc_ccitt(buf, n - 2); buf[n - 2] = (uint8_t)c; buf[n - 1] = (uint8_t)(c >> 8);
    k_init(&b); assert(k_song_load(&b, buf, n) == K_SONG_OK);
    E = b.params[0][K_PAGE_SOUND] + 4; assert(E[13] == 49 && E[15] == 27);              /* RES 60 -> the same damping; KTR 64 -> 27 */
    E = b.params[1][K_PAGE_SOUND] + 4; assert(E[6] == 27 && E[10] == 60);               /* the bent SAW's DCW moved, the resonant one's not */
    E = b.params[2][K_PAGE_SOUND] + 4; assert(E[13] == 126 && E[14] == 13);             /* Trio: its old top (120 .. 127) */
    E = b.params[3][K_PAGE_SOUND] + 4; assert(E[3] == 55);                              /* SRATE: the same hold */
    puts("song version 1: ok");
}

int main(void)
{
    test_levels();
    test_reso();
    test_ktr();
    test_dcw();
    test_drive();
    test_accent();
    test_lfo_amp();
    test_glide();
    test_srate();
    test_song_v1();
    puts("engine_curves_test: ok");
    return 0;
}
