/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* engine_sweep: the built-in synth engines measured through the real audio path (k_audio_*, 44.1 kHz), as a user would hear
 * them: each engine value swept over its range, the engines' loudness at their defaults, the filters' resonance and tuning, and
 * the clicks at a note's start, end, retrigger and steal. The DSP is the core's (integers); this tool may use floats.
 *   build/kreisel_engine_sweep levels            each engine at its defaults: one note and a chord, RMS and peak (dBFS)
 *   build/kreisel_engine_sweep sweep [engine]    every value of each engine's SOUND/EDIT list over its range: RMS (dB) and
 *                                                spectral centroid (octaves), and where along the knob the change happens
 *   build/kreisel_engine_sweep reso              Retro's and Trio's resonance: the peak over the pass band (dB) along RES
 *   build/kreisel_engine_sweep tune              the filter's peak (RES at its top) against the cutoff the screen shows
 *   build/kreisel_engine_sweep clicks [DIR]      a 110 Hz sine: note on, off, retrigger, steal, engine change, LFO square to AMP:
 *                                                the energy over 3 kHz at the event, dB under the sine (WAVs into DIR)
 *   build/kreisel_engine_sweep vel               Retro's brightness along the velocity (the accent)
 *   build/kreisel_engine_sweep ktr               the filter's key tracking at KTR 0, 27, 64, 127 (how far the cutoff follows)
 *   build/kreisel_engine_sweep alias             drive, fold, resonance: the energy off the harmonics at C3 .. C7
 *   build/kreisel_engine_sweep ab DIR            the A/B cases as DIR/<case>.wav (run on the build before and after)
 *   build/kreisel_engine_sweep presets DIR       every factory preset of the seven engines as DIR/p_<engine>_<n>.wav
 *   build/kreisel_engine_sweep cmp A B NAME..    two of those WAV sets compared: identical, or their 1/3-octave bands' difference
 *   build/kreisel_engine_sweep song IN.krs OUT.wav [SEC]   a song played from its start (stereo) */
#include "kreisel.h"
#include "kreisel_audio.h"
#include "kreisel_engine.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SR 44100
#define MAXLEN (SR * 6)
#define FRAME 735
#define NFFT 8192

enum { E_RETRO, E_PHASE, E_TRIO, E_LOFI, E_ORGAN, E_DIGITAL, E_FORMANT };
static const char *const ENAME[] = {"Retro", "Phase", "Trio", "Lofi", "Organ", "Digital", "Formant"};
#define NENG 7

static float L[MAXLEN];
static KApp g;

typedef struct { int at, note, vel, on; } Ev;

/* render len samples of engine e (its defaults, then set() on the app), the events in ev; the left side into L */
typedef void (*setfn)(KApp *g, void *ctx);
static void render(int e, setfn set, void *ctx, const Ev *ev, int nev, int len)
{
    KAudio a;
    float buf[2 * FRAME];
    int done = 0, i, k;
    k_init(&g);
    k_track_engine(&g, 0, e);
    if (set) set(&g, ctx);
    k_audio_init(&a, SR);
    k_audio_sync(&a, &g);
    while (done < len) {
        int n = len - done < FRAME ? len - done : FRAME;
        for (k = 0; k < nev; k++) if (ev[k].at >= done && ev[k].at < done + n) {   /* (an event inside the frame: render up to it) */
            if (ev[k].at > done) { n = ev[k].at - done; break; }
            k_audio_note(&a, 0, ev[k].note, ev[k].vel, ev[k].on);
        }
        k_audio_render(&a, buf, (size_t)n);
        for (i = 0; i < n; i++) L[done + i] = buf[2 * i];
        done += n;
    }
}

static double db(double x) { return x > 1e-30 ? 10.0 * log10(x) : -300.0; }
static double rms_db(int from, int to) { double s = 0; int i; for (i = from; i < to; i++) s += (double)L[i] * L[i]; return db(s / (to - from)); }
static double peak_db(int from, int to) { double p = 0; int i; for (i = from; i < to; i++) if (fabs(L[i]) > p) p = fabs(L[i]); return db(p * p); }

static void fft(double *re, double *im, int n)
{
    int i, j, k, m;
    for (i = 1, j = 0; i < n; i++) {
        int b = n >> 1;
        for (; j & b; b >>= 1) j ^= b;
        j ^= b;
        if (i < j) { double t = re[i]; re[i] = re[j]; re[j] = t; t = im[i]; im[i] = im[j]; im[j] = t; }
    }
    for (m = 2; m <= n; m <<= 1) {
        const double a = -2.0 * M_PI / m;
        for (k = 0; k < m / 2; k++) {
            const double wr = cos(a * k), wi = sin(a * k);
            for (i = k; i < n; i += m) {
                const int q = i + m / 2;
                const double tr = re[q] * wr - im[q] * wi, ti = re[q] * wi + im[q] * wr;
                re[q] = re[i] - tr; im[q] = im[i] - ti;
                re[i] += tr; im[i] += ti;
            }
        }
    }
}
static double P[NFFT / 2];
static void spectrum(int at, int avg)   /* Hann power spectrum averaged over avg windows from at (half overlap) */
{
    static double re[NFFT], im[NFFT];
    int i, w;
    memset(P, 0, sizeof P);
    for (w = 0; w < avg; w++) {
        for (i = 0; i < NFFT; i++) { re[i] = L[at + w * NFFT / 2 + i] * (0.5 - 0.5 * cos(2 * M_PI * i / (NFFT - 1))); im[i] = 0; }
        fft(re, im, NFFT);
        for (i = 0; i < NFFT / 2; i++) P[i] += re[i] * re[i] + im[i] * im[i];
    }
}
static double centroid_oct(void)   /* the spectral centroid (log2 Hz) of P, over 20 Hz */
{
    double s = 0, w = 0;
    int i;
    for (i = (int)(20.0 * NFFT / SR); i < NFFT / 2; i++) { s += P[i] * i; w += P[i]; }
    return w > 0 ? log2(s / w * SR / NFFT) : 0;
}

