/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* fx_meas: the effects' knobs swept and measured.
 *   build/kreisel_fx_meas sweep [name]   every effect's every value 0..100 in steps of 5 (the host's mapping, the others at 50),
 *                                        its figure (what the knob means), and the dead and jumping ranges found
 *   build/kreisel_fx_meas zip [name]     each value swept 0 -> 100 over 2 s (a UI frame of 735 samples a step) on a 110 Hz sine:
 *                                        the energy above 4 kHz against the same at rest, dB (steps and clicks put energy there)
 *   build/kreisel_fx_meas wav DIR name v0 v1 v2 ...   a 3 s phrase through the effect at those values, DIR/name.wav
 * The effect runs as the host runs it (kreisel_fx.c): a track's signal >> 2 (FX_HEADROOM), so 8192 is a loud voice. Floats here
 * are the tool's; the DSP is the core's. */
#include "kreisel.h"
#include "kreisel_audio.h"
#include "kreisel_fx.h"
#include "kreisel_plugin.h"
#include "kreisel_effect.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SR 44100
#define N (SR * 4 / 32 * 32)   /* (whole blocks of 32) */
#define NFFT 32768
#define BLK 32

static int32_t IN[N], OUT[N];
static double P[NFFT / 2], PI_[NFFT / 2];
static float RE[NFFT], IM[NFFT];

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
static void spectrum(const int32_t *x, double *p)
{
    int i;
    for (i = 0; i < NFFT; i++) {
        const double t = 2.0 * M_PI * i / (NFFT - 1);
        RE[i] = (float)(x[i] * (0.35875 - 0.48829 * cos(t) + 0.14128 * cos(2 * t) - 0.01168 * cos(3 * t)));
        IM[i] = 0;
    }
    fft(RE, IM, NFFT);
    for (i = 0; i < NFFT / 2; i++) p[i] = (double)RE[i] * RE[i] + (double)IM[i] * IM[i];
}
static double db(double x) { return x > 1e-30 ? 10.0 * log10(x) : -300.0; }
#define HZ ((double)SR / NFFT)

/* ------------------------------------------------------------ inputs --- */
enum { I_SINE440, I_SINE220, I_SINE2637, I_NOISE, I_IMPULSE, I_SILENCE, I_SINE110, I_SINE1K, I_PHRASE };
static void make_input(int kind, double amp)
{
    uint32_t r = 1;
    int i;
    for (i = 0; i < N; i++) {
        double v = 0;
        switch (kind) {
        case I_SINE440: v = sin(2 * M_PI * 440.0 * i / SR); break;
        case I_SINE220: v = sin(2 * M_PI * 220.0 * i / SR); break;
        case I_SINE2637: v = sin(2 * M_PI * 2637.02 * i / SR); break;
        case I_SINE110: v = sin(2 * M_PI * 110.0 * i / SR); break;
        case I_SINE1K: v = sin(2 * M_PI * 1000.0 * i / SR); break;
        case I_NOISE: r = r * 1664525u + 1013904223u; v = ((double)(r >> 8) / 8388608.0 - 1.0) * 1.7; break;   /* rms ~ amp */
        case I_IMPULSE: v = i == SR / 10 ? 1.0 : 0.0; break;
        case I_PHRASE: {   /* a plucked saw phrase, C3 E3 G3 C4 each 0.375 s, then silence for the tails */
            static const double F[4] = {130.81, 164.81, 196.0, 261.63};
            const int n = i / (SR * 3 / 8);
            if (n < 4) { const double t = (double)(i % (SR * 3 / 8)) / SR, ph = fmod(F[n] * t, 1.0); v = (2 * ph - 1) * exp(-t * 6); }
            break;
        }
        default: break;
        }
        IN[i] = (int32_t)lrint(v * amp);
    }
}

/* the host's mapping (kreisel_fx.c): 0..100 to 0..32767 */
static int32_t hv(int v) { return (v * 32767 + 50) / 100; }

static uint8_t MEM[1 << 20] __attribute__((aligned(8)));
static uint8_t ST[4096] __attribute__((aligned(8)));
static const KEffectDSP *D;

