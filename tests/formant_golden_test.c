/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* The Formant engine's sound, kept as it was: a few phrases rendered through the whole audio path and hashed (FNV-1a over the
 * 16-bit samples). Taken on the desktop build before the engine became a built-in one (2026-11-21); a change to the DSP that is
 * meant must change the numbers here on purpose. */
#include "kreisel.h"
#include "kreisel_audio.h"
#include "kreisel_engine_api.h"
#include "k_formant.h"
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>


typedef struct { int16_t v[KFMT_NPARAMS]; int n; int notes[4]; } Case;

static void h_(uint32_t *h, int16_t s) { *h = (*h ^ (uint8_t)s) * 16777619u; *h = (*h ^ (uint8_t)(s >> 8)) * 16777619u; }
static uint32_t render(const Case *c, int engine)
{
    static KApp g;
    KAudio a;
    float buf[2 * 441];
    uint32_t h = 2166136261u;
    int k, i, j;
    KVal *P;
    k_init(&g);
    g.sound[0] = engine;
    P = g.params[0][K_PAGE_SOUND] + 4;
    for (k = 0; k < KFMT_NPARAMS; k++) P[k] = c->v[k];
    k_audio_init(&a, 44100);
    k_audio_sync(&a, &g);
    for (j = 0; j < c->n; j++) k_audio_note(&a, 0, c->notes[j], 100 + 9 * j, 1);
    for (k = 0; k < 60; k++) {
        k_audio_render(&a, buf, 441);
        for (i = 0; i < 882; i++) { int16_t s = (int16_t)(buf[i] * 32767.0f); h = (h ^ (uint8_t)s) * 16777619u; h = (h ^ (uint8_t)(s >> 8)) * 16777619u; }
    }
    return h;
}

/* the integer helpers against the 64-bit expressions they stand for, on random values and the ends of their ranges */
static uint32_t rs = 12345u;
static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return rs; }
static void test_helpers(void)
{
    int n, i;
    static const int32_t END[] = {0, 1, -1, 32767, 32768, -32768, 32769, 16383, 16384, -16384, 0x7FFFFFFF, (int32_t)0x80000000, 0x40000000, -0x40000000, 127, -127, 126, 128, 254, 255, 381};
    for (n = 0; n < 2000000; n++) {
        int32_t b = (n & 3) == 0 ? (int32_t)END[rnd() % (sizeof END / sizeof END[0])] : (n & 3) == 1 ? (int32_t)(rnd() >> (rnd() & 31)) : (int32_t)rnd();
        uint32_t a = (n & 7) == 0 ? 65535u : (n & 7) == 1 ? 0u : rnd() & 65535u;
        uint32_t g0 = rnd() % 32768u, g1 = (n & 15) == 0 ? 32767u : rnd() % 32768u, g2 = rnd() % 32768u;
        int32_t t0 = b, t1 = (int32_t)rnd(), t2 = END[rnd() % (sizeof END / sizeof END[0])];
        assert(kfmt_q15(a, b) == (int32_t)(((int64_t)a * b) >> 15));
        assert(kfmt_mix3(t0, t1, t2, g0, g1, g2) == (int32_t)((((int64_t)t0 * g0) + ((int64_t)t1 * g1) + ((int64_t)t2 * g2)) >> 14));
        assert(kfmt_div127(b) == b / 127);
        if (n < 100000) { uint32_t f = rnd() % 8821u, x = rnd() % 901u;   /* (the phase of a centre, the vibrato's rate) */
            assert(f * ((uint32_t)((1ull << 31) / 44100)) + f * ((uint32_t)((1ull << 31) % 44100)) / 44100 == (uint32_t)(((uint64_t)f << 31) / 44100));
            assert(x * ((uint32_t)((1ull << 32) / 4410000u)) + x * ((uint32_t)((1ull << 32) % 4410000u)) / 4410000u == (uint32_t)(((uint64_t)x << 32) / 4410000u)); }
    }
    for (i = 0; i < 32768; i++) assert(kfmt_div127(i * 64) == (int32_t)(((int64_t)i * 16384) / (127 << 8)));   /* (the vowel's place) */
    puts("formant helpers: ok");
}

