/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* Live FX: FX held, the 27 keys play effects. Fune's own design. Nothing here is saved: the song and its
 * values never change, and a release puts back exactly what was there.
 *   the white keys: 16 effects (a key's strength its depth; two at once layer); pressed twice quickly: locked on (FX let go, it stays);
 *   once more: off. The black keys: the rate (1/4 1/8 1/16 1/32 3), then the tracks it acts on (All 1 2 3 4, not the drums).
 *   K1 .. K4 while FX is held: the newest effect's depth, the rate, its colour, its mix (none saved).
 * The sequence's effects change what the sequencer plays (Repeat Roll Stop Drop Kick Half Fill); the sound's work on the tracks it
 * acts on, summed apart before the master's limiter (Low High Sweep Gate Crush Throw Echo Wide Duck). Integers only. */
#ifndef KREISEL_LIVE_H
#define KREISEL_LIVE_H
#include <stdint.h>

enum { LFX_LOW, LFX_HIGH, LFX_SWEEP, LFX_REPEAT, LFX_ROLL, LFX_STOP, LFX_GATE, LFX_CRUSH,
       LFX_THROW, LFX_ECHO, LFX_DROP, LFX_KICK, LFX_HALF, LFX_FILL, LFX_WIDE, LFX_DUCK, LFX_COUNT };
enum { LFX_R4, LFX_R8, LFX_R16, LFX_R32, LFX_R3, LFX_RATES };            /* the black keys' first five: the rate */
enum { LFX_T_ALL, LFX_T1, LFX_T2, LFX_T3, LFX_T4, LFX_T_NODRUM, LFX_TARGETS };   /* ... the next six: the tracks it acts on */
#define LFX_SEQ_MASK ((1u << LFX_REPEAT) | (1u << LFX_ROLL) | (1u << LFX_STOP) | (1u << LFX_DROP) | (1u << LFX_KICK) | (1u << LFX_HALF) | (1u << LFX_FILL))
#define LFX_BARS 32          /* the waveform the surface shows: 32 slices of a bar (a slice half a step) */
#define LFX_LOCK_MS 350u     /* a key pressed again within this: locked */
#define LFX_KEY_RATE0 16     /* the first black key (K_ACT_KEY's numbering): the rates, then the targets */

/* the spectrum behind a computer's Live page (not on the FM-1: no room, no page) */
#ifndef K_LIVE_SPEC
#ifdef KREISEL_BITMAP_FONT
#define K_LIVE_SPEC 0
#else
#define K_LIVE_SPEC 1
#endif
#endif
#define LFX_SPEC_BANDS 16
#define LFX_SPEC_COLS 96
/* what the sound shows of itself (KAudio makes it, k_audio_take_peaks copies it to the app; the web's worklet posts it): the
 * waveform's slices, each track's level (0 .. 100), the newest at wave_w - 1; the output's spectrum, a column every ~23 ms, low
 * band first (0 .. 100), the newest at spec_w - 1 */
typedef struct {
    uint8_t wave[LFX_BARS][4];
    uint8_t wave_w;
#if K_LIVE_SPEC
    uint8_t spec_w;
    uint8_t spec[LFX_SPEC_COLS][LFX_SPEC_BANDS];
#endif
} KLiveScope;

typedef struct {
    uint16_t keys;           /* effects whose key is down (FX held) */
    uint16_t locked;         /* effects locked on */
    uint16_t on;             /* keys | locked: what plays */
    int8_t newest[2];        /* the last two effects begun that still play (newest first), -1 none: the screen's, K1 .. K4's */
    uint8_t depth[LFX_COUNT], color[LFX_COUNT], mix[LFX_COUNT];   /* 0 .. 100 */
    int8_t rate, target;     /* LFX_R*, LFX_T* */
    uint8_t used;            /* a key or a knob was used under this FX hold: its release turns no page */
    uint8_t page;            /* a computer's Live page is up (the web, the desktop): its pad and buttons */
    uint32_t kdown;          /* the keys (K_ACT_KEY ids) that went down as effects: their releases are ours wherever FX is */
    uint32_t tap_ms[LFX_COUNT];
    uint32_t on_ms[LFX_COUNT];   /* when each began (the screen: Repeat's span) */
    int16_t kacc[4];         /* K2's detents toward the next rate */
    KLiveScope scope;        /* from the sound (k_audio_take_peaks) */
} KLive;

struct KApp;
void k_live_init(struct KApp *a);   /* (k_init): nothing playing, the defaults */
/* the actions (kreisel.c calls them; a platform through k_dispatch). 1: taken */
int k_live_key(struct KApp *a, int id, int down, int vel, uint32_t ms);   /* a key while FX is held, or the release of one that was */
int k_live_knob(struct KApp *a, int k, int d);                             /* K1 .. K4 under FX held */
void k_live_fx_up(struct KApp *a);                                        /* FX let go: the effects held stop (the locked stay) */
/* a computer's pad and buttons (the Live page): effect k on or off at a depth (0 .. 100) and a rate; lock toggles its lock */
void k_live_set(struct KApp *a, int k, int on, int depth, int rate);
void k_live_lock(struct KApp *a, int k);
void k_live_target(struct KApp *a, int t);
int k_live_led(const struct KApp *a, int id, uint32_t ms);   /* a key's LED under FX held: 1 lit, 0 dark (locked: blinking) */
uint16_t k_live_tracks(const struct KApp *a);   /* the tracks the effects act on (a bit a track) */
const char *k_live_name(int k);                 /* at most four letters */
#endif
