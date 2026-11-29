/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* Live FX, the look (step 1; Fune's own design, nothing taken from elsewhere). Integers only.
 *  - the performance surface (FM-1, Zero): FX held, it rises from the bottom over the page. A row: SELECT's cap and the tools (FX +
 *    SELECT still opens them), the effects held by name, the rate, the tracks; the master's waveform as 32 bars, each the tracks'
 *    shares stacked in their colours, with the held effect drawn on it; a ruler of the steps; then the keys as they lie (as GLO's
 *    strip): the black keys the rates and the tracks, the white keys the sixteen effects as pictures.
 *  - the web's Live page: a big XY pad (x the depth, y the rate) over the output's spectrum and waveform scrolling, the effect's
 *    picture under each finger; a row of the sixteen effects as picture buttons. */
#include "draw_int.h"
#include "draw_livefx.h"
#include <string.h>

static const char *const RATE[LFX_RATES] = {"1/4", "1/8", "1/16", "1/32", "3"};
static const uint8_t RATE_BARS[LFX_RATES] = {8, 4, 2, 1, 3};   /* a rate's span in bars of the waveform (32 bars a bar of 4/4: 1/8 is 4) */
#define NAME_OF(k) k_live_name(k)
static int uses_rate(int k) { return k == LFX_SWEEP || k == LFX_REPEAT || k == LFX_ROLL || k == LFX_GATE || k == LFX_ECHO || k == LFX_DUCK; }
static int is_held(const KLiveView *v, int k) { return v->held[0] == k || v->held[1] == k; }
static int depth_of(const KLiveView *v, int k) { return v->held[0] == k ? v->depth[0] : v->held[1] == k ? v->depth[1] : 0; }

/* ------------------------------------------------------------------------------------------------- the pictures --- */
/* each on a 12 x 12 grid, scaled to the box; lines one grid unit thick (at least a pixel) */
static int PX, PY, PS, PT;
static uint32_t pic_under;   /* the face under a picture (Kick's ring is cut with it; th.bg unless fxpic() says) */
static int gx(int u) { return PX + (u * PS + 6) / 12; }
static int gy(int u) { return PY + (u * PS + 6) / 12; }
static void L(int x0, int y0, int x1, int y1, uint32_t c) { g_line(&cv, gx(x0), gy(y0), gx(x1), gy(y1), PT, c); }
static void B(int x, int y, int w, int h, uint32_t c) { g_fill(&cv, gx(x), gy(y), gx(x + w) - gx(x) > 0 ? gx(x + w) - gx(x) : 1, gy(y + h) - gy(y) > 0 ? gy(y + h) - gy(y) : 1, c); }
static void D(int x, int y, uint32_t c) { const int d = PT + (PS >= 20); g_fill(&cv, gx(x) - d / 2, gy(y) - d / 2, d, d, c); }   /* a dot */
static void disc(int cx, int cy, int r, int half, uint32_t c)   /* a filled disc (half: its lower half only), in pixels */
{
    int dy;
    for (dy = half ? 0 : -r; dy <= r; dy++) { const int hw = (int)g_isqrt((uint32_t)(r * r - dy * dy)); g_fill(&cv, cx - hw, cy + dy, 2 * hw + 1, 1, c); }
}
void lfx_pic(int k, int x, int y, int s, uint32_t col)
{
    PX = x; PY = y; PS = s; PT = s >= 20 ? s / 12 + 1 : 1;
    switch (k) {
    case LFX_LOW: L(1, 4, 6, 4, col); L(6, 4, 8, 6, col); L(8, 6, 10, 10, col); L(10, 10, 11, 11, col); break;   /* a low-pass: flat, then falling */
    case LFX_HIGH: L(1, 11, 2, 10, col); L(2, 10, 4, 6, col); L(4, 6, 6, 4, col); L(6, 4, 11, 4, col); break;
    case LFX_SWEEP:   /* a resonant peak, the arrows it moves on */
        L(1, 7, 4, 7, col); L(4, 7, 6, 2, col); L(6, 2, 7, 6, col); L(7, 6, 9, 9, col);
        L(2, 11, 10, 11, col); L(2, 11, 3, 10, col); L(10, 11, 9, 10, col); break;
    case LFX_REPEAT: B(1, 3, 2, 6, col); B(5, 3, 2, 6, col); B(9, 3, 2, 6, col); L(1, 11, 11, 11, col); break;   /* the same slice three times */
    case LFX_ROLL: B(1, 3, 1, 7, col); B(5, 3, 1, 7, col); B(8, 3, 1, 7, col); B(10, 3, 1, 7, col); B(11, 3, 1, 7, col); break;   /* hits closing in */
    case LFX_STOP: L(1, 2, 5, 3, col); L(5, 3, 8, 5, col); L(8, 5, 10, 8, col); L(10, 8, 11, 11, col); break;   /* the tape slowing: pitch falling */
    case LFX_GATE: L(1, 9, 1, 3, col); L(1, 3, 4, 3, col); L(4, 3, 4, 9, col); L(4, 9, 7, 9, col); L(7, 9, 7, 3, col); L(7, 3, 10, 3, col); L(10, 3, 10, 9, col); L(10, 9, 11, 9, col); break;
    case LFX_CRUSH: L(1, 11, 1, 8, col); L(1, 8, 4, 8, col); L(4, 8, 4, 5, col); L(4, 5, 7, 5, col); L(7, 5, 7, 2, col); L(7, 2, 11, 2, col); break;   /* stairs */
    case LFX_THROW: L(2, 1, 2, 11, col); L(2, 4, 11, 11, col); L(2, 11, 11, 11, col); D(5, 9, col); D(8, 10, col); break;   /* a hit, its long tail */
    case LFX_ECHO: L(2, 2, 2, 11, col); L(6, 5, 6, 11, col); L(10, 8, 10, 11, col); L(1, 11, 11, 11, col); break;   /* the hit and its repeats, fading */
    case LFX_DROP: { int i; for (i = 1; i < 12; i += PS >= 20 ? 3 : 2) { D(i, 3, col); D(i, 6, col); } B(1, 9, 11, 2, col); break; }   /* the bands gone but one */
    case LFX_KICK: {   /* a drum's head: a ring (cut with the face under it), a dot */
        const int cx = gx(6), cy = gy(6), r = (5 * PS) / 12;
        disc(cx, cy, r, 0, col); disc(cx, cy, r - (PS >= 20 ? PS / 8 : 1) - 1, 0, pic_under); disc(cx, cy, r / 3, 0, col); break; }
    case LFX_HALF: disc(gx(6), gy(4), (5 * PS) / 12, 1, col); L(1, 11, 11, 11, col); break;   /* half a disc */
    case LFX_FILL: D(2, 9, col); D(5, 9, col); D(8, 6, col); D(8, 9, col); D(11, 3, col); D(11, 6, col); D(11, 9, col); break;   /* hits piling up */
    case LFX_WIDE: L(6, 2, 6, 10, col); L(1, 6, 4, 6, col); L(1, 6, 3, 4, col); L(1, 6, 3, 8, col); L(8, 6, 11, 6, col); L(11, 6, 9, 4, col); L(11, 6, 9, 8, col); break;
    case LFX_DUCK: L(1, 3, 1, 10, col); L(1, 10, 5, 3, col); L(5, 3, 5, 10, col); L(5, 10, 9, 3, col); L(9, 3, 9, 10, col); L(9, 10, 11, 6, col); break;   /* the pump */
    default: break;
    }
}
static void fxpic(int k, int x, int y, int s, uint32_t col, uint32_t under) { pic_under = under; lfx_pic(k, x, y, s, col); pic_under = th.bg; }

