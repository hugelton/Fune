/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* sample_meas: the desktop's sample engines (Sampler, Granular, SoundFont) measured through the real audio path (k_audio_*,
 * 44.1 kHz), on WAVs it writes itself. Linux and macOS only.
 *   build/kreisel_sample_meas [DIR]     the table (and, with DIR, each case as DIR/<case>.wav)
 * The figures (dB, lower is better unless said):
 *   pitch   the played tone against the asked one, cents
 *   spur    a sine played off its own pitch: the energy not at the tone it should be (the interpolation's error, an image)
 *   seam    a held loop whose ends do not meet: the energy not at the sine's harmonics, and its click (the largest 2nd difference
 *           over the sine's own, dB: 0 is none)
 *   end     a one-shot whose END falls mid-sound: the largest 2nd difference after its end over the sine's own (a step's click)
 *   rms     Granular: its level as DENS rises (frozen and scattered), dBFS; flat is right */
#include "kreisel.h"
#include "kreisel_audio.h"
#include "kreisel_engine_api.h"
#include "kreisel_plugin.h"
#include "sample/k_smp.h"
#include "sample/k_wav.h"
#include "../tests/sf2_make.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define SR 44100
#define LEN (SR * 2)
static float out[LEN];
static const char *wdir;

static double db(double x) { return x > 1e-30 ? 10.0 * log10(x) : -300.0; }
static int checking, fails;   /* --check: the figures below held (ctest kreisel_sample_dsp_check) */
static void need(int ok, const char *what, double v)
{
    if (!checking) return;
    printf("%s %-50s %8.2f\n", ok ? "  ok" : "FAIL", what, v);
    if (!ok) fails++;
}

static void make(const char *name, double hz, int n)   /* a WAV of a sine at hz (any, not a whole period), n frames */
{
    int16_t *f = malloc((size_t)n * sizeof *f);
    char path[600];
    int i;
    for (i = 0; i < n; i++) f[i] = (int16_t)lrint(20000 * sin(2 * M_PI * hz * i / SR));
    snprintf(path, sizeof path, "%s/%s", k_smp_dir(), name);
    if (k_wav_write(path, f, (uint32_t)n, 1, SR) != K_WAV_OK) { fprintf(stderr, "write %s\n", path); exit(1); }
    free(f);
}
static void wav(const char *name, int n)
{
    char path[600];
    FILE *f;
    uint32_t v, i;
    uint16_t s;
    if (!wdir) return;
    snprintf(path, sizeof path, "%s/%s.wav", wdir, name);
    if (!(f = fopen(path, "wb"))) return;
    fwrite("RIFF", 1, 4, f); v = 36 + (uint32_t)n * 4; fwrite(&v, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f);
    v = 16; fwrite(&v, 4, 1, f); s = 3; fwrite(&s, 2, 1, f); s = 1; fwrite(&s, 2, 1, f);
    v = SR; fwrite(&v, 4, 1, f); v = SR * 4; fwrite(&v, 4, 1, f); s = 4; fwrite(&s, 2, 1, f); s = 32; fwrite(&s, 2, 1, f);
    fwrite("data", 1, 4, f); v = (uint32_t)n * 4; fwrite(&v, 4, 1, f);
    for (i = 0; i < (uint32_t)n; i++) fwrite(&out[i], 4, 1, f);
    fclose(f);
}
static void play(const KApp *g, int note, int n)   /* track 0 holds note for n frames: the left side into out */
{
    static KAudio a;
    float buf[2 * 441];
    int i, k;
    k_audio_init(&a, SR);
    k_audio_sync(&a, g);
    k_audio_note(&a, 0, note, 127, 1);
    for (k = 0; k < n / 441; k++) {
        k_audio_render(&a, buf, 441);
        for (i = 0; i < 441; i++) out[k * 441 + i] = buf[2 * i];
    }
}