/* area A's measure (tools/fx_meas.c mix): MASTER 100 (unity), C3 (and C3 G3 C4 E4 G4 C5), velocity 100; the peak over 0.1 .. 4 s and
 * where it falls, the peak of the sustain (1 .. 4 s), the RMS of the sustain */
static void set_unity(KApp *a, void *ctx) { (void)ctx; a->master = 100; }
static void unity(void)
{
    static const int CH[6] = {48, 55, 60, 64, 67, 72}, NV[3] = {1, 4, 6};
    int e, j, k, i, at;
    printf("%-8s", "engine");
    for (j = 0; j < 3; j++) printf("  %dv peak (at s)  sus.pk  sus.rms", NV[j]);
    printf("\n");
    for (e = 0; e < NENG; e++) {
        printf("%-8s", ENAME[e]);
        for (j = 0; j < 3; j++) {
            Ev ev[6];
            double pk = 0;
            for (k = 0; k < NV[j]; k++) { ev[k].at = 0; ev[k].note = CH[k]; ev[k].vel = 100; ev[k].on = 1; }
            render(e, set_unity, 0, ev, NV[j], SR * 4);
            for (i = at = SR / 10; i < SR * 4; i++) if (fabs(L[i]) > pk) { pk = fabs(L[i]); at = i; }
            printf("  %7.1f (%4.2f)  %6.1f  %7.1f", db(pk * pk), (double)at / SR, peak_db(SR, SR * 4), rms_db(SR, SR * 4));
        }
        printf("\n");
    }
}

/* -------------------------------------------------------------------- levels --- */
/* each engine at its defaults, velocity 100, MASTER as k_init has it: 1, 4 and 6 voices (C, then a seventh chord, then two more
 * notes an octave up) held 3 s on roots C2 .. C6; the largest peak over the roots and the sustained RMS (1 .. 3 s) at C4 */
static void peaks(void)
{
    static const int ROOT[] = {36, 48, 60, 72, 84}, CH[6] = {0, 4, 7, 11, 14, 17}, NV[3] = {1, 4, 6};
    int e, j, r, k;
    printf("%-8s", "engine");
    for (j = 0; j < 3; j++) printf("  %dv peak  %dv rms", NV[j], NV[j]);
    printf("   (dBFS; peak: the most over C2 .. C6, rms: C4 from 1 to 3 s)\n");
    for (e = 0; e < NENG; e++) {
        printf("%-8s", ENAME[e]);
        for (j = 0; j < 3; j++) {
            double pk = -300, rm = 0;
            for (r = 0; r < 5; r++) {
                Ev ev[6];
                double p;
                for (k = 0; k < NV[j]; k++) { ev[k].at = 0; ev[k].note = ROOT[r] + CH[k]; ev[k].vel = 100; ev[k].on = 1; }
                render(e, 0, 0, ev, NV[j], SR * 3);
                p = peak_db(0, SR * 3);
                if (p > pk) pk = p;
                if (ROOT[r] == 60) rm = rms_db(SR, SR * 3);
            }
            printf("  %7.1f  %7.1f", pk, rm);
        }
        printf("\n");
    }
}

static void levels(void)
{
    static const Ev ONE[] = {{0, 60, 100, 1}};
    static const Ev CHORD[] = {{0, 60, 100, 1}, {0, 64, 100, 1}, {0, 67, 100, 1}};
    static const Ev LOW[] = {{0, 36, 100, 1}};
    int e;
    printf("%-8s %9s %9s %9s %9s %9s\n", "engine", "C4 rms", "C4 peak", "C2 rms", "chord rms", "chord pk");
    for (e = 0; e < NENG; e++) {
        double r1, p1, r2, rc, pc;
        render(e, 0, 0, ONE, 1, SR); r1 = rms_db(SR / 4, SR); p1 = peak_db(0, SR);
        render(e, 0, 0, LOW, 1, SR); r2 = rms_db(SR / 4, SR);
        render(e, 0, 0, CHORD, 3, SR); rc = rms_db(SR / 4, SR); pc = peak_db(0, SR);
        printf("%-8s %9.1f %9.1f %9.1f %9.1f %9.1f\n", ENAME[e], r1, p1, r2, rc, pc);
    }
}

/* --------------------------------------------------------------------- sweep --- */
typedef struct { int idx, val; } One;
static void set_one(KApp *a, void *ctx) { const One *o = ctx; a->params[0][K_PAGE_SOUND][4 + o->idx] = (KVal)o->val; }

