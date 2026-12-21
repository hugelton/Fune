/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* MOTION: the track's events of the pattern in hand, a row each, and an add row. */
#include "draw_int.h"

void page_motion(KApp *a)
{
    uint8_t idx[K_MOTIONS];
    const int t = a->track, pat = a->pattern[t] & 3;
    const int n = k_motion_rows(a, t, pat, idx, K_MOTIONS);
    const int rows = n + 1, vis = 7;
    int r, off = a->motion_off, sel = a->motion_sel;
    char line[28];
    KRect w = pic;
    if (sel < 0) sel = 0;
    if (sel > n) sel = n;
    if (sel < off) off = sel;
    if (sel >= off + vis) off = sel - vis + 1;
    if (off < 0) off = 0;
    well(w);
    snprintf(line, sizeof line, "T%d  %c  %s", t + 1, 'A' + pat, (a->motion_on >> t & 1u) ? "Play" : "Off");
    g_text_box(&cv, w.x + 4, w.y + 2, w.w - 8, 14, GF_S, line, th.text, 0);
    for (r = 0; r < vis && off + r < rows; r++) {
        const int row = off + r, y = w.y + 18 + r * 16, on = row == sel;
        if (row == n) snprintf(line, sizeof line, "+");
        else {
            const KMotion *m = &a->motion[idx[row]];
            snprintf(line, sizeof line, "%2d  %-4s  %d", (m->at & 15) + 1, k_motion_name(a, t, m->k), m->v);
        }
        if (on) g_rrect(&cv, w.x + 2, y, w.w - 4, 15, 3, th.sel);
        g_text_box(&cv, w.x + 6, y, w.w - 12, 15, GF_S, line, on ? th.ink : th.text, 0);
    }
}