static void fx_start(int type, const int *v)
{
    const KPlugin *p = k_effect_at(type);
    size_t m;
    int k;
    D = p->dsp;
    m = D->mem_size ? D->mem_size(K_AUDIO_FS) : 0;
    memset(ST, 0, sizeof ST); memset(MEM, 0, sizeof MEM);
    D->init(ST, m ? MEM : 0, K_AUDIO_FS);
    for (k = 0; k < (int)D->num_params; k++) D->set_param(ST, (unsigned)k, hv(v[k]));
    if (type >= 1 && type <= (int)K_FX_BUILTINS) D->set_param(ST, 0xF0u, 120);   /* PD_HOST_TEMPO */
}
static void fx_run(int n)
{
    int i;
    memcpy(OUT, IN, sizeof(int32_t) * (size_t)n);
    for (i = 0; i < n; i += BLK) D->process(ST, OUT + i, OUT + i, BLK);
    for (i = 0; i < n; i++) OUT[i] = OUT[i] < -65535 ? -65535 : OUT[i] > 65535 ? 65535 : OUT[i];   /* (the host's rail) */
}

/* ----------------------------------------------------------- figures --- */
enum { F_CENTS = 100 };
enum { F_GAIN, F_THD, F_ALIAS, F_CENT, F_ECHO, F_RT, F_LFO, F_DEPTH, F_PITCH, F_SPREAD, F_LEVEL, F_CLICKS, F_COMB, F_LPF, F_PEAK, F_NONE };
static const char *fname(int f);
static const char *FNAME[] = {"gain dB", "thd dB", "alias dB", "centroid Hz", "echo ms", "rt60 ms", "lfo Hz", "depth dB", "pitch st",
                              "spread dB", "level dBFS", "clicks/s", "comb dB", "-3dB Hz", "peak dB", "-"};
