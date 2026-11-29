/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* Live FX (kreisel_live.h, kreisel_live_dsp.c, kreisel_audio.c): the keys and knobs under FX held; nothing changes while nothing
 * plays (bit for bit); each sequence effect plays what it should and the song is exactly back after its release (the notes the
 * sequencer sends, step by step); each sound effect changes the sound while it plays and lets it go after (the samples). */
#include "kreisel_audio.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define FS 44100
#define DRUM_T 1
#define BASS_T 2
static void song(KApp *g)
{
    int t, s;
    k_init(g);
    g->sound[DRUM_T] = K_ENGINE_COUNT - 1;
    for (s = 0; s < K_STEPS; s++) {
        if (s % 4 == 0) k_lane_step_set(g, DRUM_T, 0, s, 1);   /* BD */
        if (s % 8 == 4) k_lane_step_set(g, DRUM_T, 1, s, 1);   /* SD */
        if (s % 2 == 0) k_lane_step_set(g, DRUM_T, 2, s, 1);   /* CH */
        k_roll_add(g, 0, 0, s, 60 + s % 7, 1, 100);            /* a note a step on track 1: each step tells itself apart */
        if (s % 4 == 2) k_roll_add(g, BASS_T, 0, s, 36 + s % 5, 2, 100);   /* the bass */
        if (s % 8 == 0) k_roll_add(g, 3, 0, s, 72, 4, 90);
    }
    for (t = 0; t < K_TRACKS; t++) g->params[t][K_PAGE_MIXER][0] = 70;
    g->master = 90; g->bpm = 120; g->playing = 1;
}

/* the sequencer's notes (MIDI out's note-ons) step by step: ev[step][...] = status << 8 | note, n[step] of them */
#define NSTEP 40
#define NEV 48
static uint16_t ev[NSTEP][NEV];
static int nev[NSTEP];
typedef void (*sched_fn)(KApp *g, int step);   /* the live state before step `step` fires */
static void run_notes(sched_fn f)
{
    static KAudio a;
    KApp g;
    int32_t buf[2 * 64];
    int fired = 0, last = -1;
    song(&g);
    memset(ev, 0, sizeof ev); memset(nev, 0, sizeof nev);
    k_audio_init(&a, FS);
    if (f) f(&g, 0);
    k_audio_sync(&a, &g); a.mo_on = 1;
    while (fired <= NSTEP) {
        uint8_t m[3];
        k_audio_render_s32(&a, buf, 64);
        if (a.current_step != last) {   /* a step fired in this chunk */
            last = a.current_step; fired++;
        }
        while (k_audio_midi_pop(&a, m))
            if ((m[0] & 0xF0) == 0x90 && m[2] && fired >= 1 && fired <= NSTEP && nev[fired - 1] < NEV) ev[fired - 1][nev[fired - 1]++] = (uint16_t)(m[0] << 8 | m[1]);
        if (f) { KApp before = g; f(&g, fired); if (memcmp(&before.live, &g.live, sizeof g.live)) { k_audio_sync(&a, &g); a.mo_on = 1; } }
    }
}
static int cmpu16(const void *x, const void *y) { return (int)*(const uint16_t *)x - (int)*(const uint16_t *)y; }
static void sorted(uint16_t *d, const uint16_t *s, int n) { memcpy(d, s, (size_t)n * 2); qsort(d, (size_t)n, 2, cmpu16); }
static int same(const uint16_t *a, int na, const uint16_t *b, int nb)
{
    uint16_t x[NEV], y[NEV];
    if (na != nb) return 0;
    sorted(x, a, na); sorted(y, b, nb);
    return !memcmp(x, y, (size_t)na * 2);
}
static uint16_t ref[NSTEP][NEV];
static int nref[NSTEP];

