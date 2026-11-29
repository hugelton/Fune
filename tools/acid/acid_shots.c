/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* The mockups of ACID's pages: the plugin loaded as the desktop loads it, its pages drawn by the
 * real renderer on the FM-1 (240 x 240), the Zero (320 x 170) and the web's surface (a desktop browser 1440 x 900, a phone 844 x
 * 390, as platforms/web/kreisel_web.c lays them out), at rest, with the second row of knobs in hand, and while an accented note
 * plays (the sweep's dot: the audio rendered first, then the frame).
 *   build/kreisel_acid_shots OUTDIR [acid.so] */
#include "kreisel.h"
#include "kreisel_audio.h"
#include "kreisel_plugin_load.h"
#include "draw.h"
#include "gfx.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t crc_tab[256];
static uint32_t crc_upd(uint32_t c, const uint8_t *p, size_t n) { while (n--) c = crc_tab[(c ^ *p++) & 255] ^ (c >> 8); return c; }
static void be32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static void chunk(FILE *f, const char *t, const uint8_t *d, uint32_t n)
{
    uint8_t h[4];
    uint32_t c;
    be32(h, n); fwrite(h, 1, 4, f); fwrite(t, 1, 4, f);
    c = crc_upd(0xFFFFFFFFu, (const uint8_t *)t, 4);
    if (n) { fwrite(d, 1, n, f); c = crc_upd(c, d, n); }
    be32(h, ~c); fwrite(h, 1, 4, f);
}
static void write_png(const char *path, const GCanvas *cv)   /* stored deflate blocks (as tools/ui_shots.c) */
{
    const size_t rowb = 1 + (size_t)cv->pw * 3, raw = rowb * (size_t)cv->ph, nblk = (raw + 65534) / 65535, zn = 2 + raw + 5 * nblk + 4;
    size_t i, o = 0, left;
    uint8_t *img = malloc(raw), *z = malloc(zn), ihdr[13];
    uint32_t a = 1, b = 0, c, n, k;
    FILE *f;
    int x, y;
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
    if (!f) { perror(path); exit(1); }
    fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
    chunk(f, "IHDR", ihdr, 13); chunk(f, "IDAT", z, (uint32_t)o); chunk(f, "IEND", 0, 0);
    fclose(f); free(img); free(z);
    printf("%s (%d x %d)\n", path, cv->pw, cv->ph);
}

static int acid;
static KApp app;
static KAudio au;
enum { AT_REST, ROW2, PLAYING };
/* a page of ACID's on a profile: track 1 plays it at its defaults, ENV 1 a gate */
static const GCanvas *frame(const KProfile *p, int surface, KPage page, int how)
{
    KCursorVisual c = {0};
    int k;
    k_init(&app);
    k_set_shown(&app, p->shown); k_set_layout(&app, k_profile_layout(p));
    app.sound[0] = acid;
    for (k = 0; k < k_engine_at(acid)->nparams; k++) app.params[0][K_PAGE_SOUND][4 + k] = k_engine_at(acid)->edit[k].def;
    app.params[0][K_PAGE_ENV1][0] = 0; app.params[0][K_PAGE_ENV1][1] = 50; app.params[0][K_PAGE_ENV1][2] = 100; app.params[0][K_PAGE_ENV1][3] = 20;
    app.track = 0;
    k_open_page(&app, page);
    if (how == ROW2) app.win = 4;
    if (how == PLAYING) {   /* an accented note, 0.12 s in: the plugin's sweep marks where it is */
        static float buf[2 * 5292];
        k_audio_init(&au, 44100);
        k_audio_sync(&au, &app);
        k_audio_note(&au, 0, 36, 127, 1);
        k_audio_render(&au, buf, 5292);
    }
    ui_draw(&app, &c, 5000);
    if (how == PLAYING) { static float b2[64]; k_audio_render(&au, b2, 32); }   /* (the dot shows while the sound moves) */
    ui_draw(&app, &c, 5016);
    return surface ? ui_surface_frame(&app, 5016) : ui_draw_canvas();
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : ".";
    char path[512];
    int i;
    acid = k_plugin_load_file(argc > 2 ? argv[2] : KREISEL_ACID);
    if (acid < 0) { fprintf(stderr, "acid.so refused (%d)\n", acid); return 1; }
    {   /* the devices with a screen of their own */
        static const char *const PROF[2] = {"fm1", "zero"};
        for (i = 0; i < 2; i++) {
            const KProfile *p = k_profile_find(PROF[i]);
            if (!p || !ui_draw_init(p, 0)) return 1;
            snprintf(path, sizeof path, "%s/%s_sound.png", dir, PROF[i]); write_png(path, frame(p, 0, K_PAGE_SOUND, AT_REST));
            snprintf(path, sizeof path, "%s/%s_sound_row2.png", dir, PROF[i]); write_png(path, frame(p, 0, K_PAGE_SOUND, ROW2));
            snprintf(path, sizeof path, "%s/%s_sound_playing.png", dir, PROF[i]); write_png(path, frame(p, 0, K_PAGE_SOUND, PLAYING));
            snprintf(path, sizeof path, "%s/%s_edit.png", dir, PROF[i]); write_png(path, frame(p, 0, K_PAGE_EDIT, AT_REST));
            ui_draw_shutdown();
        }
    }
    {   /* the web: its surface around the page, as kreisel_web.c lays it out (a desktop browser; a phone) */
        static const struct { const char *name; int w, h, desktop; } WEB[2] = {{"web_desktop", 1440, 900, 1}, {"web_phone", 844, 390, 0}};
        for (i = 0; i < 2; i++) {
            const unsigned in = WEB[i].desktop ? (K_IN_TOUCH | K_IN_MOUSE | K_IN_KEYBOARD | K_IN_PAD) : K_IN_TOUCH;
            const KProfile *p;
            int pw, ph;
            ui_surface_set_desktop(WEB[i].desktop);
            ui_surface_layout(WEB[i].w, WEB[i].h, &pw, &ph);
            p = k_profile_custom_like("web", pw, ph, in);
            if (!p || !ui_draw_init(p, 0) || !ui_surface_init(1)) return 1;
            snprintf(path, sizeof path, "%s/%s_sound.png", dir, WEB[i].name); write_png(path, frame(p, 1, K_PAGE_SOUND, AT_REST));
            snprintf(path, sizeof path, "%s/%s_sound_playing.png", dir, WEB[i].name); write_png(path, frame(p, 1, K_PAGE_SOUND, PLAYING));
            ui_draw_shutdown();
        }
    }
    return 0;
}