/* --------------------------------------------------------------------------------------- the tracks' small marks --- */
static void target_mark(int t, int drum, int x, int cy, int w, int h, uint32_t off)   /* the tracks it acts on: a dot a track (lit: in) */
{
    int i;
    const int n = K_TRACKS < 4 ? K_TRACKS : 4, dw = (w - (n - 1)) / n;
    for (i = 0; i < n; i++) {
        const int in = t == LFX_T_ALL || t == LFX_T1 + i || (t == LFX_T_NODRUM && i != drum);
        g_fill(&cv, x + i * (dw + 1), cy - h / 2, dw, h, in ? track_hue(i) : off);
    }
}
static void rate_mark(int r, int cx, int cy, uint32_t col)   /* a rate as dots: one for 1/4, two for 1/8, four, eight; three in a triangle */
{
    static const int8_t P[LFX_RATES][8][2] = {
        {{0, 0}}, {{0, -2}, {0, 2}}, {{-1, -3}, {-1, 1}, {2, -3}, {2, 1}}, {{-2, -5}, {-2, -2}, {-2, 1}, {-2, 4}, {1, -5}, {1, -2}, {1, 1}, {1, 4}},
        {{0, -3}, {-2, 2}, {2, 2}}};
    static const uint8_t N[LFX_RATES] = {1, 2, 4, 8, 3};
    int i;
    for (i = 0; i < N[r]; i++) g_fill(&cv, cx + P[r][i][0] - (r == LFX_R4), cy + P[r][i][1] - (r == LFX_R4), r == LFX_R4 ? 3 : 2, r == LFX_R4 ? 3 : 2, col);
}

