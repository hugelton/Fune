/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* The Formant's SOUND page, on every screen (2026-11-21: the FM-1's too). Black and white, a cyber look after the
 * owner's ask (2026-11-20): thin white lines on black, a dot grid, corner brackets, readouts in small type, no colour. A mouth
 * says the vowel: its jaw opens with the vowel (A wide, I and U nearly shut) and with the voice's loudness, its lips spread for
 * E and I and round for O and U, teeth showing when open; beside it the three formants as peaks over a log frequency line; under
 * both a ruler of the five vowels with the place in hand. Then the controls as tiles (the row in hand white, the rest outlined).
 * The mouth eases toward its shape a frame at a time while a voice sounds. Integer only, as all drawing. */
#include "draw_int.h"
#include "kreisel_audio.h"
#include "k_formant.h"

#define FM_BG 0x000000
#define FM_INK 0xFFFFFF
#define FM_MID 0x8A8A8A
#define FM_DIM 0x3A3A3A
#define FM_GRID 0x1C1C1C

int formant_live;
static int cur_open = 4 << 8, cur_wide = 70 << 8, cur_round = 0, cur_tx = 52 << 8, cur_ty = 52 << 8;   /* the mouth as shown, easing to its aim */

static int isqrt(int v)
{
    int r = 0, b = 1 << 14;
    if (v <= 0) return 0;
    while (b > v) b >>= 2;
    while (b) { if (v >= r + b) { v -= r + b; r = (r >> 1) + b; } else r >>= 1; b >>= 2; }
    return r;
}

/* log2 of v (> 0), Q8 (a straight line between powers of two: a picture's scale) */
static int log2q8(int v)
{
    int e = 0;
    if (v < 1) v = 1;
    while ((v >> e) > 1) e++;
    return (e << 8) + (int)(((v << 8) >> e) - 256);   /* (v < 2^20: 32 bits) */
}

static void brackets(int x, int y, int w, int h, int l, uint32_t c)   /* four corner marks */
{
    g_fill(&cv, x, y, l, 1, c); g_fill(&cv, x, y, 1, l, c);
    g_fill(&cv, x + w - l, y, l, 1, c); g_fill(&cv, x + w - 1, y, 1, l, c);
    g_fill(&cv, x, y + h - 1, l, 1, c); g_fill(&cv, x, y + h - l, 1, l, c);
    g_fill(&cv, x + w - l, y + h - 1, l, 1, c); g_fill(&cv, x + w - 1, y + h - l, 1, l, c);
}

/* the vocal tract seen from the side (a head cut down the middle, facing right), in units of a 100 x 100 box mapped to (ox, oy)
 * at scale sc (Q8): the skull, nose and nasal cavity still; the palate and the throat's back wall still; the jaw (the lower lip,
 * the lower teeth, the chin) dropped by jaw units; the tongue a curve from its tip over its hump (tx, ty: forward, up) down to
 * its root and the larynx; the lips pushed out and closed toward each other by round (/256). While it sounds: the vocal folds
 * shiver and rings leave the lips. */
