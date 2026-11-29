/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* The Sampler's slices (k_slice.h). The onsets: the sound's level in hops of ~5.8 ms (256 frames at 44.1 kHz), how much each hop
 * rises over the three before it (a spectral flux without the spectrum: enough for drums and plucks), the peaks of that rise that
 * stand above 1/20 of the largest, at least ~23 ms apart; each moved back to where it first stands above a quarter of its level
 * (a hit's start, not its loudest point), less 32 frames. */
#include "k_slice.h"
#include <stdlib.h>
#include <string.h>

int k_onsets(const int16_t *f, uint32_t n, int ch, uint32_t rate, uint32_t *pos, uint16_t *str, int max)
{
    const uint32_t hop = rate >= 32000 ? (rate >= 88200 ? 512u : 256u) : 128u;
    const uint32_t nh = hop ? n / hop : 0, gap = 4;   /* (4 hops: ~23 ms) */
    uint32_t *lv, *rise, h, i, top = 0, last = 0;
    int cnt = 0, have_last = 0;
    if (!f || nh < 4 || max < 1 || (ch != 1 && ch != 2)) return 0;
    lv = malloc(nh * sizeof *lv);
    rise = malloc(nh * sizeof *rise);
    if (!lv || !rise) { free(lv); free(rise); return 0; }
    for (h = 0; h < nh; h++) {   /* the level: the mean of |x| over the hop */
        uint64_t a = 0;
        for (i = h * hop; i < (h + 1) * hop; i++) {
            const int32_t v = ch == 2 ? ((int32_t)f[2 * i] + f[2 * i + 1]) >> 1 : f[i];
            a += (uint32_t)(v < 0 ? -v : v);
        }
        lv[h] = (uint32_t)(a / hop);
    }
    for (h = 0; h < nh; h++) {   /* the rise over the three before (none in the first: the file's start is a slice's anyway) */
        uint32_t m = 0, k;
        for (k = 1; k <= 3 && k <= h; k++) if (lv[h - k] > m) m = lv[h - k];
        rise[h] = h && lv[h] > m + m / 4 ? lv[h] - m : 0;
        if (rise[h] > top) top = rise[h];
    }
    if (top) for (h = 1; h + 1 < nh; h++) {
        uint32_t at, q, lo;
        if (rise[h] * 20 < top || rise[h] < 24 || rise[h] < rise[h - 1] || rise[h] < rise[h + 1]) continue;
        if (have_last && h - last < gap) {   /* too close to the one before: keep the stronger */
            if (rise[h] > rise[last] && cnt) { cnt--; } else continue;
        }
        at = (h - 1) * hop;   /* the first frame of the hops before and this that stands above a quarter of this one's level, less a little */
        lo = lv[h] / 4 > 8 ? lv[h] / 4 : 8;
        for (q = (h - 1) * hop; q < (h + 1) * hop; q++) {
            const int32_t v = ch == 2 ? ((int32_t)f[2 * q] + f[2 * q + 1]) >> 1 : f[q];
            if ((uint32_t)(v < 0 ? -v : v) > lo) { at = q > (h - 1) * hop + 32 ? q - 32 : (h - 1) * hop; break; }
        }
        if (cnt == max) {   /* full: drop the weakest, if this one is stronger */
            int w = 0, k;
            for (k = 1; k < cnt; k++) if (str[k] < str[w]) w = k;
            if (str[w] >= (rise[h] > 65535 ? 65535 : rise[h])) continue;
            memmove(&pos[w], &pos[w + 1], (size_t)(cnt - w - 1) * sizeof *pos);
            memmove(&str[w], &str[w + 1], (size_t)(cnt - w - 1) * sizeof *str);
            cnt--;
        }
        pos[cnt] = at;
        str[cnt] = (uint16_t)(rise[h] > 65535 ? 65535 : rise[h]);
        cnt++;
        last = h; have_last = 1;
    }
    free(lv); free(rise);
    return cnt;
}

int k_slice_bounds(int64_t s, int64_t e, int want, const uint32_t *on, const uint16_t *str, int non, int64_t *b)
{
    int k, cnt = 1;
    if (want < 1) want = 1;
    if (want > K_SLICE_MAX) want = K_SLICE_MAX;
    if (e <= s) e = s + 1;
    b[0] = s;
    if (!on || non < 1 || want == 1) {   /* even */
        for (k = 1; k <= want; k++) b[k] = s + (e - s) * k / want;
        return want;
    }
    {   /* the strongest want - 1 inside, kept apart; then in order of place */
        const int64_t apart = (e - s) / 256 > 1 ? (e - s) / 256 : 1;
        uint8_t used[K_ONSET_MAX];
        int64_t pick[K_SLICE_MAX];
        int np = 0, i, j;
        if (non > K_ONSET_MAX) non = K_ONSET_MAX;
        memset(used, 0, sizeof used);
        while (np < want - 1) {
            int best = -1;
            for (i = 0; i < non; i++) {
                const int64_t p = on[i];
                int ok = !used[i] && p - s >= apart && e - p >= apart;
                for (j = 0; ok && j < np; j++) if ((p > pick[j] ? p - pick[j] : pick[j] - p) < apart) ok = 0;
                if (ok && (best < 0 || str[i] > str[best])) best = i;
            }
            if (best < 0) break;
            used[best] = 1;
            pick[np++] = on[best];
        }
        for (i = 1; i < np; i++) { const int64_t v = pick[i]; for (j = i; j > 0 && pick[j - 1] > v; j--) pick[j] = pick[j - 1]; pick[j] = v; }
        for (i = 0; i < np; i++) b[cnt++] = pick[i];
    }
    b[cnt] = e;
    return cnt;
}
