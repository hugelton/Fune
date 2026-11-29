/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* The tracks' samples (k_smp.h). */
#include "k_smp.h"
#include "k_wav.h"
#include "k_sf2.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char dir[K_SAMPLE_PATH_MAX];
static struct { char path[K_SMP_NAME]; int id, sf; } trk[K_SMP_TRACKS];
static int let_go[K_SMP_TRACKS * 4], nlet;
/* the SoundFonts loaded (a track's .sf2): shared by path, counted */
#define K_SF2_SLOTS K_SMP_TRACKS
static struct { char full[K_SAMPLE_PATH_MAX]; KSf2 sf; int refs; } sfs[K_SF2_SLOTS];
static int sf_let_go[K_SMP_TRACKS * 4], nsflet;
static int sf_last_err;

static int sf_load(const char *full)
{
    int i, fr = -1;
    for (i = 0; i < K_SF2_SLOTS; i++) {
        if (sfs[i].refs && !strcmp(sfs[i].full, full)) { sfs[i].refs++; return i; }
        if (!sfs[i].refs && fr < 0) fr = i;
    }
    if (fr < 0) { sf_last_err = K_WAV_ERR_TOO_BIG; return -1; }
    if ((sf_last_err = k_sf2_load(full, &sfs[fr].sf, k_sample_mem_max() > k_sample_mem_used() ? k_sample_mem_max() - k_sample_mem_used() : 1)) != K_WAV_OK) return -1;
    snprintf(sfs[fr].full, sizeof sfs[fr].full, "%s", full);
    sfs[fr].refs = 1;
    return fr;
}
static void sf_release(int i)
{
    if (i < 0) return;
    if (nsflet < (int)(sizeof sf_let_go / sizeof sf_let_go[0])) sf_let_go[nsflet++] = i;
}
static void sf_free(int i)
{
    if (i < 0 || i >= K_SF2_SLOTS || !sfs[i].refs) return;
    if (--sfs[i].refs == 0) k_sf2_free(&sfs[i].sf);
}
int k_smp_is_sf2(const char *path)
{
    const size_t n = path ? strlen(path) : 0;
    return n > 4 && (!strcmp(path + n - 4, ".sf2") || !strcmp(path + n - 4, ".SF2") || !strcmp(path + n - 4, ".Sf2"));
}
static uint32_t gen;
static int ready;

static void setup(void)
{
    int t;
    if (ready) return;
    for (t = 0; t < K_SMP_TRACKS; t++) trk[t].id = trk[t].sf = -1;
    ready = 1;
}

void k_smp_set_dir(const char *d) { snprintf(dir, sizeof dir, "%s", d ? d : ""); }
const char *k_smp_dir(void) { return dir; }

int k_smp_full(const char *path, char *out, int n)
{
    int r;
    if (!path || !path[0] || n < 1) return 0;
    r = path[0] == '/' || !dir[0] ? snprintf(out, (size_t)n, "%s", path) : snprintf(out, (size_t)n, "%s/%s", dir, path);
    return r > 0 && r < n;
}

static void release(int id)
{
    if (id < 0) return;
    if (nlet < (int)(sizeof let_go / sizeof let_go[0])) let_go[nlet++] = id;
    else k_sample_free(id);   /* (never: collected every frame) */
}

int k_smp_assign(int t, const char *path)
{
    char full[K_SAMPLE_PATH_MAX];
    int id;
    setup();
    if (t < 0 || t >= K_SMP_TRACKS) return K_WAV_ERR_IO;
    if (!path || !path[0]) {
        release(trk[t].id);
        sf_release(trk[t].sf);
        trk[t].id = trk[t].sf = -1;
        trk[t].path[0] = 0;
        gen++;
        return K_WAV_OK;
    }
    if (strlen(path) >= K_SMP_NAME || !k_smp_full(path, full, sizeof full)) return K_WAV_ERR_IO;
    if (k_smp_is_sf2(path)) {   /* a SoundFont: its own store (the SoundFont engine plays it) */
        const int sf = sf_load(full);
        release(trk[t].id);
        sf_release(trk[t].sf);
        trk[t].id = -1;
        trk[t].sf = sf;
        snprintf(trk[t].path, sizeof trk[t].path, "%s", path);
        gen++;
        return sf < 0 ? sf_last_err : K_WAV_OK;
    }
    id = k_sample_load(full);
    release(trk[t].id);
    sf_release(trk[t].sf);
    trk[t].sf = -1;   /* (a file not there: the track keeps its path, silent, and a song saved keeps it) */
    trk[t].id = id;
    snprintf(trk[t].path, sizeof trk[t].path, "%s", path);
    gen++;
    return id < 0 ? k_sample_last_error() : K_WAV_OK;
}

