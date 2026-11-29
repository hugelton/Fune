/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* The Sampler (K_WITH_SAMPLES: Linux and macOS): the recorder (a start that waits for a sound, what came before it kept, the
 * level, the gain brought up, the WAV written and read back), the tracks' samples, the engine played at pitch (an octave up is
 * twice as fast, KEY off stays at ROOT's, reversed, a loop that keeps sounding, a one-shot that ends), and a song keeping the path. */
#define _GNU_SOURCE   /* (memmem) */
#include "kreisel.h"
#include "kreisel_audio.h"
#include "kreisel_engine_api.h"
#include "kreisel_song.h"
#include "kreisel_save.h"
#include "sample/k_rec.h"
#include "sample/k_smp.h"
#include "sample/k_wav.h"
#include "sample/k_slice.h"
#include "sf2_make.h"
#include "k_formant.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int mkdir_p_ok(const char *d) { return mkdir(d, 0755) == 0; }

static char dir[256];

static void test_recorder(void)
{
    int16_t in[4000];
    char path[400];
    KWav w;
    int i;
    assert(k_rec_init(44100, 3000) == 0);
    assert(k_rec_state() == K_REC_IDLE);
    for (i = 0; i < 4000; i++) in[i] = 0;
    for (i = 2000; i < 4000; i++) in[i] = (int16_t)((i & 1) ? 4000 : -4000);   /* silence, then a sound */
    k_rec_input16(in, 500, 1);                       /* not started: nothing kept, the level seen */
    assert(k_rec_frames() == 0);
    assert(k_rec_start(1) == 0 && k_rec_state() == K_REC_WAIT);
    k_rec_input16(in, 2000, 1);                      /* silence: still waiting */
    assert(k_rec_state() == K_REC_WAIT && k_rec_frames() == 0);
    k_rec_input16(in + 2000, 1000, 1);
    assert(k_rec_state() == K_REC_ON);
    assert(k_rec_frames() == K_REC_PREROLL + 1000);  /* the attack kept: what came just before */
    assert(k_rec_data()[K_REC_PREROLL - 1] == 0 && k_rec_data()[K_REC_PREROLL] == -4000);
    assert(k_rec_level() == 4000 && k_rec_level() == 3000);   /* the peak, then falling back as it is read */
    k_rec_input16(in + 2000, 2000, 1);               /* past the buffer: it stops by itself, full */
    assert(k_rec_state() == K_REC_IDLE && k_rec_frames() == 3000);
    {   /* recorded at once, the silence before the sound cut when kept */
        assert(k_rec_start(0) == 0);
        k_rec_input16(in, 4000, 1);                  /* 2000 frames of silence, then the sound (stops full at 3000) */
        assert(k_rec_frames() == 3000);
        k_rec_stop();
        assert(k_rec_trim(K_REC_THRESHOLD) == 2000 - K_REC_PREROLL && k_rec_frames() == 1000 + K_REC_PREROLL);
        assert(k_rec_data()[K_REC_PREROLL] == -4000);
        assert(k_rec_trim(K_REC_THRESHOLD) == 0);    /* (again: nothing more) */
        assert(k_rec_start(0) == 0);
        k_rec_input16(in, 1500, 1);                  /* silence alone: kept whole */
        k_rec_stop();
        assert(k_rec_trim(K_REC_THRESHOLD) == 0 && k_rec_frames() == 1500);
        assert(k_rec_trim_tail(K_REC_THRESHOLD, 100) == 0 && k_rec_frames() == 1500);   /* (silence alone: kept) */
        assert(k_rec_start(0) == 0);
        k_rec_input16(in + 2000, 1000, 1);           /* the sound, then 1500 frames of silence after it */
        k_rec_input16(in, 1500, 1);
        k_rec_stop();
        assert(k_rec_frames() == 2500);
        assert(k_rec_trim_tail(K_REC_THRESHOLD, 600) == 900 && k_rec_frames() == 1600);   /* the sound and 600 frames of its tail */
        assert(k_rec_data()[1599] == 0 && k_rec_trim_tail(K_REC_THRESHOLD, 600) == 0);    /* (faded to 0; again: nothing more) */
    }
    {   /* stereo in: mixed down */
        int16_t st[4] = {1000, 3000, -2000, 0};
        assert(k_rec_start(0) == 0 && k_rec_state() == K_REC_ON);
        k_rec_input16(st, 2, 2);
        assert(k_rec_frames() == 2 && k_rec_data()[0] == 2000 && k_rec_data()[1] == -1000);
        k_rec_stop();
    }
    {   /* floats in, then written and read back */
        float f[441];
        for (i = 0; i < 441; i++) f[i] = (float)(0.1 * sin(2 * 3.14159265358979 * i / 441.0 * 4));
        assert(k_rec_start(0) == 0);
        k_rec_input(f, 441, 1);
        k_rec_stop();
        assert(k_rec_frames() == 441);
        {   /* 0.1 brought up to just under -1 dBFS (+18 dB) */
            int pk = 0;
            assert(k_rec_normalize(24) == 18);
            for (i = 0; i < 441; i++) if (abs(k_rec_data()[i]) > pk) pk = abs(k_rec_data()[i]);
            assert(pk <= 29204 && pk > 25000);
        }
        snprintf(path, sizeof path, "%s/rec.wav", dir);
        assert(k_rec_save(path) == K_WAV_OK);
        assert(k_wav_load(path, &w, 0) == K_WAV_OK);
        assert(w.nframes == 441 && w.channels == 1 && w.rate == 44100);
        for (i = 0; i < 441; i++) assert(w.frames[i] == k_rec_data()[i]);
        k_wav_free(&w);
    }
    k_rec_shutdown();
    assert(k_rec_start(0) != 0);                     /* no buffer: refused */
    puts("recorder: ok");
}

