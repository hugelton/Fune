/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* SoundFont 2 files (k_sf2.h). After the SoundFont 2.04 specification: RIFF "sfbk", LIST "sdta" (smpl), LIST "pdta" (phdr pbag pgen
 * inst ibag igen shdr; the modulator lists are skipped). A preset's zone points at an instrument, an instrument's zone at a sample;
 * the first zone of either with no instrument / sample is its global zone (its generators the others' defaults). */
#include "k_sf2.h"
#include "k_wav.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { G_START = 0, G_END = 1, G_LSTART = 2, G_LEND = 3, G_START_C = 4, G_END_C = 12, G_PAN = 17, G_INST = 41, G_KEYS = 43,
       G_VELS = 44, G_LSTART_C = 45, G_ATTEN = 48, G_LEND_C = 50, G_COARSE = 51, G_FINE = 52, G_SAMPLE = 53, G_MODES = 54,
       G_ROOT = 58, G_N = 61 };

typedef struct { int16_t v[G_N]; uint64_t set; } gens_t;

static uint32_t u16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t u32(const uint8_t *p) { return u16(p) | u16(p + 2) << 16; }

typedef struct { const uint8_t *p; uint32_t n; } chunk_t;   /* a chunk's data */

/* the sub-chunk `id` of a LIST's data, or {0, 0} */
static chunk_t find(const uint8_t *p, uint32_t n, const char *id)
{
    uint32_t at = 0;
    chunk_t c = {0, 0};
    while (at + 8 <= n) {
        const uint32_t len = u32(p + at + 4);
        if (len > n - at - 8) break;
        if (!memcmp(p + at, id, 4)) { c.p = p + at + 8; c.n = len; return c; }
        at += 8 + len + (len & 1u);
    }
    return c;
}
/* the LIST of type `type` among the RIFF's chunks */
static chunk_t list(const uint8_t *p, uint32_t n, const char *type)
{
    uint32_t at = 0;
    chunk_t c = {0, 0};
    while (at + 12 <= n) {
        const uint32_t len = u32(p + at + 4);
        if (len > n - at - 8) break;
        if (!memcmp(p + at, "LIST", 4) && len >= 4 && !memcmp(p + at + 8, type, 4)) { c.p = p + at + 12; c.n = len - 4; return c; }
        at += 8 + len + (len & 1u);
    }
    return c;
}

/* the generators of bag b (its gen list from bag[b] to bag[b + 1]) over g */
static void read_gens(const chunk_t *bag, const chunk_t *gen, uint32_t b, gens_t *g)
{
    const uint32_t g0 = u16(bag->p + 4 * b), g1 = u16(bag->p + 4 * (b + 1)), ng = gen->n / 4;
    uint32_t i;
    for (i = g0; i < g1 && i < ng; i++) {
        const uint32_t op = u16(gen->p + 4 * i);
        if (op >= G_N) continue;
        g->v[op] = (int16_t)u16(gen->p + 4 * i + 2);
        g->set |= (uint64_t)1 << op;
    }
}
static int has(const gens_t *g, int op) { return (int)((g->set >> op) & 1u); }
static int16_t val(const gens_t *g, int op, int16_t def) { return has(g, op) ? g->v[op] : def; }
static void over(gens_t *to, const gens_t *from)   /* from's generators over to's */
{
    int op;
    for (op = 0; op < G_N; op++) if (has(from, op)) { to->v[op] = from->v[op]; to->set |= (uint64_t)1 << op; }
}
static void range(const gens_t *g, int op, int *lo, int *hi)
{
    if (has(g, op)) { const uint16_t r = (uint16_t)g->v[op]; *lo = r & 0xFF; *hi = r >> 8; }
    else { *lo = 0; *hi = 127; }
}
static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static int by_bank(const void *a, const void *b)
{
    const KSf2Preset *x = a, *y = b;
    if (x->bank != y->bank) return x->bank < y->bank ? -1 : 1;
    return x->prog < y->prog ? -1 : x->prog > y->prog ? 1 : 0;
}