/* ------------------------------------------------------------------------------------- the surface (FM-1, Zero) --- */
static const uint8_t BLACK_AFTER[11] = {0, 1, 2, 4, 5, 7, 8, 9, 11, 12, 14};   /* the white key each black key follows (as GLO's strip) */
static int bar_src(const KLiveView *v, int i)   /* the bar the waveform shows at i: Repeat held, the span from `since` again and again */
{
    if (v->real) return i;   /* (the sound's own slices: repeated already) */
    if (is_held(v, LFX_REPEAT) && i >= v->since) return v->since + (i - v->since) % RATE_BARS[v->rate];
    return i;
}
/* a filter's gain across the waveform, 0..256 (a little over at the corner: its resonance) */
static int filt_gain(int k, int depth, int x, int x0, int w)
{
    const int u = (x - x0) * 256 / w, c = k == LFX_LOW ? 256 - depth * 220 / 100 : depth * 220 / 100 + 18, slope = 70;
    int d = k == LFX_LOW ? u - c : c - u, g;
    if (d < -24) return 256;
    if (d < 0) return 256 + (24 + d) * 28 / 24;   /* (the bump up to the corner) */
    if (d >= slope) return 14;
    g = 284 - d * d * 270 / (slope * slope);
    return g < 14 ? 14 : g;
}
void ui_livefx_surface(const KApp *a, const KLiveView *v, int rise)
{
    const int hmax = cv.h - HEAD_H - 4, h = hmax < 142 ? hmax : 142, bx = 2, by = cv.h - 2 - h * rise / 256, bw = cv.w - 4;
    const int pad = 4, x0 = bx + pad, wd = bw - 2 * pad, ww = wd / 16;
    const int wh = h >= 140 ? 28 : 24, kbh = 16, keys_y = by + h - pad - (kbh + 3 + wh), wy_keys = keys_y + kbh + 3;
    const int ry = keys_y - 4 - 5, row_y = by + pad, wave_y = row_y + 16 + 3, wave_h = ry - 3 - wave_y, mid = wave_y + wave_h / 2, half = wave_h / 2 - 1;
    const uint32_t face = th.surf, faint = k_mix(face, th.text, 10);
    int i, t, k;
    hue_app = a;
    g_rrect_frame(&cv, bx, by, bw, h, 6, k_mix(face, th.text, 22), face);
    {   /* the row: SELECT -> the tools (as today's strip), then the effects held, the rate, the tracks */
        int x = x0 + 2, xr = bx + bw - pad - 2;
        const int cy = row_y + 8;
        if (prof->input & K_IN_KNOBS) { x += keycap(x, row_y, "SELECT", 0) + 4; draw_wait_arrow(x, cy, 10, th.mid); x += 10 + 4; }
        g_icon(&cv, x, cy - 7, 14, GI_T_TOOLS, th.mid);
        target_mark(v->target, v->drum, xr - 22, cy, 22, 6, k_mix(face, th.text, 16));
        xr -= 22 + 8;
        if ((v->held[0] >= 0 && uses_rate(v->held[0])) || (v->held[1] >= 0 && uses_rate(v->held[1]))) {
            const int w = g_text_w(GF_S, RATE[v->rate]);
            g_text(&cv, xr - w, cy - g_text_h(GF_S) / 2, GF_S, RATE[v->rate], th.text); xr -= w + 8;
        }
        for (k = 1; k >= 0; k--) if (v->held[k] >= 0) {
            const int w = g_text_w(GF_M, NAME_OF(v->held[k]));
            g_text(&cv, xr - w, cy - g_text_h(GF_M) / 2, GF_M, NAME_OF(v->held[k]), th.text); xr -= w + 6;
        }
    }
    /* the waveform: 32 bars, each the tracks' shares stacked from the middle out (the drum track innermost: it stays where it is) */
    g_fill(&cv, x0, mid, wd, 1, k_mix(face, th.text, 12));
    {
        const int flt = is_held(v, LFX_LOW) ? LFX_LOW : is_held(v, LFX_HIGH) ? LFX_HIGH : -1, fd = flt >= 0 ? depth_of(v, flt) : 0;
        const int drop = is_held(v, LFX_DROP);
        int order[4], no = 0;
        if (v->drum >= 0 && v->drum < 4) order[no++] = v->drum;
        for (t = 0; t < 4 && t < K_TRACKS; t++) if (t != v->drum) order[no++] = t;
        for (i = 0; i < LFX_BARS; i++) {
            const int x = x0 + i * wd / LFX_BARS + 1, w = (i + 1) * wd / LFX_BARS - i * wd / LFX_BARS - 2, j = bar_src(v, i);
            const int lim = flt >= 0 ? half * filt_gain(flt, fd, x + w / 2, x0, wd) / 256 : 9999;
            int up = 0, tot = 0;
            for (k = 0; k < no; k++) tot += v->wave[j][order[k]];
            if (tot < 200) tot = 200;   /* (the tracks together past the room: scaled down to fit) */
            for (k = 0; k < no; k++) {
                const int tr = order[k], sh = v->wave[j][tr] * half / tot, gone = drop && tr != v->drum;
                int a0 = up, a1 = up + sh;
                const uint32_t hue = track_hue(tr), full = gone ? k_mix(face, hue, 14) : hue, cut = k_mix(face, hue, 24);
                if (sh <= 0) continue;
                if (gone) {   /* Drop: the band gone, its place a faint outline */
                    g_fill(&cv, x, mid - a1, w, 1, full); g_fill(&cv, x, mid + a1, w, 1, full);
                    up = a1; continue;
                }
                if (a0 < lim) {   /* under the filter's curve: full; over it: cut, faint */
                    const int e = a1 < lim ? a1 : lim;
                    g_fill(&cv, x, mid - e, w, e - a0, full); g_fill(&cv, x, mid + a0 + 1, w, e - a0, full);
                    a0 = e;
                }
                if (a1 > a0) { g_fill(&cv, x, mid - a1, w, a1 - a0, cut); g_fill(&cv, x, mid + a0 + 1, w, a1 - a0, cut); }
                up = a1;
            }
        }
        if (flt >= 0) {   /* the filter's curve, above and (mirrored) below the middle */
            int p16[2 * 64], n = 0, x;
            for (x = x0; x <= x0 + wd && n < 64; x += 4) {
                int g = half * filt_gain(flt, fd, x, x0, wd) / 256;
                if (g > half + 2) g = half + 2;
                p16[2 * n] = x * 16; p16[2 * n + 1] = (mid - g) * 16; n++;
            }
            g_curve16(&cv, p16, n, 22, th.text);
            for (i = 0; i < n; i++) p16[2 * i + 1] = (2 * mid) * 16 - p16[2 * i + 1];
            g_curve16(&cv, p16, n, 17, k_mix(face, th.text, 45));
        }
        if (is_held(v, LFX_REPEAT)) {   /* the span repeating: lit where it was taken, its copies framed */
            const int span = RATE_BARS[v->rate];
            for (i = v->since; i < LFX_BARS; i += span) {
                const int xa = x0 + i * wd / LFX_BARS, xb = x0 + (i + span < LFX_BARS ? i + span : LFX_BARS) * wd / LFX_BARS - 1;
                if (i == v->since) g_rrect_a(&cv, xa, wave_y, xb - xa, wave_h, 3, th.text, 40);
                else { g_fill(&cv, xa, wave_y, 1, wave_h, k_mix(face, th.text, 50)); g_fill(&cv, xa, wave_y, xb - xa, 1, k_mix(face, th.text, 30)); g_fill(&cv, xa, wave_y + wave_h - 1, xb - xa, 1, k_mix(face, th.text, 30)); }
            }
        }
    }
    {   /* the ruler: a tick a step, taller on the beats; Repeat's span lit, its copies after it dim */
        const int span = RATE_BARS[v->rate], rep = is_held(v, LFX_REPEAT);
        for (i = 0; i < LFX_BARS; i += 2) {
            const int x = x0 + i * wd / LFX_BARS, beat = i % 8 == 0;
            g_fill(&cv, x, ry + (beat ? 0 : 2), 1, beat ? 5 : 3, k_mix(face, th.text, beat ? 45 : 25));
        }
        if (rep) for (i = v->since; i < LFX_BARS; i += span) {
            const int xa = x0 + i * wd / LFX_BARS + 1, xb = x0 + (i + span < LFX_BARS ? i + span : LFX_BARS) * wd / LFX_BARS - 1;
            g_rrect(&cv, xa, ry + 1, xb - xa, 3, 1, i == v->since ? th.text : k_mix(face, th.text, 35));
        }
    }
    /* the keys, as they lie: the white keys the effects, the black keys the rates and the tracks */
    for (i = 0; i < LFX_COUNT; i++) {
        const int x = x0 + i * wd / 16 + 1, w = ww - 2, held = (v->keys >> i) & 1, lock = (v->locked >> i) & 1;
        const int ps = w - 2 < 13 ? w - 2 : 13, px = x + (w - ps) / 2, py = wy_keys + (lock || held ? 4 : (wh - ps) / 2);
        const uint32_t f = held ? th.accent : faint;
        g_rrect(&cv, x, wy_keys, w, wh, 3, f);
        if (lock) {   /* locked on: framed, a lock under its picture */
            g_fill(&cv, x, wy_keys, w, 1, th.text); g_fill(&cv, x, wy_keys + wh - 1, w, 1, th.text);
            g_fill(&cv, x, wy_keys, 1, wh, th.text); g_fill(&cv, x + w - 1, wy_keys, 1, wh, th.text);
        }
        fxpic(i, px, py, ps, held ? th.ink : lock ? th.text : th.mid, f);
        if (held) { const int d = (is_held(v, i) ? depth_of(v, i) : 80) * (w - 4) / 100; g_fill(&cv, x + 2, wy_keys + wh - 5, d > 1 ? d : 1, 2, th.ink); }   /* (its depth) */
        else if (lock) lock_glyph(x + w / 2 - 3, wy_keys + wh - 6, th.text);
    }
    for (i = 0; i < 11; i++) {
        const int cx = x0 + (BLACK_AFTER[i] + 1) * wd / 16, w = ww * 2 / 3 + 1, x = cx - w / 2;
        if (i < LFX_RATES) {
            const int on = v->rate == i;
            g_rrect(&cv, x, keys_y, w, kbh, 3, on ? th.accent : faint);
            rate_mark(i, cx, keys_y + kbh / 2, on ? th.ink : th.mid);
        } else {
            const int tg = i - LFX_RATES, on = v->target == tg, n = K_TRACKS < 4 ? K_TRACKS : 4;
            int q, y = keys_y + 3;
            const int sh = (kbh - 6) / n;
            if (on) g_rrect(&cv, x - 1, keys_y - 1, w + 2, kbh + 2, 4, th.text);
            g_rrect(&cv, x, keys_y, w, kbh, 3, k_mix(face, th.text, 6));
            for (q = 0; q < n; q++, y += sh) {   /* its tracks, a stripe each (as the strip's scenes) */
                const int in = tg == LFX_T_ALL || tg == LFX_T1 + q || (tg == LFX_T_NODRUM && q != v->drum);
                if (in) g_fill(&cv, x + 2, y, w - 4, sh - 1 > 0 ? sh - 1 : 1, on ? track_hue(q) : k_mix(face, track_hue(q), 55));
            }
        }
    }
}