/* a WAV of a sine, `period` frames a cycle, n frames */
static void make_sine(const char *name, int period, int n, int stereo)
{
    char path[400];
    int16_t *f = malloc((size_t)n * 2 * sizeof *f);
    int i;
    for (i = 0; i < n; i++) {
        const int16_t v = (int16_t)(20000 * sin(2 * 3.14159265358979 * i / period));
        if (stereo) { f[2 * i] = v; f[2 * i + 1] = v; } else f[i] = v;
    }
    snprintf(path, sizeof path, "%s/%s", dir, name);
    assert(k_wav_write(path, f, (uint32_t)n, stereo ? 2 : 1, 44100) == K_WAV_OK);
    free(f);
}

static float out[44100];
/* track 0 plays note for n frames (held): the left channel into out */
static void play(const KApp *g, int note, int n)
{
    KAudio a;
    float buf[2 * 441];
    int i, k;
    k_audio_init(&a, 44100);
    k_audio_sync(&a, g);
    k_audio_note(&a, 0, note, 127, 1);
    for (k = 0; k < n / 441; k++) {
        k_audio_render(&a, buf, 441);
        for (i = 0; i < 441; i++) out[k * 441 + i] = buf[2 * i];
    }
}
/* the frequency in out[from .. to): upward zero crossings a second */
static double freq(int from, int to)
{
    int i, c = 0, first = -1, last = -1;
    for (i = from + 1; i < to; i++) if (out[i - 1] < 0 && out[i] >= 0) { c++; if (first < 0) first = i; last = i; }
    return c > 1 ? (c - 1) * 44100.0 / (last - first) : 0;
}
static double rms(int from, int to)
{
    double s = 0;
    int i;
    for (i = from; i < to; i++) s += (double)out[i] * out[i];
    return sqrt(s / (to - from));
}

