/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* A part's voices as its engine asks for its values now (interface 1.9, KPluginExt.voices), through Macro (extern/fune-plugins/macro):
 * on the FM-1's room its heavy models play fewer voices (Wave 4, Harm 5, the others 6: its measured costs), a held chord thins at
 * once when the model turns heavy, and a desktop's room keeps all six. */
#include "kreisel.h"
#include "kreisel_audio.h"
#include "kreisel_engine_api.h"
#include "kreisel_plugin_load.h"
#include "kreisel_dsp.h"
#include <assert.h>
#include <stdio.h>

static int macro;
static KAudio au;
static float buf[2 * 8192];

static void take(KApp *g, int model)   /* track 1 plays Macro, that model, its other defaults; ENV 1 a gate with a short release */
{
    int i;
    k_init(g);
    g->sound[0] = macro;
    for (i = 0; i < k_engine_at(macro)->nparams; i++) g->params[0][K_PAGE_SOUND][4 + i] = k_engine_at(macro)->edit[i].def;
    g->params[0][K_PAGE_SOUND][4] = model;
    g->params[0][K_PAGE_ENV1][0] = 0; g->params[0][K_PAGE_ENV1][1] = 50;
    g->params[0][K_PAGE_ENV1][2] = 100; g->params[0][K_PAGE_ENV1][3] = 0;
    k_audio_init(&au, 44100);
    k_audio_sync(&au, g);
}
static int chord(KApp *g, int model)   /* six keys held: the voices sounding a moment later */
{
    int k;
    take(g, model);
    for (k = 0; k < 6; k++) k_audio_note(&au, 0, 48 + 3 * k, 100, 1);
    k_audio_render(&au, buf, 8192);
    k_audio_render(&au, buf, 8192);
    return au.voices[0];
}

int main(void)
{
    static const KDeviceCaps fm1 = {44100u, 16u * 1024u, 120u, 6u, 0u}, desk = {44100u, 1u << 20, 2000u, 6u, K_NEED_FLOAT};
    static const int WANT[8] = {6, 6, 6, 6, 5, 4, 6, 6};   /* Pair Fold FM Grain Harm Wave Chord Noise */
    KApp g;
    int m;
    k_plugin_set_caps(&fm1);
    macro = k_plugin_load_file(KREISEL_MACRO);
    assert(macro >= K_ENGINE_COUNT && k_engine_find(K_UID('m', 'a', 'c', 'r')) == macro);
    assert(k_plugin_at(macro)->version >= 2);
    for (m = 0; m < 8; m++) {
        const int n = chord(&g, m);
        printf("macro on the FM-1's room: model %d plays %d of six\n", m, n);
        assert(n == WANT[m]);
    }
    /* a held chord, the model turned heavy: thinned at once (the voices over the cap let go) */
    assert(chord(&g, 0) == 6);
    g.params[0][K_PAGE_SOUND][4] = 5;
    k_audio_sync(&au, &g);
    k_audio_render(&au, buf, 8192);
    k_audio_render(&au, buf, 8192);
    assert(au.voices[0] == 4);
    /* a built-in engine is never asked */
    assert(k_plugin_part_voices(0, 0) == 0);
    /* a desktop's room: every voice, whichever model */
    k_plugin_set_caps(&desk);
    for (m = 0; m < 8; m++) assert(chord(&g, m) == 6);
    printf("macro on a desktop's room: six voices each\n");
    return 0;
}