static void sweep(const char *only)
{
    static const Ev ONE[] = {{0, 48, 100, 1}};
    static double rm[256], ce[256];
    int e, i, v;
    for (e = 0; e < NENG; e++) {
        const KEngine *en = &K_ENGINE[e];
        if (only && strcmp(only, ENAME[e])) continue;
        for (i = 0; i < en->nparams; i++) {
            const KParamDesc *d = &en->edit[i];
            const int n = d->max - d->min + 1;
            double cum = 0, tot = 0, big = 0, a10 = -1, a90 = -1, at_big = 0, dd[256];
            One o = {i, 0};
            if (n < 2 || n > 256) continue;
            for (v = d->min; v <= d->max; v++) {
                o.val = v;
                render(e, set_one, &o, ONE, 1, SR * 7 / 10);
                rm[v - d->min] = rms_db(SR / 3, SR * 7 / 10);
                spectrum(SR / 3, 1);
                ce[v - d->min] = centroid_oct();
            }
            for (v = 1; v < n; v++) {   /* a step's change: RMS in 3 dB units plus the centroid in octaves */
                double r0 = rm[v - 1] < -90 ? -90 : rm[v - 1], r1 = rm[v] < -90 ? -90 : rm[v];
                dd[v] = fabs(r1 - r0) / 3.0 + fabs(ce[v] - ce[v - 1]);
                tot += dd[v];
                if (dd[v] > big) { big = dd[v]; at_big = v + d->min; }
            }
            for (v = 1; v < n; v++) {
                cum += dd[v];
                if (a10 < 0 && cum >= 0.1 * tot) a10 = v - 1 + d->min;
                if (a90 < 0 && cum >= 0.9 * tot) a90 = v + d->min;
            }
            printf("%-8s %-6s %4d..%-4d rms %6.1f..%6.1f dB  cent %5.2f..%5.2f oct  10-90%% at %4.0f..%4.0f (%3.0f%% of range)  "
                   "biggest step %.2f at %d (%2.0f%% of all)\n",
                   ENAME[e], d->label, d->min, d->max, rm[0], rm[n - 1], ce[0], ce[n - 1], a10, a90,
                   100.0 * (a90 - a10) / (n - 1), big, (int)at_big, tot > 0 ? 100.0 * big / tot : 0);
            if (getenv("SWEEP_CSV")) {
                for (v = 0; v < n; v++) printf("  %d %.2f %.3f\n", v + d->min, rm[v], ce[v]);
            }
        }
    }
}

/* ---------------------------------------------------------------------- reso --- */
typedef struct { int e, res, cut; } Rs;
static void set_reso(KApp *a, void *ctx)
{
    const Rs *r = ctx;
    KVal *E = a->params[0][K_PAGE_SOUND] + 4;
    if (r->e == E_RETRO) { E[5] = 0; E[7] = 0; E[10] = 127; E[11] = 0; E[12] = (KVal)r->cut; E[13] = (KVal)r->res; E[15] = 0; }
    else { E[3] = 0; E[4] = 3; E[5] = 3; E[6] = 3; E[8] = 127; E[9] = 0; E[10] = 0; E[12] = (KVal)r->cut; E[13] = (KVal)r->res; E[14] = 0; }
    a->params[0][K_PAGE_ENV_DEST][1] = 50;   /* (ENV 1 off the filter) */
}
static double reso_peak(int e, int res, int cut, double *fpk)   /* the spectrum's peak over its level in the pass band (dB) */
{
    static const Ev ONE[] = {{0, 60, 100, 1}};
    Rs r = {e, res, cut};
    double pass = 0, pk = 0;
    int i, ip = 0, n = 0;
    render(e, set_reso, &r, ONE, 1, SR * 2);
    spectrum(SR / 2, 24);
    for (i = 1; i < NFFT / 2; i++) {   /* the pass band: 40 .. 120 Hz (a cutoff above 300 Hz) */
        const double f = (double)i * SR / NFFT;
        if (f > 40 && f < 120) { pass += P[i]; n++; }
    }
    pass /= n;
    for (i = 4; i < NFFT / 2 - 4; i++) {   /* the peak, smoothed over 9 bins */
        double s = 0; int k;
        for (k = -4; k <= 4; k++) s += P[i + k];
        s /= 9;
        if (s > pk) { pk = s; ip = i; }
    }
    if (fpk) *fpk = (double)ip * SR / NFFT;
    return db(pk / pass);
}
static void reso(void)
{
    int e, res;
    for (e = 0; e < 3; e += 2) {
        printf("%s, CUT 70 (%.0f Hz): RES -> the peak over the pass band\n", ENAME[e], 30.0 * pow(16000 / 30.0, 70 / 127.0));
        for (res = 0; res <= 127; res += (res < 120 ? 8 : 7)) printf("  RES %3d  %5.1f dB\n", res, reso_peak(e, res, 70, 0));
    }
}
static void tune(void)
{
    int e, cut;
    for (e = 0; e < 3; e += 2) {
        printf("%s, RES 127: CUT -> the peak's frequency against the screen's\n", ENAME[e]);
        for (cut = 60; cut <= 127; cut += 8) {
            double f, g = reso_peak(e, 127, cut, &f), want = 30.0 * pow(16000 / 30.0, cut / 127.0);
            printf("  CUT %3d  shown %7.0f Hz  peak %7.0f Hz (%+5.2f st)  %5.1f dB  peak %6.1f dBFS\n", cut, want, f, 12 * log2(f / want), g, peak_db(0, SR * 2));
        }
    }
}

/* key tracking: Retro's noise through the filter at RES 127, CUT 64, KTR 0 / 27 / 64 / 127, notes C2 C4 C6: the peak (the filter's
 * cutoff) moves by KTR % of the keys' octaves */