/* the factory presets: each sounds (not silent, never clipping) with a note held, and sits in the table as the engine's own */
static void test_presets(int e)
{
    static KApp g;
    const int n = k_factory_count(K_FORMANT_UID);
    int p, i, k;
    assert(n >= 6 && n <= 8);
    for (p = 0; p < n; p++) {
        KAudio a;
        float buf[2 * 441], peak = 0, e2 = 0;
        k_init(&g);
        k_track_engine(&g, 0, e);
        assert(k_factory_apply(&g, 0, p) == 0);
        assert(g.sound[0] == e && strlen(g.preset_name[0]) <= 5);   /* (a name a card can show) */
        k_audio_init(&a, 44100); k_audio_sync(&a, &g); k_audio_note(&a, 0, 57, 100, 1);
        for (k = 0; k < 40; k++) {
            k_audio_render(&a, buf, 441);
            if (k >= 10) for (i = 0; i < 882; i++) { const float v = buf[i] < 0 ? -buf[i] : buf[i]; if (v > peak) peak = v; e2 += buf[i] * buf[i]; }
        }
        printf("  %-6s peak %.3f rms %.4f\n", g.preset_name[0], peak, sqrtf(e2 / (30 * 882)));
        assert(peak > 0.02f && peak < 1.0f);
    }
    puts("formant presets: ok");
}

/* the LFO's depths and FADE, through the whole audio path */
typedef struct { uint32_t h; KFormantState st; int32_t pk_att, pk_rel; } Run;
static Run run(KVal lfo_rate, KVal lfo_wave, int depth_item, int depth, int fade, int blocks, int release_at)
{
    static KApp g;
    KAudio a;
    float buf[2 * 441];
    Run r;
    int k, i, e = k_engine_find(K_UID('K', 'F', 'M', 'T'));
    k_init(&g);
    k_track_engine(&g, 0, e);   /* (its own defaults) */
    g.params[0][K_PAGE_SOUND][4 + KFMT_FADE] = fade;
    g.params[0][K_PAGE_SOUND][4 + KFMT_VOWL] = 64;   /* (the middle: room to move both ways) */
    g.params[0][K_PAGE_LFO][0] = lfo_rate; g.params[0][K_PAGE_LFO][1] = lfo_wave; g.params[0][K_PAGE_LFO][3] = 0;
    if (depth_item >= 0) g.params[0][K_PAGE_LFO][K_LFO_OWN_SLOT + depth_item] = depth;
    k_audio_init(&a, 44100);
    k_audio_sync(&a, &g);
    k_audio_note(&a, 0, 57, 100, 1);
    r.h = 2166136261u; r.pk_att = r.pk_rel = 0;
    for (k = 0; k < blocks; k++) {
        float pk = 0;
        if (k == release_at) k_audio_note(&a, 0, 57, 0, 0);
        k_audio_render(&a, buf, 441);
        for (i = 0; i < 882; i++) { int16_t s = (int16_t)(buf[i] * 32767.0f); const float v = buf[i] < 0 ? -buf[i] : buf[i]; if (v > pk) pk = v; h_(&r.h, s); }
        if (k == 0) r.pk_att = (int32_t)(pk * 10000);
        if (k == release_at + 3) r.pk_rel = (int32_t)(pk * 10000);
    }
    k_audio_formant_state(0, &r.st);
    return r;
}
static void test_lfo_and_fade(void)
{
    enum { VOWL, SHFT, RES, BRTH, TONE, PIT, LVL, N = 7 };
    static const char *const NM[N] = {"Vowel", "Shift", "Res", "Breath", "Tone", "Pitch", "Level"};
    const Run z = run(100, 3, -1, 0, 13, 20, -1), quiet = run(0, 0, -1, 0, 13, 20, -1);   /* (square wave: full both ways at once; and none) */
    Run r[N];
    int d, i, j;
    /* every depth 0, the LFO running: the same samples as no LFO at all */
    for (d = 0; d < N; d++) { r[d] = run(100, 3, d, 0, 13, 20, -1); assert(r[d].h == z.h); }
    /* a depth moves its target and only it: Vowel the vowel (and so the formants and widths), Shift the formants' places, Res their widths, Level
     * the loudness; Breath, Tone, Pitch change the sound and nothing the picture shows; all seven sounds differ from silence of the LFO and each other */
    for (d = 0; d < N; d++) {
        const KFormantState *s = &r[d].st;
        r[d] = run(100, 3, d, d == SHFT ? 40 : 50, 13, 20, -1);
        assert(r[d].h != z.h && r[d].h != quiet.h || d == LVL);
        assert((s->vowel != z.st.vowel) == (d == VOWL));
        assert((s->f[0] != z.st.f[0] || s->f[1] != z.st.f[1] || s->f[2] != z.st.f[2]) == (d == VOWL || d == SHFT));
        assert((s->bw[0] != z.st.bw[0] || s->bw[1] != z.st.bw[1] || s->bw[2] != z.st.bw[2]) == (d == VOWL || d == RES));
        printf("  lfo %-6s: vowel %d f %d %d %d\n", NM[d], s->vowel, s->f[0], s->f[1], s->f[2]);
    }
    for (i = 0; i < N; i++) for (j = i + 1; j < N; j++) assert(r[i].h != r[j].h);
    {   /* the other direction: a negative depth is the other way about */
        const Run neg = run(100, 3, VOWL, -50, 13, 20, -1);
        assert((neg.st.vowel < z.st.vowel) != (r[VOWL].st.vowel < z.st.vowel));
    }
    /* FADE's ends: 0 sounds at once and lets go quickly, 127 comes up slowly and rings long */
    {
        const Run lo = run(0, 0, -1, 0, 0, 90, 60), hi = run(0, 0, -1, 0, 127, 90, 60);
        printf("  fade 0: attack %d release %d; fade 127: attack %d release %d (peaks of a block, 1e-4)\n", lo.pk_att, lo.pk_rel, hi.pk_att, hi.pk_rel);
        assert(lo.pk_att > 3 * hi.pk_att && hi.pk_att >= 0);
        assert(lo.pk_rel * 3 < hi.pk_rel);
    }
    puts("formant LFO and FADE: ok");
}