static const char *fname(int f) { return f == F_CENTS ? "cents +-" : FNAME[f]; }
static double rms(const int32_t *x, int n) { double s = 0; int i; for (i = 0; i < n; i++) s += (double)x[i] * x[i]; return sqrt(s / n); }
static int peak_bin(const double *p, double f, double w)
{
    int i, lo = (int)((f - w) / HZ), hi = (int)((f + w) / HZ), b = lo;
    for (i = lo; i <= hi; i++) if (p[i] > p[b]) b = i;
    return b;
}
static double off_f0(double f0, int harm)   /* energy not at f0 (or its harmonics), over all, dB */
{
    double tot = 0, off = 0;
    int i, k;
    for (i = (int)(20 / HZ); i < NFFT / 2; i++) {
        int at = 0;
        tot += P[i];
        for (k = 1; k * f0 < SR / 2; k++) { if (!harm && k > 1) break; if (fabs(i * HZ - k * f0) <= 10) { at = 1; break; } }
        if (!at) off += P[i];
    }
    return db(off / tot);
}
static double env_lfo(int want_depth)   /* the 1 kHz sine's level, 2 ms windows: its rate (crossings of its mean) or its depth */
{
    static double e[N / 88];
    int n = 0, i, cross = 0, first = -1, last = -1;
    double m = 0, lo = 1e30, hi = 0;
    for (i = SR / 2; i + 88 <= N; i += 88) { e[n] = rms(OUT + i, 88); m += e[n]; n++; }
    m /= n;
    for (i = 0; i < n; i++) { if (e[i] < lo) lo = e[i]; if (e[i] > hi) hi = e[i]; }
    if (want_depth) return db((hi * hi + 1) / (lo * lo + 1));
    for (i = 1; i < n; i++) if (e[i - 1] < m && e[i] >= m) { cross++; if (first < 0) first = i; last = i; }
    if (cross < 2 || hi - lo < hi * 0.02) return 0;
    return (cross - 1) / ((last - first) * 88.0 / SR);
}
static double measure(int f, int type, const int *v)
{
    int i;
    switch (f) {
    case F_GAIN: make_input(I_SINE440, 8192); fx_start(type, v); fx_run(N); return db(pow(rms(OUT + SR, SR) / rms(IN + SR, SR), 2));
    case F_THD: make_input(I_SINE220, 8192); fx_start(type, v); fx_run(N); spectrum(OUT + SR, P); return off_f0(220, 0);
    case F_ALIAS: make_input(I_SINE2637, 8192); fx_start(type, v); fx_run(N); spectrum(OUT + SR, P); return off_f0(2637.02, 1);
    case F_CENT: case F_LPF: case F_COMB: case F_PEAK: {
        double num = 0, den = 0;
        make_input(I_NOISE, 4096); fx_start(type, v); fx_run(N);
        spectrum(IN + SR, PI_); spectrum(OUT + SR, P);
        if (f == F_CENT) { for (i = (int)(20 / HZ); i < NFFT / 2; i++) { num += P[i] * i * HZ; den += P[i]; } return num / (den + 1e-30); }
        {   /* the response, in third-octave-ish bands of 1/12 octave */
            double H[120], fr[120], mx = -1e9, base;
            int nb = 0, b;
            for (double fc = 40; fc < 18000 && nb < 120; fc *= pow(2, 1.0 / 12), nb++) {
                double a = 0, c = 0;
                for (i = (int)(fc * pow(2, -1.0 / 24) / HZ); i <= (int)(fc * pow(2, 1.0 / 24) / HZ); i++) { a += P[i]; c += PI_[i]; }
                H[nb] = db(a / (c + 1e-30)); fr[nb] = fc;
                if (H[nb] > mx) mx = H[nb];
            }
            if (f == F_PEAK) { base = (H[0] + H[1] + H[2]) / 3; return mx - base; }
            if (f == F_COMB) { double lo2 = 1e9, hi2 = -1e9; for (b = 0; b < nb; b++) if (fr[b] > 200 && fr[b] < 6000) { if (H[b] < lo2) lo2 = H[b]; if (H[b] > hi2) hi2 = H[b]; } return hi2 - lo2; }
            base = (H[0] + H[1] + H[2]) / 3;
            for (b = nb - 1; b >= 0; b--) if (H[b] >= base - 3) return fr[b];
            return 0;
        }
    }
    case F_ECHO: case F_RT: {
        make_input(I_IMPULSE, 16384); fx_start(type, v); fx_run(N);
        if (f == F_ECHO) {
            int at = SR / 10 + SR / 1000, b = at;   /* the strongest after the first ms */
            for (i = at; i < N; i++) if (abs(OUT[i]) > abs(OUT[b])) b = i;
            return OUT[b] ? (b - SR / 10) * 1000.0 / SR : 0;
        } else {   /* Schroeder: the backward energy, -5 .. -25 dB, x 3 */
            static double S[N];
            double acc = 0, t5 = -1, t25 = -1;
            for (i = N - 1; i >= SR / 10; i--) { acc += (double)OUT[i] * OUT[i]; S[i] = acc; }
            if (acc <= 0) return 0;
            for (i = SR / 10; i < N; i++) {
                const double d = db(S[i] / acc);
                if (t5 < 0 && d <= -5) t5 = i;
                if (t25 < 0 && d <= -25) { t25 = i; break; }
            }
            return t25 > 0 && t5 > 0 ? (t25 - t5) * 3 * 1000.0 / SR : 0;
        }
    }
    case F_LFO: case F_DEPTH: make_input(I_SINE1K, 8192); fx_start(type, v); fx_run(N); return env_lfo(f == F_DEPTH);
    case F_PITCH: {
        int b; double a0, b0, c0, fq;
        make_input(I_SINE440, 8192); fx_start(type, v); fx_run(N); spectrum(OUT + SR, P);
        for (i = (int)(20 / HZ); i < NFFT / 2; i++) P[i] *= (i * HZ > 400 && i * HZ < 480) ? 1e-6 : 1;   /* the dry out of the way */
        b = peak_bin(P, 440, 430);
        a0 = log(P[b - 1] + 1e-30); b0 = log(P[b] + 1e-30); c0 = log(P[b + 1] + 1e-30);
        fq = (b + 0.5 * (a0 - c0) / (a0 - 2 * b0 + c0)) * HZ;
        return 12 * log2(fq / 440);
    }
    case F_SPREAD: make_input(I_SINE440, 8192); fx_start(type, v); fx_run(N); spectrum(OUT + SR, P); return off_f0(440, 1);
    case F_CENTS: {   /* the 440 Hz sine's pitch swing: zero crossings, the period's spread, +- cents (max) */
        int last = -1, lo = 1 << 30, hi = 0;
        make_input(I_SINE440, 8192); fx_start(type, v); fx_run(N);
        for (i = SR / 2; i < N; i++) if (OUT[i - 1] < 0 && OUT[i] >= 0) {
            const int at = (int)(((double)i - (double)OUT[i] / (OUT[i] - OUT[i - 1])) * 256);
            if (last >= 0) { const int per = at - last; if (per < lo) lo = per; if (per > hi) hi = per; }
            last = at;
        }
        return 1200 * log2((double)hi / lo) / 2;
    }
    case F_LEVEL: make_input(I_SILENCE, 0); fx_start(type, v); fx_run(N); return db(pow(rms(OUT + SR, 2 * SR) / 32768.0, 2));
    case F_CLICKS: {
        int c = 0, on = 0;
        make_input(I_SILENCE, 0); fx_start(type, v); fx_run(N);
        for (i = SR; i < N; i++) { const int a = abs(OUT[i]) > 2000; if (a && !on) c++; on = a; }
        return c / 3.0;
    }
    default: return 0;
    }
}

