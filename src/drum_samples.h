/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
#ifndef KREISEL_DRUM_SAMPLES_H
#define KREISEL_DRUM_SAMPLES_H
/* DRUM's sample pieces (src/drum_samples.c, made by tools/gen_drum_samples.py from assets/drums): mono at 44.1 kHz, in the
 * order of the pieces SP BD, SP CH, SP OH. 12 bits each, two in three bytes (k_drum_sample_at). */
#include <stdint.h>
#define K_DRUM_SAMPLES 3
typedef struct { const uint8_t *d; uint32_t n; } KDrumSample;
extern const KDrumSample K_DRUM_SAMPLE[K_DRUM_SAMPLES];
/* the k-th point (k < n), as int16 (the 12 bits times 16) */
static inline int32_t k_drum_sample_at(const KDrumSample *S, uint32_t k)
{
    const uint8_t *p = S->d + (k >> 1) * 3u;
    const uint32_t v = (k & 1u) ? ((uint32_t)p[1] >> 4) | ((uint32_t)p[2] << 4) : (uint32_t)p[0] | (((uint32_t)p[1] & 15u) << 8);
    return (int32_t)(v << 20) >> 16;
}
#endif