typedef struct { int ktr; } Kt;
static void set_ktr(KApp *a, void *ctx)
{
    KVal *E = a->params[0][K_PAGE_SOUND] + 4;
    E[5] = 0; E[7] = 0; E[10] = 127; E[11] = 0; E[12] = 64; E[13] = 127; E[15] = (KVal)((const Kt *)ctx)->ktr;
    a->params[0][K_PAGE_ENV_DEST][1] = 50;
}
static void ktr(void)
{
    static const int K[] = {0, 27, 64, 127}, N[] = {36, 60, 84};
    unsigned k, j;
    for (k = 0; k < 4; k++) {
        double f[3];
        Kt c = {K[k]};
        for (j = 0; j < 3; j++) {
            Ev ev = {0, N[j], 100, 1};
            double pk = 0;
            int i, ip = 0;
            render(E_RETRO, set_ktr, &c, &ev, 1, SR * 2);
            spectrum(SR / 2, 24);
            for (i = 4; i < NFFT / 2 - 4; i++) { double s = 0; int q; for (q = -4; q <= 4; q++) s += P[i + q]; if (s > pk) { pk = s; ip = i; } }
            f[j] = (double)ip * SR / NFFT;
        }
        printf("KTR %3d: peak C2 %6.0f  C4 %6.0f  C6 %6.0f Hz: follows %3.0f %% (C2..C4), %3.0f %% (C4..C6)\n", K[k], f[0], f[1], f[2],
               100 * log2(f[1] / f[0]) / 2, 100 * log2(f[2] / f[1]) / 2);
    }
}

/* -------------------------------------------------------------------- clicks --- */
/* a 2nd-order high-pass at 3 kHz (bilinear Butterworth) over L: the largest |y| in [from, to) in dB under the sine's peak */
static double hp_peak(int from, int to, double ref)
{
    const double w = tan(M_PI * 3000.0 / SR), k = 1.0 / (1 + sqrt(2.0) * w + w * w);
    const double b0 = k, b1 = -2 * k, b2 = k, a1 = 2 * (w * w - 1) * k, a2 = (1 - sqrt(2.0) * w + w * w) * k;
    double x1 = 0, x2 = 0, y1 = 0, y2 = 0, pk = 0;
    int i;
    for (i = 0; i < to; i++) {
        const double x = L[i], y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
        x2 = x1; x1 = x; y2 = y1; y1 = y;
        if (i >= from && fabs(y) > pk) pk = fabs(y);
    }
    return 20 * log10((pk + 1e-12) / ref);
}
typedef struct { int atk, rel, ldamp, wave, eng2; } Ck;
static void set_ck(KApp *a, void *ctx)
{
    const Ck *c = ctx;
    KVal *E = a->params[0][K_PAGE_SOUND] + 4;
    E[2] = 0; E[4] = 3; E[7] = 0; E[12] = 127; E[13] = 0; E[15] = 0;   /* Retro: SIN alone, the filter open */
    a->params[0][K_PAGE_ENV1][0] = (KVal)c->atk; a->params[0][K_PAGE_ENV1][2] = 100; a->params[0][K_PAGE_ENV1][3] = (KVal)c->rel;
    if (c->ldamp) { a->params[0][K_PAGE_LFO][0] = 70; a->params[0][K_PAGE_LFO][1] = (KVal)c->wave; a->params[0][K_PAGE_LFO][7] = (KVal)c->ldamp; }
}
static void clicks(const char *dir)
{
    static const struct { const char *name; Ck c; Ev ev[8]; int nev, from, to; } C[] = {
        {"on_atk0", {0, 20, 0, 0, 0}, {{SR / 10, 45, 100, 1}}, 1, SR / 10 - 64, SR / 10 + 2000},
        {"off_rel0", {0, 0, 0, 0, 0}, {{0, 45, 100, 1}, {SR / 2, 45, 0, 0}}, 2, SR / 2 - 64, SR / 2 + 2000},
        {"retrig", {0, 20, 0, 0, 0}, {{0, 45, 100, 1}, {SR / 2, 45, 100, 1}}, 2, SR / 2 - 64, SR / 2 + 2000},
        {"steal", {0, 20, 0, 0, 0}, {{0, 45, 100, 1}, {10, 47, 100, 1}, {20, 49, 100, 1}, {30, 50, 100, 1}, {40, 52, 100, 1}, {50, 54, 100, 1},
                                    {SR / 2, 57, 100, 1}}, 7, SR / 2 - 64, SR / 2 + 2000},
        {"lfo_sqr_amp", {0, 20, 63, 3, 0}, {{0, 45, 100, 1}}, 1, SR / 3, SR},
        {"lfo_sh_amp", {0, 20, 63, 4, 0}, {{0, 45, 100, 1}}, 1, SR / 3, SR},
        {"lfo_sin_amp", {0, 20, 63, 0, 0}, {{0, 45, 100, 1}}, 1, SR / 3, SR},
    };
    unsigned k;
    for (k = 0; k < sizeof C / sizeof C[0]; k++) {
        double ref, hp;
        render(E_RETRO, set_ck, (void *)&C[k].c, C[k].ev, C[k].nev, SR);
        ref = pow(10, peak_db(SR / 4, SR / 2 - 100) / 20);
        if (ref < 1e-6) ref = pow(10, peak_db(0, SR) / 20);
        hp = hp_peak(C[k].from, C[k].to, ref);
        printf("%-12s  over 3 kHz at the event %6.1f dB (re the sine's peak %.1f dBFS)\n", C[k].name, hp, 20 * log10(ref));
        if (dir) {
            char path[512];
            FILE *f;
            int16_t s;
            int i;
            snprintf(path, sizeof path, "%s/click_%s.raw", dir, C[k].name);
            if ((f = fopen(path, "wb"))) { for (i = 0; i < SR; i++) { s = (int16_t)lrint(L[i] * 32767); fwrite(&s, 2, 1, f); } fclose(f); }
        }
    }
}