static void test_engine(void)
{
    static KApp g;
    const int idx = k_engine_find(K_SAMPLER_UID);
    KVal *P;
    double f;
    assert(idx >= K_ENGINE_COUNT);
    assert(k_plugin_check(&K_SAMPLER_PLUGIN, 1) == 0);
    make_sine("sine441.wav", 100, 44100, 0);         /* 441 Hz, a second */
    make_sine("sine_st.wav", 100, 44100, 1);
    k_init(&g);
    g.sound[0] = idx;
    P = g.params[0][K_PAGE_SOUND] + 4;
    {   int k; for (k = 0; k < k_engine_at(idx)->nparams; k++) P[k] = k_engine_at(idx)->edit[k].def; }
    play(&g, 60, 4410);                              /* no sample: silent */
    assert(rms(0, 4410) < 1e-6);
    assert(k_smp_assign(0, "sine441.wav") == K_WAV_OK);
    assert(k_smp_sample(0) && k_smp_sample(0)->nframes == 44100 && !strcmp(k_smp_path(0), "sine441.wav"));
    play(&g, 60, 8820);                              /* at ROOT: the file's own pitch */
    f = freq(2205, 8820);
    printf("root %.1f Hz\n", f);
    assert(fabs(f - 441) < 3);
    play(&g, 72, 8820);                              /* an octave up: twice */
    f = freq(2205, 8820);
    printf("+12 %.1f Hz\n", f);
    assert(fabs(f - 882) < 5);
    play(&g, 55, 8820);                              /* a fourth down */
    f = freq(2205, 8820);
    assert(fabs(f - 441 * pow(2, -5 / 12.0)) < 3);
    P[KSMP_KEY] = 0;                                        /* KEY off: every key at ROOT's */
    play(&g, 72, 8820);
    assert(fabs(freq(2205, 8820) - 441) < 3);
    P[KSMP_KEY] = 1;
    P[KSMP_TUNE] = 50;                                       /* TUNE +50 ct */
    play(&g, 60, 8820);
    assert(fabs(freq(2205, 8820) - 441 * pow(2, 50 / 1200.0)) < 3);
    P[KSMP_TUNE] = 0;
    P[KSMP_DIR] = 1;                                        /* reversed: the same tone */
    play(&g, 60, 8820);
    assert(fabs(freq(2205, 8820) - 441) < 3);
    P[KSMP_DIR] = 0;
    {   /* a one-shot ends at END; a loop keeps sounding */
        P[KSMP_END] = 3;                                    /* END at 4/128 of the second: 1378 frames */
        play(&g, 60, 13230);
        assert(rms(441, 1300) > 0.01 && rms(4410, 13230) < 1e-4);
        P[KSMP_LOOP] = 1;                                    /* LOOP FWD */
        play(&g, 60, 13230);
        assert(rms(4410, 13230) > 0.01);
        P[KSMP_LOOP] = 2;                                    /* PING */
        play(&g, 60, 13230);
        assert(rms(4410, 13230) > 0.01);
        P[KSMP_END] = 127; P[KSMP_LOOP] = 0;
    }
    assert(k_smp_assign(0, "sine_st.wav") == K_WAV_OK);   /* stereo: as mono */
    play(&g, 60, 8820);
    assert(fabs(freq(2205, 8820) - 441) < 3);
    assert(k_smp_assign(0, "nothere.wav") != K_WAV_OK);  /* missing: kept by name, silent */
    assert(!strcmp(k_smp_path(0), "nothere.wav") && !k_smp_sample(0));
    play(&g, 60, 4410);
    assert(rms(0, 4410) < 1e-6);
    puts("engine: ok");
}