typedef struct { int ox, oy, sc; } tract_map;
static int TX(const tract_map *m, int x) { return m->ox + (x * m->sc >> 8); }
static int TY(const tract_map *m, int y) { return m->oy + (y * m->sc >> 8); }
static void tpoly(const tract_map *m, const int *p, int n, int th, uint32_t c)   /* (x, y) pairs, a line through them */
{
    int k;
    for (k = 1; k < n; k++) g_line(&cv, TX(m, p[2 * k - 2]), TY(m, p[2 * k - 1]), TX(m, p[2 * k]), TY(m, p[2 * k + 1]), th, c);
}
static void tract(const tract_map *m, int jaw, int round, int tx, int ty, int sounding, int th, int low)   /* low: from the nose down */
{
    const int pr = round * 5 / 256, gap = 1 + jaw * (300 - round) / 300, j2 = jaw / 2;
    static const int SKULL[] = {66, 0, 50, -3, 32, 2, 18, 14, 12, 34, 16, 56, 24, 70, 24, 100};
    static const int NOSE[] = {66, 0, 70, 12, 75, 21, 85, 32, 86, 35, 81, 37};
    static const int NASAL[] = {76, 31, 62, 28, 48, 30, 40, 37, 47, 35, 62, 34, 74, 35, 76, 31};
    static const int PALATE[] = {76, 41, 66, 37, 56, 36, 48, 38, 42, 42, 38, 48, 35, 56, 34, 70, 34, 88, 35, 97};
    int up[8], lo[18], tg[2 * 17 + 8], k;
    if (low) { tpoly(m, SKULL + 10, 3, 1, FM_DIM); tpoly(m, NOSE + 4, 4, 1, FM_MID); }   /* (the skull's back and the nose's tip) */
    else { tpoly(m, SKULL, 8, 1, FM_DIM); tpoly(m, NOSE, 6, 1, FM_MID); }
    tpoly(m, NASAL, 8, 1, FM_DIM);
    tpoly(m, PALATE, 10, th, FM_INK);
    up[0] = 81; up[1] = 37; up[2] = 82 + pr; up[3] = 40; up[4] = 82 + pr; up[5] = 43; up[6] = 77; up[7] = 44;   /* the upper lip */
    tpoly(m, up, 4, th, FM_INK);
    g_fill(&cv, TX(m, 76), TY(m, 41), th + 1, (4 * m->sc >> 8) + 1, FM_MID);   /* the upper teeth */
    {   /* the lower lip and the chin, down with the jaw */
        const int L[] = {77, 44 + gap, 82 + pr, 44 + gap, 83 + pr, 48 + jaw, 79, 53 + jaw, 76, 57 + jaw, 79, 65 + jaw, 71, 71 + j2,
                         58, 74 + jaw / 3, 54, 86};
        memcpy(lo, L, sizeof L);
        tpoly(m, lo, 9, th, FM_INK);
        g_line(&cv, TX(m, 54), TY(m, 86), TX(m, 54), TY(m, 100), 1, FM_MID);
        g_fill(&cv, TX(m, 76), TY(m, 45 + jaw), th + 1, (3 * m->sc >> 8) + 1, FM_MID);   /* the lower teeth */
    }
    {   /* the tongue: a quadratic from its tip over its hump to its root, then the epiglottis and the larynx */
        const int x0 = 74, y0 = 49 + jaw, x2 = 44, y2 = 76;
        const int cx = 2 * tx - (x0 + x2) / 2, cy = 2 * (ty + j2) - (y0 + y2) / 2;
        int n = 0;
        for (k = 0; k <= 16; k++) {
            const int u = 16 - k;
            tg[n++] = (u * u * x0 + 2 * u * k * cx + k * k * x2) / 256;
            tg[n++] = (u * u * y0 + 2 * u * k * cy + k * k * y2) / 256;
            {   /* (never through the palate: two units under it at least) */
                const int px = tg[n - 2], roof = px >= 66 ? 39 + (px - 66) * 4 / 10 : px >= 48 ? 38 : 38 + (48 - px) * 3 / 2;
                if (tg[n - 1] < roof + 2) tg[n - 1] = roof + 2;
            }
        }
        tg[n++] = 41; tg[n++] = 82; tg[n++] = 41; tg[n++] = 89; tg[n++] = 39; tg[n++] = 97;
        tpoly(m, tg, n / 2, th + 1, FM_INK);
        for (k = 2; k < 15; k += 2) {   /* its body, hatched down to the floor of the mouth */
            const int px = tg[2 * k], py = tg[2 * k + 1];
            g_line(&cv, TX(m, px), TY(m, py + 2), TX(m, px), TY(m, (py + 2 > 64 + j2 ? py + 2 : 64 + j2)), 1, FM_DIM);
        }
    }
    {   /* the vocal folds: a pair of marks, shivering while it sounds */
        const int sh = sounding ? (int)((now / 30) & 1) : 0;
        g_line(&cv, TX(m, 35), TY(m, 93), TX(m, 37 - sh), TY(m, 94), th, FM_INK);
        g_line(&cv, TX(m, 39), TY(m, 93), TX(m, 37 + sh), TY(m, 94), th, FM_INK);
    }
    if (sounding) for (k = 0; k < 3; k++) {   /* rings leaving the lips */
        const int r = 3 + (int)((now / 40 + (uint32_t)k * 6) % 18), lx = 84 + pr, ly = 44 + gap / 2, a = 255 - r * 12;
        int dy, px = -1, py = 0;
        for (dy = -r / 2; dy <= r / 2; dy++) {
            const int dx = isqrt(r * r - dy * dy), X = TX(m, lx + dx - r / 2), Y = TY(m, ly + dy);
            if (px >= 0) g_line(&cv, px, py, X, Y, 1, (uint32_t)(a < 60 ? 60 : a) * 0x010101u);
            px = X; py = Y;
        }
    }
}