void k_smp_clear_all(void)
{
    int t;
    for (t = 0; t < K_SMP_TRACKS; t++) if (trk[t].path[0]) k_smp_assign(t, "");
}

const char *k_smp_path(int t) { return t >= 0 && t < K_SMP_TRACKS ? trk[t].path : ""; }
const KSample *k_smp_sample(int t) { setup(); return t >= 0 && t < K_SMP_TRACKS ? k_sample_get(trk[t].id) : 0; }
const KSf2 *k_smp_sf2(int t) { setup(); return t >= 0 && t < K_SMP_TRACKS && trk[t].sf >= 0 && sfs[trk[t].sf].refs ? &sfs[trk[t].sf].sf : 0; }
uint32_t k_smp_gen(void) { return gen; }

void k_smp_collect(void)
{
    while (nlet) k_sample_free(let_go[--nlet]);
    while (nsflet) sf_free(sf_let_go[--nsflet]);
}

static int wav_name(const char *s)
{
    const size_t n = strlen(s);
    return n > 4 && s[0] != '.' && (!strcmp(s + n - 4, ".wav") || !strcmp(s + n - 4, ".WAV") || !strcmp(s + n - 4, ".Wav"));
}
static int by_name(const void *a, const void *b) { return strcmp((const char *)a, (const char *)b); }

static int by_name_dir(const void *a, const void *b) { return strcmp((const char *)a, (const char *)b); }

int k_smp_list_in(const char *sub, char (*names)[K_SMP_NAME], int max, int dirs)
{
    char path[K_SAMPLE_PATH_MAX];
    DIR *d;
    struct dirent *e;
    int n = 0;
    if (!dir[0] || max < 1) return 0;
    if (sub && sub[0]) { if (snprintf(path, sizeof path, "%s/%s", dir, sub) >= (int)sizeof path) return 0; }
    else snprintf(path, sizeof path, "%s", dir);
    if (!(d = opendir(path))) return 0;
    while ((e = readdir(d)) != 0 && n < max) {
        const size_t l = strlen(e->d_name);
        if (e->d_name[0] == '.' || l >= K_SMP_NAME) continue;
        if (dirs == 1) {
            char full[K_SAMPLE_PATH_MAX];
            DIR *q;
            if (snprintf(full, sizeof full, "%s/%s", path, e->d_name) >= (int)sizeof full || !(q = opendir(full))) continue;
            closedir(q);
            snprintf(names[n++], K_SMP_NAME, "%s", e->d_name);
        } else if (dirs == 2 ? k_smp_is_sf2(e->d_name) : wav_name(e->d_name)) snprintf(names[n++], K_SMP_NAME, "%s", e->d_name);
    }
    closedir(d);
    qsort(names, (size_t)n, K_SMP_NAME, dirs == 1 ? by_name_dir : by_name);
    return n;
}

int k_smp_list(char (*names)[K_SMP_NAME], int max) { return k_smp_list_in("", names, max, 0); }

int k_smp_step(int t, int d, char *out, int n)
{
    static char names[256][K_SMP_NAME];
    const char *cur = k_smp_path(t), *slash = strrchr(cur, '/');
    char sub[K_SMP_NAME] = "";
    int c, i, at = -1;
    if (slash && cur[0] != '/') { snprintf(sub, sizeof sub, "%.*s", (int)(slash - cur), cur); cur = slash + 1; }   /* (its own folder's files) */
    else if (slash) cur = "";
    c = k_smp_list_in(sub, names, 256, k_smp_is_sf2(k_smp_path(t)) ? 2 : 0);
    if (!c) return -1;
    for (i = 0; i < c; i++) if (!strcmp(names[i], cur)) at = i;
    at = at < 0 ? (d < 0 ? c - 1 : 0) : ((at + d) % c + c) % c;
    if (sub[0]) snprintf(out, (size_t)n, "%s/%s", sub, names[at]); else snprintf(out, (size_t)n, "%s", names[at]);
    return 0;
}
