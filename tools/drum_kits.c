/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* drum_kits: each of DRUM's factory kits through the real audio path (k_audio_render, 44.1 kHz): a bar of each lane in turn
 * (eighths at 120 BPM: 8 hits, 2 s a lane, lanes 1 .. 8), written as DIR/kit<n>_<name>.wav (24-bit stereo). For listening to a
 * change in the drum voices or their samples before and after.
 *   build/kreisel_drum_kits DIR */
#include "kreisel.h"
#include "kreisel_audio.h"
#include "kreisel_engine.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SR 44100
#define HIT (SR / 4)                     /* an eighth at 120 BPM */
#define LEN (K_LANES * 8 * HIT)

static float W[2 * LEN];

static void put(FILE *f, uint32_t v, int n) { while (n--) { fputc((int)(v & 255u), f); v >>= 8; } }
static void wav(const char *path)
{
    FILE *f = fopen(path, "wb");
    uint32_t i;
    if (!f) { perror(path); return; }
    fwrite("RIFF", 1, 4, f); put(f, 36 + LEN * 6u, 4); fwrite("WAVEfmt ", 1, 8, f);
    put(f, 16, 4); put(f, 1, 2); put(f, 2, 2); put(f, SR, 4); put(f, SR * 6u, 4); put(f, 6, 2); put(f, 24, 2);
    fwrite("data", 1, 4, f); put(f, LEN * 6u, 4);
    for (i = 0; i < 2u * LEN; i++) {
        double x = W[i] * 8388608.0;
        int32_t s = (int32_t)(x < 0 ? x - .5 : x + .5);
        s = s > 8388607 ? 8388607 : s < -8388608 ? -8388608 : s;
        put(f, (uint32_t)s, 3);
    }
    fclose(f);
}

int main(int argc, char **argv)
{
    static KApp g;
    const char *dir = argc > 1 ? argv[1] : ".";
    const uint32_t uid = K_UID('D', 'R', 'U', 'M');
    const int drum = k_engine_find(uid), n = k_factory_count(uid);
    int kit;
    if (drum < 0) { fprintf(stderr, "no DRUM\n"); return 1; }
    for (kit = 0; kit < n; kit++) {
        KAudio a;
        float buf[2 * 735];
        int done = 0, i;
        char path[512], name[32];
        k_init(&g);
        k_track_engine(&g, 0, drum);
        if (k_factory_apply(&g, 0, kit)) { fprintf(stderr, "kit %d: not applied\n", kit); return 1; }
        k_audio_init(&a, SR);
        k_audio_sync(&a, &g);
        while (done < LEN) {
            const int m = LEN - done < 735 ? LEN - done : 735;
            if (done % HIT < 735 && done % HIT < m) k_audio_note(&a, 0, done / (8 * HIT), 100, 1);   /* (each lane a bar of eighths) */
            k_audio_render(&a, buf, (size_t)m);
            memcpy(W + 2 * done, buf, sizeof(float) * 2u * (size_t)m);
            done += m;
        }
        snprintf(name, sizeof name, "%s", k_factory_name(uid, kit));
        for (i = 0; name[i]; i++) if (name[i] == ' ') name[i] = '_';
        snprintf(path, sizeof path, "%s/kit%d_%s.wav", dir, kit + 1, name);
        wav(path);
        printf("%s\n", path);
    }
    return 0;
}
