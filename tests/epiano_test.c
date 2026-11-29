/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* EPNO (extern/fune-plugins/epiano), the electric piano, loaded as a desktop loads it with the FM-1's room: it registers, its six factory
 * presets are listed after the host's (KPluginExt.presets) and every word of them sets something; it plays at the note's pitch,
 * louder and brighter when struck harder, a full chord at the hardest never clips nor runs away in any preset, it decays while
 * held and is gone soon after the key; a song names it by id and finds it again. */
#include "kreisel.h"
#include "kreisel_audio.h"
#include "kreisel_engine_api.h"
#include "kreisel_plugin_load.h"
#include "kreisel_song.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static int ep;
static KAudio au;
static float buf[2 * 44100];

typedef struct { double rms, peak, dc, hf; int up; } Meas;
static Meas meas(const float *b, size_t n)   /* left channel: rms, peak, mean, the share of the first difference (brightness) */
{
    Meas m = {0, 0, 0, 0, 0};
    double d = 0;
    size_t i;
    for (i = 0; i < n; i++) {
        const double x = b[2 * i];
        assert(isfinite(x));
        m.rms += x * x; m.dc += x;
        if (fabs(x) > m.peak) m.peak = fabs(x);
        if (i) { d += (x - b[2 * i - 2]) * (x - b[2 * i - 2]); if (b[2 * i - 2] < 0.f && x >= 0.f) m.up++; }
    }
    m.hf = m.rms > 0 ? d / m.rms : 0;
    m.rms = sqrt(m.rms / (double)n); m.dc /= (double)n;
    return m;
}
static void start(KApp *g)
{
    k_audio_init(&au, 44100);
    k_audio_sync(&au, g);
}
static void take(KApp *g, int preset)   /* track 1 plays EPNO: its defaults, or a factory preset of its own */
{
    int i;
    k_init(g);
    g->sound[0] = ep;
    for (i = 0; i < k_engine_at(ep)->nparams; i++) g->params[0][K_PAGE_SOUND][4 + i] = k_engine_at(ep)->edit[i].def;
    if (preset >= 0) assert(k_factory_apply(g, 0, k_factory_count(K_UID('e', 'p', 'n', 'o')) - 6 + preset) == 0);
}

int main(void)
{
    static const KDeviceCaps fm1 = {44100u, 16u * 1024u, 120u, 6u, 0u};
    static const int CHORD[6] = {48, 55, 60, 64, 67, 72};
    static uint8_t song[4096];
    const uint32_t uid = K_UID('e', 'p', 'n', 'o');
    char bad[64] = "";
    KApp g;
    Meas soft, hard, a4, tail, rel;
    int p, k;
    k_plugin_set_caps(&fm1);
    ep = k_plugin_load_file(KREISEL_EPIANO);
    assert(ep >= K_ENGINE_COUNT && k_engine_find(uid) == ep);
    assert(k_plugin_check(k_plugin_at(ep), 0) == 0 && k_plugin_at(ep)->version == 2);   /* (2: the first block's ramps, 2026-11-26) */
    assert(k_engine_at(ep)->nparams == 8 && k_engine_at(ep)->page2 == 4);
    assert(!strcmp(k_engine_at(ep)->name, "EPNO") && !strcmp(k_engine_long_name(ep), "E.Piano"));   /* (SDK 1.6: its long name) */
    assert(!strcmp(k_engine_long_name(0), k_engine_at(0)->name));   /* (a built-in engine: its name) */
    assert(k_plugin_layout(ep, K_LPAGE_SOUND, K_SCR_SQUARE) && k_plugin_layout(ep, K_LPAGE_EDIT, K_SCR_LARGE));

    /* its presets, after the host's (none for its id): six, by name; every word sets something */
    assert(k_factory_count(uid) == 6 && !strcmp(k_factory_name(uid, 0), "Mellow") && !strcmp(k_factory_name(uid, 5), "Felt"));
    assert(!strcmp(k_factory_name(uid, 6), ""));
    assert(k_factory_check(bad, sizeof bad) == 0);
    take(&g, 2);
    assert(!strcmp(g.preset_name[0], "Bark") && g.params[0][K_PAGE_SOUND][4 + 1] == 120);

    /* A4: 440 Hz (44 upward crossings a tenth of a second, from 0.3 s on), Felt (little index) */
    take(&g, 5); start(&g);
    k_audio_note(&au, 0, 69, 100, 1);
    k_audio_render(&au, buf, 13230);
    k_audio_render(&au, buf, 4410);
    a4 = meas(buf, 4410);
    assert(a4.up >= 43 && a4.up <= 45 && a4.rms > 1e-3);

    /* harder is louder and brighter (the first 0.1 s of middle C) */
    take(&g, -1); start(&g);
    k_audio_note(&au, 0, 60, 30, 1);
    k_audio_render(&au, buf, 4410);
    soft = meas(buf, 4410);
    start(&g);
    k_audio_note(&au, 0, 60, 127, 1);
    k_audio_render(&au, buf, 4410);
    hard = meas(buf, 4410);
    assert(hard.rms > 2 * soft.rms && hard.hf > 1.3 * soft.hf);

    /* it decays while held (2 s later quieter), and the damper ends it (0.5 s after the key, from the defaults' REL) */
    k_audio_render(&au, buf, 44100);
    k_audio_render(&au, buf, 44100);
    tail = meas(buf, 4410);
    assert(tail.rms < 0.5 * hard.rms && tail.rms > 1e-5);
    k_audio_note(&au, 0, 60, 0, 0);
    k_audio_render(&au, buf, 22050);
    k_audio_render(&au, buf, 4410);
    rel = meas(buf, 4410);
    assert(rel.rms < 0.01 * tail.rms);

    /* every preset: a six-note chord at the hardest, then the top of the keys: no clipping, no DC, nothing runs away */
    for (p = 0; p < 6; p++) {
        Meas c, top;
        take(&g, p); start(&g);
        for (k = 0; k < 6; k++) k_audio_note(&au, 0, CHORD[k], 127, 1);
        k_audio_render(&au, buf, 44100);
        c = meas(buf, 44100);
        assert(c.peak < 0.99 && c.rms > 1e-3 && fabs(c.dc) < 0.01);
        start(&g);
        for (k = 0; k < 6; k++) k_audio_note(&au, 0, 96 + 2 * k, 127, 1);
        k_audio_render(&au, buf, 22050);
        top = meas(buf, 22050);
        assert(top.peak < 0.99 && top.rms > 1e-4 && fabs(top.dc) < 0.01);
        printf("epiano %-10s chord peak %.3f rms %.3f | top peak %.3f\n", k_factory_name(uid, p), c.peak, c.rms, top.peak);
    }

    /* a song names it by id, and its values come back */
    take(&g, 3);
    k = (int)k_song_save(&g, song, sizeof song);
    assert(k > 0);
    k_init(&g);
    assert(k_song_load(&g, song, (size_t)k) == 0 && !k_track_missing(&g, 0) && g.sound[0] == ep);
    assert(g.params[0][K_PAGE_SOUND][4 + 0] == 127);

    printf("epiano: A4 %d crossings; soft rms %.4f hf %.4f, hard rms %.4f hf %.4f; held 2 s %.4f, released %.6f\n"
           "kreisel epiano test: OK\n", a4.up, soft.rms, soft.hf, hard.rms, hard.hf, tail.rms, rel.rms);
    return 0;
}
