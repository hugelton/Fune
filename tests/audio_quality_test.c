/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* The sound's quality, held where it was brought: tools/audio_meas.c's cases rendered through
 * the whole audio path, their figures (alias, spur, zipper: dB of the whole, lower is better) under bounds a few dB above what the
 * code gives, each well under what it gave before the change (in the comment). */
#define AUDIO_MEAS_NO_MAIN
#include "../tools/audio_meas.c"
#include <assert.h>
#include <stdlib.h>
/* the low notes item 2 left alone (checked against main c25b158 then: e8545223 7362312e bd25b694 219b414c), taken again after the
 * 22-bit output (item 4), which changes every sample's word */
#define LOW_RSAW 0x8f24d6bdu
#define LOW_SUB 0x60829371u
#define LOW_D3 0xe515ecdfu
#define LOW_D5 0xca2a067au

static double fig(const char *name)
{
    const Case *c = find_case(name);
    assert(c);
    return run(c, 0);
}

/* the largest second difference in the window, over the window's peak: a click stands out of a wave's own edges */
static double d2_peak(void)
{
    double pk = 0, d = 0;
    int i;
    for (i = AT + 2; i < AT + NFFT; i++) {
        const double x = fabs(L[i] - 2 * L[i - 1] + L[i - 2]);
        if (x > d) d = x;
        if (fabs(L[i]) > pk) pk = fabs(L[i]);
    }
    return d / pk;
}

static double mean(void)
{
    double m = 0;
    int i;
    for (i = AT; i < AT + NFFT; i++) m += L[i];
    return m / NFFT;
}

static uint32_t hash_l(void)   /* FNV-1a over the left side's samples as rendered */
{
    uint32_t h = 2166136261u;
    int i, k;
    for (i = 0; i < LEN; i++) {
        uint32_t b;
        memcpy(&b, &L[i], 4);
        for (k = 0; k < 4; k++) h = (h ^ ((b >> (8 * k)) & 255u)) * 16777619u;
    }
    return h;
}
static uint32_t hash_of(const char *name) { fig(name); return hash_l(); }

static void test_sync(void)   /* item 1: hard sync band-limited (Retro, Trio); Trio keeps the fraction of a sample */
{
    double saw_d2, f;
    fig("retro_saw_c5");
    saw_d2 = d2_peak();
    f = fig("retro_sync_c5"); assert(f < -38.0);   /* before -31.8 */
    assert(d2_peak() < saw_d2 * 1.5 && fabs(mean()) < 1e-3);   /* no spike at the sync point, no DC */
    f = fig("retro_sync_c7"); assert(f < -30.0);   /* before -24.0 */
    f = fig("trio_sync_c5"); assert(f < -36.0);     /* before -18.3 */
    assert(d2_peak() < saw_d2 * 1.5 && fabs(mean()) < 1e-3);
    f = fig("trio_sync_c7"); assert(f < -29.0);     /* before -11.5 */
}

static void test_high_notes(void)   /* item 2: Phase's resonant waves and Digital's index held under Nyquist; Phase's sub band-limited */
{
    assert(fig("phase_rsaw_c7") < -31.0);    /* before -23.8 */
    assert(fig("phase_sub_c6") < -40.0);     /* before -26.2 */
    assert(fig("phase_sub_c7") < -38.0);     /* before -23.4 */
    assert(fig("digital_idx_c6") < -31.0);   /* before -21.8 */
    assert(fig("digital_idx_c7") < -30.0);   /* before -1.2 */
    assert(fig("digital_r4_c6") < -25.0);    /* before -3.7 */
    if (getenv("AUDIO_QUALITY_PRINT")) {
        printf("low: %08x %08x %08x %08x\n", hash_of("phase_rsaw_c3"), hash_of("phase_sub_c3"), hash_of("digital_idx_c3"), hash_of("digital_idx_c5"));
        return;
    }
    /* low notes as they were */
    assert(hash_of("phase_rsaw_c3") == LOW_RSAW && hash_of("phase_sub_c3") == LOW_SUB && hash_of("digital_idx_c3") == LOW_D3 &&
           hash_of("digital_idx_c5") == LOW_D5);
}