/* the slices: hits found where they are, the strongest first; the engine plays the slice of each key, once */
static void test_slices(void)
{
    static KApp g;
    static int16_t f[88200];
    static const int at[5] = {0, 20000, 45000, 60000, 70000}, per[5] = {100, 50, 25, 40, 200}, amp[5] = {20000, 20000, 20000, 2500, 20000};
    char path[400];
    uint32_t pos[K_ONSET_MAX];
    uint16_t st[K_ONSET_MAX];
    int64_t b[K_SLICE_MAX + 1];
    int i, k, c;
    KVal *P;
    memset(f, 0, sizeof f);
    for (k = 0; k < 5; k++)   /* a burst of a sine each, falling away over 8000 frames */
        for (i = 0; i < 8000; i++) f[at[k] + i] = (int16_t)(amp[k] * (8000 - i) / 8000 * sin(2 * 3.14159265358979 * i / per[k]));
    c = k_onsets(f, 88200, 1, 44100, pos, st, K_ONSET_MAX);
    printf("onsets:"); for (i = 0; i < c; i++) printf(" %u(%u)", (unsigned)pos[i], (unsigned)st[i]); printf("\n");
    assert(c == 4);
    for (k = 1; k < 5; k++) assert(pos[k - 1] <= (uint32_t)at[k] && pos[k - 1] + 300 >= (uint32_t)at[k]);
    assert(st[2] < st[0] / 4);                           /* the quiet one: weak */
    assert(k_slice_bounds(0, 88200, 4, 0, 0, 0, b) == 4 && b[1] == 22050 && b[2] == 44100 && b[4] == 88200);   /* even */
    assert(k_slice_bounds(0, 88200, 4, pos, st, c, b) == 4);   /* the three strongest */
    assert(b[1] == pos[0] && b[2] == pos[1] && b[3] == pos[3] && b[4] == 88200);
    assert(k_slice_bounds(0, 88200, 16, pos, st, c, b) == 5);  /* fewer hits than asked: all of them */
    assert(k_slice_bounds(30000, 88200, 8, pos, st, c, b) == 4 && b[0] == 30000 && b[1] == pos[1]);   /* inside START .. END only */
    assert(k_slice_of(61, 60, 4) == 1 && k_slice_of(64, 60, 4) == 0 && k_slice_of(59, 60, 4) == 3);
    snprintf(path, sizeof path, "%s/hits.wav", dir);
    assert(k_wav_write(path, f, 88200, 1, 44100) == K_WAV_OK);
    k_init(&g);
    g.sound[0] = k_engine_find(K_SAMPLER_UID);
    P = g.params[0][K_PAGE_SOUND] + 4;
    for (k = 0; k < KSMP_NPARAMS; k++) P[k] = k_engine_at(g.sound[0])->edit[k].def;
    assert(k_smp_assign(0, "hits.wav") == K_WAV_OK && k_smp_sample(0)->nonset == 4);
    P[KSMP_MODE] = KSMP_AUTO; P[KSMP_SLCS] = 4;
    play(&g, 61, 8820);                                  /* slice 2: the 882 Hz hit, at its own pitch */
    assert(fabs(freq(100, 4000) - 882) < 8);
    play(&g, 62, 8820);                                  /* slice 3: 1764 Hz */
    assert(fabs(freq(100, 4000) - 1764) < 15);
    play(&g, 64, 8820);                                  /* round again: slice 1, 441 Hz */
    assert(fabs(freq(100, 4000) - 441) < 4);
    P[KSMP_TUNE] = 50;                                   /* TUNE still turns it */
    play(&g, 64, 8820);
    assert(fabs(freq(100, 4000) - 441 * pow(2, 50 / 1200.0)) < 4);
    P[KSMP_TUNE] = 0;
    P[KSMP_MODE] = KSMP_SLICE; P[KSMP_SLCS] = 8;         /* even eighths: 11025 frames each, once */
    play(&g, 60, 22050);
    assert(rms(441, 7000) > 0.01 && rms(12000, 22050) < 1e-4);
    P[KSMP_LOOP] = 1;                                    /* (a slice never loops) */
    play(&g, 60, 22050);
    assert(rms(12000, 22050) < 1e-4);
    P[KSMP_LOOP] = 0;
    P[KSMP_DIR] = 1;                                     /* reversed: from its end back to its start */
    play(&g, 60, 22050);
    assert(rms(3000, 10000) > 0.01 && rms(12000, 22050) < 1e-4);
    assert(k_smp_assign(0, "") == K_WAV_OK);
    puts("slices: ok");
}

/* the Granular: the file's pitch at ROOT, an octave up, a frozen grain cloud that outlasts a short file, silence with no file */
static void test_granular(void)
{
    static KApp g;
    KVal *P;
    uint32_t at[48];
    int k;
    assert(k_plugin_check(&K_GRANULAR_PLUGIN, 1) == 0);
    make_sine("short441.wav", 100, 4410, 0);         /* 441 Hz, 0.1 s */
    k_init(&g);
    g.sound[0] = k_engine_find(K_GRANULAR_UID);
    assert(g.sound[0] >= K_ENGINE_COUNT);
    P = g.params[0][K_PAGE_SOUND] + 4;
    for (k = 0; k < KGRN_NPARAMS; k++) P[k] = k_engine_at(g.sound[0])->edit[k].def;
    play(&g, 60, 4410);
    assert(rms(0, 4410) < 1e-6);                      /* no file: silent */
    assert(k_smp_assign(0, "sine441.wav") == K_WAV_OK);
    P[KGRN_SPRY] = 0; P[KGRN_SIZE] = 100; P[KGRN_DENS] = 9;   /* a grain every 4410 frames (overlap 1): in phase with the sine */
    play(&g, 60, 22050);
    printf("granular root %.1f Hz, rms %.3f\n", freq(4410, 22050), rms(4410, 22050));
    assert(fabs(freq(4410, 22050) - 441) < 4 && rms(4410, 22050) > 0.02);
    assert(k_audio_granular_heads(0, at, 48) > 0);
    play(&g, 72, 22050);                              /* an octave up */
    assert(fabs(freq(4410, 22050) - 882) < 8);
    P[KGRN_KEY] = 0;                                  /* KEY off: ROOT's */
    play(&g, 72, 22050);
    assert(fabs(freq(4410, 22050) - 441) < 4);
    P[KGRN_KEY] = 1;
    assert(k_smp_assign(0, "short441.wav") == K_WAV_OK);   /* frozen (SPD 0) in a short file: it goes on sounding */
    P[KGRN_POS] = 64;
    play(&g, 60, 44100);
    assert(rms(30000, 44100) > 0.02);
    P[KGRN_SPD] = 100; P[KGRN_SPRY] = 60; P[KGRN_JIT] = 30; P[KGRN_REV] = 64; P[KGRN_DENS] = 127;   /* moving, scattered: still sound, never loud */
    play(&g, 60, 44100);
    assert(rms(4410, 44100) > 0.005);
    { int i; for (i = 0; i < 44100; i++) assert(fabsf(out[i]) <= 1.0f); }
    assert(k_smp_assign(0, "") == K_WAV_OK);
    puts("granular: ok");
}

