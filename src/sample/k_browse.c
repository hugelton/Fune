/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
 *
 * The Sampler's file browser (k_browse.h). */
#include "k_browse.h"
#include "k_wav.h"
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char names[K_BROWSE_MAX][K_SMP_NAME];
static uint8_t kind[K_BROWSE_MAX];
static uint32_t lens[K_BROWSE_MAX];
static char was[K_SMP_NAME], sub[K_SMP_NAME];
static int count, sel = -1, track = -1, armed, sf2;   /* sf2: the list is of .sf2 files (a SoundFont track) */

static uint32_t rd16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t rd32(const uint8_t *p) { return rd16(p) | rd16(p + 2) << 16; }

int k_wav_info(const char *path, uint32_t *frames, uint32_t *rate, int *channels)
{
    uint8_t h[12], c[8], f[40];
    FILE *fp = fopen(path, "rb");
    uint32_t fr = 0, ch = 0, bits = 0, fmt = 0, data = 0;
    int have_fmt = 0;
    if (!fp) return K_WAV_ERR_IO;
    if (fread(h, 1, 12, fp) != 12 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4)) { fclose(fp); return K_WAV_ERR_NOT_WAVE; }
    for (;;) {   /* the chunks up to "data": its size is all that is read of it */
        uint32_t n;
        if (fread(c, 1, 8, fp) != 8) { fclose(fp); return K_WAV_ERR_TRUNCATED; }
        n = rd32(c + 4);
        if (!memcmp(c, "fmt ", 4)) {
            const uint32_t k = n < sizeof f ? n : (uint32_t)sizeof f;
            if (n < 16 || fread(f, 1, k, fp) != k) { fclose(fp); return K_WAV_ERR_TRUNCATED; }
            fmt = rd16(f); ch = rd16(f + 2); fr = rd32(f + 4); bits = rd16(f + 14);
            if (fmt == 0xFFFE && k >= 26) fmt = rd16(f + 24);   /* EXTENSIBLE: the sub-format's first two bytes */
            have_fmt = 1;
            n -= k;
        } else if (!memcmp(c, "data", 4)) {
            data = n;
            break;
        }
        if (fseek(fp, (long)(n + (n & 1u)), SEEK_CUR) != 0) { fclose(fp); return K_WAV_ERR_TRUNCATED; }
    }
    fclose(fp);
    if (!have_fmt) return K_WAV_ERR_TRUNCATED;
    if (!((fmt == 1 && (bits == 16 || bits == 24)) || (fmt == 3 && bits == 32))) return K_WAV_ERR_FORMAT;
    if (ch < 1 || ch > 2) return K_WAV_ERR_CHANNELS;
    if (frames) *frames = data / (ch * (bits / 8));
    if (rate) *rate = fr;
    if (channels) *channels = (int)ch;
    return K_WAV_OK;
}

/* the list of sub: ".." (in a subfolder), its folders, its WAV files; sel on `want` (a base name), else the first file */
static void list(const char *want)
{
    static char tmp[K_BROWSE_MAX][K_SMP_NAME];
    char full[1100], rel[K_SMP_NAME * 2];
    int i, nd, nf, first_file;
    count = 0;
    if (sub[0]) { snprintf(names[count], K_SMP_NAME, ".."); kind[count] = K_BROWSE_UP; lens[count++] = 0; }
    nd = k_smp_list_in(sub, tmp, K_BROWSE_MAX - count, 1);
    for (i = 0; i < nd; i++) { memcpy(names[count], tmp[i], K_SMP_NAME); kind[count] = K_BROWSE_DIR; lens[count++] = 0; }
    first_file = count;
    nf = k_smp_list_in(sub, tmp, K_BROWSE_MAX - count, sf2 ? 2 : 0);
    for (i = 0; i < nf; i++) {
        uint32_t fr = 0, r = 0;
        memcpy(names[count], tmp[i], K_SMP_NAME);
        kind[count] = K_BROWSE_FILE;
        snprintf(rel, sizeof rel, "%s%s%s", sub, sub[0] ? "/" : "", tmp[i]);
        lens[count] = !sf2 && k_smp_full(rel, full, sizeof full) && k_wav_info(full, &fr, &r, 0) == K_WAV_OK && r ? (uint32_t)((uint64_t)fr * 1000u / r) : 0;
        count++;
    }
    sel = count ? (first_file < count ? first_file : 0) : -1;
    for (i = 0; i < count; i++) if (want && !strcmp(names[i], want)) sel = i;
}

/* row i's path as the track keeps it (relative to the samples folder) */
static int rel_of(int i, char *out, int n)
{
    const int r = snprintf(out, (size_t)n, "%s%s%s", sub, sub[0] ? "/" : "", names[i]);
    return r > 0 && r < n;
}

void k_browse_set_sf2(int on) { sf2 = on != 0; }