int k_sf2_parse(const uint8_t *buf, size_t n, KSf2 *sf, size_t max_bytes)
{
    chunk_t sdta, pdta, smpl, phdr, pbag, pgen, inst, ibag, igen, shdr;
    uint32_t np, ni, ns, p, cap = 0;
    memset(sf, 0, sizeof *sf);
    if (n < 12 || memcmp(buf, "RIFF", 4) || memcmp(buf + 8, "sfbk", 4)) return K_WAV_ERR_NOT_WAVE;
    if (u32(buf + 4) < 4 || u32(buf + 4) - 4 > n - 12) return K_WAV_ERR_TRUNCATED;
    sdta = list(buf + 12, u32(buf + 4) - 4, "sdta");
    pdta = list(buf + 12, u32(buf + 4) - 4, "pdta");
    if (!sdta.p || !pdta.p) return K_WAV_ERR_TRUNCATED;
    smpl = find(sdta.p, sdta.n, "smpl");
    phdr = find(pdta.p, pdta.n, "phdr"); pbag = find(pdta.p, pdta.n, "pbag"); pgen = find(pdta.p, pdta.n, "pgen");
    inst = find(pdta.p, pdta.n, "inst"); ibag = find(pdta.p, pdta.n, "ibag"); igen = find(pdta.p, pdta.n, "igen");
    shdr = find(pdta.p, pdta.n, "shdr");
    if (!smpl.p || !phdr.p || !pbag.p || !pgen.p || !inst.p || !ibag.p || !igen.p || !shdr.p) return K_WAV_ERR_TRUNCATED;
    np = phdr.n / 38; ni = inst.n / 22; ns = shdr.n / 46;
    if (np < 2 || ni < 2 || ns < 2) return K_WAV_ERR_FORMAT;   /* (each list ends with a terminal record) */
    np--; ni--; ns--;
    if (max_bytes && smpl.n > max_bytes) return K_WAV_ERR_TOO_BIG;
    sf->nsmpl = smpl.n / 2;
    sf->smpl = malloc(sf->nsmpl ? sf->nsmpl * 2 : 2);
    sf->presets = calloc(np, sizeof *sf->presets);
    if (!sf->smpl || !sf->presets) { k_sf2_free(sf); return K_WAV_ERR_NOMEM; }
    {   uint32_t i; for (i = 0; i < sf->nsmpl; i++) sf->smpl[i] = (int16_t)u16(smpl.p + 2 * i); }
    sf->bytes = (size_t)sf->nsmpl * 2;
    for (p = 0; p < np; p++) {
        const uint8_t *h = phdr.p + 38 * p;
        const uint32_t b0 = u16(h + 24), b1 = u16(h + 38 + 24);
        KSf2Preset *pr = &sf->presets[sf->npresets++];
        gens_t pglob;
        uint32_t b;
        memset(&pglob, 0, sizeof pglob);
        memcpy(pr->name, h, 20); pr->name[20] = 0;
        { int k; for (k = 0; pr->name[k]; k++) if (pr->name[k] < 32 || pr->name[k] > 126) pr->name[k] = '?'; }   /* (ASCII shown) */
        pr->prog = (uint16_t)u16(h + 20); pr->bank = (uint16_t)u16(h + 22);
        pr->zone0 = sf->nzones;
        for (b = b0; b < b1 && 4 * (b + 1) + 2 <= pbag.n; b++) {
            gens_t pz, iglob;
            uint32_t i, ib0, ib1, j;
            int pklo, pkhi, pvlo, pvhi;
            memset(&pz, 0, sizeof pz);
            read_gens(&pbag, &pgen, b, &pz);
            if (!has(&pz, G_INST)) { if (b == b0) pglob = pz; continue; }
            { gens_t t = pglob; over(&t, &pz); pz = t; }
            i = (uint16_t)pz.v[G_INST];
            if (i >= ni) continue;
            range(&pz, G_KEYS, &pklo, &pkhi); range(&pz, G_VELS, &pvlo, &pvhi);
            ib0 = u16(inst.p + 22 * i + 20); ib1 = u16(inst.p + 22 * (i + 1) + 20);
            memset(&iglob, 0, sizeof iglob);
            for (j = ib0; j < ib1 && 4 * (j + 1) + 2 <= ibag.n; j++) {
                gens_t z;
                const uint8_t *s;
                KSf2Zone *o;
                int klo, khi, vlo, vhi, sid, root;
                int64_t st, en, ls, le;
                memset(&z, 0, sizeof z);
                read_gens(&ibag, &igen, j, &z);
                if (!has(&z, G_SAMPLE)) { if (j == ib0) iglob = z; continue; }
                { gens_t t = iglob; over(&t, &z); z = t; }
                sid = (uint16_t)z.v[G_SAMPLE];
                if (sid >= (int)ns) continue;
                s = shdr.p + 46 * (uint32_t)sid;
                if (u16(s + 44) & 0x8000u) continue;   /* (a ROM sample: not in the file) */
                range(&z, G_KEYS, &klo, &khi); range(&z, G_VELS, &vlo, &vhi);
                if (klo < pklo) klo = pklo;
                if (khi > pkhi) khi = pkhi;
                if (vlo < pvlo) vlo = pvlo;
                if (vhi > pvhi) vhi = pvhi;
                if (klo > khi || vlo > vhi) continue;
                st = (int64_t)u32(s + 20) + val(&z, G_START, 0) + (int64_t)val(&z, G_START_C, 0) * 32768;
                en = (int64_t)u32(s + 24) + val(&z, G_END, 0) + (int64_t)val(&z, G_END_C, 0) * 32768;
                ls = (int64_t)u32(s + 28) + val(&z, G_LSTART, 0) + (int64_t)val(&z, G_LSTART_C, 0) * 32768;
                le = (int64_t)u32(s + 32) + val(&z, G_LEND, 0) + (int64_t)val(&z, G_LEND_C, 0) * 32768;
                if (st < 0) st = 0;
                if (en > (int64_t)sf->nsmpl) en = sf->nsmpl;
                if (en < st + 2) continue;
                if (ls < st) ls = st;
                if (le > en) le = en;
                root = has(&z, G_ROOT) && z.v[G_ROOT] >= 0 && z.v[G_ROOT] <= 127 ? z.v[G_ROOT] : s[40] <= 127 ? s[40] : 60;
                if (sf->nzones == cap) {
                    KSf2Zone *nz = realloc(sf->zones, (cap = cap ? cap * 2 : 64) * sizeof *nz);
                    if (!nz) { k_sf2_free(sf); return K_WAV_ERR_NOMEM; }
                    sf->zones = nz;
                }
                o = &sf->zones[sf->nzones++];
                o->lokey = (uint8_t)klo; o->hikey = (uint8_t)khi; o->lovel = (uint8_t)vlo; o->hivel = (uint8_t)vhi;
                o->root = (uint8_t)root;
                o->loop = (val(&z, G_MODES, 0) & 1) && le > ls + 1;
                o->tune = (int16_t)clampi((val(&z, G_COARSE, 0) + val(&pz, G_COARSE, 0)) * 100 + val(&z, G_FINE, 0) + val(&pz, G_FINE, 0) + (int8_t)s[41], -12000, 12000);
                o->atten = (int16_t)clampi(val(&z, G_ATTEN, 0) + val(&pz, G_ATTEN, 0), 0, 1440);
                o->pan = (int16_t)clampi(val(&z, G_PAN, 0) + val(&pz, G_PAN, 0), -500, 500);
                o->start = (uint32_t)st; o->end = (uint32_t)en; o->lstart = (uint32_t)ls; o->lend = (uint32_t)le;
                o->rate = u32(s + 36) ? u32(s + 36) : 44100;
            }
        }
        pr->nzone = sf->nzones - pr->zone0;
    }
    qsort(sf->presets, sf->npresets, sizeof *sf->presets, by_bank);
    return K_WAV_OK;
}

