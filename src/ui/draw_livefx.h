/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* Live FX's look: the surface while FX is held (the FM-1, the Zero) and a computer's Live page. What it
 * shows comes in a KLiveView: ui_livefx_view makes it from the app (kreisel_live.h); tools/live_fx_mock.c fills one by hand. */
#ifndef KREISEL_DRAW_LIVEFX_H
#define KREISEL_DRAW_LIVEFX_H
#include "draw.h"

typedef struct {
    int8_t held[2];        /* the newest two effects playing (LFX_*), -1 none: named, drawn on the waveform */
    uint16_t keys;         /* the effects whose key is down (lit) */
    uint8_t depth[2];      /* their depth 0..100 (a key's strength; the pad's x) */
    uint16_t locked;       /* a bit an effect: locked on (the key pressed twice) */
    int8_t rate, target;   /* LFX_R*, LFX_T* */
    int8_t drum;           /* the drum track (its band stays on Drop), -1 none */
    int8_t since;          /* the bar (0..LFX_BARS-1) where the effect held began: Repeat's span starts there */
    uint8_t wave[LFX_BARS][4];   /* each bar: each track's share of the level, 0..100 (stacked: at most 200 in all) */
    int fingers;           /* the web pad: fingers down (0..2); finger i plays held[i] at depth[i] (x) and rate y_rate[i] */
    int8_t y_rate[2];
    uint32_t t;            /* the pad's spectrum: its scroll, in columns */
    uint16_t picked;       /* the Live page: the effects its pad plays (outlined) */
    uint8_t real;          /* the wave is the sound's (repeated already): Repeat only framed, not copied */
} KLiveView;

void lfx_pic(int k, int x, int y, int s, uint32_t col);   /* effect k's picture in an s x s box */
/* the FM-1's (and the Zero's) performance surface while FX is held: from the bottom of the screen, over the frame drawn last */
void ui_livefx_surface(const KApp *a, const KLiveView *v, int rise);   /* rise 0 .. 256: how far up */
void ui_livefx_view(const KApp *a, KLiveView *v);   /* the view of the app's Live FX */
void draw_live_surface(const KApp *a, int rise);    /* (draw_strip: FX held) */
#ifndef KREISEL_BITMAP_FONT
/* the web's Live page, in the page's box of the frame drawn last (not in the FM-1's image) */
void ui_livefx_page(const KApp *a, const KLiveView *v);
void draw_live_page(const KApp *a);   /* (ui_draw: the app's Live page up) */
int ui_livefx_finger(KApp *a, int id, int phase, int x, int y, uint32_t ms);   /* a finger on it: 1 taken */
#endif
#endif