#define NF 32768
static float RE[NF], IM[NF];
static double PW[NF / 2];
static void fft(float *re, float *im, int n)
{
    int i, j, k, m;
    for (i = 1, j = 0; i < n; i++) { int b = n >> 1; for (; j & b; b >>= 1) j ^= b; j ^= b; if (i < j) { float t = re[i]; re[i] = re[j]; re[j] = t; t = im[i]; im[i] = im[j]; im[j] = t; } }
    for (m = 2; m <= n; m <<= 1) {
        const double a = -2.0 * M_PI / m;
        for (k = 0; k < m / 2; k++) {
            const float wr = (float)cos(a * k), wi = (float)sin(a * k);
            for (i = k; i < n; i += m) { const int q = i + m / 2; const float tr = re[q] * wr - im[q] * wi, ti = re[q] * wi + im[q] * wr; re[q] = re[i] - tr; im[q] = im[i] - ti; re[i] += tr; im[i] += ti; }
        }
    }
}
static void spec(int at)
{
    int i;
    for (i = 0; i < NF; i++) {
        const double t = 2.0 * M_PI * i / (NF - 1);
        RE[i] = (float)(out[at + i] * (0.35875 - 0.48829 * cos(t) + 0.14128 * cos(2 * t) - 0.01168 * cos(3 * t))); IM[i] = 0;
    }
    fft(RE, IM, NF);
    for (i = 0; i < NF / 2; i++) PW[i] = (double)RE[i] * RE[i] + (double)IM[i] * IM[i];
}
static double peak_hz(double near, double *pw)   /* the strongest bin within 3 % of near, parabolic */
{
    const double hz = (double)SR / NF;
    int i, lo = (int)(near * 0.97 / hz), hi = (int)(near * 1.03 / hz) + 1, pk = lo;
    double a, b, c;
    for (i = lo; i <= hi; i++) if (PW[i] > PW[pk]) pk = i;
    a = log(PW[pk - 1] + 1e-30); b = log(PW[pk] + 1e-30); c = log(PW[pk + 1] + 1e-30);
    if (pw) *pw = PW[pk];
    return (pk + 0.5 * (a - c) / (a - 2 * b + c)) * hz;
}
static double off(double f0, int harm)   /* energy not within 8 Hz of f0 (harm: of k f0), over the whole, above 20 Hz */
{
    const double hz = (double)SR / NF;
    double t = 0, o = 0;
    int i, k;
    for (i = (int)(20 / hz); i < NF / 2; i++) {
        int in = 0;
        t += PW[i];
        for (k = 1; k * f0 < SR / 2 + 10 && !in; k++) { if (fabs(i * hz - k * f0) <= 8) in = 1; if (!harm) break; }
        if (!in) o += PW[i];
    }
    return db(o / t);
}
static double cents(double got, double want) { return 1200 * log2(got / want); }

static KVal *engine(KApp *g, uint32_t uid)
{
    KVal *P;
    int k;
    k_init(g);
    g->sound[0] = k_engine_find(uid);
    P = g->params[0][K_PAGE_SOUND] + 4;
    for (k = 0; k < k_engine_at(g->sound[0])->nparams; k++) P[k] = k_engine_at(g->sound[0])->edit[k].def;
    return P;
}