/* the formants as peaks over 100 .. 4000 Hz (a log line), each labelled */
static void spectrum(int x, int y, int w, int h, const KFormantState *s)
{
    static const int TICK[] = {200, 500, 1000, 2000, 3000};
    const int l0 = log2q8(100), l1 = log2q8(4000), top = h - 6 - g_text_h(GF_S);   /* (the peaks stay under the names) */
    int c, k, prev = -1, fx[3], bx[3];
    char b[16];
    g_fill(&cv, x, y + h - 1, w, 1, FM_MID);
    for (k = 0; k < 5; k++) { const int tx = x + (log2q8(TICK[k]) - l0) * w / (l1 - l0); g_fill(&cv, tx, y + h - 3, 1, 3, FM_MID); }
    for (k = 0; k < 3; k++) {   /* a Lorentzian each, its width the formant's in pixels */
        const int f = s->f[k] > 1 ? s->f[k] : 1, e = (log2q8(f) - l0) * w / (l1 - l0);
        fx[k] = e;
        bx[k] = (log2q8(s->f[k] + s->bw[k]) - log2q8(f)) * w / (l1 - l0) + 1;
        if (bx[k] > 200) bx[k] = 200;   /* (g bx^2 stays in 32 bits) */
    }
    for (c = 0; c < w; c++) {
        int a = 0;
        for (k = 0; k < 3; k++) {
            const int d = c - fx[k];
            a += s->g[k] * (bx[k] * bx[k]) / (bx[k] * bx[k] + d * d);
        }
        {
            const int ph = a * top / 32768, yy = y + h - 2 - (ph > top ? top : ph);
            if (!(c & 1)) g_fill(&cv, x + c, yy, 1, y + h - 1 - yy, FM_DIM);
            if (prev >= 0) g_line(&cv, x + c - 1, prev, x + c, yy, 1, FM_INK);
            prev = yy;
        }
    }
    for (k = 0, prev = -1000; k < 3; k++) {   /* their names over the peaks (one too near the one before: left out) */
        const int fxk = x + fx[k];
        snprintf(b, sizeof b, "F%d", k + 1);
        if (fxk - g_text_w(GF_S, b) / 2 < prev + 3) continue;
        g_text(&cv, fxk - g_text_w(GF_S, b) / 2, y, GF_S, b, k ? FM_MID : FM_INK);
        prev = fxk + g_text_w(GF_S, b) / 2;
    }
}

/* the mouth and the formants in a well (wx, wy, ww x wh): a dot grid, brackets, the mouth at the left, the formants at the right.
 * big: a screen with room for the whole head and the corner readouts; else from the nose down. The mouth eases a frame at a time
 * toward the vowel's shape (opened by the loudness while a voice sounds, shut when none does) */