/* --------------------------------------------------------------------- alias --- */
/* a held note: the energy off the note's harmonics (+-8 Hz), over the whole, dB (as tools/audio_meas.c) */
typedef struct { int n; One v[8]; } Many;
static void set_many(KApp *a, void *ctx) { const Many *m = ctx; int k; for (k = 0; k < m->n; k++) a->params[0][K_PAGE_SOUND][4 + m->v[k].idx] = (KVal)m->v[k].val; }
static double alias_of(int e, const Many *m, int note)
{
    Ev ev = {0, note, 100, 1};
    const double f0 = 440.0 * pow(2.0, (note - 69) / 12.0), hz = (double)SR / NFFT;
    double tot = 0, off = 0;
    int i, k;
    render(e, set_many, (void *)m, &ev, 1, SR * 2);
    spectrum(SR / 2, 6);
    for (i = (int)(20.0 / hz); i < NFFT / 2; i++) {
        int at = 0;
        for (k = 1; k * f0 < SR / 2 + 10 && !at; k++) if (fabs(i * hz - k * f0) <= 8.0 + 2 * hz) at = 1;
        tot += P[i];
        if (!at) off += P[i];
    }
    return db(off / tot);
}
static void alias(void)
{
    static const struct { const char *name; int e; Many m; } C[] = {
        {"retro saw drv0", E_RETRO, {5, {{2, 0}, {7, 0}, {12, 127}, {13, 0}, {14, 0}}}},
        {"retro saw drv127", E_RETRO, {5, {{2, 0}, {7, 0}, {12, 127}, {13, 0}, {14, 127}}}},
        {"retro 2saw res127 cut127", E_RETRO, {5, {{2, 0}, {7, 127}, {12, 127}, {13, 127}, {14, 0}}}},
        {"trio saw drv127", E_TRIO, {6, {{2, 0}, {9, 0}, {10, 0}, {12, 127}, {13, 0}, {15, 127}}}},
        {"phase sine fold0", E_PHASE, {4, {{2, 0}, {6, 0}, {11, 0}, {13, 0}}}},
        {"phase sine fold64", E_PHASE, {4, {{2, 0}, {6, 0}, {11, 0}, {13, 64}}}},
        {"phase sine fold127", E_PHASE, {4, {{2, 0}, {6, 0}, {11, 0}, {13, 127}}}},
        {"phase saw drv127", E_PHASE, {4, {{2, 0}, {6, 100}, {11, 0}, {15, 127}}}},
        {"digital drive127", E_DIGITAL, {2, {{4, 60}, {9, 127}}}},
        {"digital drive0", E_DIGITAL, {2, {{4, 60}, {9, 0}}}},
        {"organ drv127", E_ORGAN, {1, {{15, 127}}}},
        {"organ drv0", E_ORGAN, {1, {{15, 0}}}},
    };
    static const int NOTES[] = {48, 72, 84, 96};
    unsigned k, j;
    printf("%-26s %8s %8s %8s %8s\n", "case", "C3", "C5", "C6", "C7");
    for (k = 0; k < sizeof C / sizeof C[0]; k++) {
        printf("%-26s", C[k].name);
        for (j = 0; j < 4; j++) printf(" %8.1f", alias_of(C[k].e, &C[k].m, NOTES[j]));
        printf("\n");
    }
}

/* ----------------------------------------------------------------------- vel --- */
static void vel(void)
{
    int v;
    for (v = 90; v <= 127; v++) {
        Ev ev = {0, 48, v, 1};
        render(E_RETRO, 0, 0, &ev, 1, SR * 7 / 10);
        spectrum(SR / 10, 1);
        printf("  vel %3d  rms %6.2f dB  centroid %6.0f Hz\n", v, rms_db(SR / 10, SR / 10 + NFFT), pow(2, centroid_oct()));
    }
}

/* ------------------------------------------------------------------------ ab --- */
/* the A/B cases: fixed notes and fixed sweeps, each a mono float WAV (DIR/<name>.wav) and its RMS / peak; run on the build before
 * and the one after, the same names */
typedef struct {
    const char *name;
    int e, sec;
    Many m;                              /* values set from the start */
    int sidx, from, to;                  /* a SOUND value swept over the whole length (sidx -1: none; 100 + i: the LFO page's i,
                                          * 200 + i: ENV 1's i) */
    Ev ev[16];
    int nev;
} Ab;
static void set_page(KApp *a, int idx, int v)
{
    if (idx >= 200) a->params[0][K_PAGE_ENV1][idx - 200] = (KVal)v;
    else if (idx >= 100) a->params[0][K_PAGE_LFO][idx - 100] = (KVal)v;
    else a->params[0][K_PAGE_SOUND][4 + idx] = (KVal)v;
}
static void set_ab(KApp *a, void *ctx)
{
    const Ab *c = ctx;
    int k;
    for (k = 0; k < c->m.n; k++) set_page(a, c->m.v[k].idx, c->m.v[k].val);
    if (c->sidx >= 0) set_page(a, c->sidx, c->from);
}
static void render_ab(const Ab *c)
{
    KAudio a;
    float buf[2 * FRAME];
    const int len = c->sec * SR;
    int done = 0, i, k;
    k_init(&g);
    k_track_engine(&g, 0, c->e);
    set_ab(&g, (void *)c);
    k_audio_init(&a, SR);
    k_audio_sync(&a, &g);
    while (done < len) {
        int n = len - done < FRAME ? len - done : FRAME;
        if (c->sidx >= 0) { set_page(&g, c->sidx, c->from + (int)lround((double)(c->to - c->from) * done / len)); k_audio_sync(&a, &g); }
        for (k = 0; k < c->nev; k++) if (c->ev[k].at >= done && c->ev[k].at < done + n) {
            if (c->ev[k].at > done) { n = c->ev[k].at - done; break; }
            k_audio_note(&a, 0, c->ev[k].note, c->ev[k].vel, c->ev[k].on);
        }
        k_audio_render(&a, buf, (size_t)n);
        for (i = 0; i < n; i++) L[done + i] = buf[2 * i];
        done += n;
    }
}
static void wav_mono(const char *path, int n)
{
    FILE *f = fopen(path, "wb");
    uint32_t v;
    uint16_t s;
    if (!f) { perror(path); return; }
    fwrite("RIFF", 1, 4, f); v = 36 + (uint32_t)n * 4; fwrite(&v, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f);
    v = 16; fwrite(&v, 4, 1, f); s = 3; fwrite(&s, 2, 1, f); s = 1; fwrite(&s, 2, 1, f);
    v = SR; fwrite(&v, 4, 1, f); v = SR * 4; fwrite(&v, 4, 1, f); s = 4; fwrite(&s, 2, 1, f); s = 32; fwrite(&s, 2, 1, f);
    fwrite("data", 1, 4, f); v = (uint32_t)n * 4; fwrite(&v, 4, 1, f);
    fwrite(L, 4, (size_t)n, f);
    fclose(f);
}
#define NOTE1(n, v) {{0, n, v, 1}}, 1   /* (no braces around it in a case) */
#define SEQ8(n, v, w) {{0, n, v, 1}, {w, n, 0, 0}, {w * 2, n + 3, v, 1}, {w * 3, n + 3, 0, 0}, {w * 4, n + 7, v, 1}, {w * 5, n + 7, 0, 0}, \
                       {w * 6, n + 12, v, 1}, {w * 7, n + 12, 0, 0}}, 8