static void sampler(void)
{
    static KApp g;
    KVal *P = engine(&g, K_SAMPLER_UID);
    static const struct { int note, tune; } PI[] = {{60, 0}, {61, 0}, {67, 0}, {72, 0}, {84, 0}, {48, 0}, {36, 0}, {60, 50}, {60, -33}, {65, 7}};
    static const struct { const char *nm; double hz; int note, tune; } SP[] = {
        {"spur_2k_+5", 2000, 65, 0}, {"spur_2k_-7", 2000, 53, 0}, {"spur_5k_+0.5", 5000, 60, 50}, {"spur_5k_-7", 5000, 53, 0},
        {"spur_9k_-5", 9000, 55, 0}, {"spur_9k_+3", 9000, 63, 0}, {"spur_500_-12.3", 500, 48, -30},
    };
    int i;
    make("s441.wav", 441, SR * 2);
    k_smp_assign(0, "s441.wav");
    printf("Sampler pitch (441 Hz file, ROOT 60):");
    for (i = 0; i < (int)(sizeof PI / sizeof PI[0]); i++) {
        double want = 441 * pow(2, (PI[i].note - 60) / 12.0 + PI[i].tune / 1200.0), got;
        P[KSMP_TUNE] = (KVal)PI[i].tune;
        play(&g, PI[i].note, NF + 4410);
        spec(4410);
        got = peak_hz(want, 0);
        printf("  %d%+d %+.2f ct", PI[i].note, PI[i].tune, cents(got, want));
        need(fabs(cents(got, want)) < 1, "Sampler pitch, cents", cents(got, want));
    }
    P[KSMP_TUNE] = 0;
    printf("\n");
    for (i = 0; i < (int)(sizeof SP / sizeof SP[0]); i++) {
        char nm[32];
        const double want = SP[i].hz * pow(2, (SP[i].note - 60) / 12.0 + SP[i].tune / 1200.0);
        snprintf(nm, sizeof nm, "f%d.wav", (int)SP[i].hz);
        make(nm, SP[i].hz, SR * 2);
        k_smp_assign(0, nm);
        P[KSMP_TUNE] = (KVal)SP[i].tune;
        play(&g, SP[i].note, NF + 4410);
        spec(4410);
        {
            const double o = off(peak_hz(want, 0), 0);
            printf("Sampler %-16s %7.1f dB  (%.0f Hz)\n", SP[i].nm, o, want);
            need(o < (SP[i].hz < 3000 ? -65 : SP[i].hz < 6000 ? -44 : -27), SP[i].nm, o);   /* (the line: -54, -34 .. -40, -22 .. -28) */
        }
        wav(SP[i].nm, NF + 4410);
    }
    P[KSMP_TUNE] = 0;
    {   /* a loop whose ends do not meet: 441 Hz, LPST and END where the sine is at different phases */
        static const struct { const char *nm; int loop, end, lpst, note; } LP[] = {
            {"seam_fwd", 1, 40, 30, 60}, {"seam_fwd_short", 1, 9, 90, 60}, {"seam_ping", 2, 40, 30, 60}, {"seam_fwd_+7", 1, 40, 30, 67},
            {"seam_rev", 1, 40, 30, 60},
        };
        k_smp_assign(0, "s441.wav");
        for (i = 0; i < 5; i++) {
            const double want = 441 * pow(2, (LP[i].note - 60) / 12.0);
            P[KSMP_DIR] = (KVal)(i == 4);   /* (the last: reversed) */
            P[KSMP_LOOP] = (KVal)LP[i].loop; P[KSMP_END] = (KVal)LP[i].end; P[KSMP_LPST] = (KVal)LP[i].lpst;
            play(&g, LP[i].note, LEN);
            spec(SR);
            {   /* the loop's clicks: the largest 2nd difference once it loops, over the sine's own (its first 0.05 .. 0.12 s) */
                double pk = 0, ref = 0;
                int k;
                for (k = SR / 20; k < SR * 12 / 100; k++) { const double d = fabs(out[k] - 2 * out[k - 1] + out[k - 2]); if (d > ref) ref = d; }
                for (k = SR / 2; k < LEN; k++) { const double d = fabs(out[k] - 2 * out[k - 1] + out[k - 2]); if (d > pk) pk = d; }
                printf("Sampler %-16s %7.1f dB off its harmonics, click %5.1f dB\n", LP[i].nm, off(want, 1), db(pk * pk / (ref * ref)));
                if (LP[i].loop == 1) need(db(pk * pk / (ref * ref)) < 6, LP[i].nm, db(pk * pk / (ref * ref)));   /* (a forward loop's seam: 36 .. 43 dB before) */
            }
            wav(LP[i].nm, LEN);
        }
        P[KSMP_LOOP] = 0; P[KSMP_END] = 127; P[KSMP_LPST] = 0; P[KSMP_DIR] = 0;
    }
    {   /* a one-shot ending mid-sound: END 20 (~0.31 s of the 2 s sine) */
        double pk = 0, ref = 0;
        int e = 0;
        P[KSMP_END] = 20;
        play(&g, 60, SR);
        for (i = SR / 2; i > 0; i--) if (fabs(out[i]) > 1e-4) { e = i; break; }   /* (its last sample) */
        for (i = e - 2000; i < e - 100; i++) { const double d = fabs(out[i] - 2 * out[i - 1] + out[i - 2]); if (d > ref) ref = d; }
        for (i = e - 100; i < e + 100; i++) { const double d = fabs(out[i] - 2 * out[i - 1] + out[i - 2]); if (d > pk) pk = d; }
        printf("Sampler %-16s %7.1f dB  (ends at %.3f s)\n", "end_oneshot", db(pk * pk / (ref * ref)), e / (double)SR);
        need(db(pk * pk / (ref * ref)) < 15, "a one-shot's END mid-sound: its click, dB (47 before)", db(pk * pk / (ref * ref)));
        wav("end_oneshot", SR / 2);
        P[KSMP_END] = 127;
    }
    {   /* slices: 8 slices of the sine, each key its slice: each slice's end */
        double pk = 0, ref = 0;
        int e = 0;
        P[KSMP_MODE] = KSMP_SLICE; P[KSMP_SLCS] = 8;
        play(&g, 61, SR);
        for (i = SR / 2; i > 0; i--) if (fabs(out[i]) > 1e-4) { e = i; break; }
        for (i = e - 2000; i < e - 100; i++) { const double d = fabs(out[i] - 2 * out[i - 1] + out[i - 2]); if (d > ref) ref = d; }
        for (i = e - 100; i < e + 100; i++) { const double d = fabs(out[i] - 2 * out[i - 1] + out[i - 2]); if (d > pk) pk = d; }
        printf("Sampler %-16s %7.1f dB  (ends at %.3f s)\n", "end_slice", db(pk * pk / (ref * ref)), e / (double)SR);
        wav("end_slice", SR / 2);
        P[KSMP_MODE] = KSMP_KEYS;
    }
    k_smp_assign(0, "");
}

