/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* Live FX mockups (step 1), drawn by the real renderer over real frames, the effect state fake:
 *   kreisel_live_fx_mock outdir
 * fm1_low, fm1_repeat_8, fm1_drop, zero_low (the performance surface, FX held over HOME); web_{desktop,phone}_{two,idle} (the Live
 * page, the web app's canvas at its scale, its touch surface under the page). Built only with -DKREISEL_LIVE_FX=ON. */
#include "draw.h"
#include "draw_livefx.h"
#include "kreisel_engine.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t crc_tab[256];
static uint32_t crc_upd(uint32_t c, const uint8_t *p, size_t n) { while (n--) c = crc_tab[(c ^ *p++) & 255u] ^ (c >> 8); return c; }
static void be32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static void chunk(FILE *f, const char *type, const uint8_t *d, size_t n)
{
    uint8_t h[8]; uint32_t c;
    be32(h, (uint32_t)n); memcpy(h + 4, type, 4);
    fwrite(h, 1, 8, f);
    c = crc_upd(0xFFFFFFFFu, (const uint8_t *)type, 4);
    if (n) { fwrite(d, 1, n, f); c = crc_upd(c, d, n); }
    be32(h, ~c); fwrite(h, 1, 4, f);
}
static int write_png(const char *path, const GCanvas *cv)   /* (stored deflate; a scaled canvas at its pixels) */
{
    const int W = cv->s > 1 ? cv->pw : cv->w, H = cv->s > 1 ? cv->ph : cv->h;
    size_t rowb = 1 + (size_t)W * 3, raw = rowb * (size_t)H, nblk = (raw + 65534) / 65535, zn = 2 + raw + 5 * nblk + 4, i, o = 0, left;
    uint8_t *img = malloc(raw), *z = malloc(zn), ihdr[13];
    uint32_t a = 1, b = 0, n, k, c;
    FILE *f;
    int x, y;
    for (n = 0; n < 256; n++) { c = n; for (k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1; crc_tab[n] = c; }
    if (!img || !z) return 0;
    for (y = 0; y < H; y++) {
        uint8_t *r = img + rowb * (size_t)y;
        r[0] = 0;
        for (x = 0; x < W; x++) { uint32_t p = GPIX_RGB(cv->px[y * W + x]); r[1 + 3 * x] = (uint8_t)(p >> 16); r[2 + 3 * x] = (uint8_t)(p >> 8); r[3 + 3 * x] = (uint8_t)p; }
    }
    for (i = 0; i < raw; i++) { a = (a + img[i]) % 65521u; b = (b + a) % 65521u; }
    z[o++] = 0x78; z[o++] = 0x01;
    for (i = 0, left = raw; left;) {
        size_t m = left > 65535 ? 65535 : left;
        z[o++] = left == m; z[o++] = (uint8_t)m; z[o++] = (uint8_t)(m >> 8); z[o++] = (uint8_t)~m; z[o++] = (uint8_t)(~m >> 8);
        memcpy(z + o, img + i, m); o += m; i += m; left -= m;
    }
    be32(z + o, (b << 16) | a); o += 4;
    be32(ihdr, (uint32_t)W); be32(ihdr + 4, (uint32_t)H); ihdr[8] = 8; ihdr[9] = 2; ihdr[10] = ihdr[11] = ihdr[12] = 0;
    f = fopen(path, "wb");
    if (!f) { free(img); free(z); return 0; }
    fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
    chunk(f, "IHDR", ihdr, 13); chunk(f, "IDAT", z, o); chunk(f, "IEND", NULL, 0);
    fclose(f); free(img); free(z);
    return 1;
}

/* the app as the screenshots have it: four tracks of notes, track 2 the drums, playing */
static void song(KApp *a, const KProfile *p, uint32_t now)
{
    const int dr = K_ENGINE_COUNT - 1;
    int t, i;
    k_init(a); k_set_shown(a, p->shown); k_set_layout(a, k_profile_layout(p));
    a->sound[1] = dr;
    for (i = 0; i < K_ENGINE[dr].nparams; i++) a->params[1][K_PAGE_SOUND][4 + i] = K_ENGINE[dr].edit[i].def;
    for (t = 0; t < K_TRACKS; t++) {
        a->hit_ms[t] = now - 60u * (unsigned)(t + 1); a->hit_v[t] = (uint8_t)(95 - 20 * t);
        for (i = 0; i < K_STEPS; i += 2 + t % 2) k_roll_add(a, t, a->pattern[t], i, 48 + (i * 5 + t * 3) % 17, 1 + i % 3, 60 + (i * 11) % 60);
    }
    for (i = 0; i < K_LANES; i++) a->lane_on[1][i] = (uint16_t)(0x1111u << (i % 4)) | (uint16_t)(i * 0x0505u);
    a->playing = 1; a->step = 5; a->beat = 1; a->master = 80; a->battery = 3; a->out_lv[0] = 78; a->out_lv[1] = 93;
}
/* a fixed fake signal: a bar of 4/4 as 32 slices; track 1 a bass line, 2 the drums (the kick each beat, the hats between), 3 chords
 * on the offbeats, 4 a pad */
static void fake_wave(KLiveView *v)
{
    static const uint8_t BASS[8] = {40, 34, 22, 30, 44, 26, 36, 20};
    int i;
    memset(v, 0, sizeof *v);
    v->held[0] = v->held[1] = -1; v->drum = 1; v->rate = LFX_R16; v->target = LFX_T_ALL; v->since = 20;
    for (i = 0; i < LFX_BARS; i++) {
        const int e = i % 8;
        v->wave[i][0] = (uint8_t)(BASS[i / 4] - e % 4 * 4);
        v->wave[i][1] = (uint8_t)(e == 0 ? 78 : e == 1 ? 56 : e == 2 ? 30 : e == 4 ? 24 : e == 5 ? 14 : 8);
        v->wave[i][2] = (uint8_t)(i % 8 >= 4 && i % 8 < 7 ? 30 - (i % 8 - 4) * 7 : 6);
        v->wave[i][3] = (uint8_t)(16 + (i * 7) % 9);
    }
}

static int surface_shot(const char *dir, const char *prof, const char *name, const KLiveView *v0)
{
    KLiveView vv = *v0, *v = &vv;
    if (v->held[0] >= 0) vv.keys |= (uint16_t)(1u << v->held[0]);
    const KProfile *p = k_profile_find(prof);
    KApp a; KCursorVisual c = {0}; char path[512]; const uint32_t now = 5000;
    song(&a, p, now);
    k_open_page(&a, K_PAGE_HOME); k_set_shown(&a, p->shown);
    if (!ui_draw_init(p, K_THEME_DARK)) return 1;
    ui_draw(&a, &c, now - 400); ui_draw(&a, &c, now);
    ui_livefx_surface(&a, v, 256);
    snprintf(path, sizeof path, "%s/%s_%s.png", dir, prof, name);
    if (!write_png(path, ui_draw_canvas())) { fprintf(stderr, "cannot write %s\n", path); return 1; }
    ui_draw_shutdown();
    printf("%s\n", path);
    return 0;
}
/* the web app's canvas: w x 520 units at scale 2 (a 1440 x 900 window: 831 units; an 844 x 390 phone at 2x: 1125), as app.html
 * lays it out; the page's box above its touch surface (draw_surface.c) */
static int web_shot(const char *dir, const char *size, int w, int desk, const char *name, const KLiveView *v)
{
    const unsigned in = desk ? (K_IN_TOUCH | K_IN_MOUSE | K_IN_KEYBOARD | K_IN_PAD) : K_IN_TOUCH;
    KApp a; KCursorVisual c = {0}; char path[512]; const uint32_t now = 5000;
    int pw, ph;
    const KProfile *p;
    ui_surface_set_desktop(desk);
    ui_surface_layout(w, 520, &pw, &ph);
    p = k_profile_custom_like("web", pw, ph, in);
    song(&a, p, now);
    k_open_page(&a, K_PAGE_MIXER); k_set_shown(&a, p->shown);
    if (!ui_draw_init(p, K_THEME_DARK)) return 1;
    ui_draw_set_scale(2);
    if (!ui_surface_init(2)) return 1;
    ui_draw(&a, &c, now - 400); ui_draw(&a, &c, now);
    ui_livefx_page(&a, v);
    snprintf(path, sizeof path, "%s/web_%s_%s.png", dir, size, name);
    if (!write_png(path, ui_surface_frame(&a, now))) { fprintf(stderr, "cannot write %s\n", path); return 1; }
    ui_draw_shutdown();
    printf("%s\n", path);
    return 0;
}

#include <time.h>
/* LFX_BENCH=1: the surface's cost against the frame under it (the HOME page drawn whole), on this computer: a ratio for the FM-1 */
static void bench(void)
{
    const KProfile *p = k_profile_find("fm1");
    KApp a; KCursorVisual c = {0}; KLiveView v; clock_t t0; double fr, sf; int i;
    song(&a, p, 5000); k_open_page(&a, K_PAGE_HOME); k_set_shown(&a, p->shown);
    fake_wave(&v); v.held[0] = LFX_LOW; v.depth[0] = 70;
    ui_draw_init(p, K_THEME_DARK);
    t0 = clock(); for (i = 0; i < 2000; i++) ui_draw(&a, &c, 5000u + (uint32_t)i * 16u); fr = (double)(clock() - t0) / CLOCKS_PER_SEC / 2000;
    t0 = clock(); for (i = 0; i < 2000; i++) ui_livefx_surface(&a, &v, 256); sf = (double)(clock() - t0) / CLOCKS_PER_SEC / 2000;
    printf("frame %.1f us, surface %.1f us (%.0f %%)\n", fr * 1e6, sf * 1e6, 100.0 * sf / fr);
    ui_draw_shutdown();
}
int main(int argc, char **argv)
{
    if (getenv("LFX_BENCH")) { bench(); return 0; }
    const char *dir = argc > 1 ? argv[1] : "build/live_fx";
    KLiveView v;
    int e = 0, i;
    fake_wave(&v); v.held[0] = LFX_LOW; v.depth[0] = 70; v.locked = 1u << LFX_WIDE;   /* Low held hard, Wide locked on */
    e |= surface_shot(dir, "fm1", "low", &v);
    e |= surface_shot(dir, "zero", "low", &v);
    fake_wave(&v); v.held[0] = LFX_REPEAT; v.depth[0] = 100; v.rate = LFX_R8; v.since = 16; v.locked = 1u << LFX_WIDE;   /* Repeat at 1/8, taken on the third beat */
    e |= surface_shot(dir, "fm1", "repeat_8", &v);
    fake_wave(&v); v.held[0] = LFX_DROP; v.depth[0] = 100; v.locked = 1u << LFX_ECHO;   /* Drop: the drums alone; Echo locked */
    e |= surface_shot(dir, "fm1", "drop", &v);
    fake_wave(&v); v.locked = 0; v.t = 40;   /* the web: idle; two fingers, Low and Repeat */
    e |= web_shot(dir, "desktop", 831, 1, "idle", &v);
    e |= web_shot(dir, "phone", 1125, 0, "idle", &v);
    v.held[0] = LFX_LOW; v.depth[0] = 72; v.y_rate[0] = LFX_R16;
    v.held[1] = LFX_REPEAT; v.depth[1] = 38; v.y_rate[1] = LFX_R8; v.rate = LFX_R8; v.fingers = 2;
    e |= web_shot(dir, "desktop", 831, 1, "two", &v);
    e |= web_shot(dir, "phone", 1125, 0, "two", &v);
    {   /* the sixteen pictures, large and small (a sheet: icons_*.png) */
        const KProfile *p = k_profile_custom(16 * 40 + 8, 104, K_IN_TOUCH);
        KApp a; KCursorVisual c = {0}; char path[512];
        song(&a, p, 5000);
        if (!ui_draw_init(p, K_THEME_DARK)) return 1;
        ui_draw_set_scale(2);
        ui_draw(&a, &c, 5000);
        {   GCanvas *cv = (GCanvas *)ui_draw_canvas();
            KTheme t; k_theme(&t, K_THEME_DARK);
            g_fill(cv, 0, 0, cv->w, cv->h, t.bg);
            for (i = 0; i < LFX_COUNT; i++) {
                const int x = 4 + i * 40;
                g_rrect(cv, x + 2, 4, 36, 36, 5, k_mix(t.bg, t.text, 12));
                lfx_pic(i, x + 8, 10, 24, t.text);
                g_rrect(cv, x + 13, 50, 15, 15, 3, k_mix(t.bg, t.text, 12));
                lfx_pic(i, x + 14, 51, 13, t.text);
                g_text_box(cv, x, 72, 40, 20, GF_S, k_live_name(i), t.mid, 0);
            }
        }
        snprintf(path, sizeof path, "%s/icons.png", dir);
        if (!write_png(path, ui_draw_canvas())) return 1;
        ui_draw_shutdown();
        printf("%s\n", path);
    }
    return e;
}