int k_sf2_load(const char *path, KSf2 *sf, size_t max_bytes)
{
    FILE *f = fopen(path, "rb");
    long n;
    uint8_t *buf;
    int r;
    memset(sf, 0, sizeof *sf);
    if (!f) return K_WAV_ERR_IO;
    if (fseek(f, 0, SEEK_END) != 0 || (n = ftell(f)) < 12 || fseek(f, 0, SEEK_SET) != 0) { fclose(f); return K_WAV_ERR_IO; }
    if (max_bytes && (size_t)n > max_bytes + (1u << 20)) { fclose(f); return K_WAV_ERR_TOO_BIG; }   /* (its sample data and a little) */
    buf = malloc((size_t)n);
    if (!buf) { fclose(f); return K_WAV_ERR_NOMEM; }
    if (fread(buf, 1, (size_t)n, f) != (size_t)n) { free(buf); fclose(f); return K_WAV_ERR_IO; }
    fclose(f);
    r = k_sf2_parse(buf, (size_t)n, sf, max_bytes);
    free(buf);
    return r;
}

void k_sf2_free(KSf2 *sf)
{
    free(sf->smpl); free(sf->presets); free(sf->zones);
    memset(sf, 0, sizeof *sf);
}

int k_sf2_zone(const KSf2 *sf, uint32_t p, int key, int vel)
{
    uint32_t i;
    if (!sf || p >= sf->npresets) return -1;
    for (i = sf->presets[p].zone0; i < sf->presets[p].zone0 + sf->presets[p].nzone; i++) {
        const KSf2Zone *z = &sf->zones[i];
        if (key >= z->lokey && key <= z->hikey && vel >= z->lovel && vel <= z->hivel) return (int)i;
    }
    return -1;
}