static void test_mixer_ramps(void)   /* item 3: a moved fader, pan or MASTER, a moving cutoff, ramp across the block (at rest: as before) */
{
    assert(fig("zip_fader") < -54.0);   /* before -48.8 (what is left: a quiet signal over the 16-bit floor) */
    assert(fig("zip_pan") < -72.0);     /* before -62.9 */
    assert(fig("zip_lfo_flt") < -77.0); /* a fast LFO on the filter: the coefficients ramp across the block; before -71.3 (with the
                                         * 22-bit output; -69.5 with the 16-bit), at rest -79.8 */
}

static void test_output22(void)   /* item 4: the output's 22 bits, TPDF dither, the limiter's ceiling and the meters */
{
    static KApp g;
    static int32_t w[2 * 4096];
    KAudio a;
    int i, t, k, low = 0;
    int32_t top = 0;
    uint32_t h1, h2;
    assert(fig("quiet_sine") < -65.0);   /* before -30.0: a -68 dBFS sine's 16-bit truncation */
    h1 = hash_l(); h2 = hash_of("quiet_sine");
    assert(h1 == h2);                    /* the dither is the same each time (KAudio.dith from k_audio_init) */
    for (i = AT; i < AT + NFFT; i++) {   /* the low bits are used: few samples on the old 16-bit grid */
        const int32_t q = (int32_t)lrintf(L[i] * 4194304.f);
        low += (q & 127) == 0;
    }
    assert(low < NFFT / 20);
    /* silence stays digital silence: no note, every word 0 */
    k_init(&g); k_audio_init(&a, 44100); k_audio_sync(&a, &g);
    k_audio_render_s32(&a, w, 4096);
    for (i = 0; i < 2 * 4096; i++) assert(w[i] == 0);
    /* a hot mix: every track a loud chord, the master up. The words never pass the limiter's ceiling (-1 dBFS: 29204 << 7), the
     * output's meter is the words' peak in Q15 */
    k_init(&g); g.master = 100;
    for (t = 0; t < K_TRACKS; t++) { g.params[t][K_PAGE_MIXER][0] = 100; g.params[t][K_PAGE_SOUND][4 + 18] = 127; }
    k_audio_init(&a, 44100); k_audio_sync(&a, &g);
    for (t = 0; t < K_TRACKS; t++) for (k = 0; k < 6; k++) k_audio_note(&a, t, 48 + 4 * k, 127, 1);
    a.pk_out[0] = a.pk_out[1] = 0;
    for (k = 0; k < 10; k++) {
        k_audio_render_s32(&a, w, 4096);
        for (i = 0; i < 2 * 4096; i++) { const int32_t x = w[i] < 0 ? -w[i] : w[i]; if (x > top) top = x; }
    }
    printf("hot: peak word %d (ceiling %d), meter %d %d, reduction %u\n", (int)top, 29204 << 7, a.pk_out[0], a.pk_out[1], (unsigned)a.lim_red);
    assert(a.lim_red > 0 && top <= (29204 << 7) && top > (29000 << 7));
    assert((int)a.pk_out[0] <= 29205 && ((int)a.pk_out[0] > 29000 || (int)a.pk_out[1] > 29000));
}

static void test_organ(void)   /* item 5: Organ's sines interpolated */
{
    assert(fig("organ_8_c4") < -78.0);   /* before -55.0 (a plain lookup of the 1024-point table) */
    assert(fig("organ_8_c6") < -78.0);
}

static double peak_hz(void)   /* the strongest line of the window, parabolic between bins */
{
    const double hz = (double)SR / NFFT;
    int i, pk = 2;
    double a, b, c;
    spectrum(L + AT);
    for (i = 2; i < NFFT / 2 - 1; i++) if (P[i] > P[pk]) pk = i;
    a = log(P[pk - 1] + 1e-30); b = log(P[pk] + 1e-30); c = log(P[pk + 1] + 1e-30);
    return (pk + 0.5 * (a - c) / (a - 2 * b + c)) * hz;
}

/* one bar alone (the others, the percussion, the click off) */
static double organ_bar_hz(int note, int bar)
{
    Case c = {"organ_bar", E_ORGAN, note, M_SPUR, {{0, 0}, {1, 0}, {2, 0}, {3, 0}, {4, 0}, {5, 0}, {14, 0}, {bar, 8}, END}, 0, 0, 0, 0, 0, {0}};
    run(&c, 0);
    return peak_hz();
}

