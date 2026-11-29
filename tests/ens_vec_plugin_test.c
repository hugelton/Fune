/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* ENSEMBLE and VECTOR as outside plugins (extern/fune-plugins/ensemble, extern/fune-plugins/vector) sound as the built-in engines did, bit for bit
 * (their versions 2; versions 3, 2026-11-26, changed ENSEMBLE's DRV and VECTOR's waves' gains: those scenes are pinned to the
 * plugins' own renders now, tests/ens_vec_golden.inc).
 *
 * The scenes below were rendered through the built-in engines (K_WITH_ENSEMBLE 1, K_WITH_VECTOR 1, before they were taken out,
 * 2026-11-22: this file built with -DENSVEC_REFERENCE against that core prints the same table) and their hashes are GOLDEN[]. The
 * plugins render the same scenes through the host here (the SDK's part memory and post stage, interface 1.5) and must give the
 * same hashes; the one scene that leaves ENSEMBLE while it rings (its tail after the switch is the host's, faded the SDK's way)
 * is compared exactly up to the switch and by its loudness after it.
 *
 *   kreisel_ens_vec_plugin_test ENSEMBLE.so VECTOR.so     (ctest gives the two libraries)
 *   kreisel_ens_vec_plugin_test --print ...               the table, to paste into GOLDEN[] */
#include "kreisel.h"
#include "kreisel_audio.h"
#include "kreisel_engine_api.h"
#include "kreisel_plugin.h"
#ifndef ENSVEC_REFERENCE
#include "kreisel_plugin_load.h"
#endif
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BLK 1024   /* frames a render call */
static int32_t buf[2 * BLK];

typedef struct {
    uint64_t h;      /* FNV-1a 64 of the frames */
    double rms;      /* of the whole scene */
    uint64_t h_pre;  /* (the switch scene) up to the switch */
    double rms_post; /* (the switch scene) after it */
} Scene;

static void hash(uint64_t *h, double *e, const int32_t *x, size_t n)
{
    size_t i;
    for (i = 0; i < n; i++) {
        uint32_t v = (uint32_t)x[i];
        int k;
        for (k = 0; k < 4; k++) { *h ^= (v >> (8 * k)) & 255u; *h *= 0x100000001b3ull; }
        *e += (double)x[i] * x[i];
    }
}
static void run(KAudio *a, int frames, uint64_t *h, double *e)
{
    while (frames > 0) {
        int n = frames > BLK ? BLK : frames;
        k_audio_render_s32(a, buf, (size_t)n);
        hash(h, e, buf, 2u * (size_t)n);
        frames -= n;
    }
}
static void take(KApp *g, int t, int e, const int *vals, int nvals)   /* track t plays engine e at its defaults, then vals */
{
    int i;
    g->sound[t] = e;
    for (i = 0; i < k_engine_at(e)->nparams; i++) g->params[t][K_PAGE_SOUND][4 + i] = k_engine_at(e)->edit[i].def;
    for (i = 0; i < nvals; i++) if (vals[i] != -999) g->params[t][K_PAGE_SOUND][4 + i] = vals[i];
}
static void quiet_others(KApp *g, int keep)
{
    int t;
    for (t = 0; t < K_TRACKS; t++) if (t >= keep) g->params[t][K_PAGE_MIXER][0] = 0;
}

#define N_ 999
/* ENSEMBLE's values, edit[] order: BASS CELLO VIOLA VLN BRASS TONE ENS RATE DEP DTN LEVEL | HPF DRV NOIS ENV VEL */
static const int ENS_FULL[] = {127, 127, 127, 127, 80, 20, 127, 127, 127, 50, 127, 64, 60, 40, 50, 90};
static const int ENS_DRY[] = {60, 90, 30, 110, 30, 110, 0, 10, 10, 0, 90, 0, 0, 0, 50, 127};
/* VECTOR's: X Y MOVE SPRD RATE LEVEL | A B C D */
static const int VEC_MOVE[] = {20, 100, 100, 127, 80, 127, 2, 3, 6, 7};
static const int VEC_CORNER[] = {127, 0, 0, 0, 0, 90, 5, 6, 7, 0};

static Scene scene(int s, int ens, int vec)
{
    static KApp g;
    static KAudio a;
    Scene r = {0xcbf29ce484222325ull, 0, 0, 0};
    double e_pre = 0;
    int n;
    k_init(&g);
    quiet_others(&g, s == 3 || s == 8 ? 2 : 1);
    k_audio_init(&a, 44100);
    switch (s) {
    case 0:   /* ENSEMBLE at its defaults: a chord, held, let go, its tail */
        take(&g, 0, ens, 0, 0);
        k_audio_sync(&a, &g);
        k_audio_note(&a, 0, 48, 100, 1); k_audio_note(&a, 0, 55, 90, 1); k_audio_note(&a, 0, 64, 110, 1);
        run(&a, 8192, &r.h, &r.rms);
        k_audio_note(&a, 0, 48, 0, 0); k_audio_note(&a, 0, 55, 0, 0); k_audio_note(&a, 0, 64, 0, 0);
        run(&a, 8192, &r.h, &r.rms);
        break;
    case 1:   /* every register, brass, drive, noise, velocity, the chorus at its widest; low and high notes */
        take(&g, 0, ens, ENS_FULL, 16);
        k_audio_sync(&a, &g);
        k_audio_note(&a, 0, 36, 40, 1); k_audio_note(&a, 0, 72, 127, 1); k_audio_note(&a, 0, 96, 70, 1);
        run(&a, 6000, &r.h, &r.rms);
        k_audio_note(&a, 0, 72, 0, 0);
        run(&a, 3000, &r.h, &r.rms);
        break;
    case 2:   /* no chorus, values turned while it plays */
        take(&g, 0, ens, ENS_DRY, 16);
        k_audio_sync(&a, &g);
        k_audio_note(&a, 0, 60, 100, 1); k_audio_note(&a, 0, 67, 100, 1);
        for (n = 0; n < 8; n++) {
            g.params[0][K_PAGE_SOUND][4 + 6] = n * 18;     /* ENS */
            g.params[0][K_PAGE_SOUND][4 + 5] = 127 - n * 15; /* TONE */
            g.params[0][K_PAGE_SOUND][4 + 11] = n * 9;     /* HPF */
            k_audio_sync(&a, &g);
            run(&a, 1500, &r.h, &r.rms);
        }
        break;
    case 3:   /* two tracks of ENSEMBLE: each its own chorus */
        take(&g, 0, ens, 0, 0);
        take(&g, 1, ens, ENS_FULL, 16);
        k_audio_sync(&a, &g);
        k_audio_note(&a, 0, 50, 100, 1); k_audio_note(&a, 1, 62, 100, 1); k_audio_note(&a, 1, 69, 100, 1);
        run(&a, 9000, &r.h, &r.rms);
        break;
    case 4:   /* leaving ENSEMBLE while it sounds (to RETRO): the voices fade, the chorus rings out */
        take(&g, 0, ens, ENS_FULL, 16);
        k_audio_sync(&a, &g);
        k_audio_note(&a, 0, 57, 100, 1); k_audio_note(&a, 0, 64, 100, 1);
        run(&a, 4096, &r.h, &r.rms);
        r.h_pre = r.h; e_pre = r.rms;
        take(&g, 0, 0, 0, 0);
        k_audio_sync(&a, &g);
        run(&a, 2048, &r.h, &r.rms);
        r.rms_post = r.rms - e_pre;
        break;
    case 5:   /* VECTOR at its defaults: notes over its three tables' tiers */
        take(&g, 0, vec, 0, 0);
        k_audio_sync(&a, &g);
        k_audio_note(&a, 0, 48, 100, 1); k_audio_note(&a, 0, 84, 100, 1); k_audio_note(&a, 0, 101, 100, 1);
        k_audio_note(&a, 0, 110, 100, 1);
        run(&a, 6000, &r.h, &r.rms);
        k_audio_note(&a, 0, 84, 0, 0);
        run(&a, 3000, &r.h, &r.rms);
        break;
    case 6:   /* VECTOR's motion, other waves, the widest spread */
        take(&g, 0, vec, VEC_MOVE, 10);
        k_audio_sync(&a, &g);
        k_audio_note(&a, 0, 60, 100, 1); k_audio_note(&a, 0, 63, 80, 1);
        run(&a, 20000, &r.h, &r.rms);
        break;
    case 7:   /* XY turned by hand while it plays, a corner, then the motion switched on */
        take(&g, 0, vec, VEC_CORNER, 10);
        k_audio_sync(&a, &g);
        k_audio_note(&a, 0, 45, 120, 1);
        for (n = 0; n < 12; n++) {
            g.params[0][K_PAGE_SOUND][4 + 0] = 127 - n * 11;
            g.params[0][K_PAGE_SOUND][4 + 1] = n * 11;
            if (n == 8) { g.params[0][K_PAGE_SOUND][4 + 2] = 60; g.params[0][K_PAGE_SOUND][4 + 4] = 127; }
            k_audio_sync(&a, &g);
            run(&a, 900, &r.h, &r.rms);
        }
        break;
    case 8:   /* two tracks: VECTOR and ENSEMBLE together */
        take(&g, 0, vec, VEC_MOVE, 10);
        take(&g, 1, ens, ENS_DRY, 16);
        k_audio_sync(&a, &g);
        k_audio_note(&a, 0, 55, 100, 1); k_audio_note(&a, 1, 59, 100, 1);
        run(&a, 8000, &r.h, &r.rms);
        break;
    }
    return r;
}
#define NSCENE 9

/* the built-in engines' renders (ENSVEC_REFERENCE, main at 1d3a8ed with K_WITH_ENSEMBLE 1 and K_WITH_VECTOR 1) */
static const Scene GOLDEN[NSCENE] = {
#include "ens_vec_golden.inc"
};

int main(int argc, char **argv)
{
    int ens, vec, s, print = 0, bad = 0;
    if (argc > 1 && !strcmp(argv[1], "--print")) { print = 1; argv++; argc--; }
#ifdef ENSVEC_REFERENCE
    (void)argv;
    ens = k_engine_find(K_UID('K', 'E', 'N', 'S'));
    vec = k_engine_find(K_UID('K', 'V', 'E', 'C'));
#else
    assert(argc >= 3);
    ens = k_plugin_load_file(argv[1]);
    vec = k_plugin_load_file(argv[2]);
    assert(ens >= K_ENGINE_COUNT && k_engine_find(K_UID('k', 'e', 'n', 's')) == ens);
    assert(vec >= K_ENGINE_COUNT && k_engine_find(K_UID('k', 'v', 'e', 'c')) == vec);
    assert(k_engine_find(K_UID('K', 'E', 'N', 'S')) < 0 && k_engine_find(K_UID('K', 'V', 'E', 'C')) < 0);
#endif
    assert(ens >= 0 && vec >= 0);
#ifndef ENSVEC_REFERENCE
    {   /* their parameters as the built-in descriptors had them; ENSEMBLE's factory presets come with it (interface 1.5) */
        static KApp g;
        char bad[32] = "";
        assert(k_engine_at(ens)->nparams == 16 && k_engine_at(ens)->page2 == 11 && k_engine_macro(ens, 0) == 3);
        assert(k_engine_at(vec)->nparams == 10 && k_engine_at(vec)->page2 == 6 && k_engine_at(vec)->nomod == 3);
        assert(k_factory_count(K_UID('k', 'e', 'n', 's')) == 6 && !strcmp(k_factory_name(K_UID('k', 'e', 'n', 's'), 1), "Cellos"));
        assert(k_factory_count(K_UID('k', 'v', 'e', 'c')) == 6);   /* (2026-11-23: Vector's presets, its corners as P.A .. P.D) */
        assert(k_factory_check(bad, sizeof bad) == 0);
        k_init(&g);
        g.sound[0] = ens;
        assert(k_factory_apply(&g, 0, 1) == 0 && !strcmp(g.preset_name[0], "Cellos"));
        assert(g.params[0][K_PAGE_SOUND][4 + 1] == 110 && g.params[0][K_PAGE_SOUND][4 + 3] == 0);   /* CELLO 110, VLN 0 */
        assert(k_factory_apply(&g, 0, 6) == -1);
        g.sound[0] = vec;   /* Vector's first: its corners by P.A .. P.D (A D S R stay ENV 1's) */
        assert(k_factory_apply(&g, 0, 0) == 0 && !strcmp(g.preset_name[0], "Glass Pad"));
        assert(g.params[0][K_PAGE_SOUND][4 + 6] == 0 && g.params[0][K_PAGE_SOUND][4 + 7] == 5 && g.params[0][K_PAGE_SOUND][4 + 9] == 6);
        assert(g.params[0][K_PAGE_ENV1][0] == 60);
    }
#endif
    for (s = 0; s < NSCENE; s++) {
        Scene r = scene(s, ens, vec);
        if (print) {
            printf("    {0x%016llxull, %.17g, 0x%016llxull, %.17g},\n", (unsigned long long)r.h, r.rms,
                   (unsigned long long)r.h_pre, r.rms_post);
            continue;
        }
        if (s == 4) {   /* exact to the switch; the tail after it within 0.1 % of the built-in's energy (the fade is the host's now) */
            const double d = fabs(r.rms_post - GOLDEN[s].rms_post) / GOLDEN[s].rms_post;
            printf("scene %d: to the switch %s, tail energy off by %.4f %%\n", s, r.h_pre == GOLDEN[s].h_pre ? "equal" : "DIFFERS",
                   100 * d);
            if (r.h_pre != GOLDEN[s].h_pre || d > 0.001 || GOLDEN[s].rms_post <= 0) bad++;
        } else {
            printf("scene %d: %s (energy %.6g, built-in %.6g)\n", s, r.h == GOLDEN[s].h ? "equal" : "DIFFERS", r.rms, GOLDEN[s].rms);
            if (r.h != GOLDEN[s].h) bad++;
        }
    }
    if (print) return 0;
    if (bad) { printf("kreisel ens vec plugin test: %d scenes differ\n", bad); return 1; }
    puts("kreisel ens vec plugin test: OK (as pinned: the built-in engines bit for bit where versions 3 left them)");
    return 0;
}
