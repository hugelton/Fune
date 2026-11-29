/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* Live FX in the sound (kreisel_live.h): what KAudio keeps of it, and the sound's effects (kreisel_live_dsp.c). The sequence's
 * effects are the sequencer's own (kreisel_audio.c: fire_step, put_step). Integers only; nothing here while no effect plays and no
 * tail rings: the tracks then mix as they always have, bit for bit. */
#ifndef KREISEL_LIVE_DSP_H
#define KREISEL_LIVE_DSP_H
#include <stdint.h>
#include "kreisel_live.h"

#ifndef K_LIVE_ECHO_N
#define K_LIVE_ECHO_N 4096   /* Echo's line, a quarter of the rate (11 kHz): 4096 of them ~370 ms (a longer rate halves to fit); 8 KB */
#endif
#define K_LIVE_WIDE_N 512    /* Wide's line: the middle, ~9 ms back */

typedef struct { int32_t ic1[2], ic2[2]; } KLiveSvf;
typedef struct {
    /* from the app (k_audio_sync) */
    uint16_t on;                       /* the effects playing */
    uint8_t depth[LFX_COUNT], color[LFX_COUNT], mix[LFX_COUNT];
    int8_t rate, bass;                 /* the rate; the bass track (Kick keeps it), -1 none */
    uint16_t tmask, drums;             /* the tracks the effects act on; the drum tracks */
    /* the sequence's */
    uint16_t seq_was;                  /* the sequence's effects on at the last step */
    uint8_t s0[3];                     /* Repeat, Roll, Half: the step each began on */
    uint16_t n[3];                     /* and the steps since */
    uint32_t steps_n;                  /* the steps since PLAY (the rate's phase) */
    uint64_t step_frame;               /* the frame the last step began on, and its length (frames) */
    int32_t step_dur;
    uint64_t stop_frame;               /* Stop began (its beat falls from there) */
    uint8_t stop_on;
    int32_t bend16;                    /* Stop's pitch: 1/16 semitones down, on the tracks it acts on */
    /* the sound's */
    uint8_t routed;                    /* this block the tracks acted on are summed apart (kreisel_audio.c: mix_block) */
    uint8_t busy;                      /* something rings on (an effect fading, Echo's tail) */
    int32_t amt[LFX_COUNT];            /* each effect's amount now, Q15 (it glides: no click on or off) */
    KLiveSvf svf[4];                   /* Low, High, Sweep, Stop's */
    int32_t gate_g, duck_g, stop_g;    /* Q15 */
    int32_t hold[2], hold_n;           /* Crush's sample held */
    int16_t wide[K_LIVE_WIDE_N];
    uint16_t wide_w;
    int16_t echo[K_LIVE_ECHO_N];
    uint16_t echo_w;
    int32_t echo_acc, echo_y0, echo_y1;   /* the quarter rate's sum in; the two last read (out: between them) */
    uint8_t echo_ph;
    uint32_t echo_quiet;               /* blocks Echo's line has been near silence (then it sleeps) */
    /* the surface's waveform: each track's peak (Q15) since the last slice; the slices (0 .. 100) */
    uint16_t pk[4];
    KLiveScope scope;
    uint8_t half_due, spec_req;        /* (spec_req: a Live page is up: the spectrum is made) */
#if K_LIVE_SPEC
    KLiveSvf band[LFX_SPEC_BANDS / 2];   /* (two bands a filter's two sides) */
    int32_t band_pk[LFX_SPEC_BANDS];
    uint32_t band_n;
#endif
    uint32_t idle_frames;
} KLiveSound;

void k_live_sound_init(KLiveSound *l);
/* the rate's length in frames: a step's length (frames) times the rate */
int32_t k_live_period(const KLiveSound *l, int32_t step_dur);
/* before a block's tracks: the amounts glide, and whether the tracks acted on are summed apart this block (l->routed) */
void k_live_begin(KLiveSound *l);
/* after them: ll, lr (the tracks acted on, Q24) through the effects, into the master's sl, sr; Throw into bus0 (the reverb's input,
 * the tracks' scale: Q24 >> 9) when bus0_on. frame: the block's first; playing: the transport runs */
void k_live_block(KLiveSound *l, int32_t *ll, int32_t *lr, int32_t *sl, int32_t *sr, int32_t *bus0, int bus0_on, uint64_t frame, int playing, uint32_t n);
/* each block (cheap; the sound unchanged): the waveform's slices, half a step each (stopped: on the clock) */
void k_live_tick(KLiveSound *l, uint64_t frame, int playing, uint32_t n);
/* the output's block (Q22 words) into the spectrum, when a page asks for it */
void k_live_spectrum(KLiveSound *l, const int32_t *bl, const int32_t *br, uint32_t n);
/* a slice of the waveform: the peaks so far, then cleared */
void k_live_slice(KLiveSound *l);
#endif