/* the harmonic bars are tempered, as a tonewheel organ's: a chord's partials meet at one pitch and do not beat. With pure ratios
 * C4's 1 3/5' sat 13.7 cents under E4's 2' (~10 Hz apart: the flutter of two notes, 2026-11-24), its 2 2/3' and 1 3/5' 2 cents
 * over G4's 4' and 2' */
static void test_organ_tempered(void)
{
    static const int8_t PAIR[4][4] = {{60, 4, 67, 5},     /* C4 5 1/3'  - G4 8' */
                                      {60, 7, 67, 6},     /* C4 2 2/3'  - G4 4' */
                                      {60, 9, 64, 8},     /* C4 1 3/5'  - E4 2' */
                                      {60, 10, 67, 8}};   /* C4 1 1/3'  - G4 2' */
    int k;
    for (k = 0; k < 4; k++) {
        const double a = organ_bar_hz(PAIR[k][0], PAIR[k][1]), b = organ_bar_hz(PAIR[k][2], PAIR[k][3]), cents = 1200.0 * log2(a / b);
        printf("organ tempered: %.2f Hz against %.2f Hz, %+.2f cents\n", a, b, cents);
        assert(fabs(cents) < 0.5);
    }
}

static void test_triangle(void)   /* item 6: the triangle's corners band-limited (polyBLAMP), Retro and Trio */
{
    assert(fig("retro_tri_c6") < -68.0);   /* before -52.2 */
    assert(fig("retro_tri_c7") < -60.0);   /* before -43.1 */
    assert(fig("trio_tri_c7") < -61.0);    /* before -44.4 */
    assert(fabs(mean()) < 1e-3);
}

/* the engines' sine (fe_tables.h) and Pendel's are one table in the image: the same points */
#define FE_TEST_ONLY
#include "fe_tables.h"
extern const int16_t PD_SINE[1025];
static void test_one_sine(void)
{
    int i;
    for (i = 0; i < 1025; i++) assert(SINE[i] == PD_SINE[i]);
}

/* the effects' idle step (kreisel_fx.c fx_run, pendel pd_fx_idle): a song (tests/fixtures) played, stopped until its effects fall silent, played
 * again; the output with the idle step and without is the same, bit for bit, and the step is taken */
#include "kreisel_fx.h"
#include "fixtures/fixture.h"
static uint32_t song_hash(int off)
{
    static KApp g;
    static float buf[2 * 4410];
    KAudio a;
    uint32_t h = 2166136261u;
    int k, i;
    k_fx_idle_test(off);
    k_init(&g);
    assert(fixture_load(&g) == 0);
    k_audio_init(&a, 44100);
    for (k = 0; k < 140; k++) {   /* 14 s: 4 playing, 6 stopped, 4 playing */
        if (k == 0 || k == 100) { g.playing = 1; k_audio_sync(&a, &g); }
        if (k == 40) { g.playing = 0; k_audio_sync(&a, &g); }
        if (k % 4 == 0) k_audio_sync(&a, &g);
        k_audio_render(&a, buf, 4410);
        for (i = 0; i < 2 * 4410; i++) { uint32_t b; memcpy(&b, &buf[i], 4); h = (h ^ b) * 16777619u; }
    }
    return h;
}
static void test_fx_idle(void)
{
    const uint32_t n0 = k_fx_idle_test(0), on = song_hash(0), n1 = k_fx_idle_test(0), off = song_hash(1);
    k_fx_idle_test(0);
    printf("fx idle: %u blocks idle; with %08x, without %08x\n", (unsigned)(n1 - n0), (unsigned)on, (unsigned)off);
    assert(n1 - n0 > 250 && on == off);   /* (the blocks idle: COLDWIRE's effects, 333; the demo song's of before, more) */
}

int main(void)
{
    test_one_sine();
    test_fx_idle();
    test_sync();
    test_high_notes();
    test_mixer_ramps();
    test_output22();
    test_organ();
    test_organ_tempered();
    test_triangle();
    puts("audio quality: ok");
    return 0;
}