/* the figure for each effect's each value (by name and value index) */
typedef struct { const char *fx; int f[8]; int base[8]; } Fig;   /* base: the others' values while one is swept (-1: 50) */
static const Fig FIGS[] = {
    {"DIST", {F_THD, F_CENT, F_GAIN}, {-1, -1, -1}}, {"CHO", {F_NONE, F_COMB, F_COMB}, {0, -1, -1}}, {"DLY", {F_ECHO, F_RT, F_NONE}, {-1, -1, -1}},
    {"REV", {F_ECHO, F_RT, F_CENT}, {-1, -1, -1}}, {"GAIN", {F_GAIN, F_NONE, F_THD}, {-1, -1, -1}}, {"FILTER", {F_LPF, F_PEAK, F_NONE}, {-1, -1, 0}},
    {"FUZZ", {F_THD, F_THD, F_CENT}, {-1, -1, -1}}, {"WAH", {F_CENT, F_PEAK, F_NONE}, {-1, -1, -1}}, {"CRUSH", {F_THD, F_ALIAS, F_CENT}, {0, 0, -1}},
    {"PHASER", {F_NONE, F_COMB, F_COMB}, {0, -1, -1}}, {"TREMOLO", {F_LFO, F_DEPTH, F_NONE}, {-1, -1, -1}}, {"WOBBLE", {F_NONE, F_CENTS, F_NONE}, {-1, -1, -1}},
    {"NOISE", {F_LEVEL, F_CLICKS, F_CENT}, {-1, 0, -1}}, {"PITCH", {F_PITCH, F_NONE, F_PITCH}, {-1, -1, -1}},
    {"AMP", {F_NONE, F_THD, F_CENT, F_CENT, F_CENT, F_GAIN, F_CENT}, {60, -1, -1, -1, -1, -1, -1}},
};
static const Fig *fig_of(const char *name)
{
    unsigned i;
    for (i = 0; i < sizeof FIGS / sizeof FIGS[0]; i++) if (!strcmp(FIGS[i].fx, name)) return &FIGS[i];
    return 0;
}

static void sweep(int type)
{
    const KPlugin *p = k_effect_at(type);
    const Fig *fg = fig_of(p->desc->name);
    int k, v, np = (int)((const KEffectDSP *)p->dsp)->num_params;
    for (k = 0; k < np; k++) {
        int vals[8] = {50, 50, 50, 50, 50, 50, 50, 50}, f = fg ? fg->f[k] : F_GAIN, j;
        double m[21], lo = 1e30, hi = -1e30;
        for (j = 0; fg && j < np; j++) if (fg->base[j] >= 0) vals[j] = fg->base[j];
        if (f == F_NONE) continue;
        printf("%-7s %-5s %-11s", p->desc->name, p->desc->edit[k].label, fname(f));
        for (v = 0; v <= 100; v += 5) {
            vals[k] = v;
            m[v / 5] = measure(f, type, vals);
            printf(" %7.1f", m[v / 5]);
            if (m[v / 5] < lo) lo = m[v / 5];
            if (m[v / 5] > hi) hi = m[v / 5];
        }
        {   /* dead: a run of steps that moves less than 2 % of the whole range; jump: one step over 30 % */
            int run = 0, i, best = 0, at = 0;
            const double span = hi - lo;
            printf("  |");
            for (i = 1; i <= 20; i++) {
                const double d = fabs(m[i] - m[i - 1]);
                if (span > 0 && d < span * 0.02) { if (++run > best) { best = run; at = i; } } else run = 0;
                if (span > 0 && d > span * 0.30) printf(" JUMP %d-%d", (i - 1) * 5, i * 5);
            }
            if (best >= 3) printf(" DEAD %d-%d", (at - best) * 5, at * 5);
        }
        printf("\n");
    }
}