static void picture(int wx, int wy, int ww, int wh, int big_scr, const KFormantState *st, int sounding)
{
    static const int OPEN[5] = {100, 55, 22, 80, 36}, WIDE[5] = {80, 100, 100, 50, 34}, ROUND[5] = {40, 0, 0, 256, 256};
    static const int TONX[5] = {50, 61, 65, 45, 47}, TONY[5] = {58, 48, 45, 52, 46};   /* the tongue's hump: forward, up (units) */   /* A E I O U: the jaw,
                                                     the lips' width (%), how round (/256) */
    const int mw = ww * 3 / 5, sx = wx + mw + 6, sw = ww - mw - 12;
    int x, y, aim_o, aim_w, aim_r, aim_x, aim_y;
    char b[32];
    for (y = wy + 4; y < wy + wh - 2; y += 8) for (x = wx + 4; x < wx + ww - 2; x += 8) g_fill(&cv, x, y, 1, 1, FM_GRID + 0x101010);
    brackets(wx, wy, ww, wh, big_scr ? 10 : 6, FM_MID);
    {
        const int tq = st->vowel * 4 / (127 << 4), seg = tq >> 4 >= 4 ? 3 : tq >> 4, fr = tq >> 4 >= 4 ? 16 : tq & 15;
        const int o = OPEN[seg] + (OPEN[seg + 1] - OPEN[seg]) * fr / 16, wd = WIDE[seg] + (WIDE[seg + 1] - WIDE[seg]) * fr / 16;
        const int lv = st->amp * 100 >> 15;
        aim_o = sounding ? o * (40 + lv * 60 / 100) / 100 : 4;
        aim_w = sounding ? wd : 70 + (wd - 70) / 3;
        aim_r = ROUND[seg] + (ROUND[seg + 1] - ROUND[seg]) * fr / 16;
        aim_x = TONX[seg] + (TONX[seg + 1] - TONX[seg]) * fr / 16;
        aim_y = sounding ? TONY[seg] + (TONY[seg + 1] - TONY[seg]) * fr / 16 : 52;
    }
    cur_open += ((aim_o << 8) - cur_open) / 3;
    cur_wide += ((aim_w << 8) - cur_wide) / 3;
    cur_round += (aim_r - cur_round) / 3;
    cur_tx += ((aim_x << 8) - cur_tx) / 3;
    cur_ty += ((aim_y << 8) - cur_ty) / 3;
    formant_live = sounding || (cur_open >> 8) != aim_o || (cur_tx >> 8) != aim_x || (cur_ty >> 8) != aim_y;
    {
        const int low = !big_scr, span = low ? 80 : 104, top = low ? 22 : -3;   /* (a small screen: units 22 .. 102, from the nose down) */
        const int side = wh - 6 < mw - 12 ? wh - 6 : mw - 12, sc = side * 256 / span;
        const tract_map tm = {wx + mw / 2 - (52 * sc >> 8), wy + 3 - (top * sc >> 8), sc};
        tract(&tm, (cur_open >> 8) * 14 / 100, cur_round, cur_tx >> 8, cur_ty >> 8, sounding, big_scr ? 2 : 1, low);
        if (big_scr) {   /* the readouts in the corners (a small screen has no room beside the lips) */
            snprintf(b, sizeof b, "jaw %d%%", cur_open >> 8);
            g_text(&cv, wx + 6, wy + 3, GF_S, b, FM_MID);
            snprintf(b, sizeof b, "round %d%%", cur_round * 100 / 256);
            g_text(&cv, wx + 6, wy + wh - g_text_h(GF_S) - 3, GF_S, b, FM_MID);
        }
    }
    g_fill(&cv, sx - 4, wy + 6, 1, wh - 12, FM_DIM);
    spectrum(sx, wy + 4, sw, wh - 8, st);
}

/* the vowels' ruler: A E I O U along a line, the place in hand marked */
static void ruler(int rx, int ry, int rw, int rh, const KFormantState *st)
{
    static const char *const L[5] = {"A", "E", "I", "O", "U"};
    const int at = rx + st->vowel * rw / (127 << 8);
    int k;
    g_fill(&cv, rx, ry + rh / 2, rw, 1, FM_DIM);
    for (k = 0; k < 5; k++) {
        const int lx = rx + k * rw / 4;
        g_fill(&cv, lx, ry + rh / 2 - 2, 1, 5, FM_MID);
        g_text(&cv, k == 4 ? lx - 4 - g_text_w(GF_S, L[k]) : lx + 4, ry + (rh - g_text_h(GF_S)) / 2 - 1, GF_S, L[k], FM_MID);
    }
    g_fill(&cv, at - 3, ry + 1, 7, rh - 2, FM_INK);
    g_fill(&cv, at, ry, 1, rh, FM_BG);
}