static const Ab AB[] = {
    /* the defaults of each engine: a chord, then a low note (unchanged but for Formant's level) */
    {"def_retro", E_RETRO, 3, {0}, -1, 0, 0, {{0, 60, 100, 1}, {0, 64, 100, 1}, {0, 67, 100, 1}, {SR, 60, 0, 0}, {SR, 64, 0, 0}, {SR, 67, 0, 0}, {SR * 3 / 2, 36, 100, 1}, {SR * 5 / 2, 36, 0, 0}}, 8},
    {"def_phase", E_PHASE, 3, {0}, -1, 0, 0, {{0, 60, 100, 1}, {0, 64, 100, 1}, {0, 67, 100, 1}, {SR, 60, 0, 0}, {SR, 64, 0, 0}, {SR, 67, 0, 0}, {SR * 3 / 2, 36, 100, 1}, {SR * 5 / 2, 36, 0, 0}}, 8},
    {"def_trio", E_TRIO, 3, {0}, -1, 0, 0, {{0, 60, 100, 1}, {0, 64, 100, 1}, {0, 67, 100, 1}, {SR, 60, 0, 0}, {SR, 64, 0, 0}, {SR, 67, 0, 0}, {SR * 3 / 2, 36, 100, 1}, {SR * 5 / 2, 36, 0, 0}}, 8},
    {"def_lofi", E_LOFI, 3, {0}, -1, 0, 0, {{0, 60, 100, 1}, {0, 64, 100, 1}, {0, 67, 100, 1}, {SR, 60, 0, 0}, {SR, 64, 0, 0}, {SR, 67, 0, 0}, {SR * 3 / 2, 36, 100, 1}, {SR * 5 / 2, 36, 0, 0}}, 8},
    {"def_organ", E_ORGAN, 3, {0}, -1, 0, 0, {{0, 60, 100, 1}, {0, 64, 100, 1}, {0, 67, 100, 1}, {SR, 60, 0, 0}, {SR, 64, 0, 0}, {SR, 67, 0, 0}, {SR * 3 / 2, 36, 100, 1}, {SR * 5 / 2, 36, 0, 0}}, 8},
    {"def_digital", E_DIGITAL, 3, {0}, -1, 0, 0, {{0, 60, 100, 1}, {0, 64, 100, 1}, {0, 67, 100, 1}, {SR, 60, 0, 0}, {SR, 64, 0, 0}, {SR, 67, 0, 0}, {SR * 3 / 2, 36, 100, 1}, {SR * 5 / 2, 36, 0, 0}}, 8},
    {"def_formant", E_FORMANT, 3, {0}, -1, 0, 0, {{0, 60, 100, 1}, {0, 64, 100, 1}, {0, 67, 100, 1}, {SR, 60, 0, 0}, {SR, 64, 0, 0}, {SR, 67, 0, 0}, {SR * 3 / 2, 36, 100, 1}, {SR * 5 / 2, 36, 0, 0}}, 8},
    /* RES swept 0 -> 127 under a held saw (Retro, CUT 50; Trio, CUT 50) */
    {"res_retro", E_RETRO, 6, {3, {{2, 0}, {12, 50}, {15, 0}}}, 13, 0, 127, NOTE1(36, 100)},
    {"res_trio", E_TRIO, 6, {3, {{3, 0}, {12, 50}, {14, 0}}}, 13, 0, 127, NOTE1(36, 100)},
    /* Phase's DCW1 swept 0 -> 127 (SAW, line 2 off, the DCW envelope held at its top) */
    {"dcw_saw", E_PHASE, 6, {3, {{4, 0}, {11, 0}, {202, 100}}}, 6, 0, 127, NOTE1(48, 100)},
    {"dcw_dsin", E_PHASE, 6, {3, {{4, 3}, {11, 0}, {202, 100}}}, 6, 0, 127, NOTE1(48, 100)},
    /* the accent: Retro's default, eight notes from velocity 104 to 118 */
    {"accent", E_RETRO, 4, {0}, -1, 0, 0, {{0, 48, 104, 1}, {SR / 4, 48, 0, 0}, {SR / 2, 48, 106, 1}, {SR * 3 / 4, 48, 0, 0}, {SR, 48, 108, 1}, {SR * 5 / 4, 48, 0, 0},
                                            {SR * 3 / 2, 48, 110, 1}, {SR * 7 / 4, 48, 0, 0}, {SR * 2, 48, 111, 1}, {SR * 9 / 4, 48, 0, 0}, {SR * 5 / 2, 48, 112, 1}, {SR * 11 / 4, 48, 0, 0},
                                            {SR * 3, 48, 114, 1}, {SR * 13 / 4, 48, 0, 0}, {SR * 7 / 2, 48, 118, 1}, {SR * 15 / 4, 48, 0, 0}}, 16},
    /* the drives turned up from 0 to 24 (the first steps) */
    {"drv_retro", E_RETRO, 4, {0}, 14, 0, 24, NOTE1(48, 100)},
    {"drv_phase", E_PHASE, 4, {0}, 15, 0, 24, NOTE1(48, 100)},
    {"drv_digital", E_DIGITAL, 4, {0}, 9, 0, 24, NOTE1(48, 100)},
    {"fold_phase", E_PHASE, 4, {0}, 13, 0, 24, NOTE1(48, 100)},
    /* key tracking at its top: RES high, notes two octaves apart (the filter follows the keys) */
    {"ktr_top", E_RETRO, 4, {4, {{12, 60}, {13, 100}, {15, 127}, {17, 50}}}, -1, 0, 0, SEQ8(36, 100, SR / 4)},
    {"ktr_def", E_RETRO, 4, {2, {{12, 60}, {13, 100}}}, -1, 0, 0, SEQ8(36, 100, SR / 4)},
    /* the LFO's square and S&H on AMP, full depth, ~5 Hz */
    {"lfo_sqr_amp", E_RETRO, 3, {6, {{2, 0}, {4, 3}, {7, 0}, {100, 82}, {101, 3}, {107, 63}}}, -1, 0, 0, NOTE1(45, 100)},
    {"lfo_sh_amp", E_RETRO, 3, {6, {{2, 0}, {4, 3}, {7, 0}, {100, 82}, {101, 4}, {107, 63}}}, -1, 0, 0, NOTE1(45, 100)},
    /* a slow glide: Retro, one oscillator a sine, GLIDE 110, an octave up and down */
    {"glide", E_RETRO, 4, {5, {{1, 110}, {2, 0}, {4, 3}, {7, 0}, {12, 127}}}, -1, 0, 0, {{0, 48, 100, 1}, {SR, 60, 100, 1}, {SR + 100, 48, 0, 0}, {SR * 5 / 2, 48, 100, 1}, {SR * 5 / 2 + 100, 60, 0, 0}}, 5},
    /* Lofi's SRATE from 0 to 24 */
    {"srate", E_LOFI, 4, {1, {{0, 2}}}, 3, 0, 24, NOTE1(60, 100)},
};
/* every factory preset of the seven engines: a chord (C4 E4 G4) a second, then C2 for a second, each as DIR/p_<engine>_<n>.wav */
typedef struct { int n; } Pr;
static void set_preset(KApp *a, void *ctx) { k_factory_apply(a, 0, ((const Pr *)ctx)->n); }
static void presets(const char *dir)
{
    static const Ev EV[] = {{0, 60, 100, 1}, {0, 64, 100, 1}, {0, 67, 100, 1}, {SR, 60, 0, 0}, {SR, 64, 0, 0}, {SR, 67, 0, 0},
                            {SR * 3 / 2, 36, 100, 1}, {SR * 5 / 2, 36, 0, 0}};
    int e, n;
    char path[512];
    for (e = 0; e < NENG; e++) {
        const int c = k_factory_count(K_ENGINE[e].uid);
        for (n = 0; n < c; n++) {
            Pr pr = {n};
            render(e, set_preset, &pr, EV, 8, SR * 3);
            printf("p_%s_%02d  %-14s rms %6.1f dBFS  peak %6.1f dBFS\n", ENAME[e], n, k_factory_name(K_ENGINE[e].uid, n), rms_db(0, SR * 3), peak_db(0, SR * 3));
            if (dir) { snprintf(path, sizeof path, "%s/p_%s_%02d.wav", dir, ENAME[e], n); wav_mono(path, SR * 3); }
        }
    }
}