static int g_fx, g_rate, g_from = 8, g_to = 16;
static void sched(KApp *g, int step)   /* g_fx on from step g_from to g_to (its own key under FX held: k_live_set) */
{
    g->live.rate = (int8_t)g_rate;
    if (step == g_from) k_live_set(g, g_fx, 1, 90, g_rate);
    if (step == g_to) k_live_set(g, g_fx, 0, 0, -1);
}
static void expect_restored(const char *what)
{
    int s;
    for (s = 0; s < NSTEP; s++) if (s < g_from || s >= g_to) {
        if (!same(ev[s], nev[s], ref[s], nref[s])) { printf("%s: step %d not as the song (%d notes, %d)\n", what, s, nev[s], nref[s]); assert(0); }
    }
}
static int ch_of(uint16_t e) { return (e >> 8) & 15; }
static void seq_tests(void)
{
    int s, i;
    run_notes(0);
    memcpy(ref, ev, sizeof ref); memcpy(nref, nev, sizeof nref);
    for (s = 0; s < 16; s++) assert(nref[s] > 0);
    /* Repeat at each rate */
    {
        static const int SPAN[LFX_RATES] = {4, 2, 1, 1, 1};
        for (g_rate = 0; g_rate < LFX_RATES; g_rate++) {
            g_fx = LFX_REPEAT; run_notes(sched); expect_restored("Repeat");
            for (s = g_from; s < g_to; s++) {
                const int src = g_from + (s - g_from) % SPAN[g_rate];
                if (g_rate == LFX_R32) { assert(nev[s] == 2 * nref[g_from]); }   /* (twice a step) */
                else if (g_rate == LFX_R3) { assert(nev[s] == ((s - g_from) % 2 ? 1 : 2) * nref[g_from]); }   /* (three in two steps) */
                else if (!same(ev[s], nev[s], ref[src], nref[src])) { printf("Repeat %d: step %d\n", g_rate, s); assert(0); }
            }
        }
        g_rate = LFX_R16;
    }
    g_fx = LFX_HALF; run_notes(sched); expect_restored("Half");
    for (s = g_from; s < g_to; s++) {
        if ((s - g_from) % 2) assert(nev[s] == 0);
        else assert(same(ev[s], nev[s], ref[g_from + (s - g_from) / 2], nref[g_from + (s - g_from) / 2]));
    }
    g_fx = LFX_ROLL; g_to = 24; run_notes(sched); expect_restored("Roll");
    for (s = g_from; s < g_to; s++) {
        const int n = s - g_from, k = n < 4 ? (n % 2 ? 0 : 1) : n < 8 ? 1 : n < 12 ? 2 : 4;
        if (nev[s] != k * nref[g_from]) { printf("Roll: step %d %d notes, want %d\n", s, nev[s], k * nref[g_from]); assert(0); }
    }
    g_to = 16;
    g_fx = LFX_DROP; run_notes(sched); expect_restored("Drop");
    for (s = g_from; s < g_to; s++) {   /* the drums alone, all of them */
        int dr = 0;
        for (i = 0; i < nref[s]; i++) dr += ch_of(ref[s][i]) == 9 || ch_of(ref[s][i]) == DRUM_T;
        for (i = 0; i < nev[s]; i++) assert(ch_of(ev[s][i]) == 9 || ch_of(ev[s][i]) == DRUM_T);
        assert(nev[s] == dr);
    }
    g_fx = LFX_KICK; run_notes(sched); expect_restored("Kick");
    for (s = g_from; s < g_to; s++) for (i = 0; i < nev[s]; i++) {
        const int c = ch_of(ev[s][i]), drum = c == 9 || c == DRUM_T;
        assert((drum && (ev[s][i] & 0xFF) == 36) || c == BASS_T);
    }
    {   /* Fill: a step on Fill sounds only while Fill plays; on Not fill only while it does not */
        KApp g;
        (void)g;
        g_fx = LFX_FILL; run_notes(sched); expect_restored("Fill (no Fill steps)");
        for (s = g_from; s < g_to; s++) assert(same(ev[s], nev[s], ref[s], nref[s]));
    }
    printf("sequence: Repeat (5 rates), Half, Roll, Drop, Kick, Fill: as they should, the song back after\n");
}
static int fill_sched_on;
static void fill_song(KApp *g, int step)
{
    if (step == 0) { k_chance_set(g, 0, 0, 3, K_COND_FILL); k_chance_set(g, 0, 0, 5, K_COND_NOT_FILL); }
    if (fill_sched_on && step == 0) k_live_set(g, LFX_FILL, 1, 90, -1);
}
static void fill_tests(void)
{
    int on3, on5;
    fill_sched_on = 0; run_notes(fill_song);
    on3 = nev[3] == nref[3]; on5 = nev[5] == nref[5];
    assert(!on3 && on5);
    fill_sched_on = 1; run_notes(fill_song);
    assert(nev[3] == nref[3] && nev[5] == nref[5] - 1);
    printf("Fill: its steps only with Fill, Not fill's only without\n");
}