static void granular(void)
{
    static KApp g;
    KVal *P = engine(&g, K_GRANULAR_UID);
    int i, d;
    k_smp_assign(0, "s441.wav");
    P[KGRN_POS] = 40;
    for (i = 0; i < 2; i++) {
        P[KGRN_SPRY] = (KVal)(i ? 60 : 0);
        double lo = 0, hi = -300;
        printf("Granular rms by DENS (SPRY %d):", i ? 60 : 0);
        for (d = 0; d <= 127; d += 16) {
            double r = 0;
            int k;
            P[KGRN_DENS] = (KVal)d;
            play(&g, 60, SR);
            for (k = SR / 4; k < SR; k++) r += (double)out[k] * out[k];
            printf("  %d: %.1f", d, db(r / (SR * 3 / 4)));
            if (d >= 16) { if (db(r / (SR * 3 / 4)) < lo) lo = db(r / (SR * 3 / 4)); if (db(r / (SR * 3 / 4)) > hi) hi = db(r / (SR * 3 / 4)); }
        }
        printf("\n");
        if (i) need(hi - lo < 4, "Granular, SPRY 60: its level over DENS 16 .. 112, spread dB (10 before)", hi - lo);
    }
    P[KGRN_SPRY] = 0; P[KGRN_DENS] = 50;
    play(&g, 60, NF + 4410);
    spec(4410);
    printf("Granular frozen 441 Hz, default grains: off its harmonics %.1f dB, off the tone %.1f dB\n", off(441, 1), off(peak_hz(441, 0), 0));
    wav("granular_frozen", NF + 4410);
    P[KGRN_SPRY] = 0; P[KGRN_SPD] = 0; P[KGRN_SIZE] = 500; P[KGRN_DENS] = 127;   /* (long grains, many: a clean tone to measure) */
    {
        static const struct { int note, tune; } PI[] = {{60, 0}, {67, 0}, {72, 0}, {53, 0}, {60, 50}};
        printf("Granular pitch:");
        for (i = 0; i < 5; i++) {
            const double want = 441 * pow(2, (PI[i].note - 60) / 12.0 + PI[i].tune / 1200.0);
            P[KGRN_TUNE] = (KVal)PI[i].tune;
            play(&g, PI[i].note, NF + 4410);
            spec(4410);
            printf("  %d%+d %+.2f ct", PI[i].note, PI[i].tune, cents(peak_hz(want, 0), want));
        }
        printf("\n");
        P[KGRN_TUNE] = 0;
    }
    k_smp_assign(0, "");
}