static double hf_ratio(const int32_t *x)
{
    double tot = 0, hf = 0;
    int i;
    spectrum(x, P);
    for (i = (int)(20 / HZ); i < NFFT / 2; i++) { tot += P[i]; if (i * HZ > 4000) hf += P[i]; }
    return db(hf / (tot + 1e-30));
}
static void zip(int type)
{
    const KPlugin *p = k_effect_at(type);
    int k, np = (int)((const KEffectDSP *)p->dsp)->num_params, i;
    for (k = 0; k < np; k++) {
        int vals[8] = {50, 50, 50, 50, 50, 50, 50, 50};
        double still, moving;
        if (!strcmp(p->desc->name, "AMP")) vals[0] = 60;
        make_input(I_SINE110, 8192);
        vals[k] = 50; fx_start(type, vals); fx_run(N); still = hf_ratio(OUT + SR);
        vals[k] = 0; fx_start(type, vals);
        memcpy(OUT, IN, sizeof OUT);
        for (i = 0; i < N; i += BLK) {
            if (i % 735 < BLK) {   /* a UI frame: the value moved on (0 -> 100 over 1 .. 3 s, as a knob turned) */
                const int x = i < SR ? 0 : i >= 3 * SR ? 100 : (int)((double)(i - SR) * 100 / (2 * SR));
                D->set_param(ST, (unsigned)k, hv(x));
            }
            D->process(ST, OUT + i, OUT + i, BLK);
        }
        moving = hf_ratio(OUT + SR + SR / 4);
        printf("%-7s %-5s still %7.1f  moving %7.1f  (+%5.1f)%s\n", p->desc->name, p->desc->edit[k].label, still, moving, moving - still,
               moving - still > 10 ? "  ZIP" : "");
    }
}

static void wav(const char *path, const int32_t *x, int n, double scale)
{
    FILE *f = fopen(path, "wb");
    uint32_t v;
    uint16_t s;
    int i;
    if (!f) { perror(path); return; }
    fwrite("RIFF", 1, 4, f); v = 36 + (uint32_t)n * 4; fwrite(&v, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f);
    v = 16; fwrite(&v, 4, 1, f); s = 3; fwrite(&s, 2, 1, f); s = 1; fwrite(&s, 2, 1, f);
    v = SR; fwrite(&v, 4, 1, f); v = SR * 4; fwrite(&v, 4, 1, f); s = 4; fwrite(&s, 2, 1, f); s = 32; fwrite(&s, 2, 1, f);
    fwrite("data", 1, 4, f); v = (uint32_t)n * 4; fwrite(&v, 4, 1, f);
    for (i = 0; i < n; i++) { const float y = (float)(x[i] * scale); fwrite(&y, 4, 1, f); }
    fclose(f);
}

int mix_main(int argc, char **argv);
int lim_main(int argc, char **argv);
int song_main(int argc, char **argv);
static int find(const char *name)
{
    int t;
    for (t = 1; t <= k_effect_count(); t++) if (!strcmp(k_effect_at(t)->desc->name, name)) return t;
    return 0;
}