/* the voice's state as the picture shows it: while a voice sounds, its own; else from the values (the vowel, the shift, the width) */
static int voice_state(KApp *a, KFormantState *st)
{
    const int t = a->track, sounding = k_audio_formant_state(t, st) && st->f[0] > 0;   /* (voices before its first render: another engine's, fading) */
    if (!sounding) k_formant_shape(k_param_get(a, K_PAGE_SOUND, KFMT_VOWL) << 8, k_param_get(a, K_PAGE_SOUND, KFMT_SHFT), k_param_get(a, K_PAGE_SOUND, KFMT_RES), st);
    return sounding;
}

/* the FM-1's SOUND (240 x 240, its look: the wooden frame, the engine's bar), the picture in a black screen where the other
 * engines' first rows are, and the row in hand under it as four knobs: SELECT moves between the two rows, K1 .. K4 turn them. */
static int formant_view_fm1(KApp *a)
{
    static const char *const L[8] = {"Vowel", "Shift", "Res", "Breath", "Tone", "Vibrato", "Vib rate", "Level"};
    const int row = a->win / 4, wx = whole.x;
    KFormantState st;
    KRect r;
    int sounding, c;
    sk_frame(a);
    sk_engine_bar(a, row);
    sounding = voice_state(a, &st);
    r = (KRect){wx + 11, SK_LY(0), whole.w - 23, SK_LY(2) - 2 - SK_LY(0)};
    g_rrect_frame(&cv, r.x, r.y, r.w, r.h, 3, sk.lcd_edge, FM_BG);
    picture(r.x + 3, r.y + 3, r.w - 6, r.h - 6 - 14, 0, &st, sounding);
    ruler(r.x + 22, r.y + r.h - 15, r.w - 30, 13, &st);
    for (c = 0; c < 2; c++) g_fill(&cv, r.x + 7, r.y + r.h - 13 + c * 6, 4, 4, c == (row & 1) ? FM_INK : FM_DIM);   /* (the row in hand: 1 or 2) */
    for (c = 0; c < 4; c++) sk_control(a, K_PAGE_SOUND, (row & 1) * 4 + c, SK_CX(c), SK_LY(2), SK_KY(2), L[(row & 1) * 4 + c], 1);
    return 1;
}

#ifndef KREISEL_BITMAP_FONT   /* (the wide screens' own: tiles, keycaps) */
static void tile(KApp *a, const KEngine *en, int i, int x, int y, int w, int h, int big)
{
    static const char *const NAME[KFMT_NPARAMS] = {"Vowel", "Shift", "Res", "Breath", "Tone", "Vibrato", "Vib rate", "Level",
                                                   "Vowel 2", "Move", "Vel"};
    const KPage pg = i < en->page2 ? K_PAGE_SOUND : K_PAGE_EDIT;
    const int ii = i < en->page2 ? i : i - en->page2, v = k_param_get(a, pg, ii), hot = hot_param(a, i) || touched_recent(a, i);
    const KParamDesc *d = &en->edit[i];
    const char *name = i < KFMT_NPARAMS ? NAME[i] : "";
    const char *unit = "";
    char val[24], num[16];
    if (i == KFMT_VOWL || i == KFMT_VOW2) {   /* a vowel: its letter, or the two it sits between */
        static const char L[5] = {'A', 'E', 'I', 'O', 'U'};
        const int tq = v * 4 * 16 / 127, seg = tq >> 4, fr = tq & 15;
        if (seg >= 4) snprintf(val, sizeof val, "U");
        else if (fr <= 2) snprintf(val, sizeof val, "%c", L[seg]);
        else if (fr >= 14) snprintf(val, sizeof val, "%c", L[seg + 1]);
        else snprintf(val, sizeof val, "%c-%c", L[seg], L[seg + 1]);
    } else {
        ui_item_value(a, pg, ii, num, sizeof num, &unit);
        snprintf(val, sizeof val, "%s%s", num, unit);
    }
    if (big) {
        g_fill(&cv, x, y, w, h, hot ? FM_INK : 0xD8D8D8);
        g_text(&cv, x + 4, y + 1, GF_S, name, 0x404040);
        g_text(&cv, x + 4, y + h - g_text_h(GF_M) - 2, GF_M, val, FM_BG);
        if (d->max > d->min) g_fill(&cv, x + 1, y + h - 2, (v - d->min) * (w - 2) / (d->max - d->min), 1, FM_BG);
    } else {
        const int vw = g_text_w(GF_S, val);
        g_fill(&cv, x, y, w, h, FM_BG);
        g_fill(&cv, x, y, w, 1, hot ? FM_INK : FM_DIM); g_fill(&cv, x, y + h - 1, w, 1, hot ? FM_INK : FM_DIM);
        g_fill(&cv, x, y, 1, h, hot ? FM_INK : FM_MID); g_fill(&cv, x + w - 1, y, 1, h, hot ? FM_INK : FM_DIM);
        g_text(&cv, x + w - 4 - vw, y + (h - g_text_h(GF_S)) / 2, GF_S, val, FM_INK);
        text_fit(x + 5, y + (h - g_text_h(GF_S)) / 2, GF_S, name, w - 13 - vw, FM_MID);
    }
    if (hot && big) { g_fill(&cv, x, y, w, 2, FM_BG); g_fill(&cv, x, y + h - 2, w, 2, FM_BG); }
    k_set_bounds(a, K_NODE_PARAM, i, (KRect){(int16_t)x, (int16_t)y, (int16_t)w, (int16_t)h});
}

