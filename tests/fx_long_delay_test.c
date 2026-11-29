/* SPDX-License-Identifier: MPL-2.0
 * The FM-1's delay line at half rate (PD_DLY_DECIM 2, PD_DLY_MAX_SAMPLES 12000: this test is built with both, as fm1.toml
 * builds it): a dotted eighth at 98 BPM (20250 samples) fits whole instead of halved, the free TIME reaches ~0.54 s, an impulse
 * comes back on time, and the line's edges hold under full-scale noise, feedback and gliding times (ASan / UBSan builds). */
#include "pd_modules.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#if PD_DLY_DECIM != 2 || PD_DLY_MAX_SAMPLES != 12000u
#error "built with -DPD_DLY_DECIM=2 -DPD_DLY_MAX_SAMPLES=12000u (CMakeLists.txt)"
#endif

#define FS 44100u
#define BLOCK 32u
static uint8_t state[256] __attribute__((aligned(8)));
static int16_t line[12000];
static const PendelDSP *const D = &PD_FX_DELAY;

static void start(int32_t time, int sync, int bpm, int32_t fb)
{
    assert(D->state_size <= sizeof state);
    assert(D->mem_size(FS) == sizeof line);   /* the pool's share is unchanged: 24 KB */
    memset(state, 0, sizeof state);
    D->init(state, line, FS);
    D->set_param(state, PD_HOST_TEMPO, bpm);
    D->set_param(state, PD_DLY_SYNC, sync ? PD_PARAM_MAX : 0);
    D->set_param(state, PD_DLY_TIME, time);
    D->set_param(state, PD_DLY_FEEDBACK, fb);
    D->reset(state);   /* the delay at its time at once (no glide) */
}

/* the place of the loudest echo of an impulse at sample 0 within `n` samples */
static unsigned echo_at(unsigned n)
{
    pd_sample buf[BLOCK];
    unsigned best = 0;
    int32_t peak = 0;
    for (unsigned t = 0; t < n; t += BLOCK) {
        for (unsigned i = 0; i < BLOCK; i++) buf[i] = t + i == 0 ? 16000 : 0;
        D->process(state, buf, buf, BLOCK);
        for (unsigned i = 0; i < BLOCK; i++)
            if (buf[i] > peak) { peak = buf[i]; best = t + i; }
    }
    assert(peak >= 4000);   /* (the pair's mean: 8000) */
    return best;
}

int main(void)
{
    /* SYNC on, a dotted eighth (36/192 of a whole note: index 8) at 98 BPM: 20250 samples, 0.459 s */
    const int32_t dotted8 = 8 * 2048 + 1024;
    const uint32_t want = 36u * FS * 5u / (4u * 98u);
    assert(pd_div_index(dotted8) == 8 && want == 20250u);
    start(dotted8, 1, 98, 0);
    unsigned at = echo_at(want + 2000u);
    printf("dotted eighth at 98 BPM: echo at %u (want %u)\n", at, want);
    assert(at + 2u >= want && at <= want + 2u);

    /* the free TIME at max: (12000 - 1) * 2 = 23998 samples, 0.544 s */
    start(PD_PARAM_MAX, 0, 98, 0);
    at = echo_at(26000u);
    printf("TIME max: echo at %u (%u ms)\n", at, at * 1000u / FS);
    assert(at + 2u >= 23998u && at <= 23998u + 2u && at * 1000u / FS >= 540u);

    /* TIME at its least: the shortest delay still reads written entries */
    start(0, 0, 98, 0);
    at = echo_at(64u);
    assert(at >= 3u && at <= 6u);

    /* full-scale noise, top feedback, times swept both ways while it plays, the tempo moved: no read or write past the line */
    start(0, 0, 98, PD_PARAM_MAX);
    uint32_t rng = 1u;
    pd_sample buf[BLOCK];
    for (unsigned b = 0; b < 40000u; b++) {
        if (b % 500u == 0) {
            D->set_param(state, PD_DLY_TIME, (int32_t)(b * 7919u % (PD_PARAM_MAX + 1u)));
            D->set_param(state, PD_DLY_SYNC, (b / 500u) & 1u ? PD_PARAM_MAX : 0);
            D->set_param(state, PD_HOST_TEMPO, 20 + (int32_t)(b / 500u * 37u % 236u));
        }
        for (unsigned i = 0; i < BLOCK; i++) {
            rng = rng * 1664525u + 1013904223u;
            buf[i] = (int16_t)(rng >> 16);
        }
        D->process(state, buf, buf, BLOCK);
        for (unsigned i = 0; i < BLOCK; i++) assert(buf[i] >= -32768 && buf[i] <= 32767);
    }

    /* idle: a pair half written is not silence; a line all zero is */
    start(PD_PARAM_MAX / 2, 0, 98, 0);
    buf[0] = 1000;
    D->process(state, buf, buf, 1);
    assert(!pd_dly_idle(state, BLOCK, 1));
    D->reset(state);
    assert(pd_dly_idle(state, BLOCK - 1u, 0) && pd_dly_idle(state, BLOCK, 1));
    memset(buf, 0, sizeof buf);
    D->process(state, buf, buf, BLOCK);
    for (unsigned i = 0; i < BLOCK; i++) assert(buf[i] == 0);

    printf("fx_long_delay_test: ok\n");
    return 0;
}
