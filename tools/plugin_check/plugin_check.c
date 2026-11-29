/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* fune-plugin-check: a desktop tool that takes one plugin library (.so / .dylib) and tells its author whether Fune will accept it
 * and how it behaves (docs/PLUGIN_CHECK.md).
 *
 *   fune-plugin-check plugin.so [--wav out.wav] [--shots dir] [--json out.json] [--src plugin.c] [--desktop-only] [--quiet] [--web]
 *
 * It loads the library as a host does (the entry kreisel_plugin, then k_plugin_check / k_plugin_fits / k_plugin_register against
 * the FM-1's room and the desktop's), describes it, plays it and measures what comes out, draws its pages with the app's own UI
 * code, and says it all as text and, for CI, as JSON. Exit status 0 only when no check failed. Unix only (dlopen).
 * The time per block is this machine's, never the FM-1's. */
#ifndef __APPLE__
#define _POSIX_C_SOURCE 200809L
#endif
#include "draw.h"
#include "kreisel.h"
#include "kreisel_audio.h"
#include "kreisel_effect.h"
#include "kreisel_engine_api.h"
#include "kreisel_fx.h"
#include "kreisel_plugin.h"
#include <ctype.h>
#include <dlfcn.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define FS 44100u
#define BLK 32                    /* the block the plugin interface counts in (KPlugin.cost) */
#ifndef KCHECK_BUILD
#define KCHECK_BUILD "unknown"
#endif

enum { ST_PASS, ST_WARN, ST_FAIL, ST_INFO };
static const char *const ST_NAME[] = {"pass", "warn", "FAIL", "info"};

/* ---- the report: checks, and the numbers the JSON carries ---- */
typedef struct { char id[32]; int st; char msg[1000]; } Check;
static Check CHK[96];
static int nchk;
static int quiet;
static void check(const char *id, int st, const char *fmt, ...)
{
    Check *c = &CHK[nchk < 95 ? nchk++ : 95];
    va_list ap;
    snprintf(c->id, sizeof c->id, "%s", id);
    c->st = st;
    va_start(ap, fmt);
    vsnprintf(c->msg, sizeof c->msg, fmt, ap);
    va_end(ap);
}
static void say(const char *fmt, ...)
{
    va_list ap;
    if (quiet) return;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
}

/* ---- what a refusal means, in words ---- */
static const char *refusal(int code)
{
    switch (code) {
    case -100: return "The library could not be opened (dlopen). Is it a shared library for this machine, with every library it needs?";
    case -101: return "The library has no exported function kreisel_plugin(). Add KREISEL_PLUGIN_EXPORT const KPlugin *kreisel_plugin(void) { return &MY_PLUGIN; }.";
    case K_PLUG_E_NULL: return "No record or no descriptor: kreisel_plugin() returned 0, or the record's desc is 0. Return a pointer to a static KPlugin whose desc points to a static KEngine.";
    case K_PLUG_E_ABI: return "Another interface: abi is not K_PLUGIN_ABI, or the record is shorter than K_PLUGIN_SIZE_1. Set .size = sizeof(KPlugin) and .abi = K_PLUGIN_ABI, and build against this SDK's headers.";
    case K_PLUG_E_UID: return "The id is not four printable characters with a lower-case letter in them. Upper case and digits only are Hugelton's own. Pick one such as K_UID('m','y','s','n').";
    case K_PLUG_E_TAKEN: return "The id is already registered (a built-in engine or another plugin has it). An id is one engine's for good: pick another.";
    case K_PLUG_E_KIND: return "The kind does not fit what the record holds: a synth or an effect needs .dsp, an effect may not be a drum, a drum needs desc->drum and desc->lanes[0]. Fix .kind, .dsp, desc->drum or desc->lanes.";
    case K_PLUG_E_FULL: return "No free slot: the host holds K_PLUGIN_SLOTS synth plugins (8 on the FM-1 and the SMK-37, 16 on the desktop and the Zero, three of them the Sampler's) and eight effect plugins beside the built-in ones.";
    case K_PLUG_E_DESC: return "The descriptor is not sound Rules: a name; 1 .. 20 parameters (an effect 1 .. 10); each with a label and min <= def <= max; labels that differ (a song finds a value by a hash of its label); macro[] < nparams; page2 <= nparams; layouts whose cells fit their grid, naming parameters that exist, on pages that fit the kind.";
    case K_PLUG_E_RATE: return "Built for another sample rate: .fs is not the device's. Set .fs to 0 and read the host's rate, or build tables for the device's.";
    case K_PLUG_E_RAM: return "Its state does not fit the device's room beside the other plugins'. Keep less state, or declare .ram truthfully and smaller.";
    case K_PLUG_E_CPU: return "Its voices take more than a track's time on the device: .cost (microseconds a voice takes per 32 samples on the FM-1) times the voices is over the budget. Make the DSP cheaper.";
    case K_PLUG_E_NEED: return "It needs what the device has not: K_NEED_FLOAT, and the FM-1 has no FPU. Write it in integers and drop the flag.";
    case K_PLUG_E_VERSION: return "Its own version is not 1 .. 255 (a song keeps it in one byte). Set .version.";
    default: return "Refused for a reason this tool does not know (a newer host?).";
    }
}
/* a closer reason for K_PLUG_E_DESC, by the rules k_plugin_check applies */
static const char *desc_why(const KPlugin *p, char *buf, size_t n)
{
    const KEngine *d = p->desc;
    int i, j;
    if (!d) return "no descriptor";
    if (!d->name || !d->name[0]) return "the name is empty";
    if (d->nparams < 1 || d->nparams > K_ENGINE_PARAMS) { snprintf(buf, n, "nparams is %d: it must be 1 .. %d", d->nparams, K_ENGINE_PARAMS); return buf; }
    if (p->kind == K_PLUG_EFFECT && d->nparams > 2 + K_FX_EXTRA_PER_SLOT) { snprintf(buf, n, "an effect has at most %d parameters, nparams is %d", 2 + K_FX_EXTRA_PER_SLOT, d->nparams); return buf; }
    for (i = 0; i < d->nparams; i++) {
        const KParamDesc *e = &d->edit[i];
        if (!e->label) { snprintf(buf, n, "parameter %d has no label", i); return buf; }
        if (e->min > e->max || e->def < e->min || e->def > e->max) { snprintf(buf, n, "parameter %d (%s): min %d, def %d, max %d is not min <= def <= max", i, e->label, e->min, e->def, e->max); return buf; }
        for (j = 0; j < i; j++)
            if (k_param_id(d->edit[j].label) == k_param_id(e->label)) { snprintf(buf, n, "parameters %d (%s) and %d (%s) share a label id: a song could not tell them apart", j, d->edit[j].label, i, e->label); return buf; }
    }
    for (i = 0; i < 4; i++) if (d->macro[i] >= d->nparams) { snprintf(buf, n, "macro[%d] is %d: it must be below nparams (%d)", i, d->macro[i], d->nparams); return buf; }
    if (d->page2 > d->nparams) { snprintf(buf, n, "page2 is %d: it must be at most nparams (%d)", d->page2, d->nparams); return buf; }
    return "the layouts (KPluginExt) are not sound: a cell past its grid, a parameter that does not exist, a page the kind may not have, or a widget bound to what it cannot take";
}

/* ---- the rooms: what each device gives plugins ---- */
typedef struct { const char *name; KDeviceCaps caps; } Room;
static const Room ROOMS[2] = {
    {"fm1", {44100u, 40960u, 120u, K_AUDIO_VOICES, 0u}},                    /* platforms/fm1hw/fm1_main.c */
    {"desktop", {44100u, 1u << 20, 2000u, K_AUDIO_VOICES, K_NEED_FLOAT}},  /* platforms/sdl/main.c */
};
typedef struct { int code; int fits; int reg; char why[300]; } RoomResult;
static RoomResult RES[2];