/* the SoundFont: a preset's zones by key (the split, the roots, the preset's +10 ct), a looped zone held, a one-shot ending,
 * a key no zone has silent, PRESETS order as the file's banks and programs */
static void test_sf2(void)
{
    static KApp g;
    KVal *P;
    char path[400];
    size_t n;
    uint8_t *b = sf2_make(&n);
    FILE *f;
    int k;
    snprintf(path, sizeof path, "%s/test.sf2", dir);
    f = fopen(path, "wb"); assert(f && fwrite(b, 1, n, f) == n); fclose(f); free(b);
    assert(k_plugin_check(&K_SF2_PLUGIN, 1) == 0);
    k_init(&g);
    g.sound[0] = k_engine_find(K_SF2_UID);
    assert(g.sound[0] >= K_ENGINE_COUNT);
    P = g.params[0][K_PAGE_SOUND] + 4;
    for (k = 0; k < KSF2_NPARAMS; k++) P[k] = k_engine_at(g.sound[0])->edit[k].def;
    play(&g, 60, 4410);
    assert(rms(0, 4410) < 1e-6);                                   /* no file */
    assert(k_smp_assign(0, "test.sf2") == K_WAV_OK && k_smp_sf2(0) && !k_smp_sample(0) && k_smp_sf2(0)->npresets == 3);
    P[KSF2_PRST] = 1;                                              /* "Test" */
    play(&g, 60, 22050);                                           /* the high zone (root 72) an octave down: 441 Hz, +10 ct */
    printf("sf2 60: %.1f Hz\n", freq(441, 22050));
    assert(fabs(freq(441, 22050) - 441 * pow(2, 10 / 1200.0)) < 3);
    assert(rms(15000, 22050) > 0.01);                              /* looped: still there long after its 4410 frames */
    play(&g, 48, 8820);                                            /* the low zone (root 60) an octave down: 220 Hz */
    assert(fabs(freq(441, 8820) - 220.5 * pow(2, 10 / 1200.0)) < 3);
    play(&g, 59, 22050);                                           /* the low zone, once: over before 0.2 s */
    assert(rms(441, 3000) > 0.01 && rms(9000, 22050) < 1e-4);
    P[KSF2_PRST] = 0;                                              /* "Other": keys 40-50 only */
    play(&g, 60, 4410);
    assert(rms(0, 4410) < 1e-6);
    play(&g, 45, 4410);
    assert(rms(441, 4410) > 0.01);
    P[KSF2_PRST] = 2;                                              /* "Pair": both halves, 441 Hz and 882 Hz summed (two upward
                                                                      crossings a 441 Hz cycle) */
    play(&g, 60, 8820);
    printf("sf2 pair: %.1f Hz\n", freq(441, 4000));
    assert(fabs(freq(441, 4000) - 882) < 10 && rms(441, 4000) > 0.01);
    P[KSF2_TUNE] = 50; P[KSF2_PRST] = 1;                           /* TUNE adds */
    play(&g, 60, 22050);
    assert(fabs(freq(441, 22050) - 441 * pow(2, 60 / 1200.0)) < 3);
    {   char nm[K_SMP_NAME]; assert(k_smp_step(0, 1, nm, sizeof nm) == 0 && !strcmp(nm, "test.sf2")); }   /* (its folder's .sf2 files) */
    assert(k_smp_assign(0, "") == K_WAV_OK && !k_smp_sf2(0));
    k_smp_collect();
    puts("sf2: ok");
}

