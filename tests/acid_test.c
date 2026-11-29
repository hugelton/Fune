/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* ACID (extern/fune-plugins/acid, an outside engine: MIT, based on Open303) as the host plays it: it fits the FM-1's room and registers; a note
 * sounds; at the extremes (resonance, accent, envelope, drive all up, the lowest and highest notes) nothing overflows or runs away;
 * it is mono (two held notes: one voice); the pitch glides only to a note that comes while the last is held (interface 1.7:
 * engine_t.poly, voice_t.legato), and jumps otherwise; the level does not follow the velocity, an accent (above 110) does;
 * its eight factory presets are listed; a song names it by id. */
#include "kreisel.h"
#include "kreisel_audio.h"
#include "kreisel_engine_api.h"
#include "kreisel_plugin_load.h"
#include "kreisel_song.h"
#include "kreisel_dsp.h"
#include "kreisel_engine_types.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static int acid;
static KAudio au;
#define N (44100 / 2)
static float buf[2 * N];

static void take(KApp *g, const int *vals)   /* track 1 plays ACID: its defaults, vals[k] >= 0 over them; ENV 1 a gate */
{
    int i;
    k_init(g);
    g->sound[0] = acid;
    for (i = 0; i < k_engine_at(acid)->nparams; i++)
        g->params[0][K_PAGE_SOUND][4 + i] = vals && vals[i] >= 0 ? vals[i] : k_engine_at(acid)->edit[i].def;
    g->params[0][K_PAGE_ENV1][0] = 0; g->params[0][K_PAGE_ENV1][1] = 50;
    g->params[0][K_PAGE_ENV1][2] = 100; g->params[0][K_PAGE_ENV1][3] = 20;
    k_audio_init(&au, 44100);
    k_audio_sync(&au, g);
}
static void render(float *b, int n) { k_audio_render(&au, b, (size_t)n); }
static double energy(const float *b, int from, int to)
{
    double s = 0;
    int i;
    for (i = from; i < to; i++) s += (double)b[2 * i] * b[2 * i];
    return s / (to - from);
}
/* the frequency over [from, to) from the rising zero crossings of the left channel (linear between samples) */
static double freq(const float *b, int from, int to)
{
    double first = -1, last = -1;
    int i, n = 0;
    for (i = from + 1; i < to; i++)
        if (b[2 * i - 2] < 0.f && b[2 * i] >= 0.f) {
            const double t = i - 1 + b[2 * i - 2] / (b[2 * i - 2] - b[2 * i]);
            if (first < 0) first = t; else n++;
            last = t;
        }
    return n ? 44100.0 * n / (last - first) : 0;
}
static int finite_and_bounded(const float *b, int n, float *peak)
{
    int i;
    *peak = 0;
    for (i = 0; i < 2 * n; i++) {
        if (!isfinite(b[i]) || fabsf(b[i]) > 1.f) return 0;
        if (fabsf(b[i]) > *peak) *peak = fabsf(b[i]);
    }
    return 1;
}