/* the view of the app's Live FX: its newest two, the keys, the locks, the rate and tracks, the sound's slices (oldest first) */
void ui_livefx_view(const KApp *a, KLiveView *v)
{
    const KLive *l = &a->live;
    int i, t, k;
    memset(v, 0, sizeof *v);
    v->real = 1;
    v->keys = l->keys; v->locked = l->locked; v->rate = l->rate; v->target = l->target; v->drum = -1;
    for (k = 0; k < 2; k++) { v->held[k] = l->newest[k]; v->depth[k] = l->newest[k] >= 0 ? l->depth[(int)l->newest[k]] : 0; }
    for (t = 0; t < K_TRACKS && t < 4; t++) if (k_is_drum(a, t)) { v->drum = (int8_t)t; break; }
    for (i = 0; i < LFX_BARS; i++) for (t = 0; t < 4; t++) v->wave[i][t] = t < K_TRACKS ? l->scope.wave[(l->scope.wave_w + i) % LFX_BARS][t] : 0;
    if (l->on >> LFX_REPEAT & 1) {   /* Repeat's span: where it began, as far back as the slices go (half a step each) */
        const int sp = RATE_BARS[l->rate], steps = (int)((uint32_t)(a->clock_ms - l->on_ms[LFX_REPEAT]) * (uint32_t)a->bpm / 15000u);
        int s0 = LFX_BARS - 1 - 2 * steps;
        while (s0 < 0) s0 += sp;
        v->since = (int8_t)s0;
    }
}
void draw_live_surface(const KApp *a, int rise)
{
    static KLiveView v;
    ui_livefx_view(a, &v);
    ui_livefx_surface(a, &v, rise);
}
#ifndef KREISEL_BITMAP_FONT   /* (the web's and a computer's: never in the FM-1's image) */
/* ------------------------------------------------------------------------------------------- the web's Live page --- */
static uint32_t hsh(uint32_t x) { x ^= x >> 16; x *= 0x7FEB352Du; x ^= x >> 15; x *= 0x846CA68Bu; x ^= x >> 16; return x; }
/* the fake output's level at time column tc and band f of n (low at 0), 0..100; the held effects shape it from column `from` */
static int spec_at(const KLiveView *v, int tc, int f, int n, int from, int span)
{
    int I, e;
    if (is_held(v, LFX_REPEAT) && tc >= from) tc = from + (tc - from) % span;
    e = tc & 15;
    I = 46 - f * 40 / n;                                                     /* the tilt: more low than high */
    if (f < n / 5) I += (16 - e) * 3 - f;                                    /* the kick, each beat */
    if (f > n / 2 && (tc & 3) == 2) I += 22 - (f - n / 2) * 10 / n;          /* the hats, offbeat */
    if ((tc & 31) == 8 && f > n / 4) I += 18;                                /* the snare */
    if (f > n / 8 && f < n / 2) I += (int)(hsh((uint32_t)(tc / 4) * 31u + (uint32_t)f / 3u) % 22u);   /* the chords */
    I += (int)(hsh((uint32_t)tc * 977u + (uint32_t)f) % 9u);
    if (tc >= from && is_held(v, LFX_LOW)) {   /* closed down from its corner */
        const int c = n * (100 - depth_of(v, LFX_LOW)) / 100;
        if (f > c) I = I * 100 / (100 + (f - c) * 40);
        else if (f > c - 2) I += 14;
    }
    return I < 0 ? 0 : I > 100 ? 100 : I;
}
static uint32_t spec_col(uint32_t base, int I)
{
    static const uint32_t LO = 0x173650, HI = 0x6FB9E6;
    return I < 50 ? k_mix(base, LO, I * 2) : k_mix(LO, HI, (I - 50) * 2);
}
static int wave_at(const KLiveView *v, int x, int from, int span)   /* the fake waveform at column x (1/4 columns), Q14 of its height */
{
    int tc = x >> 2, env;
    if (is_held(v, LFX_REPEAT) && tc >= from) { tc = from + (tc - from) % span; x = (tc << 2) | (x & 3); }
    env = 5000 + (16 - (tc & 15)) * 600;
    if (tc >= from && is_held(v, LFX_LOW)) return env * g_isin((uint32_t)x * 0x05000000u) / 16384 * 2 / 3;
    return env * (g_isin((uint32_t)x * 0x05000000u) + g_isin((uint32_t)x * 0x13800000u) / 3) / 16384;
}
static KRect s_pad, s_btn[LFX_COUNT];   /* (as last drawn: the fingers' targets) */
void ui_livefx_page(const KApp *a, const KLiveView *v)
{
    const KRect W = whole;
    const int bh = W.h >= 300 ? 46 : 38, gap = 4, py = W.y, ph = W.h - bh - 6, px = W.x, pw = W.w;
    const int cw = 4, cols = (pw - 2) / cw, rows = (ph - 2) / cw, from = cols * 64 / 100, span = (int)RATE_BARS[v->rate] * 2;
    const uint32_t pbg = k_mix(th.bg, th.surf, 60);
    int i, c, r;
    hue_app = a;
    g_fill(&cv, W.x, W.y, W.w, W.h, th.bg);
    g_rrect_frame(&cv, px, py, pw, ph, 8, k_mix(th.bg, th.text, 18), pbg);
    s_pad = (KRect){(int16_t)px, (int16_t)py, (int16_t)pw, (int16_t)ph};
#if K_LIVE_SPEC
    if (v->real) {   /* the sound's spectrum: a column each ~23 ms, the newest at the right edge; sixteen bands, low at the foot */
        const KLiveScope *sc = &a->live.scope;
        for (c = 0; c < LFX_SPEC_COLS; c++) for (r = 0; r < LFX_SPEC_BANDS; r++) {
            const int I = sc->spec[(sc->spec_w + c) % LFX_SPEC_COLS][r], x0 = px + 1 + c * (pw - 2) / LFX_SPEC_COLS, x1 = px + 1 + (c + 1) * (pw - 2) / LFX_SPEC_COLS;
            const int y1 = py + ph - 1 - r * (ph - 2) / LFX_SPEC_BANDS, y0 = py + ph - 1 - (r + 1) * (ph - 2) / LFX_SPEC_BANDS;
            if (I > 4) g_fill(&cv, x0, y0, x1 - x0, y1 - y0, spec_col(pbg, I * 82 / 100));
        }
    } else
#endif
    for (c = 0; c < cols; c++) for (r = 0; r < rows; r++) {   /* the spectrum: time to the right (the newest at the edge), low at the foot */
        const int I = spec_at(v, (int)v->t + c, r, rows, (int)v->t + from, span);
        if (I > 6) g_fill(&cv, px + 1 + c * cw, py + ph - 1 - (r + 1) * cw, cw, cw, spec_col(pbg, I * 82 / 100));
    }
    {   /* the rates: five rows of the pad (y), their names at its left; the row a finger is on lit */
        for (r = 0; r < LFX_RATES; r++) {
            const int y0 = py + r * ph / LFX_RATES, y1 = py + (r + 1) * ph / LFX_RATES;
            int lit = 0, f;
            for (f = 0; f < v->fingers; f++) if (v->y_rate[f] == r) lit = 1;
            if (lit) g_rrect_a(&cv, px + 1, y0 + 1, pw - 2, y1 - y0 - 1, 2, th.text, 22);
            if (r) for (i = px + 4; i < px + pw - 4; i += 6) g_fill(&cv, i, y0, 3, 1, k_mix(pbg, th.text, 22));
            g_text(&cv, px + 8, (y0 + y1) / 2 - g_text_h(GF_S) / 2, GF_S, RATE[r], lit ? th.text : k_mix(pbg, th.text, 55));
        }
        for (i = 1; i < 4; i++) g_fill(&cv, px + i * pw / 4, py + ph - 7, 1, 5, k_mix(pbg, th.text, 40));   /* the depth's quarters, at the foot */
    }
    if (v->real) {   /* the sound's level, slice by slice (the tracks together), above and below the middle */
        int p16[2 * (LFX_BARS + 1)], t;
        const int mid = py + ph / 2, amp = ph * 40 / 100;
        for (i = 0; i <= LFX_BARS; i++) {
            const int j = i < LFX_BARS ? i : LFX_BARS - 1;
            int lv = 0;
            for (t = 0; t < 4; t++) lv += v->wave[j][t];
            p16[2 * i] = (px + 2 + i * (pw - 4) / LFX_BARS) * 16; p16[2 * i + 1] = (mid - (lv > 200 ? 200 : lv) * amp / 200) * 16;
        }
        g_curve16(&cv, p16, LFX_BARS + 1, 18, k_mix(pbg, th.text, 85));
        for (i = 0; i <= LFX_BARS; i++) p16[2 * i + 1] = 2 * mid * 16 - p16[2 * i + 1];
        g_curve16(&cv, p16, LFX_BARS + 1, 17, k_mix(pbg, th.text, 50));
    } else {   /* the waveform, across the middle */
        static int p16[2 * 1200];
        const int mid = py + ph / 2, amp = ph * 22 / 100;
        int n = 0, x;
        for (x = px + 2; x < px + pw - 2 && n < 1200; x += 2) {
            const int col = (x - px - 1) * 4 / cw;
            p16[2 * n] = x * 16; p16[2 * n + 1] = (mid * 16) - wave_at(v, (int)v->t * 4 + col, ((int)v->t + from), span) * amp / 1024; n++;
        }
        for (i = 0; i < n - 1; i += 99) g_curve16(&cv, p16 + 2 * i, n - i < 100 ? n - i : 100, 18, k_mix(pbg, th.text, 85));   /* (a curve takes so many points at a time) */
    }
    {   /* the fingers: crosshairs to the edges, a ring with the effect's picture, its name and depth beside */
        int f;
        for (f = 0; f < v->fingers; f++) {
            const int k = v->held[f], fx = px + v->depth[f] * pw / 100, fy = py + (2 * v->y_rate[f] + 1) * ph / (2 * LFX_RATES), R = ph >= 300 ? 30 : 24;
            char b[8];
            for (i = py + 2; i < py + ph - 2; i += 6) if (i < fy - R || i > fy + R) g_fill(&cv, fx, i, 1, 3, k_mix(pbg, th.text, 60));
            for (i = px + 2; i < px + pw - 2; i += 6) if (i < fx - R || i > fx + R) g_fill(&cv, i, fy, 3, 1, k_mix(pbg, th.text, 60));
            g_rrect_a(&cv, fx - R - 6, fy - R - 6, 2 * R + 12, 2 * R + 12, R + 6, th.text, 30);
            g_rrect(&cv, fx - R, fy - R, 2 * R, 2 * R, R, th.text);
            g_rrect(&cv, fx - R + 2, fy - R + 2, 2 * R - 4, 2 * R - 4, R - 2, th.accent);
            fxpic(k, fx - R * 6 / 10, fy - R * 6 / 10, R * 12 / 10, th.ink, th.accent);
            {   const int lx = fx + R + 10, ly = fy - g_text_h(GF_M) + 2;
                const int tw = g_text_w(GF_M, NAME_OF(k));
                g_rrect_a(&cv, lx - 5, ly - 3, tw + 10, 2 * g_text_h(GF_M) + 4, 6, pbg, 200);   /* (over the waveform: a ground of its own) */
                g_text(&cv, lx, ly, GF_M, NAME_OF(k), th.text);
                snprintf(b, sizeof b, "%d", v->depth[f]);
                g_text(&cv, lx, ly + g_text_h(GF_M) + 1, GF_S, b, th.mid);
            }
        }
    }
    {   /* the sixteen effects: picture buttons (held: lit; locked: framed, a lock) */
        const int y = py + ph + 6, bw = (pw - 15 * gap) / 16;
        for (i = 0; i < LFX_COUNT; i++) {
            const int x = px + i * (bw + gap) + (pw - 16 * bw - 15 * gap) / 2, held = v->real ? (v->keys >> i) & 1 : is_held(v, i), lock = (v->locked >> i) & 1;
            const int s = (bh - 14 < bw - 12 ? bh - 14 : bw - 12), pick = (v->picked >> i) & 1;
            const uint32_t f = held ? th.accent : k_mix(th.bg, th.text, 12);
            s_btn[i] = (KRect){(int16_t)x, (int16_t)y, (int16_t)bw, (int16_t)bh};
            g_rrect(&cv, x, y, bw, bh, 6, f);
            if (lock || (pick && !held)) g_rrect_frame(&cv, x, y, bw, bh, 6, lock ? th.text : th.mid, f);
            if (lock) lock_glyph(x + bw - 11, y + 8, th.text);
            fxpic(i, x + (bw - s) / 2, y + (bh - s) / 2, s, held ? th.ink : lock ? th.text : th.mid, f);
        }
    }
}
/* the Live page's fingers: a button pressed plays its effect while held (a tap picks it for the pad, two taps lock it); a finger on
 * the pad plays the effects picked, the first finger the first: x the depth, y the rate. Through the core's commands (k_live_*) */