/* how strong out[from .. to) is at hz (Goertzel), as an amplitude */
static double tone_at(int from, int to, double hz)
{
    const double w = 2 * 3.14159265358979 * hz / 44100, c = 2 * cos(w);
    double s0 = 0, s1 = 0, s2 = 0;
    int i;
    for (i = from; i < to; i++) { s0 = out[i] + c * s1 - s2; s2 = s1; s1 = s0; }
    return sqrt(s1 * s1 + s2 * s2 - c * s1 * s2) / (to - from);
}

/* the Formant: it sounds, never clips; A's second formant near 1100 Hz, I's near 1800: the harmonics there follow the vowel;
 * SHFT moves them up; the screen's state follows */
static void test_formant(void)
{
    static KApp g;
    KVal *P;
    KFormantState st;
    double a1100, a1760, i1100, i1760;
    int k;
    assert(k_plugin_check(k_plugin_at(k_engine_find(K_FORMANT_UID)), 1) == 0);
    k_init(&g);
    g.sound[0] = k_engine_find(K_FORMANT_UID);
    assert(g.sound[0] >= 0 && g.sound[0] < K_ENGINE_COUNT - 1);   /* (built in, before DRUM) */
    P = g.params[0][K_PAGE_SOUND] + 4;
    for (k = 0; k < KFMT_NPARAMS; k++) P[k] = k_engine_at(g.sound[0])->edit[k].def;
    P[KFMT_VIB] = 0; P[KFMT_BRTH] = 0;
    play(&g, 54, 22050);                                    /* A at 185 Hz: harmonics 1110 (6th) and 1850 (10th) */
    assert(rms(4410, 22050) > 0.02);
    { int i; for (i = 0; i < 22050; i++) assert(fabsf(out[i]) <= 1.0f); }
    a1100 = tone_at(4410, 22050, 1110); a1760 = tone_at(4410, 22050, 1850);
    assert(k_audio_formant_state(0, &st) > 0 && st.f[0] == 650 && st.f[1] == 1080);
    P[KFMT_VOWL] = 64;                                      /* I */
    play(&g, 54, 22050);
    i1100 = tone_at(4410, 22050, 1110); i1760 = tone_at(4410, 22050, 1850);
    printf("formant: A %.4f %.4f, I %.4f %.4f (1110, 1850 Hz)\n", a1100, a1760, i1100, i1760);
    assert(a1100 > 2 * i1100 && i1760 > 2 * a1760);
    assert(k_audio_formant_state(0, &st) > 0 && st.f[0] < 300 && st.f[1] > 1800);
    P[KFMT_SHFT] = 12;                                      /* an octave up: the formants twice as high */
    play(&g, 57, 4410);
    assert(k_audio_formant_state(0, &st) > 0 && st.f[0] > 560 && st.f[0] < 600);
    P[KFMT_SHFT] = 0; P[KFMT_VOWL] = 0; P[KFMT_VOW2] = 127; P[KFMT_MOVE] = 20;   /* a glide from A to U over ~0.3 s */
    play(&g, 57, 22050);
    assert(k_audio_formant_state(0, &st) > 0 && st.vowel >= 126 << 8);
    k_formant_shape(16 << 8, 0, 64, &st);                   /* with no voice: between A and E */
    assert(st.f[0] < 650 && st.f[0] > 400 && !st.amp);
    puts("formant: ok");
}

static void test_song(void)
{
    static KApp g, h;
    static uint8_t buf[K_SAVE_BUF];
    char name[K_SMP_NAME];
    size_t n;
    assert(k_song_max_size() <= K_SAVE_BUF);
    k_init(&g);
    g.sound[1] = k_engine_find(K_SAMPLER_UID);
    k_smp_clear_all();
    assert(k_smp_assign(1, "sine441.wav") == K_WAV_OK);
    n = k_song_save(&g, buf, sizeof buf);
    assert(n > 0);
    k_smp_clear_all();
    assert(!k_smp_sample(1));
    k_init(&h);
    assert(k_song_load(&h, buf, n) == K_SONG_OK);
    assert(h.sound[1] == g.sound[1]);
    assert(!strcmp(k_smp_path(1), "sine441.wav") && k_smp_sample(1) && !k_smp_path(0)[0]);
    {   /* the files in the folder, by name, and PRESETS' steps through them */
        char names[8][K_SMP_NAME];
        assert(k_smp_list(names, 8) == 3 && !strcmp(names[0], "rec.wav") && !strcmp(names[2], "sine_st.wav"));
        assert(k_smp_step(1, 1, name, sizeof name) == 0 && !strcmp(name, "sine_st.wav"));
        assert(k_smp_step(1, -1, name, sizeof name) == 0 && !strcmp(name, "rec.wav"));
        assert(k_smp_step(3, 1, name, sizeof name) == 0 && !strcmp(name, "rec.wav"));   /* (none yet: the first) */
    }
    k_smp_clear_all();
    n = k_song_save(&g, buf, sizeof buf);            /* no sample: no SMPL chunk, the song as before */
    assert(!memmem(buf, n, "SMPL", 4));
    puts("song: ok");
}