static void soundfont(void)
{
    static KApp g;
    KVal *P = engine(&g, K_SF2_UID);
    char path[600];
    size_t n;
    uint8_t *b = sf2_make(&n);
    FILE *f;
    int i;
    snprintf(path, sizeof path, "%s/m.sf2", k_smp_dir());
    f = fopen(path, "wb"); fwrite(b, 1, n, f); fclose(f); free(b);
    k_smp_assign(0, "m.sf2");
    P[KSF2_PRST] = 1;   /* "Test": the high zone root 72, the low root 60, the preset +10 ct; the zones loop a 441 Hz sine */
    printf("SoundFont pitch (+10 ct preset):");
    {
        static const int N[] = {60, 61, 66, 72, 79, 84, 96};
        for (i = 0; i < 7; i++) {
            const double want = 441 * pow(2, (N[i] - 60) / 12.0 + 10 / 1200.0);
            play(&g, N[i], NF + 4410);
            spec(4410);
            printf("  %d %+.2f ct", N[i], cents(peak_hz(want, 0), want));
            need(fabs(cents(peak_hz(want, 0), want)) < 1, "SoundFont pitch, cents", cents(peak_hz(want, 0), want));
        }
    }
    printf("\n");
    play(&g, 66, NF + 4410);
    spec(4410);
    printf("SoundFont key 66 (loop held, +6 st): off its harmonics %.1f dB\n", off(peak_hz(441 * pow(2, 6 / 12.0 + 10 / 1200.0), 0), 1));
    need(off(peak_hz(441 * pow(2, 6 / 12.0 + 10 / 1200.0), 0), 1) < -70, "SoundFont, a loop at +6 st: off its harmonics, dB (-66.5 before)", off(peak_hz(441 * pow(2, 6 / 12.0 + 10 / 1200.0), 0), 1));
    wav("sf2_66", NF + 4410);
    k_smp_assign(0, "");
}

int main(int argc, char **argv)
{
    char tmp[] = "/tmp/fune_smeas_XXXXXX";
    checking = argc > 1 && !strcmp(argv[1], "--check");
    wdir = argc > 1 && !checking ? argv[1] : 0;
    if (!mkdtemp(tmp)) return 1;
    k_smp_set_dir(tmp);
    if (k_plugin_register_host(&K_SAMPLER_PLUGIN) < K_ENGINE_COUNT || k_plugin_register_host(&K_GRANULAR_PLUGIN) < K_ENGINE_COUNT ||
        k_plugin_register_host(&K_SF2_PLUGIN) < K_ENGINE_COUNT) { fprintf(stderr, "the sample engines: not registered\n"); return 1; }
    sampler();
    granular();
    soundfont();
    {   char cmd[300]; snprintf(cmd, sizeof cmd, "rm -rf %s", tmp); if (system(cmd) != 0) return 1; }
    if (checking) printf("%s\n", fails ? "sample_meas check: FAILED" : "sample_meas check: ok");
    return fails ? 1 : 0;
}