int k_browse_open(int t)
{
    const char *p, *slash;
    track = t;
    armed = 0;
    snprintf(was, sizeof was, "%s", k_smp_path(t));
    p = was;
    slash = strrchr(p, '/');
    sub[0] = 0;
    if (slash && p[0] != '/') { snprintf(sub, sizeof sub, "%.*s", (int)(slash - p), p); p = slash + 1; }   /* (in a subfolder: open there) */
    else if (slash) p = "";
    list(p);
    if (!count && sub[0]) { sub[0] = 0; list(0); }   /* (that folder gone: the top) */
    return count;
}

void k_browse_close(int keep)
{
    if (track < 0) return;
    if (!keep && strcmp(k_smp_path(track), was) != 0) k_smp_assign(track, was);
    track = -1;
    sel = -1;
    armed = 0;
}

int k_browse_is_open(void) { return track >= 0; }
int k_browse_track(void) { return track; }
int k_browse_count(void) { return track >= 0 ? count : 0; }
int k_browse_sel(void) { return track >= 0 ? sel : -1; }
const char *k_browse_name(int i) { return track >= 0 && i >= 0 && i < count ? names[i] : 0; }
int k_browse_kind(int i) { return track >= 0 && i >= 0 && i < count ? kind[i] : -1; }
uint32_t k_browse_ms(int i) { return track >= 0 && i >= 0 && i < count ? lens[i] : 0; }
const char *k_browse_folder(void) { return sub; }

int k_browse_pick(int i)
{
    char rel[K_SMP_NAME];
    if (track < 0 || i < 0 || i >= count) return -1;
    sel = i;
    armed = 0;
    if (kind[i] != K_BROWSE_FILE) return 0;   /* (a folder: the track keeps what it has) */
    if (!rel_of(i, rel, sizeof rel)) return K_WAV_ERR_IO;
    return strcmp(k_smp_path(track), rel) ? k_smp_assign(track, rel) : 0;
}

int k_browse_move(int d)
{
    int i;
    if (track < 0 || !count) return -1;
    i = sel + d;
    return k_browse_pick(i < 0 ? 0 : i >= count ? count - 1 : i);
}

int k_browse_enter(void)
{
    char from[K_SMP_NAME];
    if (track < 0 || sel < 0 || sel >= count || kind[sel] == K_BROWSE_FILE) return 0;
    armed = 0;
    if (kind[sel] == K_BROWSE_UP) {   /* up: the folder we came from in hand */
        char *slash = strrchr(sub, '/');
        snprintf(from, sizeof from, "%s", slash ? slash + 1 : sub);
        if (slash) *slash = 0; else sub[0] = 0;
        list(from);
    } else {
        char nsub[K_SMP_NAME];
        if (snprintf(nsub, sizeof nsub, "%s%s%s", sub, sub[0] ? "/" : "", names[sel]) >= (int)sizeof nsub) return 0;
        snprintf(sub, sizeof sub, "%s", nsub);
        list(0);
    }
    return 1;
}

int k_browse_arm(void)
{
    if (track < 0 || sel < 0 || sel >= count || kind[sel] != K_BROWSE_FILE) return 0;
    armed = 1;
    return 1;
}
int k_browse_armed(void) { return track >= 0 && armed; }
void k_browse_disarm(void) { armed = 0; }

int k_browse_delete(void)
{
    char rel[K_SMP_NAME], full[1100], tdir[1100], to[1300];
    int i, at;
    if (track < 0 || sel < 0 || sel >= count || kind[sel] != K_BROWSE_FILE || !rel_of(sel, rel, sizeof rel)) return -1;
    armed = 0;
    if (!k_smp_full(rel, full, sizeof full) || snprintf(tdir, sizeof tdir, "%s/" K_BROWSE_TRASH, k_smp_dir()) >= (int)sizeof tdir) return -1;
    mkdir(tdir, 0755);
    for (i = 0; i < 1000; i++) {   /* a name not taken in the trash */
        if (i) snprintf(to, sizeof to, "%s/%d-%s", tdir, i, names[sel]); else snprintf(to, sizeof to, "%s/%s", tdir, names[sel]);
        if (access(to, F_OK) != 0) break;
    }
    if (i == 1000 || rename(full, to) != 0) return -1;
    if (!strcmp(was, rel)) was[0] = 0;   /* (BACK no longer has it to put back: the track keeps what it gets now) */
    at = sel;
    {   char keep[K_SMP_NAME]; snprintf(keep, sizeof keep, "%s", names[at + 1 < count ? at + 1 : at > 0 ? at - 1 : at]); list(keep); }
    if (sel >= 0 && kind[sel] == K_BROWSE_FILE) { const int s0 = sel; sel = -1; k_browse_pick(s0); }
    else if (!strcmp(k_smp_path(track), rel)) k_smp_assign(track, "");
    if (!was[0]) snprintf(was, sizeof was, "%s", k_smp_path(track));
    return 0;
}
