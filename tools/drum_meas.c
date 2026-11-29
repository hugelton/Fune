/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* drum_meas: DRUM's voices measured one hit at a time. This tool
 * takes the audio's translation unit in whole (kreisel_audio.c), so it drives drum_on / drum_block itself, before the mixer, the
 * limiter and the dither: a hit's own samples, full scale 32767. The DSP is the core's (integers); this tool may use floats.
 *   build/kreisel_drum_meas sweep [piece]      every lane and kit value of each piece over its range: level, decay, centroid, pitch
 *   build/kreisel_drum_meas levels             each piece at its defaults: peak, RMS, loudness
 *   build/kreisel_drum_meas clicks             a retrigger, a choke and a steal: the step each leaves (2nd difference, dB)
 *   build/kreisel_drum_meas alias              the metal bank's squares and the V1 squares alone: energy off their harmonics
 *   build/kreisel_drum_meas wav DIR            A/B WAVs (each piece's hit at its default, and the cases above)
 * Figures are what the brush-up's tables quote; run it on two builds and compare. */
#include "../src/kreisel_audio.c"
#include <stdio.h>

#define SR 44100
#define MAXN (SR * 6)
static float X[MAXN];
static int XN;

/* ------------------------------------------------------------ setup --- */
static KApp G;
static KAudio A;
static int16_t LANE[K_LANE_VALS];
static uint8_t KIT[4];

static void defaults(int piece)
{
    int i;
    for (i = 0; i < K_LANE_VALS; i++) LANE[i] = 0;
    LANE[0] = (int16_t)piece; LANE[1] = 64; LANE[2] = 64; LANE[3] = 64; LANE[4] = 100;
    LANE[5] = 0; LANE[6] = 50; LANE[7] = 50; LANE[8] = 0; LANE[K_LANE_PAN] = 50;
    KIT[0] = 64; KIT[1] = 64; KIT[2] = 0; KIT[3] = 0;
}
static void setup(void)
{
    const int drum = k_engine_find(K_UID('D', 'R', 'U', 'M'));
    static int once;
    if (!once) { k_init(&G); k_track_engine(&G, 0, drum); once = 1; }
    k_audio_init(&A, SR);
    k_audio_sync(&A, &G);
    memset(A.drum, 0, sizeof A.drum);
    memcpy(A.lane_p[0][0], LANE, sizeof LANE);
    memcpy(A.lane_p[0][1], LANE, sizeof LANE);
    A.dp[0][0] = KIT[0]; A.dp[0][1] = KIT[1]; A.dp[0][2] = KIT[2]; A.dp[0][3] = KIT[3]; A.dp[0][4] = 0;
    d_pool = 0;
}
/* n samples of track 0's drum voices into X from `at` (the voices as they are) */
static void run(int at, int n)
{
    int i, k;
    for (i = at; i < at + n && i + CTL <= MAXN; i += CTL) {
        int32_t b[CTL];
        memset(b, 0, sizeof b);
        for (k = 0; k < K_DRUM_POOL; k++) if (A.drum[k].active && A.drum[k].track == 0) drum_block(&A.drum[k], b);
        drum_tails(&A, 0, b);
        for (k = 0; k < CTL; k++) X[i + k] = (float)b[k] / 32767.0f;
        A.frame += CTL;
    }
    if (at + n > XN) XN = at + n;
}
static void hit(int lane) { drum_on(&A, 0, lane); }
static void one(int piece_unused, double secs) { (void)piece_unused; setup(); XN = 0; hit(0); run(0, (int)(secs * SR)); }

/* ---------------------------------------------------------- analysis --- */
static double db(double x) { return x > 1e-30 ? 10.0 * log10(x) : -300.0; }
static double peak_db(void) { double p = 0; int i; for (i = 0; i < XN; i++) if (fabs(X[i]) > p) p = fabs(X[i]); return db(p * p); }
static double energy_db(void) { double e = 0; int i; for (i = 0; i < XN; i++) e += (double)X[i] * X[i]; return db(e / SR); }   /* dB of (sum x^2) / fs: 0 = a full-scale second */
/* the decay: ms from the 5 ms window at the peak until a window falls `drop` dB below it (-1 never) */
static double decay_ms(double drop)
{
    const int W = SR / 200;
    double pk = 0;
    int i, w, at = 0, nw = XN / W;
    for (w = 0; w < nw; w++) { double e = 0; for (i = 0; i < W; i++) e += (double)X[w * W + i] * X[w * W + i]; if (e > pk) { pk = e; at = w; } }
    for (w = at; w < nw; w++) { double e = 0; for (i = 0; i < W; i++) e += (double)X[w * W + i] * X[w * W + i]; if (db(e) < db(pk) - drop) return (w - at) * 5.0; }
    return -1;
}
#define NF 65536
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
/* the power spectrum of X[at .. at + n) (n a power of 2 <= NF), Blackman-Harris when win, else rectangular (a whole hit) */
static void spec(int at, int n, int win)
{
    int i;
    for (i = 0; i < n; i++) {
        const double t = 2.0 * M_PI * i / (n - 1), w = win ? 0.35875 - 0.48829 * cos(t) + 0.14128 * cos(2 * t) - 0.01168 * cos(3 * t) : 1.0;
        RE[i] = at + i < XN ? (float)(X[at + i] * w) : 0.0f; IM[i] = 0;
    }
    fft(RE, IM, n);
    for (i = 0; i < n / 2; i++) PW[i] = (double)RE[i] * RE[i] + (double)IM[i] * IM[i];
}
static double centroid(void)   /* of the whole hit (its first 1.5 s) */
{
    double s = 0, w = 0;
    int i;
    spec(0, NF, 0);
    for (i = 1; i < NF / 2; i++) { s += PW[i] * i; w += PW[i]; }
    return w > 0 ? s / w * SR / NF : 0;
}
static double hf_whole(double fc)   /* the energy above fc over the whole hit, dB (PW as centroid() left it) */
{
    double t = 0, h = 0;
    int i;
    for (i = 1; i < NF / 2; i++) { t += PW[i]; if (i * (double)SR / NF > fc) h += PW[i]; }
    return db(h / (t + 1e-30));
}
static double pitch(int at_ms)   /* the strongest partial (Hz) in 8192 samples from at_ms, parabolic */
{
    int i, pk = 2;
    double a, b, c;
    spec(at_ms * SR / 1000, 8192, 1);
    for (i = 2; i < 4096 - 1; i++) if (PW[i] > PW[pk]) pk = i;
    a = log(PW[pk - 1] + 1e-30); b = log(PW[pk] + 1e-30); c = log(PW[pk + 1] + 1e-30);
    return (pk + 0.5 * (a - c) / (a - 2 * b + c)) * SR / 8192.0;
}
static double hf_db(int at, int n, double fc)   /* energy above fc in X[at, at+n), over the whole of it */
{
    double t = 0, h = 0;
    int i;
    spec(at, 4096, 1);
    (void)n;
    for (i = 1; i < 2048; i++) { t += PW[i]; if (i * (double)SR / 4096 > fc) h += PW[i]; }
    return db(h / (t + 1e-30));
}

/* ------------------------------------------------------------- sweep --- */
typedef struct { const char *name; int kit, idx, lo, hi; } Knob;
static const Knob KNOBS[] = {
    {"LVL", 0, 4, 0, 127}, {"TUNE", 0, 1, 0, 127}, {"TONE", 0, 2, 0, 127}, {"DCAY", 0, 3, 0, 127},
    {"ATK", 0, 5, 0, 100}, {"PDEP", 0, 6, 0, 100}, {"PTIM", 0, 7, 0, 100}, {"CLIK", 0, 8, 0, 100},
    {"KTUN", 1, 0, 0, 127}, {"KDCY", 1, 1, 0, 127}, {"CRSH", 1, 2, 0, 127},
};
static void sweep(int only)
{
    int p, k, s;
    for (p = 0; p < K_DRUM_PIECES; p++) {
        if (only >= 0 && p != only) continue;
        printf("== %d %s\n", p, k_audio_drum_piece(p));
        for (k = 0; k < (int)(sizeof KNOBS / sizeof KNOBS[0]); k++) {
            const Knob *K = &KNOBS[k];
            printf("  %-5s", K->name);
            for (s = 0; s <= 8; s++) {
                const int v = K->lo + (K->hi - K->lo) * s / 8;
                defaults(p);
                if (K->kit) KIT[K->idx] = (uint8_t)v; else LANE[K->idx] = (int16_t)v;
                one(p, 3.0);
                { const double c = centroid(), h = hf_whole(1000.0);
                  printf(" | %3d: %5.1f %5.1f %5.0f %5.0f %5.1f %6.1f", v, peak_db(), energy_db(), decay_ms(30), c, h, pitch(30)); }
            }
            printf("\n");
        }
    }
    printf("(each: value: peak dBFS, energy dB, T30 ms, centroid Hz, energy above 1 kHz dB, strongest partial at 30 ms Hz)\n");
}
static void sweep_fine(int p, int kit, int idx, int lo, int hi, int stepv)
{
    int v;
    printf("== %s %s[%d] %d..%d\n", k_audio_drum_piece(p), kit ? "kit" : "lane", idx, lo, hi);
    for (v = lo; v <= hi; v += stepv) {
        defaults(p);
        if (kit) KIT[idx] = (uint8_t)v; else LANE[idx] = (int16_t)v;
        one(p, 4.0);
        { const double c = centroid(), h = hf_whole(1000.0), h4 = hf_whole(4000.0);
          printf("  %3d  peak %6.1f  energy %6.1f  T30 %6.0f  T60 %6.0f  centroid %6.0f  >1k %6.1f  >4k %6.1f  partial %7.1f\n", v, peak_db(), energy_db(), decay_ms(30), decay_ms(60), c, h, h4, pitch(30)); }
    }
}

/* ------------------------------------------------------------ levels --- */
/* loudness, roughly: the K-weighting's shape (a +4 dB shelf over ~1.5 kHz, a high-pass at 38 Hz) on the first 300 ms' spectrum,
 * its energy over 300 ms, dB */
static double kloud(void)
{
    double e = 0;
    int i;
    for (i = 0; i < NF; i++) { RE[i] = i < SR * 3 / 10 && i < XN ? X[i] : 0.0f; IM[i] = 0; }
    fft(RE, IM, NF);
    for (i = 1; i < NF / 2; i++) {
        const double f = i * (double)SR / NF, sh = 1 + 0.585 * f * f / (f * f + 1500.0 * 1500.0), hp = f * f * f * f / (f * f * f * f + 2085136.0);
        e += ((double)RE[i] * RE[i] + (double)IM[i] * IM[i]) * sh * sh * hp;
    }
    return db(2 * e / NF / (SR * 0.3));
}
static void levels(void)
{
    int p;
    printf("%-8s %7s %7s %7s %7s %7s\n", "piece", "peak", "rms50", "energy", "T30", "loud");
    for (p = 0; p < K_DRUM_PIECES; p++) {
        double r = 0;
        int i;
        defaults(p); one(p, 3.0);
        for (i = 0; i < SR / 20; i++) r += (double)X[i] * X[i];
        printf("%-8s %7.1f %7.1f %7.1f %7.0f %7.1f\n", k_audio_drum_piece(p), peak_db(), db(r / (SR / 20)), energy_db(), decay_ms(30), kloud());
    }
}

/* ------------------------------------------------------------ clicks --- */
/* the 2nd difference's largest step in [at - 32, at + 96) over its typical size in the 10 ms before: a step shows as a spike */
static double step_db(int at)
{
    double pk = 0, ref = 0;
    int i, n = 0;
    for (i = at - 32; i < at + 96 && i < XN; i++) { const double d = fabs(X[i] - 2 * X[i - 1] + X[i - 2]); if (d > pk) pk = d; }
    for (i = at - 441 - 32; i < at - 32; i++) { const double d = fabs(X[i] - 2 * X[i - 1] + X[i - 2]); if (d > ref) ref = d; n++; }
    return db(pk * pk) - db(ref * ref);
}
static int crush_over;   /* (the kit's CRSH for the retrigger) */
static double retrig_db(int p, int ms)   /* the same lane struck again at ms, the new hit taken away: the old one's step, dB */
{
    static float Y[MAXN];
    const int at = (int)(ms / 1000.0 * SR) / CTL * CTL + 7 * CTL;
    int i;
    defaults(p); LANE[3] = 100; KIT[2] = (uint8_t)crush_over;
    setup(); XN = 0; A.frame = (uint64_t)at; hit(0); run(at, SR); memcpy(Y, X, sizeof(float) * (size_t)(at + SR));   /* the new hit alone */
    setup(); XN = 0; hit(0); run(0, at); hit(0); run(at, SR);
    for (i = at; i < at + SR; i++) X[i] -= Y[i];   /* (what is left: the old hit, its cut or its tail) */
    return step_db(at);
}
static double retrig_peak(int p, int ms)   /* the same, the old hit's largest value after the cut over its largest before */
{
    const int at = (int)(ms / 1000.0 * SR) / CTL * CTL + 7 * CTL;
    double a = 0, b = 0;
    int i;
    retrig_db(p, ms);
    for (i = 0; i < at; i++) if (fabs(X[i]) > a) a = fabs(X[i]);
    for (i = at; i < at + 4 * CTL; i++) if (fabs(X[i]) > b) b = fabs(X[i]);
    return b / (a + 1e-12);
}
static double choke_db(int oh, int ch)   /* a closed hat (silent) at 80 ms on an open one: the step at the choke */
{
    int at;
    defaults(oh); setup(); XN = 0;
    A.lane_p[0][1][0] = (int16_t)ch; A.lane_p[0][1][4] = 0;   /* (the closed hat silent: only its choke heard) */
    hit(0); at = (int)(0.08 * SR) / CTL * CTL; run(0, at); hit(1); run(at, SR / 2);
    return step_db(at + CTL);
}
static double steal_db(void)   /* 13 long kicks over two tracks: track 0's stolen voice's step */
{
    int i, at = 0;
    defaults(0); LANE[3] = 127; setup(); XN = 0;
    for (i = 0; i < K_LANES; i++) { memcpy(A.lane_p[0][i], LANE, sizeof LANE); A.lane_p[0][i][1] = (int16_t)(20 + i * 12); }
    for (i = 0; i < 13; i++) {   /* (eight lanes on track 0 then lanes again on track 1: 13 voices) */
        if (i < 8) hit(i); else { memcpy(A.lane_p[1][i - 8], LANE, sizeof LANE); A.dp[1][0] = A.dp[1][1] = 64; drum_on(&A, 1, i - 8); }
        run(at, 10 * CTL); at += 10 * CTL;
    }
    return step_db(at - 10 * CTL);
}
static void clicks(void)
{
    static const int RT[] = {0, 22, 3, 5, 31, 33, 2};   /* T8 BD, T8 OH, T8 SD, K7 SD, SP BD, SP OH, K5 BD */
    static const int OH[][2] = {{22, 21}, {24, 23}, {26, 25}, {33, 32}};
    int r;
    printf("retrigger (the same lane again at 60 ms, the new hit taken away): the old hit's step over its 10 ms before, dB\n");
    for (r = 0; r < (int)(sizeof RT / sizeof RT[0]); r++) printf("  %-7s step %6.1f dB\n", k_audio_drum_piece(RT[r]), retrig_db(RT[r], 60));
    printf("choke (a closed hat at 80 ms on an open one, lanes 1, 2): step dB at the choke\n");
    for (r = 0; r < 4; r++) printf("  %-7s step %6.1f dB\n", k_audio_drum_piece(OH[r][0]), choke_db(OH[r][0], OH[r][1]));
    printf("steal (12 long hits, then one more): the stolen slot's step, dB\n");
    printf("  T8 BD   step %6.1f dB (track 0 hears its stolen voice's tail)\n", steal_db());
}

/* ------------------------------------------------------------- alias --- */
/* energy off the harmonic sets of the given frequencies (+-tol Hz) over the whole, from at for 32768 samples */
static double off_sets(const double *f, int nf, double tol, int at)
{
    const double hz = (double)SR / 32768;
    double tot = 0, off = 0;
    int i, j, k;
    spec(at, 32768, 1);
    for (i = (int)(20 / hz); i < 16384; i++) {
        const double fi = i * hz;
        int in = 0;
        tot += PW[i];
        for (j = 0; j < nf && !in; j++) for (k = 1; k * f[j] < SR / 2 + tol; k++) if (fabs(fi - k * f[j]) <= tol) { in = 1; break; }
        if (!in) off += PW[i];
    }
    if (getenv("DM_TOP")) {   /* (the strongest bins off the sets) */
        int t;
        for (t = 0; t < 6; t++) {
            int best = -1;
            for (i = (int)(20 / hz); i < 16384; i++) {
                int in = 0;
                for (j = 0; j < nf && !in; j++) for (k = 1; k * f[j] < SR / 2 + tol; k++) if (fabs(i * hz - k * f[j]) <= tol) { in = 1; break; }
                if (!in && PW[i] > 0 && (best < 0 || PW[i] > PW[best])) best = i;
            }
            if (best < 0) break;
            printf("    off %.0f Hz %.1f dB\n", best * hz, db(PW[best] / tot));
            for (i = best - 6; i <= best + 6; i++) if (i >= 0 && i < 16384) PW[i] = 0;
        }
    }
    return db(off / tot);
}
static double squares_alias(int p)   /* a piece's metal squares alone (no filters, no drive, held): energy off their harmonics */
{
    double f[8];
    KDrumVoice *v;
    int k;
    defaults(p); LANE[3] = 127; KIT[1] = 127; setup(); XN = 0; hit(0);
    v = &A.drum[0];
    for (k = 0; k < 6; k++) v->e[k].k1 = v->e[k].k2 = 65536u;   /* (held: the measure wants a steady tone) */
    v->mdrive = 0; v->mm[0] = v->mm[1] = 0; v->lpk = v->hpk = 0; v->nlvl[0] = v->nlvl[1] = 0; v->mlvl /= 4;   /* (quieter: no clamp) */
    for (k = 0; k < v->mn; k++) f[k] = DP[p].m.hz[k];
    run(0, 32768 + 4096);
    return off_sets(f, v->mn, 8.0, 2048);
}
static double v1_alias(int p)   /* a V1 piece's square, held: energy off its harmonics */
{
    double f;
    KDrumVoice *v;
    defaults(p); setup(); XN = 0; hit(0);
    v = &A.drum[0];
    v->e[0].k1 = v->e[0].k2 = 65536u; v->e[0].cut = 0;
    f = v->inc[0] * (double)SR / 4294967296.0;
    run(0, 32768 + 4096);
    return off_sets(&f, 1, 8.0, 2048);
}
static void alias(void)
{
    static const int MP[] = {21, 17, 25};   /* T8 CH (squares), T8 CB, K7 CH */
    int r, k;
    printf("metal squares alone (no filters, no drive, the envelope held): energy off their harmonics, dB\n");
    for (r = 0; r < 3; r++) printf("  %-7s squares %6.1f dB\n", k_audio_drum_piece(MP[r]), squares_alias(MP[r]));
    printf("metal as the piece plays it (filters, drive), envelope held: energy off the squares' harmonics, dB\n");
    for (r = 0; r < 3; r++) {
        double f[8];
        KDrumVoice *v;
        defaults(MP[r]); setup(); XN = 0; hit(0);
        v = &A.drum[0];
        for (k = 0; k < 6; k++) v->e[k].k1 = v->e[k].k2 = 65536u;
        v->nlvl[0] = v->nlvl[1] = 0;
        for (k = 0; k < v->mn; k++) f[k] = DP[MP[r]].m.hz[k];
        run(0, 32768 + 4096);
        printf("  %-7s piece   %6.1f dB\n", k_audio_drum_piece(MP[r]), off_sets(f, v->mn, 8.0, 2048));
    }
    printf("V1 squares (the oscillator held): energy off its harmonics, dB\n");
    for (r = 29; r <= 30; r++) printf("  %-7s %6.1f dB\n", k_audio_drum_piece(r), v1_alias(r));
    printf("sample pieces pitched (TUNE): energy off a sine's harmonics is not measurable here (recorded sounds); see wav\n");
}

/* the metal's drive: what it folds back. The pre-drive signal (the squares through the piece's filters) is taken, then driven in
 * floats at 1x and at 8x (windowed-sinc up, the drive, a windowed-sinc low-pass down): the 1x spectrum's excess over the 8x is
 * the alias. Also the first-order antiderivative form (ADAA) of the same drive at 1x */
/* the core's softclip: tanh to +-2, flat past it (TANH_Q15's last point) */
static double sclip(double u) { return u > 2 ? tanh(2.0) : u < -2 ? -tanh(2.0) : tanh(u); }
static double lncosh(double x) { const double a = fabs(x); return a > 2 ? 2 + log1p(exp(-4.0)) - M_LN2 + (a - 2) * tanh(2.0) : a + log1p(exp(-2 * a)) - M_LN2; }
static double drive_res[8][4];   /* each piece's: plain, ADAA, x2, this build (dB), as drive_alias found them */
static int drive_quiet;
static void drive_alias(void)
{
    static const int MP[] = {21, 22, 25, 28, 17};   /* T8 CH, T8 OH, K7 CH, K7 CY, T8 CB */
    static float pre[65536], up[65536 * 8];
    static double y1[65536], y8[65536], ya[65536], y2[65536], ybuild[65536];
    int r;
    if (!drive_quiet) printf("the metal's drive (pre-drive signal of each piece, envelope held): energy the 1x drive adds over the 8x one, dB of the 8x\n");
    for (r = 0; r < 5; r++) {
        KDrumVoice *v;
        double dr, e8 = 0, ex1 = 0, exa = 0, ex2 = 0, exb = 0, cgain = 1;
        int i, k, n = 32768 + 8192, j;
        defaults(MP[r]); setup(); XN = 0; hit(0);
        v = &A.drum[0];
        for (k = 0; k < 6; k++) v->e[k].k1 = v->e[k].k2 = 65536u;
        v->nlvl[0] = v->nlvl[1] = 0; v->lpk = v->hpk = 0;
        dr = v->mdrive; v->mdrive = 0; v->mlvl = 256; v->gain = 32767;   /* (a sixteenth: no clamp before the output) */
        if (dr == 0) { if (!drive_quiet) printf("  %-7s no drive\n", k_audio_drum_piece(MP[r])); continue; }
        run(0, n);
        {   /* (the piece's soft clip after it, small: a gain of cdrive / 4 x 3 / 4, taken back) */
            const double cg = DP[MP[r]].clip == DC_SOFT ? DP[MP[r]].cdrive / 4.0 * 0.75 : 1.0;
            for (i = 0; i < n; i++) pre[i] = (float)(X[i] * 32767.0 * 32768.0 / VOICE_FS * 16.0 / cg);   /* (back to the drive's input: x 16) */
            cgain = cg;
        }
        { double pk = 0; for (i = 0; i < n; i++) if (fabs(pre[i]) > pk) pk = fabs(pre[i]); if (pk * 16 / 16 > 32767.0 * 16) printf("  (clamped?)\n"); }
        {   /* the same, the drive the build's own (x1 or x2): yi, advanced by its delay */
            static double yi[65536];
#if defined(K_DRUM_METAL_OS2) && K_DRUM_METAL_OS2
            const int dl = 7;   /* (the x2 drive's delay) */
#else
            const int dl = 0;
#endif
            setup(); XN = 0; hit(0);
            v = &A.drum[0];
            for (k = 0; k < 6; k++) v->e[k].k1 = v->e[k].k2 = 65536u;
            v->nlvl[0] = v->nlvl[1] = 0; v->lpk = v->hpk = 0; v->mlvl = 256; v->gain = 32767;   /* (quiet: the piece's clip after it stays linear) */
            run(0, n);
            for (i = 0; i < n; i++) yi[i] = i + dl < n ? X[i + dl] * 32768.0 / VOICE_FS * 16.0 / cgain : 0;
            memcpy(ybuild, yi, sizeof yi);
        }
        for (i = 0; i < n; i++) y1[i] = sclip(pre[i] * dr / 32768.0);
        for (i = 1; i < n; i++) { const double a = pre[i - 1] * dr / 32768.0, b = pre[i] * dr / 32768.0; ya[i] = fabs(b - a) > 1e-6 ? (lncosh(b) - lncosh(a)) / (b - a) : sclip((a + b) / 2); }
        for (i = 0; i < n * 8; i++) {   /* up x8: windowed sinc, 32 zero crossings a side */
            double acc = 0;
            const int c = i / 8, ph = i % 8;
            for (j = -32; j <= 32; j++) {
                const int m = c - j;
                const double t = j + ph / 8.0, w = 0.5 + 0.5 * cos(M_PI * t / 33.0);
                if (m < 0 || m >= n) continue;
                acc += pre[m] * (fabs(t) < 1e-9 ? 1.0 : sin(M_PI * t) / (M_PI * t)) * w;
            }
            up[i] = (float)sclip(acc * dr / 32768.0);
        }
        for (i = 0; i < n; i++) {   /* down: a windowed-sinc low-pass at 20 kHz on the x8 stream, every eighth */
            double acc = 0;
            for (j = -256; j <= 256; j++) {
                const int m = i * 8 + j;
                const double t = j / 8.0 * (20000.0 / 22050.0), w = 0.5 + 0.5 * cos(M_PI * j / 257.0);
                if (m < 0 || m >= n * 8) continue;
                acc += up[m] * (fabs(t) < 1e-9 ? 1.0 : sin(M_PI * t) / (M_PI * t)) * w * (20000.0 / 22050.0) / 8.0;
            }
            y8[i] = acc;
        }
        {   /* x2 as the integer one does it: the odd points a half-sample interpolation of TH taps a side, the drive on both, back down
             * as (even + the driven odd interpolated at it) / 2 */
            const int TH = getenv("DM_TH") ? atoi(getenv("DM_TH")) : 4;
            static double ci[16], od[65536];
            double sum = 0;
            for (k = 0; k < 2 * TH; k++) { const double t = k - TH + 0.5; ci[k] = sin(M_PI * t) / (M_PI * t) * (0.5 + 0.5 * cos(M_PI * t / (TH + 0.5))); sum += ci[k]; }
            for (k = 0; k < 2 * TH; k++) ci[k] /= sum;
            for (i = 0; i < n; i++) {   /* od[i]: the driven point between i and i + 1 */
                double acc = 0;
                for (k = 0; k < 2 * TH; k++) { const int m = i + k - TH + 1; if (m >= 0 && m < n) acc += ci[k] * pre[m]; }
                od[i] = sclip(acc * dr / 32768.0);
            }
            for (i = 0; i < n; i++) {   /* the driven odd points interpolated at i: between i - 1 and i */
                double acc = 0;
                for (k = 0; k < 2 * TH; k++) { const int m = i - 1 + k - TH + 1; if (m >= 0 && m < n) acc += ci[k] * od[m]; }
                y2[i] = 0.5 * (y1[i] + acc);
            }
        }
        {   /* spectra over 32768 from 4096: the excess of 1x (and ADAA, x2) over 8x below 20 kHz */
            static double P8[16384], P1[16384], PA[16384], P2[16384], PB[16384];
            double *Y[5] = {y8, y1, ya, y2, ybuild}, *PP[5] = {P8, P1, PA, P2, PB};
            int q;
            for (q = 0; q < 5; q++) {
                for (i = 0; i < 32768; i++) { const double t = 2.0 * M_PI * i / 32767; RE[i] = (float)(Y[q][4096 + i] * (0.35875 - 0.48829 * cos(t) + 0.14128 * cos(2 * t) - 0.01168 * cos(3 * t))); IM[i] = 0; }
                fft(RE, IM, 32768);
                for (i = 0; i < 16384; i++) PP[q][i] = (double)RE[i] * RE[i] + (double)IM[i] * IM[i];
            }
            for (i = 15; i < 16384 * 20000 / 22050; i++) { e8 += P8[i]; if (P1[i] > P8[i]) ex1 += P1[i] - P8[i]; if (PA[i] > P8[i]) exa += PA[i] - P8[i]; if (P2[i] > P8[i]) ex2 += P2[i] - P8[i]; if (PB[i] > P8[i]) exb += PB[i] - P8[i]; }
        }
        if (getenv("DM_DBG")) {
            double e = 0, f = 0, g = 0; int lag, best = 0; double bc = -1;
            for (lag = -10; lag <= 10; lag++) { double c = 0; for (i = 4096; i < 36864; i++) c += ybuild[i] * y2[i + lag]; if (c > bc) { bc = c; best = lag; } }
            for (i = 4096; i < 36864; i++) { e += (ybuild[i] - y2[i + best]) * (ybuild[i] - y2[i + best]); f += y2[i] * y2[i]; g += pre[i] * pre[i]; }
            printf("    build vs float x2: lag %d, error %.1f dB; pre rms %.0f\n", best, db(e / f), sqrt(g / 32768));
        }
        drive_res[r][0] = db(ex1 / e8); drive_res[r][1] = db(exa / e8); drive_res[r][2] = db(ex2 / e8); drive_res[r][3] = db(exb / e8);
        if (!drive_quiet) printf("  %-7s drive x%.0f: plain %6.1f dB   ADAA %6.1f dB   x2 %6.1f dB   this build %6.1f dB\n", k_audio_drum_piece(MP[r]), dr, db(ex1 / e8), db(exa / e8), db(ex2 / e8), db(exb / e8));
    }
}

/* --------------------------------------------------------------- wav --- */
static void wav(const char *path)
{
    FILE *f = fopen(path, "wb");
    uint32_t v, i;
    uint16_t s;
    if (!f) { perror(path); return; }
    fwrite("RIFF", 1, 4, f); v = 36 + (uint32_t)XN * 4; fwrite(&v, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f);
    v = 16; fwrite(&v, 4, 1, f); s = 3; fwrite(&s, 2, 1, f); s = 1; fwrite(&s, 2, 1, f);
    v = SR; fwrite(&v, 4, 1, f); v = SR * 4; fwrite(&v, 4, 1, f); s = 4; fwrite(&s, 2, 1, f); s = 32; fwrite(&s, 2, 1, f);
    fwrite("data", 1, 4, f); v = (uint32_t)XN * 4; fwrite(&v, 4, 1, f);
    for (i = 0; i < (uint32_t)XN; i++) { const float x = X[i] * 0.5f; fwrite(&x, 4, 1, f); }   /* (-6 dB: room for the loud ones) */
    fclose(f);
}
static void wavs(const char *dir)
{
    char path[600], nm[32];
    int p, i, at;
    for (p = 0; p < K_DRUM_PIECES; p++) {   /* each piece: four hits, TONE 0 / 64 / 127 and DCAY 20 */
        static const int TN[4][2] = {{2, 0}, {2, 64}, {2, 127}, {3, 20}};
        setup(); XN = 0; at = 0;
        for (i = 0; i < 4; i++) {
            defaults(p); LANE[TN[i][0]] = (int16_t)TN[i][1];
            memcpy(A.lane_p[0][0], LANE, sizeof LANE);
            hit(0); run(at, SR * 3 / 4); at += SR * 3 / 4;
        }
        snprintf(nm, sizeof nm, "%s", k_audio_drum_piece(p));
        for (i = 0; nm[i]; i++) if (nm[i] == ' ') nm[i] = '_';
        snprintf(path, sizeof path, "%s/piece_%02d_%s.wav", dir, p, nm);
        wav(path);
    }
    /* rolls: the same lane every 40 ms (a retrigger each), T8 BD and T8 OH with long decays */
    {
        static const int RP[] = {0, 22, 31, 33, 35 - 1};
        int r;
        for (r = 0; r < 5; r++) {
            defaults(RP[r]); LANE[3] = 110; setup(); XN = 0;
            for (i = 0; i < 16; i++) { hit(0); run(i * 1764, 1764); }
            run(16 * 1764, SR);
            snprintf(nm, sizeof nm, "%s", k_audio_drum_piece(RP[r]));
            for (i = 0; nm[i]; i++) if (nm[i] == ' ') nm[i] = '_';
            snprintf(path, sizeof path, "%s/roll_%s.wav", dir, nm);
            wav(path);
        }
    }
    /* chokes: an open hat closed at 120 ms, four times, each pair */
    {
        static const int OH[][2] = {{22, 21}, {24, 23}, {26, 25}, {33, 32}};
        int r;
        for (r = 0; r < 4; r++) {
            defaults(OH[r][0]); setup(); XN = 0;
            A.lane_p[0][1][0] = (int16_t)OH[r][1];
            for (i = 0; i < 4; i++) { hit(0); run(i * SR / 2, SR / 8); hit(1); run(i * SR / 2 + SR / 8, SR / 2 - SR / 8); }
            snprintf(nm, sizeof nm, "%s", k_audio_drum_piece(OH[r][0]));
            for (i = 0; nm[i]; i++) if (nm[i] == ' ') nm[i] = '_';
            snprintf(path, sizeof path, "%s/choke_%s.wav", dir, nm);
            wav(path);
        }
    }
    /* sweeps: a hit each 0.4 s while one value steps across its range */
    {
        static const struct { const char *nm; int p, kit, idx, lo, hi; } SW[] = {
            {"sp_ch_tone", 32, 0, 2, 0, 127}, {"sp_bd_tone", 31, 0, 2, 0, 127}, {"sp_oh_dcay", 33, 0, 3, 0, 127},
            {"t8_cng_tone", 9, 0, 2, 0, 127}, {"t8_bd_tone", 0, 0, 2, 0, 127}, {"t8_sd_pdep", 3, 0, 6, 0, 100},
            {"tp_zp_tone", 34, 0, 2, 0, 127}, {"t8_bd_crsh", 0, 1, 2, 0, 127}, {"sp_bd_tune", 31, 0, 1, 0, 127},
            {"t8_oh_tone", 22, 0, 2, 0, 127}, {"v1_po_tune", 29, 0, 1, 0, 127}, {"t8_cb_dcay", 17, 0, 3, 0, 127},
        };
        int r;
        for (r = 0; r < (int)(sizeof SW / sizeof SW[0]); r++) {
            setup(); XN = 0;
            for (i = 0; i < 12; i++) {
                defaults(SW[r].p);
                if (SW[r].kit) A.dp[0][SW[r].idx] = (uint8_t)(SW[r].lo + (SW[r].hi - SW[r].lo) * i / 11);
                else LANE[SW[r].idx] = (int16_t)(SW[r].lo + (SW[r].hi - SW[r].lo) * i / 11);
                memcpy(A.lane_p[0][0], LANE, sizeof LANE);
                hit(0); run(i * SR * 2 / 5, SR * 2 / 5);
            }
            snprintf(path, sizeof path, "%s/sweep_%s.wav", dir, SW[r].nm);
            wav(path);
        }
    }
}

/* ------------------------------------------------------------- check --- */
/* the brush-up's figures held (ctest kreisel_drum_dsp_check): 0 when every one holds */
static int fails;
static void need(int ok, const char *what, double v)
{
    printf("%s %-58s %8.2f\n", ok ? "ok  " : "FAIL", what, v);
    if (!ok) fails++;
}
typedef struct { double en, hf, cen, p10, t30; } Hit;
static Hit hit_at(int p, int idx, int kit, int v)
{
    Hit h;
    defaults(p);
    if (kit) KIT[idx] = (uint8_t)v; else LANE[idx] = (int16_t)v;
    one(p, 2.0);
    h.en = energy_db(); h.cen = centroid(); h.hf = hf_whole(1000.0); h.p10 = pitch(10); h.t30 = decay_ms(30);
    return h;
}
/* how far two hits are apart, the largest of: energy and > 1 kHz (dB), the centroid and the partial at 10 ms (semitones x 3: a
 * third of a semitone counts as 1 dB), the decay (T30, its ratio's dB) */
static double apart(Hit a, Hit b)
{
    double d = fabs(a.en - b.en), x;
    if ((x = fabs(a.hf - b.hf)) > d) d = x;
    if (a.cen > 0 && b.cen > 0 && (x = fabs(36 * log2(a.cen / b.cen))) > d) d = x;
    if (a.p10 > 0 && b.p10 > 0 && (x = fabs(36 * log2(a.p10 / b.p10))) > d) d = x;
    if (a.t30 > 0 && b.t30 > 0 && (x = fabs(20 * log10(a.t30 / b.t30))) > d) d = x;
    return d;
}
static int check(void)
{
    char what[96];
    int p;
    for (p = 0; p < K_DRUM_PIECES; p++) {   /* every piece: TONE moves it both ways from its middle, TUNE moves it, DCAY's lower half too */
        const Hit m = hit_at(p, 2, 0, 64);
        double d;
        d = apart(hit_at(p, 2, 0, 0), m); snprintf(what, sizeof what, "%s TONE 0 against 64 (dB, or its like)", k_audio_drum_piece(p)); need(d >= 1.0, what, d);
        d = apart(hit_at(p, 2, 0, 127), m); snprintf(what, sizeof what, "%s TONE 127 against 64", k_audio_drum_piece(p)); need(d >= 1.0, what, d);
        d = apart(hit_at(p, 1, 0, 0), hit_at(p, 1, 0, 127)); snprintf(what, sizeof what, "%s TUNE 0 against 127", k_audio_drum_piece(p)); need(d >= 3.0, what, d);
        d = apart(hit_at(p, 3, 0, 0), m); snprintf(what, sizeof what, "%s DCAY 0 against 64", k_audio_drum_piece(p)); need(d >= 1.0, what, d);
    }
    for (p = 31; p <= 33; p++) {   /* the samples' DCAY: no step at its middle */
        const double d = hit_at(p, 3, 0, 64).en - hit_at(p, 3, 0, 63).en;
        snprintf(what, sizeof what, "%s DCAY 63 against 64 (energy, dB)", k_audio_drum_piece(p)); need(fabs(d) <= 1.0, what, d);
    }
    {   /* CRSH: its first step heard (the bits off: 4), the Crushed kit's 70 is 8 */
        static float Y[MAXN];
        double r = 0, t = 0;
        int i;
        defaults(0); one(0, 1.0); memcpy(Y, X, sizeof(float) * SR);
        defaults(0); KIT[2] = 1; one(0, 1.0);
        need(A.drum[0].crush == 4, "CRSH 1: four bits off", A.drum[0].crush);
        for (i = 0; i < SR; i++) { r += (double)(X[i] - Y[i]) * (X[i] - Y[i]); t += (double)Y[i] * Y[i]; }
        need(db(r / t) > -65, "CRSH 1: what it changes, dB of the hit", db(r / t));
        defaults(0); KIT[2] = 70; one(0, 0.1);
        need(A.drum[0].crush == 8, "CRSH 70: eight bits off", A.drum[0].crush);
    }
    need(retrig_db(0, 60) < 12, "retrigger T8 BD at 60 ms: the old hit's step, dB", retrig_db(0, 60));
    need(retrig_db(2, 60) < 6, "retrigger K5 BD", retrig_db(2, 60));
    need(retrig_db(31, 60) < 6, "retrigger SP BD", retrig_db(31, 60));
    need(retrig_peak(22, 60) < 1.05, "retrigger T8 OH: its tail no louder than it was", retrig_peak(22, 60));
    crush_over = 70;
    need(retrig_peak(26, 60) < 1.05, "retrigger K7 OH, CRSH 70: its tail no louder than it was", retrig_peak(26, 60));
    crush_over = 0;
    need(steal_db() < 10, "steal: the stolen kick's step, dB", steal_db());
    need(choke_db(33, 32) < 3, "choke SP OH: the step, dB", choke_db(33, 32));
    need(choke_db(22, 21) < 3, "choke T8 OH", choke_db(22, 21));
#if K_DRUM_METAL_BLEP
    need(squares_alias(21) < -32, "T8 CH's squares: off their harmonics, dB", squares_alias(21));
    need(squares_alias(25) < -20, "K7 CH's squares", squares_alias(25));
#endif
    need(v1_alias(29) < -30, "V1 PO's square: off its harmonics, dB", v1_alias(29));
    need(v1_alias(30) < -30, "V1 PI's square", v1_alias(30));
#if K_DRUM_METAL_OS2
    drive_quiet = 1; drive_alias();
    need(drive_res[0][3] < -22, "T8 CH's drive: what it folds back, dB", drive_res[0][3]);
    need(drive_res[2][3] < -18, "K7 CH's drive", drive_res[2][3]);
#endif
    printf("%s\n", fails ? "drum_meas check: FAILED" : "drum_meas check: ok");
    return fails ? 1 : 0;
}

/* a song file (.krs) from its start for sec seconds, a stereo float WAV through the real path (the owner's songs, before and after) */
#include "kreisel_song.h"
static void song(const char *in, const char *out, int sec)
{
    static uint8_t buf[1 << 20];
    static float st[2 * 735];
    FILE *f = fopen(in, "rb"), *o;
    size_t n;
    int done = 0, len = sec * SR;
    uint32_t v;
    uint16_t h;
    if (!f) { perror(in); return; }
    n = fread(buf, 1, sizeof buf, f);
    fclose(f);
    k_init(&G);
    if (k_song_load(&G, buf, n) != K_SONG_OK) { fprintf(stderr, "%s: not a song\n", in); return; }
    G.playing = 1;
    k_audio_init(&A, SR);
    k_audio_sync(&A, &G);
    if (!(o = fopen(out, "wb"))) { perror(out); return; }
    fwrite("RIFF", 1, 4, o); v = 36 + (uint32_t)len * 8; fwrite(&v, 4, 1, o); fwrite("WAVEfmt ", 1, 8, o);
    v = 16; fwrite(&v, 4, 1, o); h = 3; fwrite(&h, 2, 1, o); h = 2; fwrite(&h, 2, 1, o);
    v = SR; fwrite(&v, 4, 1, o); v = SR * 8; fwrite(&v, 4, 1, o); h = 8; fwrite(&h, 2, 1, o); h = 32; fwrite(&h, 2, 1, o);
    fwrite("data", 1, 4, o); v = (uint32_t)len * 8; fwrite(&v, 4, 1, o);
    while (done < len) {
        const int k = len - done < 735 ? len - done : 735;
        k_audio_render(&A, st, (size_t)k);
        k_audio_sync(&A, &G);
        fwrite(st, 8, (size_t)k, o);
        done += k;
    }
    fclose(o);
}

int main(int argc, char **argv)
{
    const char *m = argc > 1 ? argv[1] : "levels";
    if (!strcmp(m, "sweep")) sweep(argc > 2 ? atoi(argv[2]) : -1);
    else if (!strcmp(m, "fine") && argc > 6) sweep_fine(atoi(argv[2]), atoi(argv[3]), atoi(argv[4]), atoi(argv[5]), atoi(argv[6]), argc > 7 ? atoi(argv[7]) : 4);
    else if (!strcmp(m, "levels")) levels();
    else if (!strcmp(m, "clicks")) clicks();
    else if (!strcmp(m, "alias")) alias();
    else if (!strcmp(m, "drive")) drive_alias();
    else if (!strcmp(m, "check")) return check();
    else if (!strcmp(m, "song") && argc > 3) song(argv[2], argv[3], argc > 4 ? atoi(argv[4]) : 40);
    else if (!strcmp(m, "wav") && argc > 2) wavs(argv[2]);
    else { fprintf(stderr, "drum_meas sweep [piece] | fine P KIT IDX LO HI [STEP] | levels | clicks | alias | wav DIR\n"); return 1; }
    return 0;
}