int main(void)
{
    static const KDeviceCaps fm1 = {44100u, 16u * 1024u, 120u, 6u, 0u};   /* the FM-1's room: no FPU */
    static uint8_t song[8192];
    static const int OPEN[] = {0, 127, 0, 0, -1, 0, -1, -1, -1};          /* a plain saw, the filter open, no envelope */
    static const int WILD[] = {0, 127, 127, 127, 105, 127, 0, -1, 127};   /* everything up */
    KApp g;
    double e, f_slide, f_jump, e100, e60, e127;
    float peak = 0;
    int i, note;
    size_t n;
    k_plugin_set_caps(&fm1);
    acid = k_plugin_load_file(KREISEL_ACID);
    assert(acid >= K_ENGINE_COUNT && k_engine_find(K_UID('a', 'c', 'i', 'd')) == acid);
    assert(k_plugin_check(k_plugin_at(acid), 0) == 0 && !strcmp(k_engine_at(acid)->name, "Acid"));
    assert(k_engine_at(acid)->nparams == 9 && k_engine_at(acid)->page2 == 6);
    assert(((const engine_t *)k_plugin_at(acid)->dsp)->poly == 1);
    assert(k_plugin_preset_count(K_UID('a', 'c', 'i', 'd')) == 8 && !strcmp(k_plugin_preset(K_UID('a', 'c', 'i', 'd'), 0)->name, "Squelch"));

    /* a note sounds, at its pitch (the filter open: a saw) */
    take(&g, OPEN);
    k_audio_note(&au, 0, 45, 100, 1);
    render(buf, N);
    e = energy(buf, N / 4, N);
    assert(e > 1e-4);
    {
        const double f = freq(buf, N / 4, N);
        printf("acid: A2 open %.1f Hz, rms %.1f dB\n", f, 10 * log10(e));
        assert(f > 108 && f < 112);
    }

    /* the extremes: every value up, notes low and high, accented, overlapping (slides): bounded, finite, and silent after */
    take(&g, WILD);
    for (note = 24; note <= 96; note += 12) {
        k_audio_note(&au, 0, note, 127, 1);
        render(buf, 4410);
        assert(finite_and_bounded(buf, 4410, &peak));
        k_audio_note(&au, 0, note + 7, 127, 1);   /* (a slide up a fifth) */
        k_audio_note(&au, 0, note, 0, 0);
        render(buf, 4410);
        assert(finite_and_bounded(buf, 4410, &peak));
        k_audio_note(&au, 0, note + 7, 0, 0);
    }
    render(buf, N);
    assert(finite_and_bounded(buf, N, &peak));
    assert(energy(buf, N / 2, N) < 1e-7 && energy(buf, N / 2, N) < energy(buf, 0, N / 4) * 1e-3);   /* nothing left ringing (-70 dB, falling) */
    printf("acid: everything up, notes C1 .. C7 accented: peak %.3f, silent after\n", peak);

    /* mono: two held notes take one voice */
    take(&g, OPEN);
    k_audio_note(&au, 0, 45, 100, 1);
    k_audio_note(&au, 0, 57, 100, 1);
    render(buf, 4410);
    assert(au.voices[0] == 1);

    /* a slide: A3 comes while A2 is held -> the frequency over the first 20 ms after is between them (~166 Hz at 60 ms); a new note (A2 let go first) jumps */
    take(&g, OPEN);
    k_audio_note(&au, 0, 45, 100, 1);
    render(buf, 4410);
    k_audio_note(&au, 0, 57, 100, 1);
    k_audio_note(&au, 0, 45, 0, 0);
    render(buf, 4410);
    f_slide = freq(buf, 0, 882);
    assert(fabs(freq(buf, 2205, 4410) - 220) < 2);   /* (it gets there) */
    take(&g, OPEN);
    k_audio_note(&au, 0, 45, 100, 1);
    render(buf, 4410);
    k_audio_note(&au, 0, 45, 0, 0);
    render(buf, 32);
    k_audio_note(&au, 0, 57, 100, 1);
    render(buf, 4410);
    f_jump = freq(buf, 0, 882);
    printf("acid: the first 20 ms after A2 -> A3: %.1f Hz with a slide, %.1f Hz without\n", f_slide, f_jump);
    assert(f_slide > 130 && f_slide < 205);
    assert(f_jump > 212 && f_jump < 228);

    /* the velocity: the level is the same at 60 and 100; an accent (127) is louder and brighter */
    for (i = 0; i < 3; i++) {
        const int vel = i == 0 ? 100 : i == 1 ? 60 : 127;
        double *dst = i == 0 ? &e100 : i == 1 ? &e60 : &e127;
        take(&g, 0);
        k_audio_note(&au, 0, 45, vel, 1);
        render(buf, 8820);
        *dst = energy(buf, 0, 8820);
    }
    printf("acid: the first 0.2 s at velocity 60 %.2f dB, 100 %.2f dB, 127 (accent) %.2f dB\n", 10 * log10(e60), 10 * log10(e100),
           10 * log10(e127));
    assert(fabs(10 * log10(e60 / e100)) < 0.3);
    assert(10 * log10(e127 / e100) > 3);

    /* a song names it by id, and its values come back */
    take(&g, WILD);
    n = k_song_save(&g, song, sizeof song);
    assert(n > 0);
    k_init(&g);
    assert(k_song_load(&g, song, n) == 0 && !k_track_missing(&g, 0) && g.sound[0] == acid);
    for (i = 0; i < 9; i++) if (WILD[i] >= 0) assert(g.params[0][K_PAGE_SOUND][4 + i] == WILD[i]);

    printf("kreisel acid test: OK\n");
    return 0;
}
