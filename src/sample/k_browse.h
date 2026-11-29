/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* The Sampler's file browser (Linux and macOS only, never the FM-1): the samples folder's WAV files as a list over the Sampler's
 * page, for one track. Moving through it gives the track the file in hand at once (k_smp_assign), so the keys play what is under
 * the cursor; closing keeps it, or puts back the file the track had when it opened. Each file's length is read from its header
 * alone when the list is made (no samples loaded for that). Folders: ".." and the subfolders first, OK goes in (the track keeps
 * its file); a track's file in a subfolder opens the list there. Deleting moves the file into the folder's trash (.trash, never
 * listed: the owner takes it back from there), asked twice (k_browse_arm, then k_browse_delete). The main thread only. */
#ifndef K_BROWSE_H
#define K_BROWSE_H
#include <stdint.h>
#include "k_smp.h"

#define K_BROWSE_MAX 256
#define K_BROWSE_TRASH ".trash"
enum { K_BROWSE_FILE, K_BROWSE_DIR, K_BROWSE_UP };   /* a row: a WAV file, a subfolder, ".." (up) */

void k_browse_set_sf2(int on);         /* the next list of .sf2 files (1: a SoundFont track), not WAV (0) */
int k_browse_open(int track);          /* the folder listed, the track's file in hand (else the first): how many files */
void k_browse_close(int keep);         /* keep 0: the track's file as it was before the browser opened */
int k_browse_is_open(void);
int k_browse_track(void);              /* the track it is for (-1 closed) */
int k_browse_count(void);
int k_browse_sel(void);                /* the row in hand, -1 none (an empty folder) */
const char *k_browse_name(int i);      /* NULL out of range (the base name: in k_browse_folder) */
int k_browse_kind(int i);              /* K_BROWSE_FILE / DIR / UP, -1 out of range */
const char *k_browse_folder(void);     /* the subfolder listed ("" the samples folder itself) */
int k_browse_enter(void);              /* the row in hand a folder (or ".."): into it, 1; a file: 0 */
int k_browse_arm(void);                /* delete asked once for the file in hand: 1 (a folder: 0, nothing) */
int k_browse_armed(void);
void k_browse_disarm(void);
int k_browse_delete(void);             /* the file in hand to the trash, the next one given to the track: 0, or -1 */
uint32_t k_browse_ms(int i);           /* its length in ms, read from its header; 0 when not readable */
int k_browse_move(int d);              /* the row d further (held at the ends), given to the track: 0, or a K_WAV_ERR_* */
int k_browse_pick(int i);              /* row i in hand, given to the track (a folder: kept as it was): 0, or a K_WAV_ERR_*, or -1 out of range */
/* the header alone: frames, rate and channels of a WAV file (PCM 16 / 24, float 32, EXTENSIBLE): 0, or a K_WAV_ERR_* */
int k_wav_info(const char *path, uint32_t *frames, uint32_t *rate, int *channels);
#endif