int main(int argc, char **argv)
{
    int t;
    if (argc < 2) { fprintf(stderr, "fx_meas sweep|zip [name] | wav DIR name v... | mix tracks notes send1 send2 [engine] [master] [wav]\n"); return 1; }
    if (!strcmp(argv[1], "mix")) return mix_main(argc, argv);
    if (!strcmp(argv[1], "lim") && argc > 3) return lim_main(argc, argv);
    if (!strcmp(argv[1], "fig") && argc > 4) {   /* fig NAME K FIGURE [v0 v1 ...]: value K swept with that figure (alias thd ...) */
        static const char *const FN[] = {"gain", "thd", "alias", "cent", "echo", "rt", "lfo", "depth", "pitch", "spread", "level", "clicks", "comb", "lpf", "peak"};
        int type = find(argv[2]), k = atoi(argv[3]), f = -1, vals[8] = {50, 50, 50, 50, 50, 50, 50, 50}, j, x;
        for (j = 0; j < 15; j++) if (!strcmp(FN[j], argv[4])) f = j;
        if (!strcmp(argv[4], "cents")) f = F_CENTS;
        if (!type || f < 0) return 1;
        for (j = 0; j < 8 && 5 + j < argc; j++) vals[j] = atoi(argv[5 + j]);
        printf("%-7s %-5s %-10s", argv[2], k_effect_at(type)->desc->edit[k].label, argv[4]);
        for (x = 0; x <= 100; x += 10) { vals[k] = x; printf(" %7.1f", measure(f, type, vals)); }
        printf("\n");
        return 0;
    }
    if (!strcmp(argv[1], "song") && argc > 2) return song_main(argc, argv);
    if (!strcmp(argv[1], "wav") && argc >= 4) {
        int vals[8] = {50, 50, 50, 50, 50, 50, 50, 50}, k, type = find(argv[3]);
        char path[512];
        if (!type) return 1;
        for (k = 0; k < 8 && 4 + k < argc; k++) vals[k] = atoi(argv[4 + k]);
        make_input(getenv("FX_HIGH") ? I_SINE2637 : I_PHRASE, 8192); fx_start(type, vals);
        if (getenv("FX_MOVE")) {   /* FX_MOVE=k: value k from its given value to FX_TO over the first 3 s, a step a UI frame */
            const int mk = atoi(getenv("FX_MOVE")), to = getenv("FX_TO") ? atoi(getenv("FX_TO")) : 100, from = vals[mk];
            int i;
            memcpy(OUT, IN, sizeof OUT);
            for (i = 0; i < N; i += BLK) {
                if (i % 735 < BLK) D->set_param(ST, (unsigned)mk, hv(from + (int)((double)(to - from) * (i < 3 * SR ? i : 3 * SR) / (3 * SR))));
                D->process(ST, OUT + i, OUT + i, BLK);
            }
        } else fx_run(N);
        snprintf(path, sizeof path, "%s/%s.wav", argv[2], getenv("FX_NAME") ? getenv("FX_NAME") : argv[3]);
        wav(path, OUT, N, 1.0 / 32768);
        return 0;
    }
    for (t = 1; t <= k_effect_count(); t++) {
        if (argc > 2 && strcmp(k_effect_at(t)->desc->name, argv[2])) continue;
        if (!strcmp(argv[1], "sweep")) sweep(t); else zip(t);
    }
    return 0;
}

/* ------------------------------------------------------------ the mix --- */
/* gain staging through the real path (k_audio_*): N notes on T tracks at the engines' defaults, the sends at s1 s2, MASTER as
 * the song's; the output's peak and level, how many blocks the limiter worked in and its deepest reduction */
static float MB[2 * N];
int mix_main(int argc, char **argv);
int mix_main(int argc, char **argv)
{
    static KApp g;
    static KAudio a;
    static const int CH[6] = {48, 55, 60, 64, 67, 72};
    const int tracks = argc > 2 ? atoi(argv[2]) : 1, notes = argc > 3 ? atoi(argv[3]) : 1, s1 = argc > 4 ? atoi(argv[4]) : 0,
              s2 = argc > 5 ? atoi(argv[5]) : 0, eng = argc > 6 ? atoi(argv[6]) : -1, master = argc > 7 ? atoi(argv[7]) : -1;
    int t, k, done = 0, lim_blocks = 0, blocks = 0;
    double pk = 0, ss = 0, red_max = 0;
    k_init(&g);
    for (t = 0; t < K_TRACKS; t++) {
        k_track_engine(&g, t, eng >= 0 ? eng : t % 7);
        g.params[t][K_PAGE_MIXER][2] = (KVal)(t < tracks ? s1 : 0);
        g.params[t][K_PAGE_MIXER][3] = (KVal)(t < tracks ? s2 : 0);
    }
    if (master >= 0) g.master = master;
    k_audio_init(&a, SR);
    k_audio_sync(&a, &g);
    for (t = 0; t < tracks; t++) for (k = 0; k < notes; k++) k_audio_note(&a, t, CH[k], 100, 1);
    while (done < N) {
        if (getenv("MIX_RELEASE") && done == 22016) for (t = 0; t < tracks; t++) for (k = 0; k < notes; k++) k_audio_note(&a, t, CH[k], 0, 0);
        k_audio_render(&a, MB + 2 * done, 32);
        if (done > SR / 10) { blocks++; if (a.lim_red) { lim_blocks++; if (a.lim_red > red_max) red_max = a.lim_red; } }
        done += 32;
        if (done % 735 < 32) k_audio_sync(&a, &g);
    }
    for (k = SR / 10 * 2; k < 2 * N; k++) { const double v = fabs(MB[k]); if (v > pk) pk = v; ss += (double)MB[k] * MB[k]; }
    {   /* the sides' likeness over the last second (the tail: 1 mono .. 0 apart) */
        double lr = 0, ll = 0, rr = 0;
        for (k = getenv("MIX_RELEASE") ? SR * 6 / 10 : N - SR; k < (getenv("MIX_RELEASE") ? SR * 12 / 10 : N); k++) { lr += (double)MB[2 * k] * MB[2 * k + 1]; ll += (double)MB[2 * k] * MB[2 * k]; rr += (double)MB[2 * k + 1] * MB[2 * k + 1]; }
        printf("corr %.2f  ", lr / sqrt(ll * rr + 1e-30));
    }
    printf("tracks %d notes %d sends %d/%d master %d: peak %6.1f dBFS rms %6.1f dBFS  limiter %d/%d blocks, deepest %.1f dB\n",
           tracks, notes, s1, s2, g.master, db(pk * pk), db(ss / (2 * N - SR / 5)), lim_blocks, blocks,
           red_max ? -20 * log10(1 - red_max / 65536) : 0);
    if (argc > 8) {   /* a stereo float WAV */
        FILE *o = fopen(argv[8], "wb");
        uint32_t v; uint16_t s;
        if (!o) return 1;
        fwrite("RIFF", 1, 4, o); v = 36 + N * 8; fwrite(&v, 4, 1, o); fwrite("WAVEfmt ", 1, 8, o);
        v = 16; fwrite(&v, 4, 1, o); s = 3; fwrite(&s, 2, 1, o); s = 2; fwrite(&s, 2, 1, o);
        v = SR; fwrite(&v, 4, 1, o); v = SR * 8; fwrite(&v, 4, 1, o); s = 8; fwrite(&s, 2, 1, o); s = 32; fwrite(&s, 2, 1, o);
        fwrite("data", 1, 4, o); v = N * 8; fwrite(&v, 4, 1, o);
        fwrite(MB, 4, 2 * N, o); fclose(o);
    }
    return 0;
}

