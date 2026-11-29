/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* Live FX to listen to (a tool, not a test): a song (a .krs file; none: a small loop of its own) played 5 bars, each effect held
 * over bars 3 and 4 (depth 85, rate 1/8, all tracks), written as DIR/<nn>_<name>.wav (24-bit stereo, 44.1 kHz); 00_dry.wav none.
 *   kreisel_live_fx_wavs DIR [song.krs] */
#include "kreisel_audio.h"
#include "kreisel_song.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SR 44100
static void put(FILE *f, uint32_t v, int n) { while (n--) { fputc((int)(v & 255u), f); v >>= 8; } }
static int wav(const char *path, const int32_t *w, uint32_t frames)   /* (the render's Q22 words) */
{
    FILE *f = fopen(path, "wb");
    uint32_t i;
    if (!f) { perror(path); return 1; }
    fwrite("RIFF", 1, 4, f); put(f, 36 + frames * 6u, 4); fwrite("WAVEfmt ", 1, 8, f);
    put(f, 16, 4); put(f, 1, 2); put(f, 2, 2); put(f, SR, 4); put(f, SR * 6u, 4); put(f, 6, 2); put(f, 24, 2);
    fwrite("data", 1, 4, f); put(f, frames * 6u, 4);
    for (i = 0; i < 2u * frames; i++) put(f, (uint32_t)(w[i] * 2), 3);   /* (Q22 at -6 dBFS: twice, to 24 bits) */
    fclose(f);
    return 0;
}
static void loop_song(KApp *g)
{
    int s;
    k_init(g);
    g->sound[1] = K_ENGINE_COUNT - 1;
    for (s = 0; s < K_STEPS; s++) {
        if (s % 4 == 0) k_lane_step_set(g, 1, 0, s, 1);
        if (s % 8 == 4) k_lane_step_set(g, 1, 1, s, 1);
        if (s % 2 == 1) k_lane_step_set(g, 1, 2, s, 1);
        if (s % 2 == 0) k_roll_add(g, 0, 0, s, 48 + (s * 5) % 12, 1, 100);
        if (s % 4 == 2) k_roll_add(g, 2, 0, s, 36 + s % 5, 2, 110);
        if (s % 8 == 0) k_roll_add(g, 3, 0, s, 67, 6, 80);
        if (s >= 12) { k_lane_step_set(g, 1, 4, s, 1); }   /* (a fill: claps on the last four, Fill only) */
    }
    for (s = 12; s < 16; s++) k_chance_set(g, 1, 0, s, K_COND_FILL);
}
int main(int argc, char **argv)
{
    static KApp g0;
    static KAudio a;
    const char *dir = argc > 1 ? argv[1] : ".";
    static int32_t w[2 * SR * 12];
    char path[512];
    int k;
    if (argc > 2) {
        static uint8_t buf[1 << 16];
        FILE *f = fopen(argv[2], "rb");
        size_t n;
        if (!f) { perror(argv[2]); return 1; }
        n = fread(buf, 1, sizeof buf, f); fclose(f);
        k_init(&g0);
        if (k_song_load(&g0, buf, n) != K_SONG_OK) { fprintf(stderr, "%s: not a song this build loads\n", argv[2]); return 1; }
    } else loop_song(&g0);
    for (k = -1; k < LFX_COUNT; k++) {
        KApp g = g0;
        const uint32_t bar = (uint32_t)(SR * 60u * 4u / (unsigned)g.bpm), total = 5 * bar;
        uint32_t done = 0;
        if (total > SR * 12) return 1;
        g.playing = 1;
        k_audio_init(&a, SR); k_audio_sync(&a, &g);
        while (done < total) {
            const uint32_t n = total - done < 256 ? total - done : 256;
            if (k >= 0 && done <= 2 * bar && done + n > 2 * bar) { k_live_set(&g, k, 1, 85, LFX_R8); k_audio_sync(&a, &g); }
            if (k >= 0 && done <= 4 * bar && done + n > 4 * bar) { k_live_set(&g, k, 0, 0, -1); k_audio_sync(&a, &g); }
            k_audio_render_s32(&a, w + 2 * done, n);
            done += n;
        }
        snprintf(path, sizeof path, "%s/%02d_%s.wav", dir, k + 1, k < 0 ? "dry" : k_live_name(k));
        if (wav(path, w, total)) return 1;
        printf("%s\n", path);
    }
    return 0;
}