/* ---- measuring ---- */
typedef struct { double peak, sumsq, sum; long n, nfull; int nonfinite; } Stat;
static double st_rms(const Stat *s) { return s->n ? sqrt(s->sumsq / (double)s->n) : 0; }
static double st_dc(const Stat *s) { return s->n ? s->sum / (double)s->n : 0; }
static void st_add(Stat *s, double x)
{
    if (!isfinite(x)) { s->nonfinite++; return; }
    if (fabs(x) > s->peak) s->peak = fabs(x);
    if (fabs(x) >= 0.999) s->nfull++;
    s->sumsq += x * x; s->sum += x; s->n++;
}
typedef struct { double min, max, sum; long n; } Timing;
static void tm_clear(Timing *t) { t->min = 1e18; t->max = 0; t->sum = 0; t->n = 0; }
#ifdef __APPLE__
static double now_us(void) { return (double)clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1e3; }   /* (nanoseconds: CLOCK_MONOTONIC here ticks in microseconds) */
#else
static double now_us(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec * 1e6 + ts.tv_nsec / 1e3; }
#endif
static void tm_add(Timing *t, double us) { if (us < t->min) t->min = us; if (us > t->max) t->max = us; t->sum += us; t->n++; }
static double tm_mean(const Timing *t) { return t->n ? t->sum / (double)t->n : 0; }

/* what was played, kept for the WAV */
static float *cap;
static size_t capn, capcap;
static int capchan = 2;
static int capturing;
static void cap_add(float l, float r)
{
    if (!capturing) return;
    if (capn + 2 > capcap) { capcap = capcap ? capcap * 2 : 1u << 20; cap = realloc(cap, capcap * sizeof *cap); if (!cap) { capcap = capn = 0; return; } }
    cap[capn++] = l;
    if (capchan == 2) cap[capn++] = r;
}

static KAudio A;
static KApp G;
static float OUT[2 * BLK];

static void synth_setup(int idx, int pi, int which)   /* track 1 plays the plugin at its defaults, but parameter pi at its min (0) or max (1) */
{
    const KEngine *d = k_engine_at(idx);
    int i;
    k_init(&G);
    G.sound[0] = idx;
    for (i = 0; i < d->nparams; i++) G.params[0][K_PAGE_SOUND][4 + i] = d->edit[i].def;
    if (d->gate) { G.params[0][K_PAGE_ENV1][0] = 0; G.params[0][K_PAGE_ENV1][2] = 100; G.params[0][K_PAGE_ENV1][3] = 10; }
    if (pi >= 0) G.params[0][K_PAGE_SOUND][4 + pi] = which ? d->edit[pi].max : d->edit[pi].min;
    k_audio_init(&A, FS);
    k_audio_sync(&A, &G);
}
static void render(size_t frames, Stat *st, Timing *tm)   /* the host's whole block path, 32 frames at a time */
{
    size_t done = 0, i;
    while (done < frames) {
        const size_t n = frames - done < BLK ? frames - done : BLK;
        const double t0 = tm ? now_us() : 0;
        k_audio_render(&A, OUT, n);
        if (tm) tm_add(tm, now_us() - t0);
        for (i = 0; i < n; i++) {
            if (st) { st_add(st, OUT[2 * i]); st_add(st, OUT[2 * i + 1]); }
            cap_add(OUT[2 * i], OUT[2 * i + 1]);
        }
        done += n;
    }
}
#define SEC(x) ((size_t)((x) * FS))

typedef struct { int note; double peak, rms; int silent; } NoteRes;
static NoteRes NR[16];
static int nnr;
static Stat DEF_HELD, DEF_TAIL;     /* the default run: everything held, every tail */
static double tail_ratio_max;       /* the largest (rms of the last 0.1 s after the release) / (rms held) */
static int hung_notes;
static int drum_synth;
static int notes_for[16];
static int nnotes;

static void pick_notes(int idx, int drumlike)
{
    static const int RANGE[] = {36, 48, 60, 69, 84, 96};
    int i;
    nnotes = 0;
    if (drumlike) {
        for (i = 0; i < K_LANES; i++) if (k_engine_at(idx)->lanes[i] && k_engine_at(idx)->lanes[i][0]) notes_for[nnotes++] = k_plugin_lane_note(idx, i);
    } else for (i = 0; i < 6; i++) notes_for[nnotes++] = RANGE[i];
}

static void synth_default(int idx)
{
    int i;
    nnr = 0;
    for (i = 0; i < nnotes; i++) {
        Stat held = {0}, tail = {0}, last = {0};
        synth_setup(idx, -1, 0);
        k_audio_note(&A, 0, notes_for[i], 100, 1);
        render(SEC(0.25), &held, 0);
        k_audio_note(&A, 0, notes_for[i], 0, 0);
        render(SEC(0.4), &tail, 0);
        render(SEC(0.1), &last, 0);
        DEF_HELD.sumsq += held.sumsq; DEF_HELD.sum += held.sum; DEF_HELD.n += held.n; DEF_HELD.nfull += held.nfull; DEF_HELD.nonfinite += held.nonfinite;
        if (held.peak > DEF_HELD.peak) DEF_HELD.peak = held.peak;
        DEF_TAIL.nonfinite += tail.nonfinite + last.nonfinite;
        if (held.peak > DEF_TAIL.peak) DEF_TAIL.peak = held.peak;
        {   /* the rest after the release: did it let go */
            const double r = st_rms(&held) > 1e-6 ? st_rms(&last) / st_rms(&held) : 0;
            if (r > tail_ratio_max) tail_ratio_max = r;
            if (r > 0.25 && st_rms(&last) > 1e-3) hung_notes++;
        }
        if (nnr < 16) { NR[nnr].note = notes_for[i]; NR[nnr].peak = held.peak; NR[nnr].rms = st_rms(&held); NR[nnr].silent = st_rms(&held) < 1e-4; nnr++; }
    }
}

static double pitch_a4(int idx, int *found)   /* A4 held, the upward zero crossings of the left channel, interpolated */
{
    static float L[22050];
    size_t i, got = 0;
    double first = -1, last = -1;
    int nc = 0;
    synth_setup(idx, -1, 0);
    k_audio_note(&A, 0, 69, 100, 1);
    render(SEC(0.1), 0, 0);
    while (got < SEC(0.5)) {
        const size_t n = SEC(0.5) - got < BLK ? SEC(0.5) - got : BLK;
        k_audio_render(&A, OUT, n);
        for (i = 0; i < n; i++) L[got + i] = OUT[2 * i];
        got += n;
    }
    for (i = 1; i < got; i++)
        if (L[i - 1] < 0.f && L[i] >= 0.f) {
            const double t = (double)(i - 1) + (double)(-L[i - 1]) / (double)(L[i] - L[i - 1]);
            if (first < 0) first = t;
            last = t; nc++;
        }
    *found = nc >= 4;
    return nc >= 4 ? (nc - 1) * (double)FS / (last - first) : 0;
}

typedef struct { int param, which; double peak, rms; int nonfinite, silent; } ExtRes;
static ExtRes EXT[2 * K_ENGINE_PARAMS];
static int next;
static int ext_nonfinite;

static void synth_extremes(int idx)
{
    static const int N3[3] = {48, 69, 84};
    const KEngine *d = k_engine_at(idx);
    int pi, w, k;
    next = 0;
    for (pi = 0; pi < d->nparams; pi++) {
        if (d->edit[pi].min == d->edit[pi].max) continue;
        for (w = 0; w < 2; w++) {
            Stat s = {0};
            for (k = 0; k < 3; k++) {
                synth_setup(idx, pi, w);
                k_audio_note(&A, 0, nnotes > 0 && drum_synth ? notes_for[k % nnotes] : N3[k], 100, 1);
                render(SEC(0.15), &s, 0);
            }
            EXT[next] = (ExtRes){pi, w, s.peak, st_rms(&s), s.nonfinite, st_rms(&s) < 1e-4};
            ext_nonfinite += s.nonfinite;
            next++;
        }
    }
}