int main(void)
{
    test_helpers();
    /* VOWL SHFT RES BRTH TONE VIB VRAT LEVEL VOW2 MOVE VEL FADE */
    static const Case C[] = {
        {{0, 0, 64, 12, 80, 24, 64, 110, 64, 0, 64, 13}, 1, {57}},                 /* the defaults */
        {{64, 0, 64, 0, 80, 0, 64, 110, 64, 0, 64, 13}, 1, {54}},                  /* I, no vibrato, no breath */
        {{0, 12, 100, 60, 40, 60, 100, 127, 127, 20, 30, 40}, 1, {60}},            /* shifted, breathy, gliding A to U */
        {{20, -7, 10, 30, 120, 90, 10, 90, 100, 90, 127, 90}, 4, {48, 55, 60, 64}}, /* four voices, a slow glide */
        {{127, 12, 127, 127, 127, 127, 127, 127, 0, 127, 127, 127}, 4, {72, 79, 84, 88}},   /* the ends: narrowest bands, loudest, breath and vibrato full */
        {{50, -12, 0, 0, 0, 0, 0, 127, 127, 5, 0, 0}, 4, {24, 28, 31, 36}},       /* the ends the other way: widest bands, lowest notes, a fast glide */
    };
    /* (2026-11-21, the LFO's targets and FADE: the voice's envelope is now the fixed one FADE sets, not ENV 1's, so the hashes were taken again on purpose. Before
     * that change they were 0xd4e43fc9 0x32bea12d 0xe581b31d 0x21b62319 0xcbaccfd9 0x41099dbd, and the LFO's targets alone (every depth 0) left them as they were.) */
    /* (2026-11-21, the 22-bit output: every word changed, taken again on purpose; before it 0xb6233325 0x1d0ab749 0x4f1b2781 0x36ea85f9
     * 0xd1e1f249 0x19cb3089) */
    /* (2026-11-26, Formant 7 dB louder, as loud as the other engines (the host's gain, kreisel_audio.c track_block): taken again on
     * purpose, the gain at 1.0 gives the old ones; before it 0x6b46c5a9 0x09dfe2b1 0x40be115e 0x97f83e59 0xd2071bf8 0x15efbc19) */
    /* (2026-11-26, the master limiter's slow follower (a held chord does not ride its beats): cases 3 and 5 reach the limiter,
     * taken again on purpose; with the fast follower alone they are as before: 0x58bd9c70 0xd850fa07) */
    static const uint32_t GOLD[] = {0x9f2a0258u, 0xd1e18361u, 0x75495863u, 0x199008d8u, 0x04a26ffdu, 0x22bac9d8u};
    int e, i, bad = 0;
    e = k_engine_find(K_UID('K', 'F', 'M', 'T'));
    assert(e >= 0);
    for (i = 0; i < (int)(sizeof C / sizeof C[0]); i++) {
        uint32_t h = render(&C[i], e);
        printf("case %d: 0x%08xu\n", i, h);
        if (GOLD[i] && h != GOLD[i]) bad++;
    }
    assert(!bad);
    test_presets(e);
    test_lfo_and_fade();
    puts("formant_golden_test: ok");
    return 0;
}