/* a song (.krs) played for some bars: its peak, level and the limiter (fx_meas song FILE BARS [WAV]) */
#include "kreisel_song.h"
int song_main(int argc, char **argv);
int song_main(int argc, char **argv)
{
    static KApp g;
    static KAudio a;
    static uint8_t buf[1 << 17];
    static float S[2 * SR * 60];
    FILE *f = fopen(argv[2], "rb");
    size_t n;
    int bars = argc > 3 ? atoi(argv[3]) : 8, lim_blocks = 0, blocks = 0;
    uint32_t total, done = 0, i;
    double pk = 0, ss = 0, red_max = 0, red_sum = 0;
    if (!f) { perror(argv[2]); return 1; }
    n = fread(buf, 1, sizeof buf, f); fclose(f);
    k_init(&g);
    if (k_song_load(&g, buf, n) != K_SONG_OK) { fprintf(stderr, "not a song\n"); return 1; }
    total = (uint32_t)(SR * 60u * 4u / (unsigned)g.bpm) * (uint32_t)bars;
    if (total > SR * 60) total = SR * 60;
    g.playing = 1;
    k_audio_init(&a, SR); k_audio_sync(&a, &g);
    while (done < total) {
        k_audio_render(&a, S + 2 * done, 32);
        blocks++; if (a.lim_red) { lim_blocks++; red_sum += a.lim_red; if (a.lim_red > red_max) red_max = a.lim_red; }
        done += 32;
        if (done % 736 == 0) k_audio_sync(&a, &g);
    }
    for (i = 0; i < 2 * total; i++) { const double v = fabs(S[i]); if (v > pk) pk = v; ss += (double)S[i] * S[i]; }
    printf("%s: bpm %d master %d, %u s: peak %6.1f dBFS rms %6.1f dBFS  limiter in %.0f %% of blocks, deepest %.1f dB, mean %.2f dB\n", argv[2], g.bpm, g.master,
           total / SR, db(pk * pk), db(ss / (2.0 * total)), 100.0 * lim_blocks / blocks, red_max ? -20 * log10(1 - red_max / 65536) : 0,
           lim_blocks ? -20 * log10(1 - red_sum / lim_blocks / 65536) : 0);
    if (argc > 4) {   /* a stereo float WAV */
        FILE *o = fopen(argv[4], "wb");
        uint32_t v; uint16_t s;
        if (!o) return 1;
        fwrite("RIFF", 1, 4, o); v = 36 + total * 8; fwrite(&v, 4, 1, o); fwrite("WAVEfmt ", 1, 8, o);
        v = 16; fwrite(&v, 4, 1, o); s = 3; fwrite(&s, 2, 1, o); s = 2; fwrite(&s, 2, 1, o);
        v = SR; fwrite(&v, 4, 1, o); v = SR * 8; fwrite(&v, 4, 1, o); s = 8; fwrite(&s, 2, 1, o); s = 32; fwrite(&s, 2, 1, o);
        fwrite("data", 1, 4, o); v = total * 8; fwrite(&v, 4, 1, o);
        fwrite(S, 4, 2 * total, o); fclose(o);
    }
    return 0;
}

