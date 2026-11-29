/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* The WAVs for listening: ACID through Fune itself (its sequencer, its mix), the 16-step line (dev/pattern.h) written into a
 * track's piano roll as a user would: an accent a step of velocity 127 (the others 100), a slide a note two steps long (it
 * overlaps the next). Two bars at 125 BPM, then half a second. For the line at a few settings, each preset, the line with no
 * accents or slides, and Fune's Retro on the same notes (for the level).
 *   build/kreisel_acid_wavs OUTDIR     (cmake --build build --target kreisel_acid_wavs) */
#include "kreisel.h"
#include "kreisel_audio.h"
#include "kreisel_plugin_load.h"
#include "pattern.h"
#include "acid_presets.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int acid;
/* preset i's engine values (by the labels of the descriptor the host took) into vals, its A D S R into adsr; 0 past the last */
static const char *preset(int i, int *vals, int *adsr)
{
    const KEngine *e = k_engine_at(acid);
    const char *w;
    int k;
    if (i < 0 || i >= (int)(sizeof ACID_PRESETS / sizeof ACID_PRESETS[0])) return 0;
    for (k = 0; k < e->nparams; k++) vals[k] = e->edit[k].def;
    for (w = ACID_PRESETS[i].set; *w;) {
        char lab[8], val[12];
        int a = 0, b = 0;
        while (*w == ' ') w++;
        while (*w && *w != '=' && a < 7) lab[a++] = *w++;
        lab[a] = 0;
        if (*w == '=') w++;
        while (*w && *w != ' ' && b < 11) val[b++] = *w++;
        val[b] = 0;
        if (!lab[1] && strchr("ADSR", lab[0])) adsr[strchr("ADSR", lab[0]) - "ADSR"] = atoi(val);
        for (k = 0; k < e->nparams; k++)
            if (!strcmp(lab, e->edit[k].label)) {
                int n;
                vals[k] = atoi(val);
                if (e->edit[k].fmt == KF_ENUM) for (n = 0; e->edit[k].names[n]; n++) if (!strcmp(e->edit[k].names[n], val)) vals[k] = n;
            }
    }
    return ACID_PRESETS[i].name;
}
static void wav(const char *path, const float *x, int frames)
{
    FILE *f = fopen(path, "wb");
    uint32_t v;
    uint16_t h;
    int i;
    if (!f) { perror(path); exit(1); }
#define U32(x) (v = (x), fwrite(&v, 4, 1, f))
#define U16(x) (h = (x), fwrite(&h, 2, 1, f))
    fwrite("RIFF", 1, 4, f); U32(36 + frames * 4); fwrite("WAVEfmt ", 1, 8, f); U32(16); U16(1); U16(2); U32(44100); U32(44100 * 4);
    U16(4); U16(16); fwrite("data", 1, 4, f); U32(frames * 4);
    for (i = 0; i < 2 * frames; i++) { long q = lrintf(x[i] * 32767.f); q = q > 32767 ? 32767 : q < -32768 ? -32768 : q; U16((uint16_t)(int16_t)q); }
    fclose(f);
}

/* track 1 plays `sound` with vals (-1: the default) and ENV 1 adsr; the line in its pattern 1 */
static double play(const char *dir, const char *name, int sound, const int *vals, const int *adsr, int accents, int slides)
{
    static KApp g;
    static KAudio a;
    enum { FR = 2 * 16 * ACID_STEP_SAMPLES + 22050 };
    static float buf[2 * FR];
    char path[512];
    double s = 0;
    int i;
    k_init(&g);
    k_roll_fill(&g, 0, 0, 0, 60);
    g.sound[0] = sound;
    for (i = 0; i < k_engine_at(sound)->nparams; i++)
        g.params[0][K_PAGE_SOUND][4 + i] = vals && vals[i] >= 0 ? vals[i] : k_engine_at(sound)->edit[i].def;
    for (i = 0; i < 4; i++) g.params[0][K_PAGE_ENV1][i] = adsr[i];
    for (i = 0; i < 16; i++) {
        const AcidStep *st = &ACID_LINE[i];
        if (st->note < 0) continue;
        k_roll_add(&g, 0, 0, i, st->note, slides && st->slide ? 2 : 1, accents && st->acc ? 127 : 100);
    }
    g.bpm = 125;
    k_audio_init(&a, 44100);
    k_audio_sync(&a, &g);
    g.playing = 1;
    k_audio_sync(&a, &g);
    for (i = 0; i < FR; i += 735) {   /* (UI frames: the app's k_audio_sync between) */
        const int n = FR - i < 735 ? FR - i : 735;
        if (i >= 2 * 16 * ACID_STEP_SAMPLES && g.playing) { g.playing = 0; k_audio_sync(&a, &g); }
        k_audio_render(&a, buf + 2 * i, (size_t)n);
    }
    float pk = 0;
    for (i = 0; i < 2 * FR; i++) { s += (double)buf[i] * buf[i]; if (fabsf(buf[i]) > pk) pk = fabsf(buf[i]); }
    snprintf(path, sizeof path, "%s/%s.wav", dir, name);
    wav(path, buf, FR);
    s = 10 * log10(s / (2 * FR) + 1e-30);
    printf("%-36s %6.1f dB RMS, peak %6.1f dBFS  %s\n", name, s, 20 * log10(pk + 1e-12), path);
    return s;
}

int main(int argc, char **argv)
{
    static const int GATE[4] = {0, 50, 100, 20};
    static const struct { const char *name; int cut, res, env, wave; } LINES[] = {
        {"line_defaults", 40, 85, 50, 0}, {"line_dark_lowres", 15, 30, 20, 0}, {"line_mid", 55, 100, 70, 0},
        {"line_open_highres", 90, 120, 90, 0}, {"line_square_mid", 55, 100, 70, 1},
    };
    const char *dir = argc > 1 ? argv[1] : ".";
    int i, v[20];
    acid = k_plugin_load_file(argc > 2 ? argv[2] : KREISEL_ACID);
    if (acid < 0) { fprintf(stderr, "acid.so refused (%d)\n", acid); return 1; }
    for (i = 0; i < (int)(sizeof LINES / sizeof LINES[0]); i++) {
        int k;
        for (k = 0; k < 20; k++) v[k] = -1;
        v[0] = LINES[i].wave; v[1] = LINES[i].cut; v[2] = LINES[i].res; v[3] = LINES[i].env;
        play(dir, LINES[i].name, acid, v, GATE, 1, 1);
    }
    for (i = 0; i < 20; i++) v[i] = -1;
    play(dir, "line_defaults_no_accents_no_slides", acid, v, GATE, 0, 0);
    for (i = 0; ; i++) {
        char name[64], *q;
        int adsr[4] = {GATE[0], GATE[1], GATE[2], GATE[3]};
        const char *pn = preset(i, v, adsr);
        if (!pn) break;
        snprintf(name, sizeof name, "preset_%d_%s", i + 1, pn);
        for (q = name; *q; q++) if (*q == ' ') *q = '_';
        play(dir, name, acid, v, adsr, 1, 1);
    }
    {
        static const int RETRO_ENV[4] = {0, 40, 60, 20};
        play(dir, "ref_retro_defaults", k_engine_find(K_UID('K', 'A', 'N', 'L')), 0, RETRO_ENV, 1, 1);
    }
    return 0;
}