static int formant_view_wide(KApp *a)
{
    const int t = a->track;
    const KEngine *en;
    const int x0 = whole.x, y0 = whole.y, W = whole.w, H = whole.h, big_scr = H >= 200;
    const int all = (a->lay & K_LAY_SYNTH_ALL) != 0;
    const int m = big_scr ? 8 : 4, hb = big_scr ? 22 : 16, gap = big_scr ? 6 : 3, rh = big_scr ? 16 : 13;
    const int tb = big_scr ? 40 : 34, ts = big_scr ? 24 : 17;
    int rows, row, th_all, wy, wh, k, c, sounding;
    KFormantState st;
    char b[64];
    if (W < 200 || H < 120) return 0;
    en = k_engine_at(a->sound[t]);
    rows = all ? (en->nparams + 3) / 4 : 2;
    row = a->win / 4;
    th_all = tb + (rows - 1) * (ts + gap);
    wy = y0 + m + hb + gap;
    wh = H - (wy - y0) - gap - (big_scr ? rh + gap : 0) - th_all - m;   /* (a small screen: no ruler row, the tiles say the vowel) */
    sounding = voice_state(a, &st);
    g_fill(&cv, x0, y0, W, H, FM_BG);
    {   /* the bar: the name in a white block, the formants' readout */
        const int kb = (prof->input & K_IN_KEYBOARD) && !(prof->input & (K_IN_PAD | K_IN_TOUCH | K_IN_MOUSE)) ? 2 * (keycap_w("B") - 6) + 6 : 0;   /* a keyboard
                                                 * alone: b n, the engine's keys */
        const int tw = g_text_w(GF_S, "Formant") + 14 + kb, by = y0 + m, ty = by + (hb - g_text_h(GF_S)) / 2;
        if (a->lay & K_LAY_ENGINE_LIST) {   /* the web: the engine's selector where every engine has it (top right: arrows, the name a list), the readout where the name was */
            snprintf(b, sizeof b, "%d  %d  %d Hz", (int)st.f[0], (int)st.f[1], (int)st.f[2]);
            g_text(&cv, x0 + m, ty, GF_S, b, sounding ? FM_INK : FM_MID);
            engine_selector(a, x0 + W - m, ty - 3, "Formant", FM_INK, 0);
            goto bar_done;
        }
        g_fill(&cv, x0 + m, by, tw, hb, FM_INK);
        g_text_box(&cv, x0 + m, by, tw - kb, hb, GF_S, "Formant", FM_BG, 0);
        if (kb) { const int kx = x0 + m + tw - kb, ky = by + (hb - 16) / 2; keycap_n(kx, ky, "B", 0); keycap_n(kx + keycap_w("B") - 6 + 2, ky, "N", 0); }
        g_fill(&cv, x0 + m + tw + 4, by + hb / 2, big_scr ? 40 : 18, 1, FM_DIM);
        snprintf(b, sizeof b, "%d  %d  %d Hz", (int)st.f[0], (int)st.f[1], (int)st.f[2]);
        g_text(&cv, x0 + W - m - g_text_w(GF_S, b), ty, GF_S, b, sounding ? FM_INK : FM_MID);
    bar_done:;
    }
    {   /* the well */
        const int wx = x0 + m, ww = W - 2 * m;
        picture(wx, wy, ww, wh, big_scr, &st, sounding);
    }
    if (big_scr) ruler(x0 + m + 10, wy + wh + gap, W - 2 * m - 20, rh, &st);
    {   /* the tiles */
        int y = wy + wh + gap + (big_scr ? rh + gap : 0);
        for (k = 0; k < rows; k++) {
            const int n0 = k * 4, big = k == row, h = big ? tb : ts;
            int n = en->nparams - n0;
            if (!all && n0 >= en->page2) break;
            if (n > 4) n = 4;
            if (!all && n0 + n > en->page2) n = en->page2 - n0;
            for (c = 0; c < n; c++) {
                const int tw = (W - 2 * m - 3 * gap) / 4, tx = x0 + m + c * (tw + gap);
                tile(a, en, n0 + c, tx, y, tw, h, big);
            }
            y += h + gap;
        }
    }
    return 1;
}
#endif

