/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* Reading a sound between its points: the 4-point, 3rd-order Hermite (Catmull-Rom) the desktop's sample players use instead of a
 * straight line (a line between points dulls the top and leaves images: a 5 kHz sine played off its pitch -34 dB with the line,
 * ~-60 with this; tools/sample_meas.c). Integer: points as int16 (|x| <= 32768), t the place between x0 and x1 in Q12. */
#ifndef K_INTERP_H
#define K_INTERP_H
#include <stdint.h>
static inline int32_t k_herm4(int32_t xm1, int32_t x0, int32_t x1, int32_t x2, int32_t t12)
{
    const int32_t c1 = (x1 - xm1) >> 1, c2 = xm1 - ((5 * x0) >> 1) + 2 * x1 - (x2 >> 1), c3 = ((x2 - xm1) >> 1) + ((3 * (x0 - x1)) >> 1);
    return x0 + ((((((c3 * t12) >> 12) + c2) * t12 >> 12) + c1) * t12 >> 12);
}
#endif