static struct { int id; int8_t k; uint32_t t0; } bf[4] = {{-1, -1, 0}, {-1, -1, 0}, {-1, -1, 0}, {-1, -1, 0}};
static struct { int id; int8_t k; uint8_t depth; int8_t rate; } pf[2] = {{-1, -1, 0, 0}, {-1, -1, 0, 0}};
static int8_t picked[2] = {LFX_LOW, LFX_REPEAT};
static uint32_t tap_ms[LFX_COUNT];
static int inr(KRect r, int x, int y) { return r.w && x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h; }
static void pad_at(int x, int y, uint8_t *depth, int8_t *rate)
{
    const int d = s_pad.w ? (x - s_pad.x) * 100 / s_pad.w : 0, r = s_pad.h ? (y - s_pad.y) * LFX_RATES / s_pad.h : 0;
    *depth = (uint8_t)(d < 1 ? 1 : d > 100 ? 100 : d);
    *rate = (int8_t)(r < 0 ? 0 : r >= LFX_RATES ? LFX_RATES - 1 : r);
}
int ui_livefx_finger(KApp *a, int id, int phase, int x, int y, uint32_t ms)
{
    int i;
    if (phase == 0) {
        if (!a->live.page) return 0;
        for (i = 0; i < LFX_COUNT; i++) if (inr(s_btn[i], x, y)) {
            int f;
            for (f = 0; f < 4 && bf[f].id >= 0; f++) {}
            if (f == 4) return 1;
            bf[f].id = id; bf[f].k = (int8_t)i; bf[f].t0 = ms;
            if (!(a->live.locked >> i & 1)) k_live_set(a, i, 1, a->live.depth[i] ? a->live.depth[i] : 80, -1);
            return 1;
        }
        if (inr(s_pad, x, y)) {
            int f, k = -1, q;
            for (f = 0; f < 2 && pf[f].id >= 0; f++) {}
            if (f == 2) return 1;
            for (q = 0; q < 2 && k < 0; q++) if (picked[q] >= 0 && pf[!f].k != picked[q]) k = picked[q];
            if (k < 0) return 1;
            pf[f].id = id; pf[f].k = (int8_t)k;
            pad_at(x, y, &pf[f].depth, &pf[f].rate);
            k_live_set(a, k, 1, pf[f].depth, pf[f].rate);
            return 1;
        }
        return 0;
    }
    for (i = 0; i < 2; i++) if (pf[i].id == id) {
        if (phase == 1) { pad_at(x, y, &pf[i].depth, &pf[i].rate); k_live_set(a, pf[i].k, 1, pf[i].depth, pf[i].rate); }
        else { k_live_set(a, pf[i].k, 0, 0, -1); pf[i].id = -1; pf[i].k = -1; }
        return 1;
    }
    for (i = 0; i < 4; i++) if (bf[i].id == id) {
        if (phase == 2) {
            const int k = bf[i].k;
            if ((uint32_t)(ms - bf[i].t0) < 250u) {   /* a tap: picked (or not) for the pad; twice quickly: locked (or unlocked) */
                if (tap_ms[k] && (uint32_t)(ms - tap_ms[k]) < LFX_LOCK_MS) {
                    k_live_lock(a, k); tap_ms[k] = 0;
                    if (picked[0] != k && picked[1] != k) { picked[1] = picked[0]; picked[0] = (int8_t)k; }   /* (the first tap's pick undone) */
                } else {
                    tap_ms[k] = ms ? ms : 1;
                    if (picked[0] == k) { picked[0] = picked[1]; picked[1] = -1; }
                    else if (picked[1] == k) picked[1] = -1;
                    else { picked[1] = picked[0]; picked[0] = (int8_t)k; }
                }
            }
            k_live_set(a, k, 0, 0, -1);
            bf[i].id = -1; bf[i].k = -1;
        }
        return 1;
    }
    return 0;
}
void draw_live_page(const KApp *a)
{
    static KLiveView v;
    int f, n = 0;
    ui_livefx_view(a, &v);
    for (f = 0; f < 2; f++) if (pf[f].id >= 0) { v.held[n] = pf[f].k; v.depth[n] = pf[f].depth; v.y_rate[n] = pf[f].rate; n++; }
    v.fingers = n;
    for (f = 0; f < 2; f++) if (picked[f] >= 0) v.picked |= (uint16_t)(1u << picked[f]);
    ui_livefx_page(a, &v);
}
#endif
