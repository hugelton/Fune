/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
 * From Pendel (the author's own), relicensed MPL-2.0 for Kreisel, 2026-11-07. */
#define PD_SINE_HERE   /* (the one PD_SINE: pd_tables.h) */
#include "pd_dsp.h"

void pd_arena_init(pd_arena *a, void *base, size_t size)
{
    a->base = base;
    a->size = size;
    a->used = 0;
}

void *pd_arena_alloc(pd_arena *a, size_t n)
{
    size_t at = (a->used + 7u) & ~(size_t)7u;            /* 8: pointers on a 64-bit host */
    if (n > a->size || at > a->size - n)
        return NULL;
    a->used = at + n;
    for (size_t i = 0; i < n; i++)                       /* no libc: the layer is freestanding */
        a->base[at + i] = 0;
    return a->base + at;
}

int pd_node_make(pd_node *n, pd_arena *a, const PendelDSP *dsp, uint32_t sample_rate)
{
    size_t m = dsp->mem_size ? dsp->mem_size(sample_rate) : 0;
    void *state = pd_arena_alloc(a, dsp->state_size);
    void *mem = m ? pd_arena_alloc(a, m) : NULL;
    if (!state || (m && !mem))
        return -1;
    dsp->init(state, mem, sample_rate);
    n->dsp = dsp;
    n->state = state;
    return 0;
}

/* the mean of a clipper over [u0, u1] (pd_dsp.h: first-order antiderivative anti-aliasing). The span splits into the part below
 * lo (worth vlo), the part between (its own mean: (s + e) / 2, or the cubic's s - s^3 / 3 on the unit scale), the part above hi
 * (vhi); their mean by their lengths. The lengths are scaled below 2^15 (the products stay in 32 bits): one divide, taken only
 * on a sample whose step crosses an edge */
static int32_t inside_mean(int32_t s, int32_t e, int cubic)
{
    int32_t h = (s + e) >> 1;
    if (cubic) {   /* (x0 + x1) / 2 - (x0 + x1)(x0^2 + x1^2) / 12, Q15, |s|, |e| <= 32767 */
        const int32_t q = ((s * s) >> 15) + ((e * e) >> 15);
        h -= (((h * q) >> 15) * 5461) >> 15;
    }
    return h;
}
int32_t pd_adaa_mean(int32_t u0, int32_t u1, int32_t lo, int32_t hi, int32_t vlo, int32_t vhi, int cubic)
{
    const int32_t a = u0 < u1 ? u0 : u1, b = u0 < u1 ? u1 : u0;
    uint32_t wl, wh, wi;
    int32_t vi = 0, s, e;
    if (a == b) return a <= lo ? vlo : a >= hi ? vhi : inside_mean(a, a, cubic);
    wl = a < lo ? (uint32_t)((b < lo ? b : lo) - a) : 0u;
    wh = b > hi ? (uint32_t)(b - (a > hi ? a : hi)) : 0u;
    s = a > lo ? a : lo;
    e = b < hi ? b : hi;
    wi = e > s ? (uint32_t)(e - s) : 0u;
    if (wi) vi = inside_mean(s, e, cubic);
    {   /* (the lengths below 2^15: one shift, by the sum's top bit) */
        const uint32_t sum = wl + wh + wi;
        if (sum >= 32768u) {
            const int sh = 17 - __builtin_clz(sum);
            wl >>= sh; wh >>= sh; wi >>= sh;
        }
    }
    if (!(wl + wh + wi)) return vi;
    return (vlo * (int32_t)wl + vhi * (int32_t)wh + vi * (int32_t)wi) / (int32_t)(wl + wh + wi);
}