static Timing T_IDLE, T_ONE, T_POLY;
static void synth_timing(int idx)
{
    int pass, v;
    static const int CH[8] = {48, 52, 55, 59, 60, 64, 67, 72};
    tm_clear(&T_IDLE); tm_clear(&T_ONE); tm_clear(&T_POLY);
    for (pass = 0; pass < 2; pass++) {   /* the first pass warms the caches and is not counted */
        synth_setup(idx, -1, 0);
        render(SEC(0.2), 0, pass ? &T_IDLE : 0);
        synth_setup(idx, -1, 0);
        k_audio_note(&A, 0, 60, 100, 1);
        render(SEC(0.5), 0, pass ? &T_ONE : 0);
        synth_setup(idx, -1, 0);
        for (v = 0; v < K_AUDIO_VOICES && v < 8; v++) k_audio_note(&A, 0, drum_synth && nnotes ? notes_for[v % nnotes] : CH[v], 100, 1);
        render(SEC(0.5), 0, pass ? &T_POLY : 0);
    }
}

/* ---- effects: a test signal through the DSP, as an insert calls it ---- */
static unsigned rng = 12345u;
static int32_t noise16(void) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return (int32_t)(rng >> 16) - 32768; }
static int fx_n;
static int32_t *fx_in;
typedef struct { double peak_out, rms_in, rms_out, rms_diff, rms_tail; long nover; } FxRes;
static FxRes FXR;
static ExtRes FXE[2 * 10];
static int nfxe;
static Timing T_FX;
static double sat_rate = 1.0;

static void fx_signal(void)   /* 0.6 s of a 220 Hz sine and a little noise, then 0.4 s of silence (the tail) */
{
    int i;
    fx_n = (int)FS;
    fx_in = malloc((size_t)fx_n * sizeof *fx_in);
    rng = 12345u;
    for (i = 0; i < fx_n; i++) fx_in[i] = i < (int)SEC(0.6) ? (int32_t)(13107.0 * sin(6.283185307179586 * 220.0 * i / FS)) + noise16() / 8 : 0;
}
static int32_t fx_scale(const KParamDesc *p, int v) { return p->max > p->min ? (int32_t)(((int64_t)(v - p->min) * 32767) / (p->max - p->min)) : 0; }
static void fx_run(const KPlugin *pl, int pi, int which, FxRes *r, Timing *tm, int capture)
{
    const KEffectDSP *dsp = pl->dsp;
    const KEngine *d = pl->desc;
    void *st = calloc(1, dsp->state_size + 16), *mem = 0;
    const size_t ms = dsp->mem_size ? dsp->mem_size(FS) : 0;
    int32_t in[BLK], out[BLK];
    int k, i, pos;
    double si = 0, so = 0, sd = 0, stl = 0;
    long nin = 0, ntl = 0;
    if (ms) mem = calloc(1, ms + 16);
    dsp->init(st, mem, FS);
    for (k = 0; k < d->nparams; k++) dsp->set_param(st, (unsigned)k, fx_scale(&d->edit[k], k == pi ? (which ? d->edit[k].max : d->edit[k].min) : d->edit[k].def));
    memset(r, 0, sizeof *r);
    for (pos = 0; pos + BLK <= fx_n; pos += BLK) {
        double t0;
        memcpy(in, fx_in + pos, sizeof in);
        t0 = tm ? now_us() : 0;
        dsp->process(st, in, out, BLK);
        if (tm) tm_add(tm, now_us() - t0);
        for (i = 0; i < BLK; i++) {
            const double o = out[i] / 32768.0, x = in[i] / 32768.0;
            if (fabs(o) > r->peak_out) r->peak_out = fabs(o);
            if (llabs(out[i]) > (1 << 20)) r->nover++;
            if (pos + i < (int)SEC(0.6)) { si += x * x; so += o * o; sd += (o - x) * (o - x); nin++; }
            else if (pos + i >= fx_n - (int)SEC(0.1)) { stl += o * o; ntl++; }
            if (capture) { const float c = (float)(o > 1 ? 1 : o < -1 ? -1 : o); cap_add(c, c); }
        }
    }
    r->rms_in = sqrt(si / (double)(nin ? nin : 1)); r->rms_out = sqrt(so / (double)(nin ? nin : 1));
    r->rms_diff = sqrt(sd / (double)(nin ? nin : 1)); r->rms_tail = sqrt(stl / (double)(ntl ? ntl : 1));
    free(st); free(mem);
}