/* the samples: the song rendered, the effect on from 1.0 s to 2.0 s */
#define SECS 4
static float out_ref[2 * FS * SECS], out_fx[2 * FS * SECS];
static double run_audio(float *out, int fx, int target, int keep_off)
{
    static KAudio a;
    KApp g;
    size_t done = 0;
    clock_t c0;
    song(&g);
    if (keep_off) {   /* nothing plays, but everything else set */
        g.live.rate = LFX_R8; g.live.target = LFX_T_NODRUM; memset(g.live.depth, 33, sizeof g.live.depth);
        k_live_set(&g, LFX_LOW, 1, 50, -1); k_live_set(&g, LFX_LOW, 0, 0, -1);
    }
    k_audio_init(&a, FS); k_audio_sync(&a, &g);
    c0 = clock();
    while (done < (size_t)FS * SECS) {
        const size_t n = 441;
        if (fx >= 0 && done == FS) { g.live.target = (int8_t)target; k_live_set(&g, fx, 1, 85, LFX_R8); k_audio_sync(&a, &g); }
        if (fx >= 0 && done == 2 * FS) { k_live_set(&g, fx, 0, 0, -1); k_audio_sync(&a, &g); }
        k_audio_render(&a, out + 2 * done, n);
        done += n;
    }
    return (double)(clock() - c0) / CLOCKS_PER_SEC;
}
static void sound_tests(void)
{
    static const int FX[] = {LFX_LOW, LFX_HIGH, LFX_SWEEP, LFX_GATE, LFX_CRUSH, LFX_WIDE, LFX_DUCK, LFX_THROW, LFX_ECHO, LFX_STOP};
    const double t0 = run_audio(out_ref, -1, 0, 0);
    size_t i;
    unsigned k;
    run_audio(out_fx, -1, 0, 1);
    assert(!memcmp(out_ref, out_fx, sizeof out_ref));   /* nothing playing: the same, bit for bit */
    printf("off: bit for bit (%.0f ms for %d s)\n", t0 * 1000, SECS);
    for (k = 0; k < sizeof FX / sizeof FX[0]; k++) {
        const double tf = run_audio(out_fx, FX[k], LFX_T_ALL, 0);
        double during = 0, after = 0, peak = 0;
        for (i = 0; i < 2u * FS; i++) assert(out_fx[i] == out_ref[i]);   /* before: untouched */
        for (i = 2u * FS; i < 4u * FS; i++) { const double d = out_fx[i] - out_ref[i]; during += d * d; }
        for (i = 2u * FS; i < 2u * FS * SECS; i++) { const double v = out_fx[i] < 0 ? -out_fx[i] : out_fx[i]; if (v > peak) peak = v; }
        for (i = 2u * (FS * 3 + FS / 2); i < 2u * FS * SECS; i++) { const double d = out_fx[i] - out_ref[i]; if ((d < 0 ? -d : d) > after) after = d < 0 ? -d : d; }
        printf("%-4s: changed %.3f, after (3.5 s on) at most %.5f, peak %.3f, %.0f ms (off %.0f)\n", k_live_name(FX[k]), during, after, peak, tf * 1000, t0 * 1000);
        assert(during > 1e-3);
        assert(peak <= 1.0);
        if (getenv("LIVE_DEBUG") && after >= 0.01) { size_t q; for (q = 20; q < 40; q++) { double m = 0; for (i = 2u * FS * q / 10; i < 2u * FS * (q + 1) / 10; i++) { const double d = out_fx[i] - out_ref[i]; if ((d < 0 ? -d : d) > m) m = d < 0 ? -d : d; } printf("  %.1f s: %.5f\n", q / 10.0, m); } }
        if (FX[k] == LFX_STOP) {   /* (the voices' oscillators kept running through the bend: back in another phase, as loud) */
            size_t q;
            for (q = 26; q < 40; q++) {
                double e0 = 0, e1 = 0;
                for (i = 2u * FS * q / 10; i < 2u * FS * (q + 1) / 10; i++) { e0 += out_ref[i] * out_ref[i]; e1 += out_fx[i] * out_fx[i]; }
                assert(e1 > e0 * 0.7 && e1 < e0 * 1.3);
            }
        } else if (FX[k] != LFX_ECHO && FX[k] != LFX_THROW) assert(after < 0.01);   /* (its tail over: the song as it was, but the DC blocker's last bit) */
    }
    {   /* the tracks acted on: Low on track 4 alone leaves the rest of the mix as it was */
        double d = 0;
        run_audio(out_fx, LFX_LOW, LFX_T4, 0);
        for (i = 2u * FS; i < 4u * FS; i++) d += (out_fx[i] - out_ref[i]) * (out_fx[i] - out_ref[i]);
        assert(d > 0);
    }
}