static void ab(const char *dir)
{
    unsigned k;
    char path[512];
    for (k = 0; k < sizeof AB / sizeof AB[0]; k++) {
        const int n = AB[k].sec * SR;
        render_ab(&AB[k]);
        printf("%-12s rms %6.1f dBFS  peak %6.1f dBFS\n", AB[k].name, rms_db(0, n), peak_db(0, n));
        if (dir) { snprintf(path, sizeof path, "%s/%s.wav", dir, AB[k].name); wav_mono(path, n); }
    }
}

/* two WAVs of ab (before, after): identical, or how far their 1/3-octave bands are apart, frame by frame (4096 samples, half
 * overlap; the bands within 40 dB of the frame's loudest): the mean and the worst difference, dB */
static float B2[MAXLEN];
static int load_wav(const char *path, float *x)
{
    FILE *f = fopen(path, "rb");
    int n;
    if (!f) return -1;
    fseek(f, 44, SEEK_SET);
    n = (int)fread(x, 4, MAXLEN, f);
    fclose(f);
    return n;
}
static void bands(const float *x, double *b)   /* 30 third-octave bands from 25 Hz of x[0 .. 4096) */
{
    static double re[4096], im[4096];
    int i, k;
    for (i = 0; i < 4096; i++) { re[i] = x[i] * (0.5 - 0.5 * cos(2 * M_PI * i / 4095)); im[i] = 0; }
    fft(re, im, 4096);
    for (k = 0; k < 30; k++) b[k] = 0;
    for (i = 1; i < 2048; i++) {
        const double f = (double)i * SR / 4096;
        k = (int)floor(3 * log2(f / 25.0));
        if (k >= 0 && k < 30) b[k] += re[i] * re[i] + im[i] * im[i];
    }
}
static void cmp(const char *da, const char *db_, int nn, char **names)
{
    int q;
    for (q = 0; q < nn; q++) {
        char pa[512], pb[512];
        int na, nb, i, k, frames = 0;
        double worst = 0, sum = 0, ra = 0, rb = 0;
        snprintf(pa, sizeof pa, "%s/%s.wav", da, names[q]);
        snprintf(pb, sizeof pb, "%s/%s.wav", db_, names[q]);
        na = load_wav(pa, L); nb = load_wav(pb, B2);
        if (na <= 0 || na != nb) { printf("%-12s (missing or not the same length)\n", names[q]); continue; }
        for (i = 0; i < na; i++) { ra += (double)L[i] * L[i]; rb += (double)B2[i] * B2[i]; }
        if (!memcmp(L, B2, (size_t)na * 4)) { printf("%-12s IDENTICAL  rms %6.1f dB\n", names[q], db(ra / na)); continue; }
        for (i = 0; i + 4096 <= na; i += 2048) {
            double ba[30], bb[30], mx = 0, d = 0;
            int n = 0;
            bands(L + i, ba); bands(B2 + i, bb);
            for (k = 0; k < 30; k++) if (ba[k] > mx) mx = ba[k];
            if (mx < 1e-12) continue;
            for (k = 0; k < 30; k++) if (ba[k] > mx * 1e-4) { const double e = fabs(10 * log10((bb[k] + 1e-20) / (ba[k] + 1e-20))); d += e; n++; if (e > worst) worst = e; }
            sum += d / n; frames++;
        }
        printf("%-12s            rms %6.1f -> %6.1f dB   bands: mean %.2f dB, worst %.1f dB\n", names[q], db(ra / na), db(rb / na), frames ? sum / frames : 0, worst);
    }
}

