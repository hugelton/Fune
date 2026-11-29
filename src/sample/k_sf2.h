/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* SoundFont 2 files (Linux and macOS only, never the FM-1): read once into memory as presets of zones, for the SoundFont engine
 * (eng_ksf2.c). What is read: the 16-bit sample data (sdta smpl; sm24 is left out), and of pdta each preset's zones flattened
 * through its instruments: the key and velocity ranges, the sample with its start, end and loop (the address offsets added),
 * the root key (overridingRootKey, else the sample's), the tune in cents (coarse, fine, the sample's correction; the preset's
 * added), whether it loops (sampleModes 1 or 3), the attenuation (cB) and the pan. Global zones give their defaults. Not read:
 * the envelopes, LFOs, filters and modulators (the host's ENV, LFO and filter play instead). Integer only. */
#ifndef K_SF2_H
#define K_SF2_H
#include <stddef.h>
#include <stdint.h>

#define K_SF2_NAME 21

typedef struct {
    uint8_t lokey, hikey, lovel, hivel;
    uint8_t root, loop;          /* loop: 1 it loops (from lstart to lend) */
    int16_t tune;                /* cents */
    int16_t atten;               /* cB (0 .. 1440) */
    int16_t pan;                 /* -500 .. 500 */
    uint32_t start, end, lstart, lend;   /* frames in smpl (end and lend one past) */
    uint32_t rate;
} KSf2Zone;

typedef struct {
    char name[K_SF2_NAME];
    uint16_t bank, prog;
    uint32_t zone0, nzone;       /* its zones: zones[zone0 .. zone0 + nzone - 1] */
} KSf2Preset;

typedef struct {
    int16_t *smpl;
    uint32_t nsmpl;
    KSf2Preset *presets;         /* in the order of bank, then program */
    uint32_t npresets;
    KSf2Zone *zones;
    uint32_t nzones;
    size_t bytes;                /* the sample data's memory */
} KSf2;

/* read a file (its sample data at most max_bytes, 0 no limit): 0, or a K_WAV_ERR_* code (k_wav.h) */
int k_sf2_load(const char *path, KSf2 *sf, size_t max_bytes);
/* the same from memory (the file's bytes): 0 or a K_WAV_ERR_* */
int k_sf2_parse(const uint8_t *buf, size_t n, KSf2 *sf, size_t max_bytes);
void k_sf2_free(KSf2 *sf);
/* the first zone of preset p that key and vel fall in, -1 none */
int k_sf2_zone(const KSf2 *sf, uint32_t p, int key, int vel);

#endif