/* the limiter on a held chord (fx_meas lim ENGINE NOTES): the chord at MASTER 100 against the same at MASTER 71 (-8.9 dB, under the
 * ceiling) scaled by the best single gain: what is left is what the limiter's moving gain and its holds added (pumping,
 * distortion), dB under the signal; also how far its gain moved over the held part */
int lim_main(int argc, char **argv);
int lim_main(int argc, char **argv)
{
    static KApp g;
    static KAudio a;
    static float A[2 * N], B[2 * N];
    static const int CH[6] = {48, 55, 60, 64, 67, 72};
    const int eng = atoi(argv[2]), notes = atoi(argv[3]);
    int pass, k, t;
    double gmin = 1e9, gmax = -1e9;
    for (pass = 0; pass < 2; pass++) {
        float *M = pass ? B : A;
        int done = 0;
        k_init(&g);
        for (t = 0; t < K_TRACKS; t++) k_track_engine(&g, t, eng);
        g.master = pass ? 71 : 100;
        k_audio_init(&a, SR);
        k_audio_sync(&a, &g);
        for (k = 0; k < notes; k++) k_audio_note(&a, 0, CH[k], 100, 1);
        while (done < N) {
            k_audio_render(&a, M + 2 * done, 32);
            if (!pass && done > SR) { const double gd = 20 * log10(1 - a.lim_red / 65536.0); if (gd < gmin) gmin = gd; if (gd > gmax) gmax = gd; }
            done += 32;
            if (done % 736 == 0) k_audio_sync(&a, &g);
        }
    }
    {   /* over 1 .. 4 s: the best gain from B to A, the residual */
        double ab = 0, bb = 0, aa = 0, rr = 0, gbest;
        for (k = 2 * SR; k < 2 * N; k++) { ab += (double)A[k] * B[k]; bb += (double)B[k] * B[k]; aa += (double)A[k] * A[k]; }
        gbest = ab / bb;
        for (k = 2 * SR; k < 2 * N; k++) { const double d = A[k] - gbest * B[k]; rr += d * d; }
        printf("engine %d, %d notes: limiter %.1f .. %.1f dB over the held part; residual %.1f dB under the signal\n", eng, notes,
               gmin, gmax, db(rr / aa));
        {   /* window by window (10 ms): each its own gain (what moves slower is the level, not a fault); what is left is distortion and
             * fast modulation; and the gain's trace, every 0.25 s */
            double r2 = 0, a2 = 0, step = 0, last = 0;
            int w;
            for (w = SR; w + 441 <= N; w += 441) {
                double x = 0, y = 0, gw;
                for (k = w; k < w + 441; k++) { x += (double)A[2 * k] * B[2 * k]; y += (double)B[2 * k] * B[2 * k]; }
                gw = x / (y + 1e-30);
                for (k = w; k < w + 441; k++) { const double d = A[2 * k] - gw * B[2 * k]; r2 += d * d; a2 += (double)A[2 * k] * A[2 * k]; }
                if (w > SR && fabs(20 * log10(gw) - last) > step) step = fabs(20 * log10(gw) - last);
                last = 20 * log10(gw);
                if ((w - SR) % (441 * 25) == 0) printf("  %.2fs %.1f dB", (double)w / SR, last);
            }
            printf("\n  10 ms windows: residual %.1f dB, the largest step between windows %.2f dB\n", db(r2 / a2), step);
        }
        if (argc > 4) {   /* the residual as a WAV to hear */
            static int32_t Rz[N];
            for (k = 0; k < N; k++) Rz[k] = (int32_t)lrint((A[2 * k] - gbest * B[2 * k]) * 32768 * 8);
            wav(argv[4], Rz, N, 1.0 / 32768);
        }
    }
    return 0;
}
