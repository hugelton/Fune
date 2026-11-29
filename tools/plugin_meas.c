/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* plugin_meas: outside synth plugins measured through the real audio path (k_audio_*, 44.1 kHz), as tools/audio_meas.c does for
 * the built-in engines. A dev tool (floats here; the DSP is the plugin's integers).
 *   build/kreisel_plugin_meas sweep  P.so ...         every parameter over its range: level, brightness, decay, pitch; flags
 *   build/kreisel_plugin_meas alias  P.so ...         held notes C4 .. C8 at the defaults and opened: what is not a harmonic
 *   build/kreisel_plugin_meas clicks P.so ...         a note's start, its end, a retrigger, a legato: the burst over 6 kHz
 *   build/kreisel_plugin_meas level  P.so ...         a note and a four-note chord at the defaults and each factory preset
 *   build/kreisel_plugin_meas wav    DIR P.so ...     the A/B phrases (WAV): a line, a chord, a sweep of each SOUND value
 * Figures: rms and peak dBFS (left), cent the spectral centroid (Hz), t20 the time a held note takes to fall 20 dB from its loudest
 * (s, 2.0: not in the hold), rel the time to fall 40 dB after the key (s), f0 the strongest partial under 2.5 kHz (Hz, parabolic).
 * sweep's flags: DEAD a run over a quarter of the range where nothing moves (every figure within 0.25 dB / 1 % / 3 ct); JUMP a
 * step of 1/32 of the range that moves a figure by over 40 % of all it moves (and by 3 dB / 30 % / 100 ct at least). */
#include "kreisel.h"
#include "kreisel_audio.h"
#include "kreisel_engine.h"
#include "kreisel_plugin_load.h"
#include "kreisel_plugin_ui.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define SR 44100
#define MAXLEN (SR * 4)
#define NF 16384
static float L[MAXLEN], R[MAXLEN];
static int eng;          /* the plugin's engine index */
static const KEngine *E;

static void wav(const char *path, int n)
{
    FILE *f = fopen(path, "wb");
    uint32_t v, i;
    uint16_t s;
    if (!f) { perror(path); return; }
    fwrite("RIFF", 1, 4, f); v = 36 + (uint32_t)n * 8; fwrite(&v, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f);
    v = 16; fwrite(&v, 4, 1, f); s = 3; fwrite(&s, 2, 1, f); s = 2; fwrite(&s, 2, 1, f);
    v = SR; fwrite(&v, 4, 1, f); v = SR * 8; fwrite(&v, 4, 1, f); s = 8; fwrite(&s, 2, 1, f); s = 32; fwrite(&s, 2, 1, f);
    fwrite("data", 1, 4, f); v = (uint32_t)n * 8; fwrite(&v, 4, 1, f);
    for (i = 0; i < (uint32_t)n; i++) { fwrite(&L[i], 4, 1, f); fwrite(&R[i], 4, 1, f); }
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
static float RE[NF], IM[NF];
static double P[NF / 2];
static void spectrum(const float *x)
{
    int i;
    for (i = 0; i < NF; i++) {
        const double t = 2.0 * M_PI * i / (NF - 1);
        RE[i] = (float)(x[i] * (0.35875 - 0.48829 * cos(t) + 0.14128 * cos(2 * t) - 0.01168 * cos(3 * t)));
        IM[i] = 0;
    }
    fft(RE, IM, NF);
    for (i = 0; i < NF / 2; i++) P[i] = (double)RE[i] * RE[i] + (double)IM[i] * IM[i];
}
static double db(double x) { return x > 1e-30 ? 10.0 * log10(x) : -300.0; }

/* ------------------------------------------------------------------------------------------------ playing --- */
static KApp g;
static KAudio au;
static void setup(const int *ov, int nov)   /* the defaults, ENV 1 a gate (A 0 S 100 R 20) unless ov says; ov: idx,val pairs */
{
    int i;
    k_init(&g);
    k_track_engine(&g, 0, eng);
    for (i = 0; i < E->nparams; i++) g.params[0][K_PAGE_SOUND][4 + i] = E->edit[i].def;
    g.params[0][K_PAGE_ENV1][0] = 0; g.params[0][K_PAGE_ENV1][1] = 50;
    g.params[0][K_PAGE_ENV1][2] = 100; g.params[0][K_PAGE_ENV1][3] = 20;
    for (i = 0; i + 1 < nov * 2; i += 2) {
        if (ov[i] >= 200) g.params[0][K_PAGE_ENV1][ov[i] - 200] = (KVal)ov[i + 1];
        else g.params[0][K_PAGE_SOUND][4 + ov[i]] = (KVal)ov[i + 1];
    }
    k_audio_init(&au, SR);
    k_audio_sync(&au, &g);
}
static void render(int from, int n)
{
    static float b[2 * 64];
    int done = 0, i;
    while (done < n) {
        const int k = n - done < 64 ? n - done : 64;
        k_audio_render(&au, b, (size_t)k);
        for (i = 0; i < k; i++) { L[from + done + i] = b[2 * i]; R[from + done + i] = b[2 * i + 1]; }
        done += k;
    }
}
/* a note held `hold` samples, then let go, `len` in all */
static void play(int note, int vel, int hold, int len)
{
    k_audio_note(&au, 0, note, vel, 1);
    render(0, hold);
    k_audio_note(&au, 0, note, 0, 0);
    render(hold, len - hold);
}

typedef struct { double rms, peak, cent, t20, rel, f0, hf, att; } Fig;
static double note_hz;
static double win_rms(int at, int w)
{
    double s = 0;
    int i;
    for (i = at; i < at + w; i++) s += (double)L[i] * L[i];
    return s / w;
}
static Fig measure(int hold, int len)
{
    Fig f;
    const int w = SR / 100;
    double mx = 0, pre, e;
    int i, last = 0;
    f.rms = db(win_rms(SR / 20, hold - SR / 20));
    f.peak = 0;
    for (i = 0; i < len; i++) if (fabs(L[i]) > f.peak) f.peak = fabs(L[i]);
    f.peak = db(f.peak * f.peak);
    for (i = 0; i + w <= hold; i += w / 2) { e = win_rms(i, w); if (e > mx) mx = e; }
    for (i = 0; i + w <= hold; i += w / 2) if (win_rms(i, w) > mx * 0.01) last = i + w;
    f.t20 = last >= hold - w ? 2.0 : (double)last / SR;
    pre = win_rms(hold - w, w);
    f.rel = 0;
    for (i = hold; i + w <= len; i += w / 4) if (win_rms(i, w) > pre * 1e-4) f.rel = (double)(i + w - hold) / SR;
    {   /* the attack's highs: over 3.5 x the note in the first 30 ms (a plain DFT of the window), against its whole */
        const int wn = SR * 3 / 100;
        double tot = 0, hi = 0;
        int b;
        for (b = 1; b < wn / 2; b++) {
            double re = 0, im = 0;
            const double fb = (double)b * SR / wn;
            int t;
            if (b % 2 && fb > 4000) continue;   /* (every other bin over 4 kHz: enough, and faster) */
            for (t = 0; t < wn; t++) { const double ph = 2 * M_PI * b * t / wn, wv = 0.5 - 0.5 * cos(2 * M_PI * t / wn); re += L[t] * wv * cos(ph); im -= L[t] * wv * sin(ph); }
            tot += re * re + im * im;
            if (fb > 3.5 * note_hz) hi += re * re + im * im;
        }
        f.att = db(hi / (tot + 1e-30));
    }
    spectrum(L + SR / 10);
    {
        const double hz = (double)SR / NF;
        double s = 0, sw = 0, hh = 0;
        int pk = 3;
        for (i = 1; i < NF / 2; i++) { s += P[i]; sw += P[i] * i * hz; if (i * hz > 3.5 * note_hz) hh += P[i]; }
        f.cent = s > 0 ? sw / s : 0;
        f.hf = db(hh / (s + 1e-30));
        for (i = 3; i < (int)(2500 / hz); i++) if (P[i] > P[pk]) pk = i;
        {
            const double a = log(P[pk - 1] + 1e-30), b = log(P[pk] + 1e-30), c = log(P[pk + 1] + 1e-30);
            f.f0 = (pk + 0.5 * (a - c) / (a - 2 * b + c)) * hz;
        }
    }
    return f;
}
static int is_mono(void) { return E->uid == K_UID('a', 'c', 'i', 'd') || E->uid == K_UID('m', 'i', 'n', 'i'); }
static int base_note(void) { return getenv("PM_NOTE") ? atoi(getenv("PM_NOTE")) : is_mono() ? 36 : 60; }
static int parse_set(const char *s, int *ov);

/* ------------------------------------------------------------------------------------------------ sweep --- */
#define NPT 129
static void sweep(void)
{
    static Fig F[NPT];
    int k, hold = SR * 3 / 2, len = SR * 5 / 2;
    for (k = 0; k < E->nparams; k++) {
        const KParamDesc *d = &E->edit[k];
        const int lo = d->min, hi = d->max, span = hi - lo, step = span > 64 ? 4 : 1;
        int x, n = 0, vals[NPT], j, q, base[34], nb = getenv("PM_SET") ? parse_set(getenv("PM_SET"), base) : 0;
        const int vel = getenv("PM_VEL") ? atoi(getenv("PM_VEL")) : 100;
        if (getenv("PM_ONLY") && strcmp(getenv("PM_ONLY"), d->label)) continue;
        for (x = lo; x <= hi && n < NPT; x += step) vals[n++] = x;
        if (vals[n - 1] != hi && n < NPT) vals[n++] = hi;
        for (j = 0; j < n; j++) {
            base[nb * 2] = k; base[nb * 2 + 1] = vals[j];
            setup(base, nb + 1);
            note_hz = 440.0 * pow(2.0, (base_note() - 69) / 12.0);
            play(base_note(), vel, hold, len);
            F[j] = measure(hold, len);
        }
        printf("\n%s %s (%d .. %d, def %d)\n", E->name, d->label, lo, hi, d->def);
        printf("   val    rms   peak    cent    t20    rel      f0     hf    att\n");
        for (j = 0; j < n; j++) {
            const int show = n <= 40 || j % 4 == 0 || j == n - 1 || vals[j] == d->def;
            if (show) printf("%6d %6.1f %6.1f %7.0f %6.3f %6.3f %7.1f %6.1f %6.1f%s\n", vals[j], F[j].rms, F[j].peak, F[j].cent, F[j].t20, F[j].rel, F[j].f0, F[j].hf, F[j].att,
                             vals[j] == d->def ? "  <def" : "");
        }
        if (n > 8) {   /* the flags, on the four figures in their units: dB, log2 Hz (cent, f0), log2 s */
            double u[6][NPT], spanq[6];
            static const char *const NM[6] = {"rms", "cent", "t20", "f0", "hf", "att"};
            static const double THR[6] = {0.25, 0.0144, 0.0144, 0.0025, 0.5, 0.5}, MIN_J[6] = {3.0, 0.38, 0.38, 0.083, 4.0, 4.0};
            int m;
            for (j = 0; j < n; j++) {
                u[0][j] = F[j].rms; u[1][j] = log2(F[j].cent + 1); u[2][j] = log2(F[j].t20 + 0.001); u[3][j] = log2(F[j].f0 + 1); u[4][j] = F[j].hf < -90 ? -90 : F[j].hf; u[5][j] = F[j].att < -90 ? -90 : F[j].att;
            }
            for (m = 0; m < 6; m++) {
                double mn = 1e9, mx = -1e9;
                for (j = 0; j < n; j++) { if (u[m][j] < mn) mn = u[m][j]; if (u[m][j] > mx) mx = u[m][j]; }
                spanq[m] = mx - mn;
            }
            {   /* DEAD: the longest run where no figure moves past its threshold from the run's start */
                int best = 0, bs = 0, s0 = 0;
                for (j = 1; j < n; j++) {
                    int moved = 0;
                    for (m = 0; m < 6; m++) if (m != 3 && fabs(u[m][j] - u[m][s0]) > THR[m]) moved = 1;
                    if (moved) s0 = j;
                    else if (j - s0 > best) { best = j - s0; bs = s0; }
                }
                if (best * 4 >= n - 1) printf("  DEAD %d .. %d (%d %% of the range)\n", vals[bs], vals[bs + best], best * 100 / (n - 1));
            }
            q = n / 32 > 1 ? n / 32 : 1;
            for (m = 0; m < 6; m++)
                for (j = q; j < n && m != 3; j++) {
                    const double dlt = fabs(u[m][j] - u[m][j - q]);
                    if (F[j - q].rms < -70 || F[j].rms < -70) continue;
                    if (dlt > 0.4 * spanq[m] && dlt > MIN_J[m]) { printf("  JUMP %s at %d .. %d: %.2f of %.2f\n", NM[m], vals[j - q], vals[j], dlt, spanq[m]); break; }
                }
        }
    }
}

/* ------------------------------------------------------------------------------------------------ alias --- */
/* the energy not within 8 Hz of a harmonic of the strongest partial near the note, over all (dB) */
static double off_harm(int note, double at, double grid)   /* the peak near `at` x the note; harmonics of `grid` x the note */
{
    const double hz = (double)SR / NF, f = 440.0 * pow(2.0, (note - 69) / 12.0) * at;
    int i, k, lo = (int)(f * 0.97 / hz), hi = (int)(f * 1.03 / hz) + 1, pk = lo;
    double tot = 0, off = 0, f0;
    for (i = lo; i <= hi; i++) if (P[i] > P[pk]) pk = i;
    {
        const double a = log(P[pk - 1] + 1e-30), b = log(P[pk] + 1e-30), c = log(P[pk + 1] + 1e-30);
        f0 = (pk + 0.5 * (a - c) / (a - 2 * b + c)) * hz * grid / at;
    }
    for (i = (int)(20.0 / hz); i < NF / 2; i++) {
        const double fi = i * hz;
        int on = 0;
        tot += P[i];
        for (k = 1; k * f0 < SR / 2 + 20; k++) if (fabs(fi - k * f0) <= 14.0 + 0.0005 * fi) { on = 1; break; }
        if (!on) off += P[i];
    }
    if (getenv("PM_PEAKS")) {   /* the strongest bins off the harmonics (local maxima), dB of the whole */
        int c = 0, j;
        printf("\n    f0 %.2f:", f0);
        for (c = 0; c < 8; c++) {
            int best = -1;
            for (j = (int)(20.0 / hz); j < NF / 2 - 1; j++) {
                int on = 0;
                for (k = 1; k * f0 < SR / 2 + 20; k++) if (fabs(j * hz - k * f0) <= 14.0 + 0.0005 * j * hz) { on = 1; break; }
                if (on || P[j] < P[j - 1] || P[j] < P[j + 1] || P[j] < 0) continue;
                if (best < 0 || P[j] > P[best]) best = j;
            }
            if (best < 0) break;
            printf(" %.0fHz %.1f", best * hz, db(P[best] / tot));
            P[best] = -1;
        }
        printf("\n");
    }
    return db(off / tot);
}
static int find_param(const char *label)
{
    int k;
    for (k = 0; k < E->nparams; k++) if (!strcmp(E->edit[k].label, label)) return k;
    return -1;
}
/* settings by label, "LABEL=V ..." (A= D= S= R= ENV 1) over the defaults, into ov pairs; returns the pairs */
static int parse_set(const char *s, int *ov)
{
    char buf[256], *tok, *save;
    int n = 0;
    snprintf(buf, sizeof buf, "%s", s);
    for (tok = strtok_r(buf, " ", &save); tok && n < 15; tok = strtok_r(0, " ", &save)) {
        char *eq = strchr(tok, '=');
        int k;
        if (!eq) continue;
        *eq = 0;
        if (!strcmp(tok, "A")) k = 200; else if (!strcmp(tok, "D")) k = 201; else if (!strcmp(tok, "S")) k = 202; else if (!strcmp(tok, "R")) k = 203;
        else if ((k = find_param(tok)) < 0) continue;   /* (P.x, L.x: not ours) */
        if (k < 200 && E->edit[k].names && (eq[1] < '0' || eq[1] > '9') && eq[1] != '-') {
            int e;
            for (e = 0; E->edit[k].names[e]; e++) if (!strcmp(E->edit[k].names[e], eq + 1)) break;
            ov[n * 2 + 1] = E->edit[k].names[e] ? e : 0;
        } else ov[n * 2 + 1] = atoi(eq + 1);
        ov[n * 2] = k;
        n++;
    }
    return n;
}
typedef struct { uint32_t uid; const char *name, *set; double at, grid; } Set;
#define U(a, b, c, d) K_UID(a, b, c, d)
static const Set SETS[] = {   /* plain settings (no detune, chorus or noise: what is left is the alias) and bright ones */
    {U('a','c','i','d'), "defaults", ""}, {U('a','c','i','d'), "saw open", "CUT=127 RES=0 ENV=0"},
    {U('a','c','i','d'), "sqr open", "WAVE=Sqr CUT=127 RES=0 ENV=0"}, {U('a','c','i','d'), "res high", "CUT=90 RES=127 ENV=0"},
    {U('a','c','i','d'), "drive", "CUT=127 RES=60 ENV=0 DRV=127"},
    {U('k','e','n','s'), "cello", "BASS=0 CELLO=127 VIOLA=0 VLN=0 ENS=0 DTN=0 TONE=127"},
    {U('k','e','n','s'), "violin", "BASS=0 CELLO=0 VIOLA=0 VLN=127 ENS=0 DTN=0 TONE=127", 2, 1},
    {U('k','e','n','s'), "brass", "BASS=0 CELLO=0 VIOLA=0 VLN=0 BRASS=127 ENS=0 DTN=0 TONE=127"},
    {U('k','e','n','s'), "drive", "BASS=0 CELLO=127 VIOLA=0 VLN=0 ENS=0 DTN=0 TONE=127 DRV=127"},
    {U('e','p','n','o'), "defaults", ""}, {U('e','p','n','o'), "hard", "TINE=127 BARK=127 TONE=127 VEL=127"},
    {U('e','p','n','o'), "no bark", "BARK=0"},
    {U('m','i','n','i'), "saw", "WAV1=Saw OSC2=0 OSC3=0 CUT=127 EMPH=0 AMT=0"}, {U('m','i','n','i'), "sqr", "WAV1=Sqr OSC2=0 OSC3=0 CUT=127 EMPH=0 AMT=0"},
    {U('m','i','n','i'), "tri", "WAV1=Tri OSC2=0 OSC3=0 CUT=127 EMPH=0 AMT=0"}, {U('m','i','n','i'), "noise off", "WAV1=Saw OSC2=0 OSC3=0 CUT=127 EMPH=0 AMT=0 KTRK=Full"},
    {U('m','a','c','r'), "pair", "MODL=Pair DCAY=127"}, {U('m','a','c','r'), "fold", "MODL=Fold DCAY=127 TIMB=127"},
    {U('m','a','c','r'), "grain", "MODL=Grain DCAY=127"},
    {U('m','a','c','r'), "harm", "MODL=Harm DCAY=127"}, {U('m','a','c','r'), "wave", "MODL=Wave DCAY=127"},
    {U('k','v','e','c'), "saw", "X=127 Y=0 SPRD=0"}, {U('k','v','e','c'), "pulse", "X=0 Y=127 SPRD=0 C=PULSE"},
    {U('k','v','e','c'), "glass", "X=127 Y=127 SPRD=0 D=GLASS"}, {U('k','v','e','c'), "bell", "X=0 Y=127 SPRD=0 C=BELL"},
    {U('f','l','a','t'), "saw", "DTN=0 CUT=127 RES=0"}, {U('f','l','a','t'), "tri", "WAVE=Tri DTN=0 CUT=127 RES=0"},
    {U('f','l','a','t'), "sqr", "WAVE=Sqr DTN=0 CUT=127 RES=0"}, {U('f','l','a','t'), "fold", "WAVE=Sine SHP=100 DTN=0 CUT=127 RES=0"},
    {U('f','l','a','t'), "sub", "DTN=0 SUB=127 CUT=127 RES=0", 0.5, 0.5}, {U('f','l','a','t'), "drive", "DTN=0 CUT=127 RES=0 DRV=127"},
    {U('k','f','m','2'), "defaults", "ENV=0"}, {U('k','f','m','2'), "index", "INDEX=127 ENV=0"},
    {U('k','f','m','2'), "ratio 4", "RATIO=4 INDEX=127 ENV=0"}, {U('k','f','m','2'), "feed", "FEED=90 INDEX=60 ENV=0"},
    {U('b','e','e','p'), "sine", ""},
};
#define NSETS (int)(sizeof SETS / sizeof SETS[0])
static void alias(void)
{
    static const int NOTES[] = {60, 72, 84, 96, 108};
    int s, j;
    printf("\n%s alias (dB of the whole not at a harmonic)    C4     C5     C6     C7     C8   (rms C4, C7 dBFS)\n", E->name);
    for (s = 0; s < NSETS; s++) {
        int ov[32], n;
        double r4 = 0, r7 = 0;
        if (SETS[s].uid != E->uid) continue;
        n = parse_set(SETS[s].set, ov);
        printf("  %-12s                             ", SETS[s].name);
        for (j = 0; j < 5; j++) {
            setup(ov, n);
            play(NOTES[j], 100, SR, SR + SR / 10);
            spectrum(L + SR / 4);
            printf(" %6.1f", off_harm(NOTES[j], SETS[s].at ? SETS[s].at : 1, SETS[s].grid ? SETS[s].grid : 1));
            if (j == 0) r4 = db(win_rms(SR / 4, NF)); else if (j == 3) r7 = db(win_rms(SR / 4, NF));
        }
        printf("   (%5.1f %5.1f)\n", r4, r7);
    }
}

/* ------------------------------------------------------------------------------------------------ clicks --- */
/* the energy over 6 kHz (a 4th-order high-pass as two biquads, float) in 3 ms after `at`, against the same in the held part
 * before it: the event's burst, dB (0: none over the sound) */
static float H[MAXLEN];
static void highpass(int n)
{
    const double f = 6000.0 / SR, w = 2 * M_PI * f, cw = cos(w), al = sin(w) / (2 * 0.7071);
    const double b0 = (1 + cw) / 2 / (1 + al), b1 = -(1 + cw) / (1 + al), b2 = b0, a1 = -2 * cw / (1 + al), a2 = (1 - al) / (1 + al);
    double x1 = 0, x2 = 0, y1 = 0, y2 = 0, z1 = 0, z2 = 0, w1 = 0, w2 = 0;
    int i;
    for (i = 0; i < n; i++) {
        const double x = L[i], y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
        const double z = b0 * y + b1 * y1 + b2 * y2 - a1 * z1 - a2 * z2;
        x2 = x1; x1 = x; y2 = y1; y1 = y; w2 = w1; w1 = z; z2 = z1; z1 = z;
        H[i] = (float)z;
    }
    (void)w2;
}
static double burst(int at, int ref_from, int ref_to)
{
    double e = 0, r = 0, all = 0;
    int i;
    for (i = at; i < at + SR * 3 / 1000; i++) e += (double)H[i] * H[i];
    e /= SR * 3 / 1000;
    for (i = ref_from; i < ref_to; i++) { r += (double)H[i] * H[i]; all += (double)L[i] * L[i]; }
    r /= ref_to - ref_from; all /= ref_to - ref_from;
    /* against the held part's own HF, floored at -60 dB of its level (a dark sound has next to none) */
    return db(e) - db(r > all * 1e-6 ? r : all * 1e-6);
}
static void clicks(void)
{
    int s;
    const int note = base_note(), t = SR / 2;
    printf("\n%s clicks (dB over 6 kHz in 3 ms against the held sound's)   on    off   retrig  other  legato\n", E->name);
    for (s = -1; s < NSETS; s++) {
        int ov[32], n = 0;
        double on, off, re, ot, lg;
        if (s >= 0 && SETS[s].uid != E->uid) continue;
        if (s >= 0) n = parse_set(SETS[s].set, ov);
        /* on, off: a note from silence, let go at t (release short: R 0) */
        ov[n * 2] = 203; ov[n * 2 + 1] = 0;
        setup(ov, n + 1);
        play(note, 100, t, 2 * t);
        highpass(2 * t);
        on = burst(0, t / 2, t - 64);
        off = burst(t, t / 2, t - 64);
        /* retrigger: the same note again while it sounds; another note (a step) let go and struck within a sample block */
        setup(ov, n + 1);
        k_audio_note(&au, 0, note, 100, 1); render(0, t);
        k_audio_note(&au, 0, note, 0, 0); k_audio_note(&au, 0, note, 100, 1); render(t, t);
        highpass(2 * t);
        re = burst(t, t / 2, t - 64);
        setup(ov, n + 1);
        k_audio_note(&au, 0, note, 100, 1); render(0, t);
        k_audio_note(&au, 0, note, 0, 0); k_audio_note(&au, 0, note + 7, 100, 1); render(t, t);
        highpass(2 * t);
        ot = burst(t, t / 2, t - 64);
        setup(ov, n + 1);   /* legato: the next while the last is held */
        k_audio_note(&au, 0, note, 100, 1); render(0, t);
        k_audio_note(&au, 0, note + 7, 100, 1); k_audio_note(&au, 0, note, 0, 0); render(t, t);
        highpass(2 * t);
        lg = burst(t, t / 2, t - 64);
        printf("  %-12s %52s %6.1f %6.1f %6.1f %6.1f %6.1f\n", s < 0 ? "defaults" : SETS[s].name, "", on, off, re, ot, lg);
    }
}

/* ------------------------------------------------------------------------------------------------ level --- */
static int preset_at = -1;   /* (setup_p: the factory preset as the host applies it, over setup's) */
static void setup_p(const int *ov, int n)
{
    setup(ov, n);
    if (preset_at >= 0) { k_factory_apply(&g, 0, preset_at); k_audio_init(&au, SR); k_audio_sync(&au, &g); }
}
static double one_pk, one_loud;
static void chord_rms(const int *ov, int n, double *one, double *four, double *pk)
{
    static const int CH[4] = {48, 55, 60, 64};
    const int hold = SR, len = SR + SR / 2;
    int i;
    setup_p(ov, n);
    play(60, 100, hold, len);
    *one = db(win_rms(SR / 10, SR * 9 / 10));
    one_pk = 0; one_loud = 0;
    for (i = 0; i < hold; i++) if (fabs(L[i]) > one_pk) one_pk = fabs(L[i]);
    for (i = 0; i + SR / 20 <= hold; i += SR / 100) { const double e = win_rms(i, SR / 20); if (e > one_loud) one_loud = e; }
    one_pk = db(one_pk * one_pk); one_loud = db(one_loud);
    setup_p(ov, n);
    for (i = 0; i < (is_mono() ? 1 : 4); i++) k_audio_note(&au, 0, CH[i], 100, 1);
    render(0, hold);
    *four = db(win_rms(SR / 10, SR * 9 / 10));
    *pk = 0;
    for (i = 0; i < hold; i++) if (fabs(L[i]) > *pk) *pk = fabs(L[i]);
    *pk = db(*pk * *pk);
}
static void level(void)
{
    int p, np = k_plugin_preset_count(E->uid);
    double a, b, c;
    printf("\n%s level (dBFS)                 one C4   chord   chord peak   one: loudest 50 ms, peak\n", E->name);
    chord_rms(0, 0, &a, &b, &c);
    printf("  %-28s %6.1f %6.1f %6.1f        %6.1f %6.1f\n", "defaults (ENV 1 a gate)", a, b, c, one_loud, one_pk);
    for (p = 0; p < np; p++) {
        preset_at = p;
        chord_rms(0, 0, &a, &b, &c);
        preset_at = -1;
        printf("  %-28s %6.1f %6.1f %6.1f        %6.1f %6.1f\n", k_plugin_preset(E->uid, p)->name, a, b, c, one_loud, one_pk);
    }
}
static void builtin_level(void)
{
    int e;
    printf("\nbuilt-in engines at their defaults (ENV 1 a gate)   one C4   chord   chord peak\n");
    for (e = 0; e < K_ENGINE_COUNT; e++) {
        const KEngine *x = k_engine_at(e);
        int i;
        double one, four, pk = 0;
        static const int CH[4] = {48, 55, 60, 64};
        if (!x || !x->name || !strcasecmp(x->name, "drum")) continue;
        k_init(&g);
        k_track_engine(&g, 0, e);
        g.params[0][K_PAGE_ENV1][0] = 0; g.params[0][K_PAGE_ENV1][1] = 50; g.params[0][K_PAGE_ENV1][2] = 100; g.params[0][K_PAGE_ENV1][3] = 20;
        k_audio_init(&au, SR); k_audio_sync(&au, &g);
        play(60, 100, SR, SR + SR / 2);
        one = db(win_rms(SR / 10, SR * 9 / 10));
        k_audio_init(&au, SR); k_audio_sync(&au, &g);
        for (i = 0; i < 4; i++) k_audio_note(&au, 0, CH[i], 100, 1);
        render(0, SR);
        four = db(win_rms(SR / 10, SR * 9 / 10));
        for (i = 0; i < SR; i++) if (fabs(L[i]) > pk) pk = fabs(L[i]);
        printf("  %-28s %6.1f %6.1f %6.1f\n", x->name, one, four, db(pk * pk));
    }
}

/* ------------------------------------------------------------------------------------------------ wav --- */
/* the A/B phrases: each a setting, a note pattern (S: sixteenths at 120 BPM, a step's note let go as the next comes; H: held
 * notes; C: a chord) and maybe one value swept over the phrase; 4 s, written as DIR/<engine>_<name>.wav */
typedef struct { uint32_t uid; const char *name, *set; char kind; int notes[8]; const char *sweep; int from, to; int preset; } Phrase;
static const Phrase PHRASES[] = {
    {U('a','c','i','d'), "line", "", 'S', {36, 36, 48, 36, 39, 36, 43, 36}, 0, 0, 0, -1},
    {U('a','c','i','d'), "retrig_open", "CUT=90 RES=40 ENV=0", 'S', {36, 36, 36, 36, 36, 36, 36, 36}, 0, 0, 0, -1},
    {U('a','c','i','d'), "squelch", "", 'S', {36, 36, 48, 36, 39, 36, 43, 36}, 0, 0, 0, 0},
    {U('k','e','n','s'), "chord", "", 'C', {48, 55, 60, 64}, 0, 0, 0, -1},
    {U('k','e','n','s'), "drv_sweep", "", 'C', {48, 55, 60, 64}, "DRV", 0, 127, -1},
    {U('e','p','n','o'), "repeat", "", 'S', {60, 60, 60, 60, 67, 67, 67, 67}, 0, 0, 0, -1},
    {U('e','p','n','o'), "chord", "", 'C', {48, 55, 60, 64}, 0, 0, 0, -1},
    {U('m','i','n','i'), "line", "", 'S', {36, 36, 48, 36, 39, 36, 43, 36}, 0, 0, 0, -1},
    {U('m','i','n','i'), "whistle", "", 'H', {60, 64, 67, 72}, 0, 0, 0, 6},
    {U('m','i','n','i'), "cut_sweep_low", "WAV1=Saw OSC2=0 EMPH=60 AMT=0 KTRK=Off", 'H', {48}, "CUT", 0, 60, -1},
    {U('m','a','c','r'), "morf_sweep", "MODL=Pair DCAY=127", 'H', {48}, "MORF", 0, 127, -1},
    {U('m','a','c','r'), "harm_sweep", "MODL=Pair DCAY=127", 'H', {48}, "HARM", 0, 127, -1},
    {U('m','a','c','r'), "defaults", "", 'S', {48, 55, 60, 48, 63, 60, 55, 58}, 0, 0, 0, -1},
    {U('m','a','c','r'), "soft_saw", "", 'S', {48, 55, 60, 48, 63, 60, 55, 58}, 0, 0, 0, 0},
    {U('m','a','c','r'), "glass_pad", "", 'C', {48, 55, 60, 64}, 0, 0, 0, 3},
    {U('k','v','e','c'), "x_sweep", "", 'C', {48, 55, 60, 64}, "X", 0, 127, -1},
    {U('k','v','e','c'), "glass_pad", "", 'C', {48, 55, 60, 64}, 0, 0, 0, 0},
    {U('f','l','a','t'), "retrig_tri", "WAVE=Tri", 'S', {48, 48, 48, 48, 55, 55, 55, 55}, 0, 0, 0, -1},
    {U('f','l','a','t'), "sub_high", "DTN=0 SUB=127 CUT=127 RES=0", 'H', {84, 91, 96}, 0, 0, 0, -1},
    {U('f','l','a','t'), "dtn_sweep", "", 'H', {48}, "DTN", 0, 40, -1},
    {U('k','f','m','2'), "ratio4_high", "RATIO=4 INDEX=127 ENV=0", 'S', {72, 76, 79, 84, 88, 91, 96, 91}, 0, 0, 0, -1},
    {U('k','f','m','2'), "env_notes", "", 'S', {60, 64, 67, 72, 67, 64, 60, 55}, 0, 0, 0, -1},
    {U('k','f','m','2'), "feed_sweep", "INDEX=40 ENV=0", 'H', {60}, "FEED", 0, 127, -1},
};
static void phrase(const Phrase *ph, const char *dir)
{
    const int len = SR * 4, step = SR / 8;   /* (a sixteenth at 120 BPM) */
    int ov[34], n = ph->set ? parse_set(ph->set, ov) : 0, sw = ph->sweep ? find_param(ph->sweep) : -1, done = 0, k, nn = 0, cur = -1;
    char path[512];
    for (k = 0; k < 8 && ph->notes[k]; k++) nn++;
    preset_at = ph->preset;
    setup_p(ov, n);
    preset_at = -1;
    if (ph->kind == 'C' || (ph->kind == 'H' && nn == 1)) for (k = 0; k < nn; k++) k_audio_note(&au, 0, ph->notes[k], 100, 1);
    while (done < len) {
        const int blk = 64;
        if (ph->kind == 'S' && done % step == 0 && done < len - SR / 2) {   /* a step: the last let go, the next struck */
            const int note = ph->notes[(done / step) % nn];
            if (cur >= 0) k_audio_note(&au, 0, cur, 0, 0);
            k_audio_note(&au, 0, note, (done / step) % 4 == 2 ? 120 : 100, 1);   /* (every fourth from the third accented) */
            cur = note;
        }
        if (ph->kind == 'S' && done == len - SR / 2 && cur >= 0) { k_audio_note(&au, 0, cur, 0, 0); cur = -1; }
        if (ph->kind == 'H' && nn > 1 && done % (len / nn) == 0) {
            if (cur >= 0) k_audio_note(&au, 0, cur, 0, 0);
            cur = ph->notes[done / (len / nn)];
            k_audio_note(&au, 0, cur, 100, 1);
        }
        if ((ph->kind == 'C' || (ph->kind == 'H' && nn == 1)) && done == len - SR / 2) for (k = 0; k < nn; k++) k_audio_note(&au, 0, ph->notes[k], 0, 0);
        if (sw >= 0 && done % 735 == 0) {
            g.params[0][K_PAGE_SOUND][4 + sw] = (KVal)(ph->from + (ph->to - ph->from) * done / (len - SR / 2 > done ? len - SR / 2 : done + 1));
            k_audio_sync(&au, &g);
        }
        render(done, blk);
        done += blk;
    }
    snprintf(path, sizeof path, "%s/%s_%s.wav", dir, E->name, ph->name);
    wav(path, len);
    {
        double pk = 0;
        int i;
        for (i = 0; i < len; i++) if (fabs(L[i]) > pk) pk = fabs(L[i]);
        printf("%-34s rms %6.1f  peak %6.1f dBFS\n", path + strlen(dir) + 1, db(win_rms(0, len)), db(pk * pk));
    }
}
static void wavs(const char *dir)
{
    int i;
    for (i = 0; i < (int)(sizeof PHRASES / sizeof PHRASES[0]); i++) if (PHRASES[i].uid == E->uid) phrase(&PHRASES[i], dir);
}

#ifndef PLUGIN_MEAS_NO_MAIN
int main(int argc, char **argv)
{
    int a;
    static const KDeviceCaps desk = {44100u, 1u << 20, 2000u, 6u, 1u};
    if (argc < 3) { fprintf(stderr, "plugin_meas sweep|alias|clicks|level|wav [DIR] P.so ...\n"); return 1; }
    k_plugin_set_caps(&desk);
    if (!strcmp(argv[1], "level")) builtin_level();
    for (a = (strcmp(argv[1], "wav") ? 2 : 3); a < argc; a++) {
        eng = !strncmp(argv[a], "builtin:", 8) ? atoi(argv[a] + 8) : k_plugin_load_file(argv[a]);
        if (eng < 0) { fprintf(stderr, "%s: %d\n", argv[a], eng); continue; }
        E = k_engine_at(eng);
        if (!strcmp(argv[1], "sweep")) sweep();
        else if (!strcmp(argv[1], "alias")) alias();
        else if (!strcmp(argv[1], "clicks")) clicks();
        else if (!strcmp(argv[1], "trace")) {   /* the other-note retrigger's samples around it (dev) */
            const int note = base_note(), t = SR / 2, ov[2] = {203, 0};
            int i;
            setup(ov, 1);
            k_audio_note(&au, 0, note, 100, 1); render(0, t);
            k_audio_note(&au, 0, note, 0, 0); k_audio_note(&au, 0, note + (getenv("PM_STEP") ? atoi(getenv("PM_STEP")) : 7), 100, 1); render(t, t);
            highpass(2 * t);
            for (i = t - 6; i < t + 70; i++) printf("%d %8.5f %8.5f\n", i - t, L[i], H[i]);
        }
        else if (!strcmp(argv[1], "level")) level();
        else if (!strcmp(argv[1], "wav")) wavs(argv[2]);
    }
    return 0;
}
#endif