/* the FM-1's EDIT: the glide in a screen (the vowel line, where the note starts and where it goes, a bar between when it moves), then VOWEL 2, MOVE, VEL */
int formant_edit_view(KApp *a)
{
    static const char *const L[4] = {"Vowel 2", "Move", "Vel", "Fade"};
    static const char *const V[5] = {"A", "E", "I", "O", "U"};
    KRect r;
    int k, rx, rw, ly, x0, x1;
    const uint32_t lit = SK_LCD_WAVE, dim = k_mix(sk.lcd, SK_LCD_WAVE, 62);
    if (a->page != K_PAGE_EDIT || k_track_missing(a, a->track) || k_engine_uid(a->sound[a->track]) != K_FORMANT_UID || !sk_geom() || !sg_fm1) return 0;
    sk_frame(a);
    r = sk_screen(K_ENGINE_NAME_KFMT, "Glide", 1);
    rx = r.x + 14; rw = r.w - 28; ly = r.y + r.h / 2 + 4;
    x0 = rx + k_param_get(a, K_PAGE_SOUND, KFMT_VOWL) * rw / 127;
    x1 = rx + k_param_get(a, K_PAGE_EDIT, KFMT_VOW2 - 8) * rw / 127;   /* (EDIT's first value) */
    g_fill(&cv, rx, ly, rw, 1, dim);
    for (k = 0; k < 5; k++) {
        const int lx = rx + k * rw / 4;
        g_fill(&cv, lx, ly - 3, 1, 7, dim);
        g_text(&cv, lx - g_text_w(GF_S, V[k]) / 2, ly + 8, GF_S, V[k], dim);
    }
    if (k_param_get(a, K_PAGE_EDIT, KFMT_MOVE - 8) && x1 != x0) {   /* it moves: a bar between, an arrowhead at the end */
        const int dir = x1 > x0 ? 1 : -1;
        g_fill(&cv, x0 < x1 ? x0 : x1, ly - 1, (x0 < x1 ? x1 - x0 : x0 - x1) + 1, 3, lit);
        for (k = 1; k <= 4; k++) g_fill(&cv, x1 - dir * k, ly - 1 - k, 1, 2 * k + 3, lit);
    }
    g_fill(&cv, x0 - 4, ly - 4, 9, 9, lit);   /* where it starts */
    g_fill(&cv, x0 - 2, ly - 2, 5, 5, sk.lcd);
    g_fill(&cv, x0 - 1, ly - 1, 3, 3, lit);
    sk_rows(a, K_PAGE_EDIT, L, 4);
    return 1;
}

/* the Formant's SOUND page by the screen: the FM-1's own, else the wide one; 0: not this page, so the engine's vanilla one */
int formant_view(KApp *a)
{
    if (a->page != K_PAGE_SOUND || k_track_missing(a, a->track) || k_engine_uid(a->sound[a->track]) != K_FORMANT_UID) return 0;
    if (sk_geom() && sg_fm1) return formant_view_fm1(a);
#ifndef KREISEL_BITMAP_FONT
    return formant_view_wide(a);
#else
    return 0;
#endif
}