/* ---- WAV and PNG ---- */
static int write_wav(const char *path, const float *x, size_t n, int chan)
{
    FILE *f = fopen(path, "wb");
    size_t i;
    uint32_t bytes = (uint32_t)(n * 2), v;
    if (!f) return 0;
#define W32(a) do { v = (a); fputc((int)(v & 255), f); fputc((int)(v >> 8 & 255), f); fputc((int)(v >> 16 & 255), f); fputc((int)(v >> 24 & 255), f); } while (0)
#define W16(a) do { v = (a); fputc((int)(v & 255), f); fputc((int)(v >> 8 & 255), f); } while (0)
    fwrite("RIFF", 1, 4, f); W32(36 + bytes); fwrite("WAVEfmt ", 1, 8, f); W32(16); W16(1); W16((uint32_t)chan); W32(FS); W32(FS * (uint32_t)chan * 2); W16((uint32_t)chan * 2); W16(16);
    fwrite("data", 1, 4, f); W32(bytes);
    for (i = 0; i < n; i++) { const double s = x[i] > 1.f ? 1. : x[i] < -1.f ? -1. : x[i]; W16((uint32_t)(uint16_t)(int16_t)lrint(s * 32767.0)); }
    fclose(f);
    return 1;
}
static uint32_t crc_tab[256];
static uint32_t crc_upd(uint32_t c, const uint8_t *p, size_t n) { while (n--) c = crc_tab[(c ^ *p++) & 255u] ^ (c >> 8); return c; }
static void be32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static void chunk(FILE *f, const char *type, const uint8_t *d, size_t n)
{
    uint8_t h[8], t[4]; uint32_t c;
    be32(h, (uint32_t)n); memcpy(h + 4, type, 4); memcpy(t, type, 4);
    fwrite(h, 1, 8, f);
    c = crc_upd(0xFFFFFFFFu, t, 4);
    if (n) { fwrite(d, 1, n, f); c = crc_upd(c, d, n); }
    be32(h, ~c); fwrite(h, 1, 4, f);
}
static int write_png(const char *path, const GCanvas *cv)   /* stored (uncompressed) deflate blocks: no zlib (as tools/ui_shots.c) */
{
    const size_t rowb = 1 + (size_t)cv->pw * 3, raw = rowb * (size_t)cv->ph, nblk = (raw + 65534) / 65535, zn = 2 + raw + 5 * nblk + 4;
    size_t i, o = 0, left;
    uint8_t *img = malloc(raw), *z = malloc(zn), ihdr[13];
    uint32_t a = 1, b = 0, c, n, k;
    FILE *f;
    int x, y;
    if (!img || !z) { free(img); free(z); return 0; }
    for (n = 0; n < 256; n++) { c = n; for (k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1; crc_tab[n] = c; }
    for (y = 0; y < cv->ph; y++) {
        uint8_t *r = img + rowb * (size_t)y;
        r[0] = 0;
        for (x = 0; x < cv->pw; x++) { const uint32_t p = GPIX_RGB(cv->px[y * cv->pw + x]); r[1 + 3 * x] = (uint8_t)(p >> 16); r[2 + 3 * x] = (uint8_t)(p >> 8); r[3 + 3 * x] = (uint8_t)p; }
    }
    for (i = 0; i < raw; i++) { a = (a + img[i]) % 65521u; b = (b + a) % 65521u; }
    z[o++] = 0x78; z[o++] = 0x01;
    for (i = 0, left = raw; left;) {
        const size_t m = left > 65535 ? 65535 : left;
        z[o++] = left == m; z[o++] = (uint8_t)m; z[o++] = (uint8_t)(m >> 8); z[o++] = (uint8_t)~m; z[o++] = (uint8_t)(~m >> 8);
        memcpy(z + o, img + i, m); o += m; i += m; left -= m;
    }
    be32(z + o, (b << 16) | a); o += 4;
    be32(ihdr, (uint32_t)cv->pw); be32(ihdr + 4, (uint32_t)cv->ph); ihdr[8] = 8; ihdr[9] = 2; ihdr[10] = ihdr[11] = ihdr[12] = 0;
    f = fopen(path, "wb");
    if (!f) { free(img); free(z); return 0; }
    fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
    chunk(f, "IHDR", ihdr, 13); chunk(f, "IDAT", z, o); chunk(f, "IEND", 0, 0);
    fclose(f); free(img); free(z);
    return 1;
}

static char SHOTS[40][300];
static int nshots;
static int shots_web;   /* --web: the web app's 640 x 360 too */
static void take_shots(const char *dir, const KPlugin *pl, int is_fx, int idx, const char *uid)
{
    static const char *const PROF[3] = {"fm1", "zero", "web"};   /* the FM-1's 240 x 240, one wide one (320 x 170); the web's (--web) */
    const KEngine *d = pl->desc;
    int pi, pg;
    for (pi = 0; pi < 2 + shots_web; pi++) {
        static const KPage PAGES[3] = {K_PAGE_SOUND, K_PAGE_EDIT, K_PAGE_DRUM};
        const KProfile *p = k_profile_find(PROF[pi]);
        const int np = is_fx ? 1 : d->drum ? 3 : 2;
        if (!p || !ui_draw_init(p, 0)) { check("shots", ST_WARN, "the %s profile could not start", PROF[pi]); continue; }
        for (pg = 0; pg < np; pg++) {
            const KPage page = is_fx ? K_PAGE_FX : PAGES[pg];
            KApp *a = malloc(sizeof *a);
            KCursorVisual c = {0};
            char path[512];
            int k;
            if (!a) break;
            k_init(a); k_set_shown(a, p->shown); k_set_layout(a, k_profile_layout(p));
            if (is_fx) {
                a->params[0][K_PAGE_FX][0] = (KVal)idx;
                for (k = 0; k < d->nparams; k++) a->params[0][K_PAGE_FX][k_fx_store_param(0, k)] = d->edit[k].def;
            } else {
                const int tr = page == K_PAGE_DRUM ? 1 : 0;
                a->sound[tr] = idx;
                for (k = 0; k < d->nparams; k++) a->params[tr][K_PAGE_SOUND][4 + k] = d->edit[k].def;
                a->track = tr;
                if (page == K_PAGE_EDIT && d->page2 >= d->nparams) continue;   /* no EDIT page: it has no second half */
            }
            if (k_page_folded(a, page)) { free(a); continue; }
            k_open_page(a, page);
            ui_draw(a, &c, 5000); ui_draw(a, &c, 5016);
            snprintf(path, sizeof path, "%s/%s_%s_%s.png", dir, uid, PROF[pi], page == K_PAGE_EDIT ? "edit" : page == K_PAGE_DRUM ? "drum" : page == K_PAGE_FX ? "fx" : "sound");
            if (write_png(path, ui_draw_canvas())) { if (nshots < 40) snprintf(SHOTS[nshots++], sizeof SHOTS[0], "%s", path); }
            else check("shots", ST_WARN, "could not write %s", path);
            free(a);
        }
        ui_draw_shutdown();
    }
    say("  %d screenshots in %s\n", nshots, dir);
}

/* ---- static hints on the source (heuristic: a scan of the text, not a compiler) ---- */
typedef struct { int line; char msg[200]; } Hint;
static Hint HINT[64];
static int nhint;
static void hint(int line, const char *fmt, ...)
{
    va_list ap;
    if (nhint >= 64) return;
    HINT[nhint].line = line;
    va_start(ap, fmt);
    vsnprintf(HINT[nhint].msg, sizeof HINT[0].msg, fmt, ap);
    va_end(ap);
    nhint++;
}
static int is_id(int c) { return isalnum(c) || c == '_'; }
static int word_at(const char *s, size_t i, const char *w)   /* the whole word w at s[i] */
{
    const size_t n = strlen(w);
    return !strncmp(s + i, w, n) && !is_id((unsigned char)s[i + n]) && (i == 0 || !is_id((unsigned char)s[i - 1]));
}
static int has_sub(const char *s, size_t n, const char *w)
{
    const size_t m = strlen(w);
    size_t i;
    for (i = 0; i + m <= n; i++) if (!strncmp(s + i, w, m)) return 1;
    return 0;
}
static int pow2_literal(const char *s, size_t i)   /* a number after an operator that is a power of two (a shift or a mask) */
{
    unsigned long v;
    char *end;
    while (s[i] == ' ' || s[i] == '\t') i++;
    if (!isdigit((unsigned char)s[i])) return 0;
    v = strtoul(s + i, &end, 0);
    if (*end == '.' ) return 0;
    return v && !(v & (v - 1));
}
static void scan_source(const char *path)
{
    FILE *f = fopen(path, "rb");
    long len;
    char *s, *c;
    size_t i, n, k;
    int line = 1, has_need_float, float_seen = 0, div_seen = 0, mem_seen = 0, io_seen = 0;
    if (!f) { check("src", ST_WARN, "cannot read the source %s", path); return; }
    fseek(f, 0, SEEK_END); len = ftell(f); fseek(f, 0, SEEK_SET);
    s = malloc((size_t)len + 1);
    if (!s || fread(s, 1, (size_t)len, f) != (size_t)len) { fclose(f); free(s); return; }
    fclose(f);
    s[len] = 0; n = (size_t)len;
    c = malloc(n + 1);
    memcpy(c, s, n + 1);
    for (i = 0; i < n; i++) {   /* comments and strings blanked, lines kept */
        if (c[i] == '/' && c[i + 1] == '/') while (i < n && c[i] != '\n') c[i++] = ' ';
        else if (c[i] == '/' && c[i + 1] == '*') { c[i] = c[i + 1] = ' '; i += 2; while (i < n && !(c[i] == '*' && c[i + 1] == '/')) { if (c[i] != '\n') c[i] = ' '; i++; } if (i < n) c[i] = c[i + 1] = ' '; i++; }
        else if (c[i] == '"' || c[i] == '\'') { const char q = c[i++]; while (i < n && c[i] != q && c[i] != '\n') { if (c[i] == '\\') c[i++] = ' '; if (i < n && c[i] != '\n') c[i] = ' '; i++; } }
    }
    has_need_float = strstr(c, "K_NEED_FLOAT") != 0;
    static const char *const MATHF[] = {"sin", "cos", "tan", "sqrt", "pow", "exp", "log", "log2", "floor", "ceil", "fabs", "fmod", "tanh", "atan", "atan2", "sinf", "cosf", "sqrtf", "powf", "expf", "logf", "fabsf", "tanhf", 0};
    static const char *const MEM[] = {"malloc", "calloc", "realloc", "free", "alloca", "strdup", 0};
    static const char *const IO[] = {"printf", "fprintf", "sprintf", "snprintf", "puts", "putchar", "fopen", "fread", "fwrite", "fclose", "scanf", "perror", "stdout", "stderr", 0};
    for (i = 0, line = 1; i < n; i++) {
        if (c[i] == '\n') { line++; continue; }
        if (is_id((unsigned char)c[i]) && (i == 0 || !is_id((unsigned char)c[i - 1]))) {
            if (word_at(c, i, "float") || word_at(c, i, "double")) { if (!has_need_float && float_seen++ < 4) hint(line, "float / double used without K_NEED_FLOAT in the record: a device with no FPU (the FM-1) will refuse it, or run it very slowly"); }
            for (k = 0; MATHF[k]; k++) {
                const size_t m = strlen(MATHF[k]);
                if (word_at(c, i, MATHF[k])) { size_t j = i + m; while (c[j] == ' ') j++; if (c[j] == '(' && !has_need_float && float_seen++ < 4) hint(line, "%s() is a floating-point library call (no K_NEED_FLOAT declared)", MATHF[k]); }
            }
            for (k = 0; MEM[k]; k++) if (word_at(c, i, MEM[k]) && mem_seen++ < 4) hint(line, "%s: a plugin keeps no heap (its state is in its voice and its own static data; the host allocates)", MEM[k]);
            for (k = 0; IO[k]; k++) if (word_at(c, i, IO[k]) && io_seen++ < 4) hint(line, "%s: stdio has no place in a plugin (the FM-1 has no stdio; never in the audio path)", IO[k]);
            if (isdigit((unsigned char)c[i])) { /* a number: handled below */ }
        }
        if (isdigit((unsigned char)c[i]) && (i == 0 || !is_id((unsigned char)c[i - 1]))) {   /* a float literal: 1.5, .5f, 2e3 */
            size_t j = i;
            int fl = 0;
            if (c[j] == '0' && (c[j + 1] == 'x' || c[j + 1] == 'X')) { j += 2; while (isxdigit((unsigned char)c[j])) j++; i = j - 1; continue; }
            while (isdigit((unsigned char)c[j])) j++;
            if (c[j] == '.' && c[j + 1] != '.') { fl = 1; j++; while (isdigit((unsigned char)c[j])) j++; }
            if ((c[j] == 'e' || c[j] == 'E') && (isdigit((unsigned char)c[j + 1]) || ((c[j + 1] == '-' || c[j + 1] == '+') && isdigit((unsigned char)c[j + 2])))) { fl = 1; j++; if (c[j] == '-' || c[j] == '+') j++; while (isdigit((unsigned char)c[j])) j++; }
            if (fl && !has_need_float && float_seen++ < 4) hint(line, "a floating-point literal (no K_NEED_FLOAT declared)");
            i = j - 1;
        }
    }
    /* division and modulo inside the audio functions (render, process, block, post, amp) */
    for (i = 0, line = 1; i < n; i++) {
        if (c[i] == '\n') line++;
        if (is_id((unsigned char)c[i]) && (i == 0 || !is_id((unsigned char)c[i - 1]))) {
            size_t j = i, b;
            int depth, bl;
            while (is_id((unsigned char)c[j])) j++;
            if (j - i > 3 && (has_sub(c + i, j - i, "render") || has_sub(c + i, j - i, "process") || has_sub(c + i, j - i, "_block") || has_sub(c + i, j - i, "_post") || has_sub(c + i, j - i, "_amp"))) {
                size_t p = j;
                while (c[p] == ' ') p++;
                if (c[p] == '(') {   /* a definition: ( ... ) then { */
                    depth = 1; p++;
                    while (p < n && depth) { if (c[p] == '(') depth++; else if (c[p] == ')') depth--; p++; }
                    while (p < n && (c[p] == ' ' || c[p] == '\n' || c[p] == '\t')) p++;
                    if (c[p] == '{') {
                        bl = 1; b = p + 1;
                        { int ln = line; size_t q;
                          for (q = i; q < b; q++) if (c[q] == '\n') ln++;
                          for (; b < n && bl; b++) {
                              if (c[b] == '\n') ln++;
                              else if (c[b] == '{') bl++;
                              else if (c[b] == '}') bl--;
                              else if ((c[b] == '/' || c[b] == '%') && c[b + 1] != '=' && !pow2_literal(c, b + 1) && div_seen++ < 6)
                                  hint(ln, "'%c' in %.*s(): a divide is slow on the FM-1 (no hardware divider) unless it is by a power of two; use a shift or a reciprocal table", c[b], (int)(j - i), c + i);
                          } }
                        i = b - 1;
                        continue;
                    }
                }
            }
            i = j - 1;
        }
    }
    free(s); free(c);
    if (!nhint) check("src", ST_PASS, "no hint raised by the text scan of %s (heuristic)", path);
    else check("src", ST_WARN, "%d hint(s) from the text scan of %s (heuristic: read them, they may be wrong)", nhint, path);
}

/* ---- JSON ---- */
static FILE *jf;
static int jc[16], jd;
static void jsep(void) { if (jc[jd]++) fputc(',', jf); }
static void jstr(const char *s) { fputc('"', jf); for (; s && *s; s++) { if (*s == '"' || *s == '\\') { fputc('\\', jf); fputc(*s, jf); } else if (*s == '\n') fputs("\\n", jf); else if ((unsigned char)*s < 32 || (unsigned char)*s > 126) fputc('?', jf); else fputc(*s, jf); } fputc('"', jf); }
static void jkey(const char *k) { jsep(); jstr(k); fputc(':', jf); }
static void jopen(char b) { fputc(b, jf); jc[++jd] = 0; }
static void jclose(char b) { jd--; fputc(b, jf); }
/* a keyed value */
static void kv_s(const char *k, const char *v) { jkey(k); jstr(v); }
static void kv_n(const char *k, double v) { jkey(k); if (isfinite(v)) fprintf(jf, "%.6g", v); else fputs("null", jf); }
static void kv_i(const char *k, long v) { jkey(k); fprintf(jf, "%ld", v); }
static void kv_b(const char *k, int v) { jkey(k); fputs(v ? "true" : "false", jf); }
static void kv_open(const char *k, char b) { jkey(k); jopen(b); }
static void el_open(char b) { jsep(); jopen(b); }

/* ---- the description ---- */
static const char *FMT[] = {"int", "pct", "bipolar pct", "time", "lfo hz", "cutoff", "db", "semitones", "enum", "bpm", "note", "on/off", "octave", "steps",
                            "midi note", "link", "center", "fx semitones", "fader", "color", "fx type", "fx division"};
static const char *fmtname(int f) { return f >= 0 && f < (int)(sizeof FMT / sizeof *FMT) ? FMT[f] : "?"; }
static const char *kindname(int k) { return k == K_PLUG_SYNTH ? "synth" : k == K_PLUG_DRUM ? "drum" : k == K_PLUG_EFFECT ? "effect" : "unknown"; }
static const char *needsname(unsigned n, char *b, size_t m) { b[0] = 0; if (n & K_NEED_FLOAT) snprintf(b, m, "float (K_NEED_FLOAT)"); else snprintf(b, m, "nothing (integers only)"); return b; }

static void describe(const KPlugin *p, const char *path)
{
    const KEngine *d = p->desc;
    char nb[64];
    int i;
    say("\nPlugin %s\n", path);
    say("  id        '%c%c%c%c'   name %s   version %u   kind %s%s\n", (int)(d->uid >> 24 & 255), (int)(d->uid >> 16 & 255), (int)(d->uid >> 8 & 255), (int)(d->uid & 255), d->name, p->version, kindname(p->kind), d->drum ? " (a drum: lanes)" : "");
    say("  declares  fs %u (0 = any)   ram %u bytes   cost %u us/voice/32 samples (FM-1)   needs %s\n", p->fs, p->ram, p->cost, needsname(p->needs, nb, sizeof nb));
    say("  pages     %s %s %s   (EDIT starts at parameter %d)   macros ", d->page_title[0] ? d->page_title[0] : "", d->page_title[1] ? d->page_title[1] : "", d->page_title[2] ? d->page_title[2] : "", d->page2);
    for (i = 0; i < 4; i++) say("%s%s", i ? ", " : "", d->macro[i] < d->nparams ? d->edit[d->macro[i]].label : "?");
    say("\n  screens   %s\n", p->ext ? "its own layouts / pictures (KPluginExt)" : "the vanilla view");
    say("  parameters (%d):\n", d->nparams);
    for (i = 0; i < d->nparams; i++) say("    %2d  %-6s %-12s %6d .. %-6d default %-6d%s%s\n", i, d->edit[i].label, fmtname(d->edit[i].fmt), d->edit[i].min, d->edit[i].max, d->edit[i].def, d->edit[i].unit ? " unit " : "", d->edit[i].unit ? d->edit[i].unit : "");
}

int main(int argc, char **argv)
{
    const char *path = 0, *wav = 0, *shots = 0, *json = 0, *src = 0;
    int desktop_only = 0, i, r, ok_any = 0, idx = -1, is_fx = 0, drumlike = 0, a4_found = 0, fx_type = 0;
    void *h = 0;
    const KPlugin *entry_rec = 0;
    KPlugin rec;
    double a4 = 0, cents = 0;
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--wav") && i + 1 < argc) wav = argv[++i];
        else if (!strcmp(argv[i], "--shots") && i + 1 < argc) shots = argv[++i];
        else if (!strcmp(argv[i], "--json") && i + 1 < argc) json = argv[++i];
        else if (!strcmp(argv[i], "--src") && i + 1 < argc) src = argv[++i];
        else if (!strcmp(argv[i], "--desktop-only")) desktop_only = 1;
        else if (!strcmp(argv[i], "--quiet")) quiet = 1;
        else if (!strcmp(argv[i], "--web")) shots_web = 1;
        else if (argv[i][0] != '-' && !path) path = argv[i];
        else { fprintf(stderr, "usage: fune-plugin-check plugin.so|.dylib [--wav out.wav] [--shots dir] [--json out.json] [--src file.c] [--desktop-only] [--quiet] [--web]\n"); return 2; }
    }
    if (!path) { fprintf(stderr, "usage: fune-plugin-check plugin.so|.dylib [--wav out.wav] [--shots dir] [--json out.json] [--src file.c] [--desktop-only] [--quiet] [--web]\n"); return 2; }

    /* 1. load it as a host does */
    h = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!h) { const char *e = dlerror(); check("load", ST_FAIL, "%s (%s)", refusal(-100), e ? e : "?"); }
    else {
        const KPlugin *(*entry)(void);
        *(void **)&entry = dlsym(h, "kreisel_plugin");
        if (!entry) check("load", ST_FAIL, "%s", refusal(-101));
        else {
            entry_rec = entry();
            if (!entry_rec) check("load", ST_FAIL, "%s", refusal(K_PLUG_E_NULL));
            else check("load", ST_PASS, "the library opens and exports kreisel_plugin()");
        }
    }
    memset(&rec, 0, sizeof rec);
    if (entry_rec && entry_rec->size >= K_PLUGIN_SIZE_1) memcpy(&rec, entry_rec, entry_rec->size < sizeof rec ? entry_rec->size : sizeof rec);
    if (entry_rec && rec.desc) {
        /* guard the description against a record that will be refused for its parameter count */
        KPlugin safe = rec;
        (void)safe;
        if (rec.abi == K_PLUGIN_ABI) {
            if (rec.desc->nparams <= K_ENGINE_PARAMS) describe(&rec, path);
            else say("\nPlugin %s\n  nparams is %d (the most is %d): not described\n", path, rec.desc->nparams, K_ENGINE_PARAMS);
        }
    }
    is_fx = rec.kind == K_PLUG_EFFECT;

    for (r = 0; r < 2 && entry_rec; r++) {
        RoomResult *rr = &RES[r];
        const KDeviceCaps *caps = &ROOMS[r].caps;
        int code;
        k_plugin_reset();
        k_plugin_set_caps(caps);
        code = k_plugin_register(entry_rec);
        rr->reg = code >= 0;
        rr->code = code >= 0 ? 0 : code;
        rr->fits = entry_rec->size >= K_PLUGIN_SIZE_1 && rec.desc ? k_plugin_fits(&rec, caps, 0) : 0;
        if (code < 0) {
            char b[300];
            const char *more = code == K_PLUG_E_DESC ? desc_why(&rec, b, sizeof b) : "";
            snprintf(rr->why, sizeof rr->why, "%s", more);
            check(r ? "room.desktop" : "room.fm1", r || !desktop_only ? ST_FAIL : ST_WARN, "refused by the %s's room (code %d)%s%s. %s", ROOMS[r].name, code, more[0] ? ": " : "", more, refusal(code));
        } else check(r ? "room.desktop" : "room.fm1", ST_PASS, "accepted by the %s's room (fs %u, ram %u, cost %u, voices %u, float %s)", ROOMS[r].name, caps->fs, caps->ram, caps->cost, caps->voices, caps->has & K_NEED_FLOAT ? "yes" : "no");
        if (code >= 0) { ok_any = 1; if (r == 1) { idx = code; } }
    }
    for (r = 0; r < 2; r++) say("  %-8s %s\n", ROOMS[r].name, RES[r].reg ? "accepted" : "REFUSED");
    for (i = 0; i < nchk; i++) if (CHK[i].st == ST_FAIL && !strncmp(CHK[i].id, "room", 4)) say("    %s\n", CHK[i].msg);

    /* the declared numbers' own sense */
    if (rec.desc && ok_any) {
        if (!rec.cost && !is_fx) check("declared.cost", ST_WARN, "cost is 0 (not said): the installer cannot check the plugin's time against a device's budget. Declare the microseconds one voice takes for 32 samples on the FM-1.");
        else check("declared.cost", ST_PASS, "cost %u", rec.cost);
        if (is_fx && rec.dsp) {
            const KEffectDSP *e = rec.dsp;
            const size_t need = e->state_size + (e->mem_size ? e->mem_size(FS) : 0);
            if (need > rec.ram) check("declared.ram", ST_WARN, "the effect's state_size + mem_size is %zu bytes, more than the declared ram (%u): declare what it keeps", need, rec.ram);
            else check("declared.ram", ST_PASS, "declared ram %u covers state_size + mem_size (%zu)", rec.ram, need);
        } else check("declared.ram", ST_INFO, "ram %u bytes declared (the tool cannot measure a synth's own state)", rec.ram);
    }

    /* the rest needs it registered in the desktop's room (the widest) or the FM-1's */
    if (ok_any && rec.desc) {
        const KDeviceCaps *use = RES[1].reg ? &ROOMS[1].caps : &ROOMS[0].caps;
        k_plugin_reset();
        k_plugin_set_caps(use);
        idx = k_plugin_register(entry_rec);
        if (is_fx) { fx_type = idx; }
        drumlike = !is_fx && rec.desc->drum;
        drum_synth = drumlike;
        capturing = wav != 0;
        if (!is_fx) {
            const KPlugin *pl;
            say("\nPlaying (a synth: %s; at the defaults, then each parameter at its minimum and maximum)\n", drumlike ? "the lanes' notes" : "notes 36 48 60 69 84 96");
            pick_notes(idx, drumlike);
            pl = k_plugin_at(idx);
            (void)pl;
            synth_default(idx);
            capturing = 0;
            if (!drumlike) { a4 = pitch_a4(idx, &a4_found); if (a4_found) cents = 1200.0 * log2(a4 / 440.0); }
            synth_extremes(idx);
            synth_timing(idx);
            {   /* each number, and the verdicts */
                const double rms = st_rms(&DEF_HELD), dc = st_dc(&DEF_HELD);
                const double frac_full = DEF_HELD.n ? (double)DEF_HELD.nfull / (double)DEF_HELD.n : 0;
                int silent_notes = 0, k, silent_ext = 0;
                for (k = 0; k < nnr; k++) { say("  note %3d  peak %.4f  rms %.4f%s\n", NR[k].note, NR[k].peak, NR[k].rms, NR[k].silent ? "  SILENT" : ""); silent_notes += NR[k].silent; }
                say("  all held: peak %.4f  rms %.4f (%.1f dBFS)  dc %+.5f  samples at full scale %.2f%%\n", DEF_HELD.peak, rms, rms > 0 ? 20 * log10(rms) : -999.0, dc, 100 * frac_full);
                if (DEF_HELD.nonfinite || DEF_TAIL.nonfinite || ext_nonfinite) check("play.finite", ST_FAIL, "non-finite output (NaN or infinity): %ld at the defaults, %d with parameters at their ends", (long)(DEF_HELD.nonfinite + DEF_TAIL.nonfinite), ext_nonfinite);
                else check("play.finite", ST_PASS, "every output sample is finite");
                if (rms < 1e-4 || silent_notes == nnr) check("play.silence", ST_FAIL, "nothing comes out: at the defaults the rms of the held notes is %.6f (under -80 dBFS). Does render() add into out[], is the level up, is the envelope open?", rms);
                else if (silent_notes) check("play.silence", ST_WARN, "%d of %d test notes are silent at the defaults (the rest sound): is part of the range dead?", silent_notes, nnr);
                else check("play.silence", ST_PASS, "every test note sounds (rms %.4f, peak %.4f)", rms, DEF_HELD.peak);
                if (frac_full >= 0.10) check("play.saturation", ST_FAIL, "stuck at full scale: %.1f%% of the held samples are at +-1.0 (the host clips them). Lower the level.", 100 * frac_full);
                else if (DEF_HELD.nfull) check("play.saturation", ST_WARN, "%ld samples reach full scale at the defaults (%.2f%%): the host clips them", DEF_HELD.nfull, 100 * frac_full);
                else check("play.saturation", ST_PASS, "no sample reaches full scale (peak %.4f)", DEF_HELD.peak);
                if (fabs(dc) > 0.1) check("play.dc", ST_FAIL, "a large DC offset: mean %+.4f of full scale. It eats headroom and thumps on note on and off.", dc);
                else if (fabs(dc) > 0.02) check("play.dc", ST_WARN, "a DC offset: mean %+.4f of full scale (partial cycles of low notes can add a little)", dc);
                else check("play.dc", ST_PASS, "DC offset %+.5f of full scale", dc);
                if (hung_notes) check("play.release", ST_WARN, "%d test note(s) still sound strongly 0.5 s after the release (the last 0.1 s is %.0f%% of the held rms): a hung voice, or a long tail?", hung_notes, 100 * tail_ratio_max);
                else check("play.release", ST_PASS, "the notes let go (the last 0.1 s after the release is at most %.1f%% of the held rms)", 100 * tail_ratio_max);
                for (k = 0; k < next; k++) silent_ext += EXT[k].silent;
                say("  parameters at their ends: %d runs, %d silent, %d non-finite samples\n", next, silent_ext, ext_nonfinite);
                if (silent_ext == next && next) check("play.extremes", ST_WARN, "every run with a parameter at its end is silent");
                else check("play.extremes", ST_PASS, "%d runs with a parameter at its minimum or maximum, %d silent (a silent end, such as a level at 0, may be right)", next, silent_ext);
                if (!drumlike) {
                    if (!a4_found) { check("pitch.a4", ST_INFO, "no clear pitch for A4 (fewer than four rising zero crossings: noise, or a sound with strong overtones)"); say("  A4: no clear pitch\n"); }
                    else if (fabs(cents) > 100) { check("pitch.a4", ST_WARN, "A4 measures %.1f Hz (%+.0f cents from 440 Hz) by zero crossings. Right for a sine; an octave or fifth off may be the overtones. Is the pitch from m->inc / m->pitch16?", a4, cents); say("  A4: %.1f Hz (%+.0f cents)\n", a4, cents); }
                    else { check("pitch.a4", ST_PASS, "A4 measures %.2f Hz (%+.1f cents from 440 Hz, by zero crossings)", a4, cents); say("  A4: %.2f Hz (%+.1f cents)\n", a4, cents); }
                }
                say("  time per %d-sample block on THIS machine, the host's whole path (%s build, not the FM-1):\n", BLK, KCHECK_BUILD);
                say("    idle        min %.2f  mean %.2f  max %.2f us\n    1 voice     min %.2f  mean %.2f  max %.2f us\n    %d voices    min %.2f  mean %.2f  max %.2f us\n", T_IDLE.min, tm_mean(&T_IDLE), T_IDLE.max, T_ONE.min, tm_mean(&T_ONE), T_ONE.max, K_AUDIO_VOICES, T_POLY.min, tm_mean(&T_POLY), T_POLY.max);
                check("timing", ST_INFO, "this machine, per %d-sample block: 1 voice mean %.2f us, %d voices mean %.2f us (idle %.2f): not the FM-1's time", BLK, tm_mean(&T_ONE), K_AUDIO_VOICES, tm_mean(&T_POLY), tm_mean(&T_IDLE));
            }
        } else {
            const KPlugin *pl = k_effect_at(k_effect_find(rec.desc->uid));
            int pi, w, k;
            double worst = 0;
            long over = 0, tailbad = 0;
            say("\nPlaying (an effect: 0.6 s of a 220 Hz sine with noise, then 0.4 s of silence; at the defaults, then each parameter at its ends)\n");
            fx_signal();
            capchan = 1;
            fx_run(pl, -1, 0, &FXR, 0, 1);
            capturing = 0;
            tm_clear(&T_FX);
            fx_run(pl, -1, 0, &FXR, 0, 0);   /* (warm) */
            fx_run(pl, -1, 0, &FXR, &T_FX, 0);
            for (pi = 0; pi < rec.desc->nparams; pi++) {
                if (rec.desc->edit[pi].min == rec.desc->edit[pi].max) continue;
                for (w = 0; w < 2; w++) {
                    FxRes x;
                    fx_run(pl, pi, w, &x, 0, 0);
                    FXE[nfxe++] = (ExtRes){pi, w, x.peak_out, x.rms_out, 0, x.rms_out < 1e-5};
                    over += x.nover;
                    if (x.rms_tail > 0.5 * x.rms_in) tailbad++;
                    if (x.peak_out > worst) worst = x.peak_out;
                }
            }
            (void)k;
            say("  default: input rms %.4f, output rms %.4f (%.1f dBFS), peak %.4f; changed by %.4f rms; last 0.1 s rms %.5f\n", FXR.rms_in, FXR.rms_out, FXR.rms_out > 0 ? 20 * log10(FXR.rms_out) : -999.0, FXR.peak_out, FXR.rms_diff, FXR.rms_tail);
            say("  parameters at their ends: %d runs, worst peak %.3f, %ld samples far over range\n", nfxe, worst, over + FXR.nover);
            if (FXR.rms_out < 1e-5) check("play.silence", ST_FAIL, "nothing comes out: the rms of the output is %.7f (the input's is %.4f). Does process() write out[]?", FXR.rms_out, FXR.rms_in);
            else check("play.silence", ST_PASS, "the effect passes sound (output rms %.4f)", FXR.rms_out);
            if (FXR.nover + over > 0 || FXR.peak_out > 32.0) check("play.runaway", ST_FAIL, "runaway output: %ld samples beyond +-32 x full scale (Q15 with headroom ends there); worst peak %.1f x full scale", FXR.nover + over, worst > FXR.peak_out ? worst : FXR.peak_out);
            else if (FXR.rms_tail > 0.5 * FXR.rms_in || tailbad) check("play.runaway", ST_FAIL, "the output is still as loud as the input 0.3 s after the input stopped (rms %.4f): feedback that grows", FXR.rms_tail);
            else check("play.runaway", ST_PASS, "no runaway: the output stays in range and dies away after the input stops");
            if (FXR.peak_out > 1.0) check("play.saturation", ST_WARN, "the output peaks at %.2f x full scale at the defaults: the host's insert clips beyond 1.0", FXR.peak_out);
            else check("play.saturation", ST_PASS, "output peak %.4f of full scale", FXR.peak_out);
            if (FXR.rms_diff < 1e-6) check("play.effect", ST_WARN, "the output equals the input at the defaults: it may do nothing until a parameter moves");
            else check("play.effect", ST_PASS, "it changes the signal at the defaults (difference rms %.4f)", FXR.rms_diff);
            check("play.finite", ST_PASS, "integer path: no float output to check");
            say("  time per %d-sample block on THIS machine (%s build, not the FM-1): min %.2f  mean %.2f  max %.2f us\n", BLK, KCHECK_BUILD, T_FX.min, tm_mean(&T_FX), T_FX.max);
            check("timing", ST_INFO, "this machine, per %d-sample block: mean %.2f us (min %.2f, max %.2f): not the FM-1's time", BLK, tm_mean(&T_FX), T_FX.min, T_FX.max);
            (void)sat_rate; (void)fx_type;
        }
        capturing = 0;
        if (wav) {
            if (write_wav(wav, cap, capn, is_fx ? 1 : 2)) say("  WAV: %s (%zu frames)\n", wav, capn / (size_t)(is_fx ? 1 : 2));
            else check("wav", ST_WARN, "could not write %s", wav);
        }
        if (shots) {
            char mk[400];
            char uid[8];
            snprintf(mk, sizeof mk, "mkdir -p '%s'", shots);
            if (system(mk) != 0) check("shots", ST_WARN, "could not make %s", shots);
            snprintf(uid, sizeof uid, "%c%c%c%c", (int)(rec.desc->uid >> 24 & 255), (int)(rec.desc->uid >> 16 & 255), (int)(rec.desc->uid >> 8 & 255), (int)(rec.desc->uid & 255));
            take_shots(shots, k_plugin_at(0) ? &rec : &rec, is_fx, is_fx ? fx_type : idx, uid);
        }
    }
    if (src) scan_source(src);

    /* the verdict */
    {
        int nf = 0, nw = 0;
        say("\nChecks\n");
        for (i = 0; i < nchk; i++) {
            if (CHK[i].st == ST_FAIL) nf++;
            if (CHK[i].st == ST_WARN) nw++;
            say("  [%-4s] %-14s %s\n", ST_NAME[CHK[i].st], CHK[i].id, CHK[i].msg);
        }
        for (i = 0; i < nhint; i++) say("  src:%d: warning (heuristic): %s\n", HINT[i].line, HINT[i].msg);
        say("\n%s: %d failed, %d warning(s)\n", nf ? "FAIL" : "PASS", nf, nw);

        if (json) {
            jf = fopen(json, "w");
            if (!jf) { fprintf(stderr, "cannot write %s\n", json); return 2; }
            jopen('{');
            kv_s("tool", "fune-plugin-check"); kv_i("format", 1); kv_s("library", path); kv_b("pass", nf == 0);
            kv_i("failed", nf); kv_i("warnings", nw);
            if (entry_rec && rec.desc && rec.abi == K_PLUGIN_ABI && rec.desc->nparams <= K_ENGINE_PARAMS) {
                const KEngine *d = rec.desc;
                char b[8];
                snprintf(b, sizeof b, "%c%c%c%c", (int)(d->uid >> 24 & 255), (int)(d->uid >> 16 & 255), (int)(d->uid >> 8 & 255), (int)(d->uid & 255));
                kv_open("plugin", '{');
                kv_s("id", b); kv_s("name", d->name ? d->name : ""); kv_i("version", rec.version); kv_s("kind", kindname(rec.kind)); kv_b("drum", d->drum);
                kv_i("fs", rec.fs); kv_i("ram", rec.ram); kv_i("cost", rec.cost); kv_b("needs_float", rec.needs & K_NEED_FLOAT);
                kv_i("page2", d->page2);
                kv_open("page_titles", '['); for (i = 0; i < 3; i++) { jsep(); jstr(d->page_title[i] ? d->page_title[i] : ""); } jclose(']');
                kv_open("macros", '['); for (i = 0; i < 4; i++) { jsep(); jstr(d->macro[i] < d->nparams && d->edit[d->macro[i]].label ? d->edit[d->macro[i]].label : ""); } jclose(']');
                kv_b("own_screens", rec.ext != 0);
                kv_open("parameters", '[');
                for (i = 0; i < d->nparams; i++) { el_open('{'); kv_s("label", d->edit[i].label ? d->edit[i].label : ""); kv_s("format", fmtname(d->edit[i].fmt)); kv_i("min", d->edit[i].min); kv_i("max", d->edit[i].max); kv_i("default", d->edit[i].def); kv_s("unit", d->edit[i].unit ? d->edit[i].unit : ""); jclose('}'); }
                jclose(']');
                jclose('}');
            }
            kv_open("rooms", '[');
            for (r = 0; r < 2; r++) { el_open('{'); kv_s("name", ROOMS[r].name); kv_i("ram", ROOMS[r].caps.ram); kv_i("cost", ROOMS[r].caps.cost); kv_i("voices", ROOMS[r].caps.voices); kv_b("float", ROOMS[r].caps.has & K_NEED_FLOAT); kv_b("accepted", RES[r].reg); kv_i("code", RES[r].code); if (RES[r].code) kv_s("message", refusal(RES[r].code)); if (RES[r].why[0]) kv_s("detail", RES[r].why); jclose('}'); }
            jclose(']');
            if (ok_any && rec.desc) {
                kv_open("measure", '{');
                kv_s("note", "times are this machine's, never the FM-1's");
                if (!is_fx) {
                    kv_n("peak", DEF_HELD.peak); kv_n("rms", st_rms(&DEF_HELD)); kv_n("dc", st_dc(&DEF_HELD)); kv_n("full_scale_fraction", DEF_HELD.n ? (double)DEF_HELD.nfull / (double)DEF_HELD.n : 0);
                    kv_i("nonfinite", DEF_HELD.nonfinite + DEF_TAIL.nonfinite + ext_nonfinite);
                    if (!drumlike) { kv_b("a4_found", a4_found); kv_n("a4_hz", a4); kv_n("a4_cents", cents); }
                    kv_open("notes", '['); for (i = 0; i < nnr; i++) { el_open('{'); kv_i("note", NR[i].note); kv_n("peak", NR[i].peak); kv_n("rms", NR[i].rms); kv_b("silent", NR[i].silent); jclose('}'); } jclose(']');
                    kv_open("extremes", '[');
                    for (i = 0; i < next; i++) { el_open('{'); kv_s("parameter", rec.desc->edit[EXT[i].param].label); kv_s("at", EXT[i].which ? "max" : "min"); kv_n("peak", EXT[i].peak); kv_n("rms", EXT[i].rms); kv_b("silent", EXT[i].silent); jclose('}'); }
                    jclose(']');
                    kv_open("block_us", '{');
                    kv_open("idle", '{'); kv_n("min", T_IDLE.min); kv_n("mean", tm_mean(&T_IDLE)); kv_n("max", T_IDLE.max); jclose('}');
                    kv_open("one_voice", '{'); kv_n("min", T_ONE.min); kv_n("mean", tm_mean(&T_ONE)); kv_n("max", T_ONE.max); jclose('}');
                    kv_open("all_voices", '{'); kv_n("min", T_POLY.min); kv_n("mean", tm_mean(&T_POLY)); kv_n("max", T_POLY.max); kv_i("voices", K_AUDIO_VOICES); jclose('}');
                    jclose('}');
                } else {
                    kv_n("input_rms", FXR.rms_in); kv_n("output_rms", FXR.rms_out); kv_n("output_peak", FXR.peak_out); kv_n("difference_rms", FXR.rms_diff); kv_n("tail_rms", FXR.rms_tail);
                    kv_open("extremes", '[');
                    for (i = 0; i < nfxe; i++) { el_open('{'); kv_s("parameter", rec.desc->edit[FXE[i].param].label); kv_s("at", FXE[i].which ? "max" : "min"); kv_n("peak", FXE[i].peak); kv_n("rms", FXE[i].rms); kv_b("silent", FXE[i].silent); jclose('}'); }
                    jclose(']');
                    kv_open("block_us", '{'); kv_n("min", T_FX.min); kv_n("mean", tm_mean(&T_FX)); kv_n("max", T_FX.max); jclose('}');
                }
                kv_s("build", KCHECK_BUILD);
                jclose('}');
            }
            kv_open("checks", '[');
            for (i = 0; i < nchk; i++) { el_open('{'); kv_s("id", CHK[i].id); kv_s("status", CHK[i].st == ST_PASS ? "pass" : CHK[i].st == ST_WARN ? "warn" : CHK[i].st == ST_FAIL ? "fail" : "info"); kv_s("message", CHK[i].msg); jclose('}'); }
            jclose(']');
            kv_open("source_hints", '[');
            for (i = 0; i < nhint; i++) { el_open('{'); kv_i("line", HINT[i].line); kv_s("message", HINT[i].msg); kv_b("heuristic", 1); jclose('}'); }
            jclose(']');
            kv_open("screenshots", '['); for (i = 0; i < nshots; i++) { jsep(); jstr(SHOTS[i]); } jclose(']');
            jclose('}');
            fputc('\n', jf);
            fclose(jf);
            say("JSON: %s\n", json);
        }
        free(cap); free(fx_in);
        return nf ? 1 : 0;
    }
}
