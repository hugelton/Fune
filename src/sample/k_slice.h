/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* The Sampler's slices (Linux and macOS only, never the FM-1): where a sound's hits begin (its onsets, found once when the file
 * loads: k_sample.c), and where the slices of START .. END fall, the same for the engine (which slice a key plays) and the screen
 * (the marks). Integer only. */
#ifndef K_SLICE_H
#define K_SLICE_H
#include <stdint.h>

#define K_SLICE_MAX 64           /* slices at most (SLCS) */
#define K_ONSET_MAX 256          /* onsets kept a file (the strongest, in order of place) */

/* the onsets of n frames (ch 1 or 2, interleaved) at rate: their frames in pos[], in order, and how strong each is in str[]
 * (larger stronger); how many (at most max). The first frame is not one (a slice starts there anyway) */
int k_onsets(const int16_t *f, uint32_t n, int ch, uint32_t rate, uint32_t *pos, uint16_t *str, int max);

/* the slices of s .. e (frames, e one past): b[0] = s, b[k] the start of slice k, b[count] = e; how many (count, 1 .. want).
 * Even (on == 0 or non == 0): want equal parts. Onsets: the want - 1 strongest onsets inside s .. e (none closer than 1/256
 * of the span to another or to an edge), fewer when the sound has fewer */
int k_slice_bounds(int64_t s, int64_t e, int want, const uint32_t *on, const uint16_t *str, int non, int64_t *b);

/* which slice key `note` plays over ROOT, of count: the keys from ROOT up, and round again (below ROOT: from the top) */
static inline int k_slice_of(int note, int root, int count)
{
    const int k = note - root;
    return count < 1 ? 0 : ((k % count) + count) % count;
}

#endif