/* a song file (.krs) played from its start for sec seconds, as a stereo float WAV: the owner's songs heard through (before, after) */
#include "kreisel_song.h"
static void song(const char *in, const char *out, int sec)
{
    static uint8_t buf[1 << 20];
    static float st[2 * FRAME];
    FILE *f = fopen(in, "rb"), *o;
    KAudio a;
    size_t n;
    int done = 0, len = sec * SR;
    uint32_t v;
    uint16_t h;
    if (!f) { perror(in); return; }
    n = fread(buf, 1, sizeof buf, f);
    fclose(f);
    k_init(&g);
    if (k_song_load(&g, buf, n) != K_SONG_OK) { fprintf(stderr, "%s: not a song\n", in); return; }
    g.playing = 1;
    k_audio_init(&a, SR);
    k_audio_sync(&a, &g);
    if (!(o = fopen(out, "wb"))) { perror(out); return; }
    fwrite("RIFF", 1, 4, o); v = 36 + (uint32_t)len * 8; fwrite(&v, 4, 1, o); fwrite("WAVEfmt ", 1, 8, o);
    v = 16; fwrite(&v, 4, 1, o); h = 3; fwrite(&h, 2, 1, o); h = 2; fwrite(&h, 2, 1, o);
    v = SR; fwrite(&v, 4, 1, o); v = SR * 8; fwrite(&v, 4, 1, o); h = 8; fwrite(&h, 2, 1, o); h = 32; fwrite(&h, 2, 1, o);
    fwrite("data", 1, 4, o); v = (uint32_t)len * 8; fwrite(&v, 4, 1, o);
    while (done < len) {
        const int k = len - done < FRAME ? len - done : FRAME;
        k_audio_render(&a, st, (size_t)k);
        k_audio_sync(&a, &g);
        fwrite(st, 8, (size_t)k, o);
        done += k;
    }
    fclose(o);
}

#ifndef ENGINE_SWEEP_NO_MAIN   /* (tests/engine_curves_test.c takes the rest) */
int main(int argc, char **argv)
{
    const char *cmd = argc > 1 ? argv[1] : "levels";
    if (!strcmp(cmd, "levels")) levels();
    else if (!strcmp(cmd, "peaks")) peaks();
    else if (!strcmp(cmd, "unity")) unity();
    else if (!strcmp(cmd, "sweep")) sweep(argc > 2 ? argv[2] : 0);
    else if (!strcmp(cmd, "reso")) reso();
    else if (!strcmp(cmd, "tune")) tune();
    else if (!strcmp(cmd, "clicks")) clicks(argc > 2 ? argv[2] : 0);
    else if (!strcmp(cmd, "vel")) vel();
    else if (!strcmp(cmd, "ktr")) ktr();
    else if (!strcmp(cmd, "alias")) alias();
    else if (!strcmp(cmd, "ab")) ab(argc > 2 ? argv[2] : 0);
    else if (!strcmp(cmd, "presets")) presets(argc > 2 ? argv[2] : 0);
    else if (!strcmp(cmd, "song") && argc > 3) song(argv[2], argv[3], argc > 4 ? atoi(argv[4]) : 30);
    else if (!strcmp(cmd, "cmp") && argc > 4) cmp(argv[2], argv[3], argc - 4, argv + 4);
    else { fprintf(stderr, "engine_sweep levels | sweep [engine] | reso | tune | clicks [dir] | vel\n"); return 1; }
    return 0;
}
#endif