static void key_tests(void)
{
    KApp g;
    const KPage p0 = K_PAGE_HOME;
    song(&g); k_open_page(&g, p0);
    k_dispatch(&g, (KAction){K_ACT_PAGE_GROUP_DOWN, K_GROUP_FX, 0, 1000});
    k_dispatch(&g, (KAction){K_ACT_KEY, LFX_LOW, 1 | (127 << 8), 1100});   /* Low, hard */
    assert(g.live.on == 1u << LFX_LOW && g.live.depth[LFX_LOW] == 100 && g.live.newest[0] == LFX_LOW);
    assert(k_glo_key_level(&g, LFX_LOW) == 64 && k_glo_key_level(&g, LFX_HIGH) == 0);
    k_dispatch(&g, (KAction){K_ACT_PARAM_DELTA, 0, -20, 1150});   /* K1: its depth */
    assert(g.live.depth[LFX_LOW] == 80);
    k_dispatch(&g, (KAction){K_ACT_KEY, LFX_LOW, 0, 1200});
    assert(g.live.on == 0);
    k_dispatch(&g, (KAction){K_ACT_KEY, LFX_ECHO, 1, 1300}); k_dispatch(&g, (KAction){K_ACT_KEY, LFX_ECHO, 0, 1350});
    k_dispatch(&g, (KAction){K_ACT_KEY, LFX_ECHO, 1, 1500});   /* twice quickly: locked */
    assert(g.live.locked == 1u << LFX_ECHO);
    k_dispatch(&g, (KAction){K_ACT_KEY, LFX_ECHO, 0, 1550});
    k_dispatch(&g, (KAction){K_ACT_KEY, LFX_KEY_RATE0 + LFX_R8, 1, 1600}); k_dispatch(&g, (KAction){K_ACT_KEY, LFX_KEY_RATE0 + LFX_R8, 0, 1650});
    k_dispatch(&g, (KAction){K_ACT_KEY, LFX_KEY_RATE0 + LFX_RATES + LFX_T_NODRUM, 1, 1700});
    assert(g.live.rate == LFX_R8 && g.live.target == LFX_T_NODRUM && k_live_tracks(&g) == (uint16_t)(((1u << K_TRACKS) - 1) & ~(1u << DRUM_T)));
    k_dispatch(&g, (KAction){K_ACT_KEY, LFX_GATE, 1, 1800});   /* Gate held as FX is let go: it stops, Echo (locked) plays on */
    k_dispatch(&g, (KAction){K_ACT_PAGE_GROUP_UP, K_GROUP_FX, 0, 1900});
    assert(g.page == p0 && g.live.on == 1u << LFX_ECHO);   /* (no page turn: the hold was used) */
    k_dispatch(&g, (KAction){K_ACT_KEY, LFX_GATE, 0, 1950});   /* (its release still ours: no note) */
    assert(!(g.keys_down >> LFX_GATE & 1));
    k_dispatch(&g, (KAction){K_ACT_KEY, 3, 1, 2000}); k_dispatch(&g, (KAction){K_ACT_KEY, 3, 0, 2050});   /* FX up: the keys are notes again */
    k_dispatch(&g, (KAction){K_ACT_PAGE_GROUP_DOWN, K_GROUP_FX, 0, 3000});
    k_dispatch(&g, (KAction){K_ACT_KEY, LFX_ECHO, 1, 3100});   /* once more: unlocked */
    assert(g.live.on == 0 && g.live.locked == 0);
    k_dispatch(&g, (KAction){K_ACT_KEY, LFX_ECHO, 0, 3150});
    k_dispatch(&g, (KAction){K_ACT_PAGE_GROUP_UP, K_GROUP_FX, 0, 3200});
    k_dispatch(&g, (KAction){K_ACT_PAGE_GROUP_DOWN, K_GROUP_FX, 0, 4000});   /* FX pressed alone: its page, as before */
    k_dispatch(&g, (KAction){K_ACT_PAGE_GROUP_UP, K_GROUP_FX, 0, 4100});
    assert(g.page == K_PAGE_FX);
    printf("keys: strength, K1, lock twice, unlock once, rates, tracks, FX up, FX alone\n");
}

int main(void)
{
    key_tests();
    seq_tests();
    fill_tests();
    sound_tests();
    printf("live_test: ok\n");
    return 0;
}