static void test_span(void)   /* k_smp_span: STRT and END as before with the fine pair at 0; each fine step 1/16384 of the file */
{
    int64_t st, e, l, n = 163840;
    int strt, end;
    for (strt = 0; strt < 128; strt += 9) for (end = strt; end < 128; end += 13) {
        assert(k_smp_span(n, strt, end, 0, 0, 0, &st, &e, &l));
        assert(st == n * strt / 128 && e == n * (end + 1) / 128 && l == st);
    }
    assert(k_smp_span(n, 10, 20, 0, 5, -3, &st, &e, &l) && st == 12800 + 50 && e == 26880 - 30);
    assert(k_smp_span(n, 0, 127, 0, -64, 63, &st, &e, &l) && st == 0 && e == n);   /* held at the file's ends */
    assert(k_smp_span(n, 50, 49, 64, 0, 0, &st, &e, &l) && e == st + 2 && l < e - 1);   /* END before START: two frames, the loop inside */
    assert(!k_smp_span(1, 0, 127, 0, 0, 0, &st, &e, &l));
    puts("span: ok");
}

static void test_preset(void)   /* a Sampler's user preset keeps its file: loaded onto another track, that track plays it */
{
    static KApp g;
    static uint8_t buf[K_SAVE_BUF];
    size_t n;
    assert(k_preset_max_size() <= K_SAVE_BUF);
    k_init(&g);
    g.sound[0] = k_engine_find(K_SAMPLER_UID);
    k_smp_clear_all();
    assert(k_smp_assign(0, "sine_st.wav") == K_WAV_OK);
    n = k_preset_save(&g, 0, "AH", buf, sizeof buf);
    assert(n > 0 && n <= k_preset_max_size() && memmem(buf, n, "SMPL", 4));
    assert(k_preset_load(&g, 2, buf, n) == K_SONG_OK);
    assert(g.sound[2] == g.sound[0] && !strcmp(k_smp_path(2), "sine_st.wav") && k_smp_sample(2));
    g.sound[1] = 0;   /* (another engine's preset: no file in it, and the track's sample left alone) */
    assert(k_smp_assign(3, "rec.wav") == K_WAV_OK);
    n = k_preset_save(&g, 1, "RT", buf, sizeof buf);
    assert(n > 0 && !memmem(buf, n, "SMPL", 4));
    assert(k_preset_load(&g, 3, buf, n) == K_SONG_OK && !strcmp(k_smp_path(3), "rec.wav"));
    k_smp_clear_all();
    puts("preset: ok");
}

int main(void)
{
    snprintf(dir, sizeof dir, "/tmp/kreisel_sampler_test_%d", (int)getpid());
    assert(mkdir_p_ok(dir));
    k_smp_set_dir(dir);
    assert(k_plugin_register_host(&K_SAMPLER_PLUGIN) >= K_ENGINE_COUNT);
    assert(k_plugin_register_host(&K_SAMPLER_PLUGIN) == K_PLUG_E_TAKEN);
    assert(k_plugin_register_host(&K_GRANULAR_PLUGIN) >= K_ENGINE_COUNT);
    assert(k_plugin_register_host(&K_SF2_PLUGIN) >= K_ENGINE_COUNT);
    test_recorder();
    test_engine();
    test_song();
    test_preset();
    test_span();
    test_slices();
    test_granular();
    test_sf2();
    test_formant();
    {   char cmd[300]; snprintf(cmd, sizeof cmd, "rm -rf %s", dir); if (system(cmd) != 0) return 1; }
    puts("sampler_test: ok");
    return 0;
}
