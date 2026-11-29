/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* SoundFont files (src/sample/k_sf2.h): the presets in bank / program order, their zones through the instruments (ranges met,
 * global zones as defaults, tunes and attenuations added), the zone a key plays, broken files refused. */
#include "sample/k_sf2.h"
#include "sample/k_wav.h"
#include "sf2_make.h"
#include <assert.h>

int main(void)
{
    size_t n;
    uint8_t *b = sf2_make(&n);
    KSf2 sf;
    const KSf2Zone *z;
    assert(k_sf2_parse(b, n, &sf, 0) == K_WAV_OK);
    assert(sf.nsmpl == 2 * (4410 + 46) && sf.npresets == 3);
    assert(!strcmp(sf.presets[0].name, "Other") && sf.presets[0].prog == 1 && sf.presets[0].nzone == 1);   /* sorted */
    assert(!strcmp(sf.presets[1].name, "Test") && sf.presets[1].prog == 5 && sf.presets[1].nzone == 2);
    z = &sf.zones[sf.presets[0].zone0];                         /* Other: keys 40-50 of the low zone only */
    assert(z->lokey == 40 && z->hikey == 50 && z->start == 0 && z->end == 4410 && !z->loop && z->atten == 60 && z->tune == 0);
    z = &sf.zones[sf.presets[1].zone0];                         /* Test: low, +10 ct from the preset's global zone */
    assert(z->lokey == 0 && z->hikey == 59 && z->root == 60 && z->tune == 10 && z->atten == 60 && z->rate == 44100);
    z = &sf.zones[sf.presets[1].zone0 + 1];                     /* high: root 72 (overridden), looped */
    assert(z->lokey == 60 && z->hikey == 127 && z->root == 72 && z->loop && z->start == 4456 && z->lstart == 5456 && z->lend == 7456);
    assert(!strcmp(sf.presets[2].name, "Pair") && sf.presets[2].bank == 1 && sf.presets[2].nzone == 2);   /* bank 1: last */
    assert(sf.zones[sf.presets[2].zone0].pan == -500 && sf.zones[sf.presets[2].zone0 + 1].pan == 500 && sf.zones[sf.presets[2].zone0 + 1].root == 60);
    assert(k_sf2_zone(&sf, 1, 30, 100) == (int)sf.presets[1].zone0 && k_sf2_zone(&sf, 1, 80, 1) == (int)sf.presets[1].zone0 + 1);
    assert(k_sf2_zone(&sf, 0, 30, 100) == -1 && k_sf2_zone(&sf, 0, 45, 100) == (int)sf.presets[0].zone0 && k_sf2_zone(&sf, 7, 45, 100) == -1);
    assert(sf.smpl[25] == 16000 && sf.smpl[4456 + 25] == 0);
    k_sf2_free(&sf);
    assert(k_sf2_parse(b, n, &sf, 1000) == K_WAV_ERR_TOO_BIG);  /* the sample data past the cap */
    assert(k_sf2_parse(b, 40, &sf, 0) != K_WAV_OK);              /* cut short */
    b[8] = 'X';
    assert(k_sf2_parse(b, n, &sf, 0) == K_WAV_ERR_NOT_WAVE);
    assert(k_sf2_load("/nonexistent.sf2", &sf, 0) == K_WAV_ERR_IO);
    free(b);
    printf("sf2: ok\n");
    return 0;
}
