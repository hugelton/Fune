/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* The Sampler's SOUND page (Linux and macOS, K_WITH_SAMPLES; never the FM-1's build: this file is not in its groups). A look of its
 * own, after the owner's ask for something bold (2026-11-14): flat blocks of colour on black, the waveform as large as the screen
 * allows, few words. From the top: a bar (the engine's tag, the file, its length), the waveform (START, END and the loop marked
 * in their controls' colours, the voices' playheads; while recording, what comes in, in red, with the input's level), then the
 * controls as tiles, a colour a column: the row in hand full and large, the other row small. It is laid out from the screen's
 * size: the Cardputer Zero's 320 x 170 (the keys alone), the H700's 320 x 240, a desktop's 640 x 360 (the mouse: each tile a
 * target, and there EDIT's row too, as that screen joins the pages). */
#include "draw_int.h"
#if K_WITH_SAMPLES && !defined(KREISEL_BITMAP_FONT)
#include "sample/k_rec.h"
#include "sample/k_smp.h"
#include "sample/k_browse.h"
#include "sample/k_slice.h"
#define NVOICE_SHOWN 8

#define SM_BG 0x0B0B0B
#define SM_WELL 0x171716
#define SM_DIM 0x4C4B47
#define SM_PAPER 0xEEEBE3
#define SM_INK 0x111111
#define SM_RED 0xFF3B2F
static const uint32_t SM_COL[4] = {0xFF6A1F, 0xFFC93C, 0x2FC6B4, 0xEEEBE3};   /* the four columns: vermilion, sun, teal, paper */

KRect sampler_rec_btn, sampler_file_btn;
KRect sampler_rows[SAMPLER_ROWS];
int sampler_row_at[SAMPLER_ROWS], sampler_rows_n;
int sampler_live;   /* (the UI keeps drawing while the input is open: its level moves) */
static int gr;      /* the track plays the Granular (the same page, its own values and marks), not the Sampler */
static int sf;      /* the track plays the SoundFont (its file's presets and keys instead of a waveform) */

/* the min and max of each column, kept while the sample and the width stay */
static struct { const int16_t *f; uint32_t n; int w, ch; int16_t lo[1280], hi[1280]; } pk;
static void peaks(const int16_t *f, uint32_t n, int ch, int w)
{
    int x;
    if (w > 1280) w = 1280;
    if (pk.f == f && pk.n == n && pk.w == w && pk.ch == ch) return;
    pk.f = f; pk.n = n; pk.w = w; pk.ch = ch;
    for (x = 0; x < w; x++) {
        const uint32_t a = (uint32_t)((uint64_t)n * (uint32_t)x / (uint32_t)w), b0 = (uint32_t)((uint64_t)n * (uint32_t)(x + 1) / (uint32_t)w);
        const uint32_t b = b0 > a ? b0 : a + 1, st = (b - a) > 512 ? (b - a) / 512 : 1;   /* (a long file: 512 looks a column) */
        int lo = 0, hi = 0;
        uint32_t i;
        for (i = a; i < b && i < n; i += st) {
            const int v = ch == 2 ? (f[2 * i] + f[2 * i + 1]) / 2 : f[i];
            if (v < lo) lo = v;
            if (v > hi) hi = v;
        }
        pk.lo[x] = (int16_t)lo; pk.hi[x] = (int16_t)hi;
    }
}

/* column k's bar about the middle line, the same either way: the largest swing of it and its neighbours (a silhouette, not the
 * stripes a sound's cycles make when a column holds less than one of them), amp px up and down */
static void wave_col(int x, int k, int yc, int amp, uint32_t col)
{
    int q, a = 0, y0, y1;
    for (q = k - 1; q <= k + 1; q++) if (q >= 0 && q < pk.w) { const int m2 = -pk.lo[q] > pk.hi[q] ? -pk.lo[q] : pk.hi[q]; if (m2 > a) a = m2; }
    y0 = yc - (a * amp >> 15); y1 = yc + (a * amp >> 15) + 1;
    if (y1 <= y0) y1 = y0 + 1;
    g_fill(&cv, x, y0, 1, y1 - y0, col);
}

static void secs(char *b, size_t n, uint32_t frames, uint32_t rate)   /* "2.31s", "45ms" */
{
    const uint32_t ms = rate ? (uint32_t)((uint64_t)frames * 1000u / rate) : 0;
    if (ms < 1000) snprintf(b, n, "%ums", (unsigned)ms);
    else snprintf(b, n, "%u.%02us", (unsigned)(ms / 1000), (unsigned)(ms % 1000 / 10));
}

static void meter(int x, int y, int w, int h, int lvl)   /* the input's level: 6 dB a step, the top two steps red */
{
    int bits = 0, k;
    while (bits < 15 && (lvl >> bits)) bits++;
    for (k = 0; k < 15; k++) {
        const int sy = y + h - (k + 1) * h / 15, sh = h / 15 - 1 > 0 ? h / 15 - 1 : 1;
        g_fill(&cv, x, sy, w, sh, k < bits ? (k >= 13 ? SM_RED : SM_PAPER) : 0x262624);
    }
}

/* where the track's file plays (k_smp_span), from its values wherever they sit (SOUND's, EDIT's) */
static int pval(KApp *a, int k)   /* the Sampler's value k, wherever it sits */
{
    const KEngine *en = k_engine_at(a->sound[a->track]);
    return k < en->page2 ? k_param_get(a, K_PAGE_SOUND, k) : k_param_get(a, K_PAGE_EDIT, k - en->page2);
}
static int span(KApp *a, const KSample *s, int64_t *st, int64_t *e, int64_t *l)
{
    if (gr) return k_smp_span(s->nframes, pval(a, KGRN_STRT), pval(a, KGRN_END), 0, 0, 0, st, e, l);
    return k_smp_span(s->nframes, pval(a, KSMP_STRT), pval(a, KSMP_END), pval(a, KSMP_LPST), pval(a, KSMP_SFIN), pval(a, KSMP_EFIN), st, e, l);
}
/* the slices of the span (MODE SLICE / AUTO, as the engine cuts them): how many, b[0 .. count]; 0 in KEYS */
static int slices(KApp *a, const KSample *s, int64_t *b)
{
    int64_t st, e, l;
    const int mode = gr ? KSMP_KEYS : pval(a, KSMP_MODE);
    if (mode == KSMP_KEYS || !span(a, s, &st, &e, &l)) return 0;
    return k_slice_bounds(st, e, pval(a, KSMP_SLCS), mode == KSMP_AUTO ? s->onset : 0, s->onset_str, s->nonset, b);
}

/* the value as a tile shows it: a position as time in the file, an enum's name as a word */
static void tile_value(KApp *a, const KEngine *en, int i, const KSample *s, char *b, size_t n)
{
    const KParamDesc *d = &en->edit[i];
    const KPage pg = i < en->page2 ? K_PAGE_SOUND : K_PAGE_EDIT;   /* (EDIT's half: read as EDIT's items, where SOUND does not show them) */
    const int ii = i < en->page2 ? i : i - en->page2, v = k_param_get(a, pg, ii);
    const char *unit = "";
    char val[16];
    if (s && gr && (i == KGRN_STRT || i == KGRN_END || i == KGRN_POS)) {   /* the Granular's: where, in the file */
        int64_t st, e, l;
        if (span(a, s, &st, &e, &l)) { secs(b, n, (uint32_t)(i == KGRN_STRT ? st : i == KGRN_END ? e : st + (e - st) * v / 127), s->rate); return; }
    }
    if (sf && i == KSF2_PRST) {   /* the preset: bank and program, as the file numbers them */
        const KSf2 *f = k_smp_sf2(a->track);
        if (f && v >= 0 && (uint32_t)v < f->npresets) { snprintf(b, n, "%u:%u", (unsigned)f->presets[v].bank, (unsigned)f->presets[v].prog); return; }
    }
    if (gr || sf) goto plain;
    if (s && (i == KSMP_STRT || i == KSMP_END || i == KSMP_LPST)) {   /* where, in the file */
        int64_t st, e, l;
        if (span(a, s, &st, &e, &l)) { secs(b, n, (uint32_t)(i == KSMP_STRT ? st : i == KSMP_END ? e : l), s->rate); return; }
    }
    if (s && (i == KSMP_SFIN || i == KSMP_EFIN)) {   /* the fine pair: how far it moves its mark, in ms */
        const int64_t us = (int64_t)s->nframes * v * 1000000 / 16384 / (s->rate ? s->rate : 1);
        const int64_t q = us < 0 ? -us : us;
        if (q < 10000) snprintf(b, n, "%c%d.%dms", us < 0 ? '-' : '+', (int)(q / 1000), (int)(q % 1000 / 100));
        else snprintf(b, n, "%c%dms", us < 0 ? '-' : '+', (int)(q / 1000));
        if (!v) snprintf(b, n, "0");
        return;
    }
    if (s && i == KSMP_SLCS && pval(a, KSMP_MODE) == KSMP_AUTO) {   /* the hits found, of those asked for */
        int64_t bd[K_SLICE_MAX + 1];
        const int c = slices(a, s, bd);
        if (c && c < v) { snprintf(b, n, "%d/%d", c, v); return; }
    }
plain:
    if (d->fmt == KF_ONOFF) { snprintf(b, n, "%s", k_switch_name(d, v)); return; }
    ui_item_value(a, pg, ii, val, sizeof val, &unit);
    snprintf(b, n, "%s%s", val, d->fmt == KF_ENUM ? "" : unit);
    if (d->fmt == KF_ENUM && strlen(b) > 2) { size_t q; for (q = 1; b[q]; q++) if (b[q] >= 'A' && b[q] <= 'Z') b[q] = (char)(b[q] + 32); }   /* "Fwd", "Ping"; LP stays */
}

/* one tile: big (the row in hand: the colour full, the value large) or small (a strip of the colour, one line) */
static void tile(KApp *a, const KEngine *en, int i, int x, int y, int w, int h, uint32_t col, int big, const KSample *s)
{
    const KParamDesc *d = &en->edit[i];
    const int hot = hot_param(a, i) || touched_recent(a, i), v = i < en->page2 ? k_param_get(a, K_PAGE_SOUND, i) : k_param_get(a, K_PAGE_EDIT, i - en->page2);
    static const char *const NAME[KSMP_NPARAMS] = {"Start", "End", "Loop", "Loop st", "Start fine", "End fine", "Mode", "Slices",
                                                   "Root", "Tune", "Dir", "Key", "Cutoff", "Res", "Type", "Env", "Level", "Vel"};   /* (words, not the cards' four capitals) */
    static const char *const GNAME[KGRN_NPARAMS] = {"Position", "Size", "Density", "Spray", "Speed", "Jitter", "Root", "Tune",
                                                   "Start", "End", "Key", "Reverse", "Cutoff", "Res", "Type", "Env", "Level", "Vel"};
    char val[24];
    static const char *const SNAME[KSF2_NPARAMS] = {"Preset", "Tune", "Cutoff", "Res", "Type", "Env", "Level", "Vel"};
    const char *name = sf ? (i < KSF2_NPARAMS ? SNAME[i] : "") : gr ? (i < KGRN_NPARAMS ? GNAME[i] : "") : i < KSMP_NPARAMS ? NAME[i] : ui_item_name(a, K_PAGE_SOUND, i);
    tile_value(a, en, i, s, val, sizeof val);
    if (big) {
        const uint32_t ink = SM_INK;
        g_fill(&cv, x, y, w, h, col);
        g_text(&cv, x + 4, y + 1, GF_S, name, k_mix(col, ink, 70));
        g_text(&cv, x + 4, y + h - g_text_h(GF_M) - 2, GF_M, val, ink);
        if (d->fmt != KF_ENUM && d->fmt != KF_ONOFF && d->max > d->min) {   /* how far: a bar along the foot */
            const int fw = (int)((int64_t)(v - d->min) * (w - 2) / (d->max - d->min));
            g_fill(&cv, x + 1, y + h - 2, w - 2, 1, k_mix(col, ink, 30));
            g_fill(&cv, x + 1, y + h - 2, fw, 1, ink);
        }
    } else {
        g_fill(&cv, x, y, w, h, 0x1C1C1B);
        g_fill(&cv, x, y, 3, h, col);
        const int vw = g_text_w(GF_S, val);
        g_text(&cv, x + w - 4 - vw, y + (h - g_text_h(GF_S)) / 2, GF_S, val, SM_PAPER);
        text_fit(x + 7, y + (h - g_text_h(GF_S)) / 2, GF_S, name, w - 11 - vw - 4, SM_DIM);   /* (the value first: the name gives way) */
    }
    if (hot) {   /* the one the keys turn: a frame of paper (black inside a lit tile) */
        const uint32_t fc = big ? SM_INK : SM_PAPER;
        g_fill(&cv, x, y, w, 2, fc); g_fill(&cv, x, y + h - 2, w, 2, fc); g_fill(&cv, x, y, 2, h, fc); g_fill(&cv, x + w - 2, y, 2, h, fc);
    }
    k_set_bounds(a, K_NODE_PARAM, i, (KRect){(int16_t)x, (int16_t)y, (int16_t)w, (int16_t)h});
}

/* the file browser (k_browse.h, TOOLS on the page): the folder's files down the left, a name and its length a row, the one in hand
 * on paper; at the right, on a screen wide enough, the waveform of the one in hand (the track has it already: the keys play it) */
static void browse_body(KApp *a, int x, int y, int w, int h, const KSample *s, int big_scr)
{
    const int n = k_browse_count(), sel = k_browse_sel(), rh = big_scr ? 20 : 15, pw = w >= 300 ? w * 2 / 5 : 0, lw = w - (pw ? pw + 6 : 0);
    const int vis = h / rh < SAMPLER_ROWS ? h / rh : SAMPLER_ROWS;
    int first = sel - vis / 2, i;
    char b[24], nm[K_SMP_NAME];
    (void)a;
    sampler_rows_n = 0;
    g_fill(&cv, x, y, w, h, SM_WELL);
    if (!n) {
        const int ty = y + h / 2 - g_text_h(GF_S);
        g_text_box(&cv, x, ty, w, 15, GF_S, "No WAV files", SM_PAPER, 0);
        text_fit(x + 8, ty + 18, GF_S, k_smp_dir(), w - 16, SM_DIM);
        return;
    }
    if (first > n - vis) first = n - vis;
    if (first < 0) first = 0;
    for (i = 0; i < vis && first + i < n; i++) {
        const int f = first + i, ry = y + i * rh, on = f == sel, ty = ry + (rh - g_text_h(GF_S)) / 2;
        const uint32_t ms = k_browse_ms(f), ink = on ? SM_INK : SM_PAPER;
        size_t l;
        int vw = 0;
        const int kd = k_browse_kind(f);
        snprintf(nm, sizeof nm, "%s", k_browse_name(f));
        l = strlen(nm);
        if (kd == K_BROWSE_FILE && l > 4) nm[l - 4] = 0;   /* (no ".wav": every one is) */
        else if (kd == K_BROWSE_DIR && l + 1 < sizeof nm) { nm[l] = '/'; nm[l + 1] = 0; }   /* a folder: "drums/" */
        if (on) g_fill(&cv, x, ry, lw, rh, SM_PAPER);
        else if (i) g_fill(&cv, x + 6, ry, lw - 12, 1, 0x232322);
        if (ms) {
            secs(b, sizeof b, ms, 1000);
            vw = g_text_w(GF_S, b);
            g_text(&cv, x + lw - 6 - vw, ty, GF_S, b, on ? SM_INK : SM_DIM);
        }
        if (on) g_fill(&cv, x, ry, 3, rh, SM_COL[0]);
        text_fit(x + 8, ty, GF_S, nm, lw - 16 - vw - 6, kd != K_BROWSE_FILE && !on ? SM_COL[2] : ink);
        sampler_rows[sampler_rows_n] = (KRect){(int16_t)x, (int16_t)ry, (int16_t)lw, (int16_t)rh};
        sampler_row_at[sampler_rows_n++] = f;
    }
    if (n > vis) {   /* where the window is in the list: a thin bar at the list's right edge */
        const int bh = h * vis / n < 6 ? 6 : h * vis / n, by = y + (h - bh) * first / (n - vis);
        g_fill(&cv, x + lw - 2, by, 2, bh, SM_DIM);
    }
    if (pw && s) {   /* the one in hand */
        const int px = x + lw + 6, yc = y + h / 2, amp = h / 2 - 4;
        int k;
        g_fill(&cv, px - 6, y, 6, h, SM_BG);
        peaks(s->frames, s->nframes, s->channels, pw);
        g_fill(&cv, px, yc, pw, 1, 0x262624);
        for (k = 0; k < pk.w; k++) wave_col(px + k, k, yc, amp, SM_PAPER);
        snprintf(b, sizeof b, "%u Hz%s", (unsigned)s->rate, s->channels == 2 ? " st" : "");
        g_text(&cv, px + 4, y + h - g_text_h(GF_S) - 2, GF_S, b, SM_DIM);
    }
}

int sampler_view(KApp *a)
{
    const int t = a->track;
    const KEngine *en;
    const KSample *s;
    const int x0 = whole.x, y0 = whole.y, W = whole.w, H = whole.h, big_scr = H >= 200;
    const int all = (a->lay & K_LAY_SYNTH_ALL) != 0;   /* (a screen that joins EDIT to SOUND: its row too) */
    const int m = big_scr ? 8 : 4, hb = big_scr ? 24 : 17, gap = big_scr ? 6 : 3;
    const int rows = all ? (k_engine_at(a->sound[t])->nparams + 3) / 4 : 2, row = a->win / 4;
    const int tb = big_scr ? 40 : 34, ts = big_scr ? 24 : 17;   /* a big tile's height, a small one's */
    const int th_all = tb + (rows - 1) * (ts + gap);
    const int wy = y0 + m + hb + gap, wh = H - (wy - y0) - gap - th_all - m;
    const int rec = k_rec_state(), live = k_rec_live(), browsing = k_browse_is_open() && k_browse_track() == a->track;
    char b[64];
    int k, c;
    if (a->page != K_PAGE_SOUND || k_track_missing(a, t) || !K_UID_SAMPLED(k_engine_uid(a->sound[t])) || W < 200 || H < 120) return 0;
    gr = k_engine_uid(a->sound[t]) == K_GRANULAR_UID;
    sf = k_engine_uid(a->sound[t]) == K_SF2_UID;
    en = k_engine_at(a->sound[t]);
    s = k_smp_sample(t);
    sampler_live = live;
    sampler_rec_btn.w = 0;
    sampler_file_btn.w = 0;
    sampler_rows_n = 0;
    g_fill(&cv, x0, y0, W, H, SM_BG);
    {   /* the bar: the tag, the file, its length; with a pointer or a finger, Rec at the right (the keys have REC) */
        const char *tag = sf ? "SoundFont" : gr ? "Granular" : "Sampler";
        const int kb = (prof->input & K_IN_KEYBOARD) && !(prof->input & (K_IN_PAD | K_IN_TOUCH | K_IN_MOUSE)) ? 2 * (keycap_w("B") - 6) + 6 : 0;   /* a keyboard
                                                 * alone: b n, the engine's keys, as caps in the tag (2026-11-20) */
        const int tw = g_text_w(GF_S, tag) + 14 + kb, by = y0 + m, ty = by + (hb - g_text_h(GF_S)) / 2;
        const int btn = (prof->input & (K_IN_MOUSE | K_IN_TOUCH)) != 0;
        const char *bl = rec != K_REC_IDLE ? "Stop" : "Rec";
        const int rw = btn ? g_text_w(GF_S, bl) + 18 : 0, re = x0 + W - m - (btn ? rw + 8 : 0);   /* (the right edge of the words) */
        int nx;
        g_fill(&cv, x0 + m, by, tw, hb, SM_COL[0]);
        g_text_box(&cv, x0 + m, by, tw - kb, hb, GF_S, tag, SM_INK, 0);
        if (kb) { const int kx = x0 + m + tw - kb, ky = by + (hb - 16) / 2; keycap_n(kx, ky, "B", 0); keycap_n(kx + keycap_w("B") - 6 + 2, ky, "N", 0); }
        if (browsing) {   /* the files: a teal block (red, asking: delete?), the folder, the one in hand's place among them */
            const int armed = k_browse_armed();
            const char *tag = armed ? "Delete?" : "Files";
            const int fw = g_text_w(GF_S, tag) + 14, cnt = k_browse_count(), fx = x0 + m + tw + 3;
            int cw;
            g_fill(&cv, fx, by, fw, hb, armed ? SM_RED : SM_COL[2]);
            g_text_box(&cv, fx, by, fw, hb, GF_S, tag, armed ? 0xFFFFFF : SM_INK, 0);
            if (armed && (prof->input & K_IN_KEYBOARD)) keycap(fx + fw + 6, by + (hb - 16) / 2, "R", 0);
            if (cnt) snprintf(b, sizeof b, "%d / %d", k_browse_sel() + 1, cnt); else b[0] = 0;
            cw = g_text_w(GF_S, b);
            g_text(&cv, x0 + W - m - cw, ty, GF_S, b, SM_PAPER);
            if (!armed && k_browse_folder()[0]) text_fit(fx + fw + 8, ty, GF_S, k_browse_folder(), x0 + W - m - cw - 8 - (fx + fw + 8), SM_PAPER);
            browse_body(a, x0 + m, wy, W - 2 * m, y0 + H - m - wy, s, big_scr);
            return 1;
        }
        if (sf && k_smp_sf2(t)) {   /* the SoundFont: the file, how many presets */
            const KSf2 *f = k_smp_sf2(t);
            const char *nm = strrchr(k_smp_path(t), '/') ? strrchr(k_smp_path(t), '/') + 1 : k_smp_path(t);
            int lw;
            snprintf(b, sizeof b, "%u presets", (unsigned)f->npresets);
            lw = g_text_w(GF_S, b);
            nx = x0 + m + tw + 8;
            g_text(&cv, re - lw, ty, GF_S, b, SM_PAPER);
            text_fit(nx, ty, GF_S, nm, re - lw - 8 - nx, SM_PAPER);
            sampler_file_btn = (KRect){(int16_t)nx, (int16_t)by, (int16_t)(re - lw - 8 - nx), (int16_t)hb};
        } else if (sf || rec != K_REC_IDLE || !s) {   /* recording, or nothing yet: a block saying so */
            const char *w = sf ? (k_smp_path(t)[0] ? "Missing" : "Empty") : rec == K_REC_ON ? "Rec" : rec == K_REC_WAIT ? "Wait" : k_smp_path(t)[0] ? "Missing" : "Empty";
            const uint32_t bc = rec == K_REC_ON ? SM_RED : rec == K_REC_WAIT ? (now / 400 & 1 ? SM_RED : 0x5A1712) : 0x2A2A28;
            const int ww = g_text_w(GF_S, w) + 14;
            g_fill(&cv, x0 + m + tw + 3, by, ww, hb, bc);
            g_text_box(&cv, x0 + m + tw + 3, by, ww, hb, GF_S, w, rec != K_REC_IDLE ? 0xFFFFFF : SM_PAPER, 0);
            nx = x0 + m + tw + 3 + ww + 8;
            if (rec == K_REC_IDLE) sampler_file_btn = (KRect){(int16_t)nx, (int16_t)by, (int16_t)(re - nx), (int16_t)hb};
            if (rec == K_REC_IDLE && k_smp_path(t)[0]) text_fit(nx, ty, GF_S, k_smp_path(t), re - nx, SM_DIM);
            else if (rec == K_REC_IDLE && !btn && (prof->input & K_IN_KEYBOARD)) keycap(nx, by + (hb - 16) / 2, "R", 0);
            if (rec == K_REC_ON) {   /* the time taken */
                secs(b, sizeof b, k_rec_frames(), k_rec_rate());
                g_text(&cv, re - g_text_w(GF_S, b), ty, GF_S, b, SM_RED);
            }
        } else {
            const int lw = (secs(b, sizeof b, s->nframes, s->rate), g_text_w(GF_S, b));
            nx = x0 + m + tw + 8;
            g_text(&cv, re - lw, ty, GF_S, b, SM_PAPER);
            text_fit(nx, ty, GF_S, s->name, re - lw - 8 - nx, SM_PAPER);
            sampler_file_btn = (KRect){(int16_t)nx, (int16_t)by, (int16_t)(re - lw - 8 - nx), (int16_t)hb};   /* (a click: the files) */
        }
        if (btn && !sf) {
            const int rx = x0 + W - m - rw;
            g_fill(&cv, rx, by, rw, hb, rec != K_REC_IDLE ? SM_PAPER : SM_RED);
            g_text_box(&cv, rx, by, rw, hb, GF_S, bl, rec != K_REC_IDLE ? SM_INK : 0xFFFFFF, 0);
            sampler_rec_btn = (KRect){(int16_t)rx, (int16_t)by, (int16_t)rw, (int16_t)hb};
        }
    }
    {   /* the waveform */
        const int mw = live ? (big_scr ? 8 : 5) : 0, wx = x0 + m, ww = W - 2 * m - (mw ? mw + 3 : 0), yc = wy + wh / 2, amp = wh / 2 - 3;
        g_fill(&cv, wx, wy, ww, wh, SM_WELL);
        if (!sf) g_fill(&cv, wx, yc, ww, 1, 0x262624);
        if (sf) {   /* the SoundFont: the preset's name large, its zones over the keys, the keys sounding */
            const KSf2 *f = k_smp_sf2(t);
            const int pr = pval(a, KSF2_PRST), lo = 21, hi = 108, nk = hi - lo + 1;
            const int kh = wh / 3 > 12 ? wh / 3 : 12, ky = wy + wh - kh - 3, kx = wx + 4, kw = ww - 8;
            uint8_t on[NVOICE_SHOWN];
            const int non = k_audio_track_notes(t, on, NVOICE_SHOWN);
            if (f && pr >= 0 && (uint32_t)pr < f->npresets) {
                const KSf2Preset *P = &f->presets[pr];
                uint32_t zi;
                int lane = 0;
                snprintf(b, sizeof b, "%s", P->name);
                text_fit(wx + 8, wy + 6, GF_M, b, ww - 16, SM_PAPER);
                for (zi = P->zone0; zi < P->zone0 + P->nzone && lane < 64; zi++, lane++) {   /* each zone a bar over its keys, in turn down */
                    const KSf2Zone *z = &f->zones[zi];
                    const int l0 = z->lokey < lo ? lo : z->lokey, h0 = z->hikey > hi ? hi : z->hikey;
                    const int lanes = (ky - 3 - (wy + 8 + g_text_h(GF_M) + 4)) / 4 > 1 ? (ky - 3 - (wy + 8 + g_text_h(GF_M) + 4)) / 4 : 1;
                    const int zy = ky - 4 - (lane % lanes) * 4;
                    if (h0 < l0) continue;
                    g_fill(&cv, kx + (l0 - lo) * kw / nk, zy, (h0 - l0 + 1) * kw / nk - 1 > 1 ? (h0 - l0 + 1) * kw / nk - 1 : 1, 3, SM_COL[zi % 4 == 3 ? 2 : zi % 3]);
                    g_fill(&cv, kx + (z->root - lo) * kw / nk, zy, 1, 3, SM_INK);   /* (its root) */
                }
            } else {
                const char *w = !f ? (k_smp_path(t)[0] ? "Missing" : "No file") : "No preset";
                g_text_box(&cv, wx, wy + wh / 3 - 8, ww, 16, GF_S, w, SM_DIM, 0);
            }
            for (k = 0; k < nk; k++) {   /* the keys: white and black, the sounding ones in vermilion */
                const int key = lo + k, x = kx + k * kw / nk, w = (k + 1) * kw / nk - k * kw / nk, pc = key % 12;
                const int black = pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
                int lit = 0, q;
                for (q = 0; q < non; q++) if (on[q] == key) lit = 1;
                g_fill(&cv, x, ky, w > 1 ? w - (w > 2) : 1, kh, lit ? SM_COL[0] : black ? 0x2A2A28 : 0x8C8A84);
                if (pc == 0) g_fill(&cv, x, ky + kh, 1, 2, SM_DIM);
            }
        } else if (rec != K_REC_IDLE) {   /* what comes in, in red, the whole of it across */
            const uint32_t n = k_rec_frames();
            if (n > 1) {
                const int16_t *f = k_rec_data();
                const int w = (int)(n < (uint32_t)ww ? n : (uint32_t)ww);
                peaks(f, n, 1, w);
                for (k = 0; k < w; k++) wave_col(wx + k, k, yc, amp, SM_RED);
                pk.f = 0;   /* (it grows: looked at again next frame) */
            }
        } else if (s && gr) {   /* the Granular: START .. END lit, POS a vermilion bar, SPRY a field about it (the wave brightest there), each grain a tick */
            const int64_t n = s->nframes;
            int64_t st = 0, e = n, l;
            uint32_t at[48];
            int nh;
            span(a, s, &st, &e, &l);
            {
                const int64_t sp = e - st, pos = st + sp * pval(a, KGRN_POS) / 127, half = sp * pval(a, KGRN_SPRY) / 254;
                const int xs = wx + (int)(st * ww / n), xe = wx + (int)(e * ww / n), xp = wx + (int)(pos * ww / n);
                const int f0 = wx + (int)((pos - half < st ? st : pos - half) * ww / n), f1 = wx + (int)((pos + half > e ? e : pos + half) * ww / n);
                peaks(s->frames, s->nframes, s->channels, ww);
                if (f1 > f0) g_fill(&cv, f0, wy, f1 - f0, wh, k_mix(SM_WELL, SM_COL[3], 14));   /* the spray: a field, the wave lit in it */
                for (k = 0; k < pk.w; k++) {
                    const int px = wx + k;
                    wave_col(px, k, yc, amp, px >= f0 && px <= f1 && px >= xs && px < xe ? SM_PAPER : px >= xs && px < xe ? k_mix(SM_PAPER, SM_DIM, 60) : SM_DIM);
                }
                g_fill(&cv, xs, wy, 1, wh, SM_DIM); g_fill(&cv, xe - 1, wy, 1, wh, SM_DIM);
                g_fill(&cv, xp, wy, 2, wh, SM_COL[0]); g_fill(&cv, xp, wy, 7, 7, SM_COL[0]);
            }
            nh = k_audio_granular_heads(t, at, 48);
            for (k = 0; k < nh; k++) g_fill(&cv, wx + (int)((int64_t)at[k] * ww / n), wy + wh / 4, 1, wh / 2, SM_COL[1]);   /* (SIZE's colour) */
            if (nh) sampler_live = 1;
        } else if (s) {
            const int64_t n = s->nframes;
            int64_t st = 0, e = n, ls64 = 0;
            int64_t bd[K_SLICE_MAX + 1];
            const int nsl = slices(a, s, bd);
            const int loop = nsl ? 0 : pval(a, KSMP_LOOP), sp = span(a, s, &st, &e, &ls64), ls = (int)ls64;
            const int xs = wx + (int)(st * ww / n), xe = wx + (int)(e * ww / n), xl = wx + (int)(ls * ww / n);
            uint32_t at[8];
            int nh;
            peaks(s->frames, s->nframes, s->channels, ww);
            if (loop) g_fill(&cv, xl, wy, xe - xl, wh, k_mix(SM_WELL, SM_COL[2], 22));   /* the loop: a teal field */
            for (k = 0; k < pk.w; k++) {
                const int px = wx + k;
                wave_col(px, k, yc, amp, px >= xs && px < xe ? SM_PAPER : SM_DIM);
            }
            /* the marks: a bar the height of the well, a block at its head in the control's colour */
            g_fill(&cv, xs, wy, 2, wh, SM_COL[0]); g_fill(&cv, xs, wy, 7, 7, SM_COL[0]);
            g_fill(&cv, xe - 2, wy, 2, wh, SM_COL[1]); g_fill(&cv, xe - 7, wy + wh - 7, 7, 7, SM_COL[1]);
            if (loop) { g_fill(&cv, xl, wy + 7, 1, wh - 7, SM_COL[2]); g_fill(&cv, xl, wy + wh - 7, 7, 7, SM_COL[2]); }
            if (nsl) {   /* the slices: a teal line at each start inside, its number at the top where there is room */
                const int sw = ww * (int)(e - st) / (int)(n ? n : 1) / nsl;
                for (k = 0; k < nsl; k++) {
                    const int bx = wx + (int)(bd[k] * ww / n), bx1 = wx + (int)(bd[k + 1] * ww / n);
                    if (k) g_fill(&cv, bx, wy + 8, 1, wh - 8, SM_COL[2]);
                    if (sw >= (big_scr ? 16 : 13) && bx1 - bx >= (big_scr ? 14 : 11)) {
                        snprintf(b, sizeof b, "%d", k + 1);
                        g_text(&cv, bx + 3, wy + wh - g_text_h(GF_S) - 2, GF_S, b, SM_COL[2]);
                    }
                }
            }
            nh = k_audio_sampler_heads(t, at, 8);
            for (k = 0; k < nh; k++) g_fill(&cv, wx + (int)((int64_t)at[k] * ww / n), wy, 1, wh, 0xFFFFFF);
            if (nh) sampler_live = 1;
        }
        if (mw) meter(wx + ww + 3, wy, mw, wh, k_rec_level());
    }
    {   /* the tiles: SOUND's two rows (and EDIT's, where the screen joins them), the row in hand large */
        int y = wy + wh + gap;
        for (k = 0; k < rows; k++) {
            const int r = k, n0 = r * 4, big = r == row, h = big ? tb : ts;
            int n = en->nparams - n0;
            if (!all && n0 >= en->page2) break;
            if (n > 4) n = 4;
            if (!all && n0 + n > en->page2) n = en->page2 - n0;
            for (c = 0; c < n; c++) {
                const int tw = (W - 2 * m - 3 * gap) / 4, tx = x0 + m + c * (tw + gap);
                tile(a, en, n0 + c, tx, y, tw, h, SM_COL[c], big, s);
            }
            y += h + gap;
        }
    }
    return 1;
}
#endif
