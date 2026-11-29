/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* The Formant engine's values by place (eng_kformant.c; every device): SOUND VOWL SHFT RES BRTH | TONE VIB VRAT
 * LEVEL, EDIT VOW2 MOVE VEL FADE. A song keeps them by name. (The Formant's LFO depths are not its parameters: the LFO page keeps them.) */
#ifndef K_FORMANT_H
#define K_FORMANT_H
enum { KFMT_VOWL, KFMT_SHFT, KFMT_RES, KFMT_BRTH, KFMT_TONE, KFMT_VIB, KFMT_VRAT, KFMT_LEVEL, KFMT_VOW2, KFMT_MOVE, KFMT_VEL, KFMT_FADE, KFMT_NPARAMS,
       KFMT_L_SHFT = KFMT_NPARAMS, KFMT_L_RES, KFMT_L_BRTH, KFMT_L_TONE };   /* (past the engine's own: the LFO's depths for Shift, Res, Breath, Tone, set by the host from the LFO page: K_LFO_OWN) */

/* The Formant's integer helpers (eng_kformant.c). The FM-1 has no 64-bit multiplier or divider (a product of two 32-bit values goes
 * through a function, a 64-bit quotient through the compiler's): these give the same bits as the 64-bit expressions beside them,
 * with 32-bit multiplies only. kfmt_q15: (a b) >> 15 for 0 <= a <= 65535 and any b: b = bh 2^15 + bl, so (a b) >> 15 =
 * a bh + ((a bl) >> 15) exactly (a bl < 2^31); the sum wraps modulo 2^32, as the int32 cast of the 64-bit value does. tests/formant_golden_test.c
 * compares each with the 64-bit form on the engine's ranges and their ends. */
#include <stdint.h>
static inline int32_t kfmt_q15(uint32_t a, int32_t b)
{
    return (int32_t)(a * (uint32_t)(b >> 15) + ((a * ((uint32_t)b & 32767u)) >> 15));
}
/* (t0 g0 + t1 g1 + t2 g2) >> 14 for 0 <= g <= 32767 and any t, to 32 bits: t = th 2^14 + tl, so the sum >> 14 = the sum of th g +
 * ((the sum of tl g) >> 14) (the tl g sum < 2^31) */
static inline int32_t kfmt_mix3(int32_t t0, int32_t t1, int32_t t2, uint32_t g0, uint32_t g1, uint32_t g2)
{
    const uint32_t h = (uint32_t)(t0 >> 14) * g0 + (uint32_t)(t1 >> 14) * g1 + (uint32_t)(t2 >> 14) * g2;
    const uint32_t l = ((uint32_t)t0 & 16383u) * g0 + ((uint32_t)t1 & 16383u) * g1 + ((uint32_t)t2 & 16383u) * g2;
    return (int32_t)(h + (l >> 14));
}
/* v / 127 truncated toward zero, no divider: the shifted sums are a little under, then the remainder is brought in (|v| < 2^31) */
static inline int32_t kfmt_div127(int32_t v)
{
    const uint32_t u = v < 0 ? 0u - (uint32_t)v : (uint32_t)v;
    uint32_t q = (u >> 7) + (u >> 14) + (u >> 21) + (u >> 28), r = u - q * 127u;
    while (r >= 127u) { q++; r -= 127u; }
    return v < 0 ? -(int32_t)q : (int32_t)q;
}
#endif
