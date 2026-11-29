/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* The tracks' samples (Linux and macOS only, never the FM-1): which sample each track's Sampler plays. A track keeps a path,
 * relative to the samples folder when the file is in it (a song keeps that path, never the frames: kreisel_song.c SMPL), and
 * the store's id of what it loaded. The main thread changes them; the audio takes them over in k_audio_sync (under the
 * platform's audio lock), and only then may a sample a track let go be freed (k_smp_collect). */
#ifndef K_SMP_H
#define K_SMP_H
#include <stdint.h>
#include "k_sample.h"
#include "k_sf2.h"

#define K_SMP_TRACKS 8

/* the Sampler's values, by place (KEngine.edit, kreisel_audio.c): SOUND STRT END LOOP LPST | SFIN EFIN MODE SLCS, EDIT ROOT TUNE DIR KEY |
 * CUT RES TYPE ENV | LEVEL VEL. A song keeps them by name, so the order may change (2026-11-19: the fine pair in, DIR and KEY to EDIT;
 * 2026-11-20: MODE and SLCS, the slices, in; the fine pair under START and END, ROOT and TUNE to EDIT) */
enum { KSMP_STRT, KSMP_END, KSMP_LOOP, KSMP_LPST, KSMP_SFIN, KSMP_EFIN, KSMP_MODE, KSMP_SLCS,
       KSMP_ROOT, KSMP_TUNE, KSMP_DIR, KSMP_KEY, KSMP_CUT, KSMP_RES, KSMP_TYPE, KSMP_ENV, KSMP_LEVEL, KSMP_VEL, KSMP_NPARAMS };
enum { KSMP_KEYS, KSMP_SLICE, KSMP_AUTO };
/* the Granular's (2026-11-20), the same track's sample: SOUND POS SIZE DENS SPRY | SPD JIT ROOT TUNE, EDIT STRT END KEY REV |
 * CUT RES TYPE ENV | LEVEL VEL */
enum { KGRN_POS, KGRN_SIZE, KGRN_DENS, KGRN_SPRY, KGRN_SPD, KGRN_JIT, KGRN_ROOT, KGRN_TUNE,
       KGRN_STRT, KGRN_END, KGRN_KEY, KGRN_REV, KGRN_CUT, KGRN_RES, KGRN_TYPE, KGRN_ENV, KGRN_LEVEL, KGRN_VEL, KGRN_NPARAMS };
/* the SoundFont's (2026-11-20), the track's .sf2: PRST TUNE CUT RES | TYPE ENV LEVEL VEL (SOUND only) */
enum { KSF2_PRST, KSF2_TUNE, KSF2_CUT, KSF2_RES, KSF2_TYPE, KSF2_ENV, KSF2_LEVEL, KSF2_VEL, KSF2_NPARAMS };   /* MODE: the sound across the keys; START .. END in SLCS equal slices, a key each; at its hits */
/* where a file of n frames plays, in frames: START, END (one past) and the loop's start, from STRT and END (0..127, 1/128 of the file
 * each) moved by SFIN and EFIN (-64..63, 1/16384 each: a 5 s file to 0.3 ms) and LPST (0..127 of START .. END). 0 when n < 2 */
static inline int k_smp_span(int64_t n, int strt, int end, int lpst, int sfin, int efin, int64_t *s, int64_t *e, int64_t *l)
{
    int64_t a, b, c;
    if (n < 2) return 0;
    strt = strt < 0 ? 0 : strt > 127 ? 127 : strt; end = end < 0 ? 0 : end > 127 ? 127 : end; lpst = lpst < 0 ? 0 : lpst > 127 ? 127 : lpst;
    sfin = sfin < -64 ? -64 : sfin > 63 ? 63 : sfin; efin = efin < -64 ? -64 : efin > 63 ? 63 : efin;
    a = n * (strt * 128 + sfin) / 16384;
    b = n * ((end + 1) * 128 + efin) / 16384;
    if (a < 0) a = 0;
    if (a > n - 2) a = n - 2;
    if (b > n) b = n;
    if (b <= a + 1) b = a + 2 <= n ? a + 2 : n, a = b - 2;
    c = a + (b - a) * lpst / 128;
    if (c >= b - 1) c = b - 2;
    *s = a; *e = b; *l = c;
    return 1;
}
#define K_SMP_NAME 128           /* a path a song keeps: at most this, less one */

/* the samples folder (the platform's: ~/.local/share/kreisel/samples, macOS Application Support/Kreisel/samples) */
void k_smp_set_dir(const char *dir);
const char *k_smp_dir(void);
/* the full path of a kept one (relative: in the folder; absolute: as it is); 0 when it does not fit */
int k_smp_full(const char *path, char *out, int n);
/* give track t this file (a path in the folder, or absolute; "" none): 0, or a K_WAV_ERR_* (it could not be read: the track keeps
 * the path, and plays nothing, as a song with a file missing opens; a path too long: the track as it was) */
int k_smp_assign(int t, const char *path);
void k_smp_clear_all(void);
const char *k_smp_path(int t);             /* as kept, "" none */
const KSample *k_smp_sample(int t);        /* 0 none */
const KSf2 *k_smp_sf2(int t);              /* a .sf2 path's SoundFont (the SoundFont engine's), 0 none */
int k_smp_is_sf2(const char *path);        /* the name ends in .sf2 */
uint32_t k_smp_gen(void);                  /* changes with every assignment: the audio takes them over when it differs */
void k_smp_collect(void);                  /* free what the tracks let go (only once the audio no longer plays it) */
/* the WAV files in the folder, sorted by name (the folder's own, no deeper): how many; names[i] up to K_SMP_NAME */
int k_smp_list(char (*names)[K_SMP_NAME], int max);
/* the same in the folder's subfolder sub ("" the folder itself, "drums", "drums/808"): its WAV files, (dirs 1) its folders, (dirs 2)
 * its SoundFonts; names
 * starting with '.' left out (the trash among them) */
int k_smp_list_in(const char *sub, char (*names)[K_SMP_NAME], int max, int dirs);
/* the next / previous file in the folder of track t's file (a subfolder's own) (d +1 / -1), its name in out: 0, or -1 none */
int k_smp_step(int t, int d, char *out, int n);

#endif
