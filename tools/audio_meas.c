/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* audio_meas: a few fixed cases rendered through the real audio path (k_audio_init / k_audio_sync / k_audio_note /
 * k_audio_render, 44.1 kHz), each written as a WAV and measured. The DSP is the core's (integers); this tool may use floats.
 *   build/kreisel_audio_meas DIR [filter]    every case (or those whose name has `filter`) as DIR/<case>.wav, and a table
 * The figures (dB, relative to the whole signal in the window, so lower is better):
 *   alias  a held note: the energy that is not at a harmonic of the played note (+-8 Hz of k f0), above 20 Hz
 *   spur   a held one-sine note: the energy not at its fundamental (the sine's own distortion and any spur)
 *   zip    a value swept while a low sine plays (UI frames of 735 samples, as the app's k_audio_sync): the energy above 4 kHz
 *          (a smooth sweep of a 110 Hz sine has next to none; steps put clicks there)
 *   peak   the largest sample, dBFS; rms the level, dBFS (both the left side). Before/after pairs: run on two builds, compare. */
#include "kreisel.h"
#include "kreisel_audio.h"
#include "kreisel_engine.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SR 44100
#define LEN (SR * 3 / 2)                 /* 1.5 s */
#define NFFT 32768                       /* the analysis window: 0.74 s from 0.5 s */
#define AT (SR / 2)
#define FRAME 735                        /* a UI frame at 60 fps: k_audio_sync between */

enum { E_RETRO, E_PHASE, E_TRIO, E_LOFI, E_ORGAN, E_DIGITAL, E_FORMANT, E_DRUM };
enum { M_ALIAS, M_SPUR, M_ZIP, M_SUB, M_DRUM };   /* M_SUB: alias against the octave under the note (a sub); M_DRUM: lanes hit, no figure */
enum { S_NONE, S_PARAM, S_FADER, S_PAN, S_FXPARAM };
typedef struct { int idx, val; } Set;
typedef struct {
    const char *name;
    int engine, note, mode;
    Set set[12];                         /* engine values (index from the engine's table), idx -1 ends; idx >= 100: LFO item idx-100 */
    int sweep, sidx, from, to;           /* what moves during the render, and over what range (linear, the whole length) */
    int fx, fxp[8];                      /* an insert on the track (k_effect_find uid, 0 none) and its values */
} Case;

#define END {-1, 0}
static const Case CASES[] = {
    /* RETRO (Analog): one oscillator, the filter open */
    {"retro_saw_c5", E_RETRO, 72, M_ALIAS, {{2, 0}, {7, 0}, {12, 127}, {13, 0}, {15, 0}, END}, 0, 0, 0, 0, 0, {0}},
    {"retro_saw_c6", E_RETRO, 84, M_ALIAS, {{2, 0}, {7, 0}, {12, 127}, {13, 0}, {15, 0}, END}, 0, 0, 0, 0, 0, {0}},
    {"retro_saw_c7", E_RETRO, 96, M_ALIAS, {{2, 0}, {7, 0}, {12, 127}, {13, 0}, {15, 0}, END}, 0, 0, 0, 0, 0, {0}},
    {"retro_sync_c5", E_RETRO, 72, M_ALIAS, {{0, 17}, {2, 0}, {3, 1}, {5, 0}, {7, 127}, {12, 127}, {13, 0}, {15, 0}, END}, 0, 0, 0, 0, 0, {0}},
    {"retro_sync_c6", E_RETRO, 84, M_ALIAS, {{0, 17}, {2, 0}, {3, 1}, {5, 0}, {7, 127}, {12, 127}, {13, 0}, {15, 0}, END}, 0, 0, 0, 0, 0, {0}},
    {"retro_sync_c7", E_RETRO, 96, M_ALIAS, {{0, 17}, {2, 0}, {3, 1}, {5, 0}, {7, 127}, {12, 127}, {13, 0}, {15, 0}, END}, 0, 0, 0, 0, 0, {0}},
    {"retro_tri_c6", E_RETRO, 84, M_ALIAS, {{2, 0}, {4, 2}, {7, 0}, {12, 127}, {13, 0}, {15, 0}, END}, 0, 0, 0, 0, 0, {0}},
    {"retro_tri_c7", E_RETRO, 96, M_ALIAS, {{2, 0}, {4, 2}, {7, 0}, {12, 127}, {13, 0}, {15, 0}, END}, 0, 0, 0, 0, 0, {0}},
    {"retro_saw_c2", E_RETRO, 36, M_ALIAS, {{2, 0}, {7, 0}, {12, 127}, {13, 0}, {15, 0}, END}, 0, 0, 0, 0, 0, {0}},
    /* TRIO: OSC 2 synced to OSC 1, alone; the triangle */
    {"trio_sync_c5", E_TRIO, 72, M_ALIAS, {{0, 17}, {2, 0}, {3, 2}, {5, 1}, {8, 0}, {9, 127}, {10, 0}, {12, 127}, {13, 0}, {14, 0}, END}, 0, 0, 0, 0, 0, {0}},
    {"trio_sync_c6", E_TRIO, 84, M_ALIAS, {{0, 17}, {2, 0}, {3, 2}, {5, 1}, {8, 0}, {9, 127}, {10, 0}, {12, 127}, {13, 0}, {14, 0}, END}, 0, 0, 0, 0, 0, {0}},
    {"trio_sync_c7", E_TRIO, 96, M_ALIAS, {{0, 17}, {2, 0}, {3, 2}, {5, 1}, {8, 0}, {9, 127}, {10, 0}, {12, 127}, {13, 0}, {14, 0}, END}, 0, 0, 0, 0, 0, {0}},
    {"trio_tri_c6", E_TRIO, 84, M_ALIAS, {{2, 0}, {4, 0}, {9, 0}, {10, 0}, {12, 127}, {13, 0}, {14, 0}, END}, 0, 0, 0, 0, 0, {0}},
    {"trio_tri_c7", E_TRIO, 96, M_ALIAS, {{2, 0}, {4, 0}, {9, 0}, {10, 0}, {12, 127}, {13, 0}, {14, 0}, END}, 0, 0, 0, 0, 0, {0}},
    /* PHASE: line 1 alone; a resonant wave and the saw opened far; the sub */
    {"phase_rsaw_c5", E_PHASE, 72, M_ALIAS, {{2, 0}, {4, 5}, {6, 127}, {11, 0}, {16, 0}, END}, 0, 0, 0, 0, 0, {0}},
    {"phase_rsaw_c6", E_PHASE, 84, M_ALIAS, {{2, 0}, {4, 5}, {6, 127}, {11, 0}, {16, 0}, END}, 0, 0, 0, 0, 0, {0}},
    {"phase_rsaw_c7", E_PHASE, 96, M_ALIAS, {{2, 0}, {4, 5}, {6, 127}, {11, 0}, {16, 0}, END}, 0, 0, 0, 0, 0, {0}},
    {"phase_saw_c6", E_PHASE, 84, M_ALIAS, {{2, 0}, {4, 0}, {6, 127}, {11, 0}, {16, 0}, END}, 0, 0, 0, 0, 0, {0}},
    {"phase_saw_c7", E_PHASE, 96, M_ALIAS, {{2, 0}, {4, 0}, {6, 127}, {11, 0}, {16, 0}, END}, 0, 0, 0, 0, 0, {0}},
    {"phase_sub_c6", E_PHASE, 84, M_SUB, {{2, 0}, {6, 0}, {11, 0}, {12, 127}, {16, 0}, END}, 0, 0, 0, 0, 0, {0}},
    {"phase_sub_c7", E_PHASE, 96, M_SUB, {{2, 0}, {6, 0}, {11, 0}, {12, 127}, {16, 0}, END}, 0, 0, 0, 0, 0, {0}},
    {"phase_sub_c3", E_PHASE, 48, M_SUB, {{2, 0}, {6, 0}, {11, 0}, {12, 127}, {16, 0}, END}, 0, 0, 0, 0, 0, {0}},
    {"phase_rsaw_c3", E_PHASE, 48, M_ALIAS, {{2, 0}, {4, 5}, {6, 127}, {11, 0}, {16, 0}, END}, 0, 0, 0, 0, 0, {0}},
    /* DIGITAL (FM2): the index at its top, ratio 2 and 4 */
    {"digital_idx_c5", E_DIGITAL, 72, M_ALIAS, {{2, 2}, {4, 127}, {5, 0}, END}, 0, 0, 0, 0, 0, {0}},
    {"digital_idx_c6", E_DIGITAL, 84, M_ALIAS, {{2, 2}, {4, 127}, {5, 0}, END}, 0, 0, 0, 0, 0, {0}},
    {"digital_idx_c7", E_DIGITAL, 96, M_ALIAS, {{2, 2}, {4, 127}, {5, 0}, END}, 0, 0, 0, 0, 0, {0}},
    {"digital_r4_c6", E_DIGITAL, 84, M_ALIAS, {{2, 4}, {4, 127}, {5, 0}, {6, 60}, END}, 0, 0, 0, 0, 0, {0}},
    {"digital_idx_c3", E_DIGITAL, 48, M_ALIAS, {{2, 2}, {4, 127}, {5, 0}, END}, 0, 0, 0, 0, 0, {0}},
    /* ORGAN: the 8' bar alone, no rotor, percussion, click or vibrato: everything but its sine is the sine's error */
    {"organ_8_c4", E_ORGAN, 60, M_SPUR, {{0, 0}, {1, 0}, {2, 0}, {3, 0}, {4, 0}, {5, 8}, {14, 0}, END}, 0, 0, 0, 0, 0, {0}},
    {"organ_8_c6", E_ORGAN, 84, M_SPUR, {{0, 0}, {1, 0}, {2, 0}, {3, 0}, {4, 0}, {5, 8}, {14, 0}, END}, 0, 0, 0, 0, 0, {0}},
    /* zipper: a 110 Hz sine (Retro's SIN, one oscillator) while a value moves */
    {"zip_cut", E_RETRO, 45, M_ZIP, {{2, 0}, {4, 3}, {7, 0}, {13, 0}, {15, 0}, END}, S_PARAM, 12, 10, 70, 0, {0}},
    {"zip_cut_res", E_RETRO, 45, M_ZIP, {{2, 0}, {4, 3}, {7, 0}, {13, 110}, {15, 0}, END}, S_PARAM, 12, 20, 60, 0, {0}},
    {"zip_shape", E_RETRO, 45, M_ZIP, {{2, 0}, {4, 5}, {7, 0}, {12, 30}, {13, 0}, {15, 0}, {100, 90}, {101, 0}, {106, 63}, END}, 0, 0, 0, 0, 0, {0}},
    /* an insert's value: FILTER (the sixth effect) on the track, its CUT swept 20 .. 70, RES 70 */
    {"zip_fx_cut", E_RETRO, 45, M_ZIP, {{2, 0}, {4, 3}, {7, 0}, {12, 127}, {13, 0}, {15, 0}, END}, S_FXPARAM, 0, 20, 70, 6, {0, 70}},
    {"zip_fader", E_RETRO, 45, M_ZIP, {{2, 0}, {4, 3}, {7, 0}, {12, 127}, {13, 0}, {15, 0}, END}, S_FADER, 0, 100, 0, 0, {0}},
    {"zip_pan", E_RETRO, 45, M_ZIP, {{2, 0}, {4, 3}, {7, 0}, {12, 127}, {13, 0}, {15, 0}, END}, S_PAN, 0, 0, 100, 0, {0}},
    {"zip_lfo_flt", E_RETRO, 45, M_ZIP, {{2, 0}, {4, 3}, {7, 0}, {12, 40}, {13, 0}, {15, 0}, {100, 100}, {101, 0}, {105, 63}, END}, 0, 0, 0, 0, 0, {0}},
    /* the output's low bits: a quiet 440 Hz sine (the fader low), its own distortion */
    {"quiet_sine", E_RETRO, 69, M_SPUR, {{2, 0}, {4, 3}, {7, 0}, {12, 127}, {13, 0}, {15, 0}, END}, S_FADER, 0, 20, 20, 0, {0}},
    /* DRUM: the three sample pieces (SP BD, SP CH, SP OH) on lanes 1 .. 3, hit in turn */
    {"drum_samples", E_DRUM, 0, M_DRUM, {END}, 0, 0, 0, 0, 0, {0}},
    {"zip_level", E_RETRO, 45, M_ZIP, {{2, 0}, {4, 3}, {7, 0}, {12, 127}, {13, 0}, {15, 0}, END}, S_PARAM, 18, 127, 10, 0, {0}},
};
#define NCASE (int)(sizeof CASES / sizeof CASES[0])

static float L[LEN], R[LEN];

static void wav(const char *path)
{
    FILE *f = fopen(path, "wb");
    uint32_t n = LEN, v, i;
    uint16_t s;
    if (!f) { perror(path); return; }
    fwrite("RIFF", 1, 4, f); v = 36 + n * 8; fwrite(&v, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f);
    v = 16; fwrite(&v, 4, 1, f); s = 3; fwrite(&s, 2, 1, f); s = 2; fwrite(&s, 2, 1, f);   /* 32-bit float, stereo */
    v = SR; fwrite(&v, 4, 1, f); v = SR * 8; fwrite(&v, 4, 1, f); s = 8; fwrite(&s, 2, 1, f); s = 32; fwrite(&s, 2, 1, f);
    fwrite("data", 1, 4, f); v = n * 8; fwrite(&v, 4, 1, f);
    for (i = 0; i < n; i++) { fwrite(&L[i], 4, 1, f); fwrite(&R[i], 4, 1, f); }
    fclose(f);
}

static void fft(float *re, float *im, int n)
{
    int i, j, k, m;
    for (i = 1, j = 0; i < n; i++) {
        int b = n >> 1;
        for (; j & b; b >>= 1) j ^= b;
        j ^= b;
        if (i < j) { float t = re[i]; re[i] = re[j]; re[j] = t; t = im[i]; im[i] = im[j]; im[j] = t; }
    }
    for (m = 2; m <= n; m <<= 1) {
        const double a = -2.0 * M_PI / m;
        for (k = 0; k < m / 2; k++) {
            const float wr = (float)cos(a * k), wi = (float)sin(a * k);
            for (i = k; i < n; i += m) {
                const int q = i + m / 2;
                const float tr = re[q] * wr - im[q] * wi, ti = re[q] * wi + im[q] * wr;
                re[q] = re[i] - tr; im[q] = im[i] - ti;
                re[i] += tr; im[i] += ti;
            }
        }
    }
}

static float RE[NFFT], IM[NFFT];
static double P[NFFT / 2];

static void spectrum(const float *x)   /* Blackman-Harris (4 terms) power spectrum of x[0 .. NFFT) */
{
    int i;
    for (i = 0; i < NFFT; i++) {
        const double t = 2.0 * M_PI * i / (NFFT - 1);
        RE[i] = (float)(x[i] * (0.35875 - 0.48829 * cos(t) + 0.14128 * cos(2 * t) - 0.01168 * cos(3 * t)));
        IM[i] = 0;
    }
    fft(RE, IM, NFFT);
    for (i = 0; i < NFFT / 2; i++) P[i] = (double)RE[i] * RE[i] + (double)IM[i] * IM[i];
}

static double db(double x) { return x > 1e-30 ? 10.0 * log10(x) : -300.0; }

/* the energy not at the harmonics (or, one: not at the fundamental) of the note, over the whole */
static double off_harm(int note, int one, double *f0_out)
{
    const double hz = (double)SR / NFFT, f = 440.0 * pow(2.0, (note - 69) / 12.0);
    int i, k, lo = (int)(f * 0.97 / hz), hi = (int)(f * 1.03 / hz), pk = lo;
    double tot = 0, off = 0, f0;
    for (i = lo; i <= hi; i++) if (P[i] > P[pk]) pk = i;   /* the fundamental as played (the tables' tuning), parabolic */
    {
        const double a = log(P[pk - 1] + 1e-30), b = log(P[pk] + 1e-30), c = log(P[pk + 1] + 1e-30);
        f0 = (pk + 0.5 * (a - c) / (a - 2 * b + c)) * hz;
    }
    *f0_out = f0;
    for (i = (int)(20.0 / hz); i < NFFT / 2; i++) {
        const double fi = i * hz;
        int at = 0;
        tot += P[i];
        for (k = 1; k * f0 < SR / 2 + 10; k++) {
            if (one && k > 1) break;
            if (fabs(fi - k * f0) <= 8.0) { at = 1; break; }
        }
        if (!at) off += P[i];
    }
    return db(off / tot);
}

static double hf_ratio(void)   /* the energy above 4 kHz, over the whole */
{
    const double hz = (double)SR / NFFT;
    double tot = 0, hf = 0;
    int i;
    for (i = (int)(20.0 / hz); i < NFFT / 2; i++) { tot += P[i]; if (i * hz > 4000.0) hf += P[i]; }
    return db(hf / tot);
}

static void apply(KApp *g, const Case *c, int x)
{
    int k;
    KVal *E = g->params[0][K_PAGE_SOUND] + 4;
    for (k = 0; k < 12 && c->set[k].idx >= 0; k++) {
        if (c->set[k].idx >= 100) g->params[0][K_PAGE_LFO][c->set[k].idx - 100] = (KVal)c->set[k].val;
        else E[c->set[k].idx] = (KVal)c->set[k].val;
    }
    if (c->sweep == S_PARAM) E[c->sidx] = (KVal)x;
    if (c->sweep == S_FADER) g->params[0][K_PAGE_MIXER][0] = (KVal)x;
    if (c->sweep == S_PAN) g->params[0][K_PAGE_MIXER][1] = (KVal)x;
    if (c->fx) {   /* the insert in slot 1, at full MIX; its values, then the swept one */
        g->params[0][K_PAGE_FX][0] = (KVal)c->fx;
        g->params[0][K_PAGE_FX][3] = 100;
        for (k = 0; k < 8; k++) if (c->fxp[k]) g->params[0][K_PAGE_FX][k_fx_store_param(0, k)] = (KVal)c->fxp[k];
        if (c->sweep == S_FXPARAM) g->params[0][K_PAGE_FX][k_fx_store_param(0, c->sidx)] = (KVal)x;
    }
}

static double run(const Case *c, const char *dir)
{
    static KApp g;
    KAudio a;
    float buf[2 * FRAME];
    int done = 0, i;
    double peak = 0, rms = 0, fig, f0 = 0;
    char path[512];
    k_init(&g);
    k_track_engine(&g, 0, c->engine);
    apply(&g, c, c->from);
    k_audio_init(&a, SR);
    k_audio_sync(&a, &g);
    if (c->mode == M_DRUM) for (i = 0; i < 3; i++) { g.lane_p[0][i][0] = (KVal)(31 + i); g.lane_p[0][i][4] = 100; }
    k_audio_sync(&a, &g);
    if (c->mode != M_DRUM) k_audio_note(&a, 0, c->note, 100, 1);
    while (done < LEN) {
        if (c->mode == M_DRUM && done % (SR / 4) < FRAME) k_audio_note(&a, 0, (done / (SR / 4)) % 3, 110, 1);   /* (a hit each 0.25 s) */
        const int n = LEN - done < FRAME ? LEN - done : FRAME;
        if (c->sweep) {
            const int x = c->from + (int)lround((double)(c->to - c->from) * done / LEN);
            apply(&g, c, x);
            k_audio_sync(&a, &g);
        }
        k_audio_render(&a, buf, (size_t)n);
        for (i = 0; i < n; i++) { L[done + i] = buf[2 * i]; R[done + i] = buf[2 * i + 1]; }
        done += n;
    }
    for (i = 0; i < LEN; i++) { const double v = fabs(L[i]); if (v > peak) peak = v; if (i >= AT && i < AT + NFFT) rms += (double)L[i] * L[i]; }
    rms /= NFFT;
    spectrum(L + AT);
    fig = c->mode == M_ZIP ? hf_ratio() : c->mode == M_DRUM ? 0 : off_harm(c->mode == M_SUB ? c->note - 12 : c->note, c->mode == M_SPUR, &f0);
    printf("%-16s %-5s %7.1f dB   peak %6.1f dBFS  rms %6.1f dBFS", c->name, c->mode == M_ZIP ? "zip" : c->mode == M_SPUR ? "spur" : c->mode == M_DRUM ? "-" : "alias",
           fig, db(peak * peak), db(rms));
    if (c->mode != M_ZIP && c->mode != M_DRUM) printf("  f0 %.2f Hz", f0);
    printf("\n");
    if (dir) { snprintf(path, sizeof path, "%s/%s.wav", dir, c->name); wav(path); }
    return fig;
}

static const Case *find_case(const char *name)   /* (tests/audio_quality_test.c) */
{
    int i;
    for (i = 0; i < NCASE; i++) if (!strcmp(CASES[i].name, name)) return &CASES[i];
    return 0;
}

#ifndef AUDIO_MEAS_NO_MAIN
int main(int argc, char **argv)
{
    int i;
    const char *dir = argc > 1 ? argv[1] : 0, *only = argc > 2 ? argv[2] : 0;
    for (i = 0; i < NCASE; i++)
        if (!only || strstr(CASES[i].name, only)) run(&CASES[i], dir);
    return 0;
}
#endif
