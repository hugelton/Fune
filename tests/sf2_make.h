/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* A small SoundFont for the tests (sf2_test.c, sampler_test.c): two sines (441 Hz and 882 Hz at 44.1 kHz, 4410 frames each), one
 * instrument (a global zone: attenuation 60 cB; keys 0-59 the low sine at its own root 60, once; keys 60-127 the high one, root 72,
 * looped), two presets: "Other" (bank 0 program 1: keys 40-50 of the instrument) and "Test" (program 5: a global fine tune of
 * +10 ct, all of it), and "Pair" (bank 1 program 0: a second instrument, a stereo pair: the low sine left, the high one right, both
 * at root 60, so a key plays both). Written in the order the file has them; the loader sorts the presets. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint8_t *p; size_t n, cap; } sfb_t;
static void sfb_put(sfb_t *b, const void *d, size_t n)
{
    if (b->n + n > b->cap) { b->cap = (b->n + n) * 2 + 256; b->p = realloc(b->p, b->cap); }
    memcpy(b->p + b->n, d, n); b->n += n;
}
static void sfb_u16(sfb_t *b, unsigned v) { uint8_t q[2] = {(uint8_t)v, (uint8_t)(v >> 8)}; sfb_put(b, q, 2); }
static void sfb_u32(sfb_t *b, uint32_t v) { sfb_u16(b, v & 0xFFFF); sfb_u16(b, v >> 16); }
static void sfb_name(sfb_t *b, const char *s) { char q[20] = {0}; strncpy(q, s, 20); sfb_put(b, q, 20); }
static void sfb_chunk(sfb_t *b, const char *id, const sfb_t *d) { sfb_put(b, id, 4); sfb_u32(b, (uint32_t)d->n); sfb_put(b, d->p, d->n); if (d->n & 1) sfb_u16(b, 0), b->n--; }
static void sfb_gen(sfb_t *b, unsigned op, unsigned v) { sfb_u16(b, op); sfb_u16(b, v); }

/* the file's bytes (malloc'd), n its length */
static uint8_t *sf2_make(size_t *n)
{
    sfb_t smpl = {0}, phdr = {0}, pbag = {0}, pgen = {0}, inst = {0}, ibag = {0}, igen = {0}, shdr = {0}, pmod = {0}, imod = {0};
    sfb_t sdta = {0}, pdta = {0}, riff = {0}, out = {0};
    int i;
    for (i = 0; i < 4410 + 46; i++) sfb_u16(&smpl, (unsigned)(uint16_t)(int16_t)(i < 4410 ? 16000 * sin(2 * M_PI * i / 100) : 0));
    for (i = 0; i < 4410 + 46; i++) sfb_u16(&smpl, (unsigned)(uint16_t)(int16_t)(i < 4410 ? 16000 * sin(2 * M_PI * i / 50) : 0));
    /* samples: low (0 .. 4410, loop 1000 .. 3000, root 60), high (4456 .. 8866, loop 1000+4456 .. 3000+4456, root 72), EOS */
    sfb_name(&shdr, "low"); sfb_u32(&shdr, 0); sfb_u32(&shdr, 4410); sfb_u32(&shdr, 1000); sfb_u32(&shdr, 3000); sfb_u32(&shdr, 44100);
    { uint8_t q[2] = {60, 0}; sfb_put(&shdr, q, 2); } sfb_u16(&shdr, 0); sfb_u16(&shdr, 1);
    sfb_name(&shdr, "high"); sfb_u32(&shdr, 4456); sfb_u32(&shdr, 4456 + 4410); sfb_u32(&shdr, 4456 + 1000); sfb_u32(&shdr, 4456 + 3000); sfb_u32(&shdr, 44100);
    { uint8_t q[2] = {60, 0}; sfb_put(&shdr, q, 2); } sfb_u16(&shdr, 0); sfb_u16(&shdr, 1);
    sfb_name(&shdr, "EOS"); for (i = 0; i < 26; i++) { uint8_t z = 0; sfb_put(&shdr, &z, 1); }
    /* the instrument: bags 0 (global), 1 (low), 2 (high); then the terminal */
    sfb_name(&inst, "inst"); sfb_u16(&inst, 0);
    sfb_name(&inst, "pair"); sfb_u16(&inst, 3);
    sfb_name(&inst, "EOI"); sfb_u16(&inst, 5);
    sfb_u16(&ibag, 0); sfb_u16(&ibag, 0);
    sfb_gen(&igen, 48, 60);                                   /* global: 60 cB */
    sfb_u16(&ibag, 1); sfb_u16(&ibag, 0);
    sfb_gen(&igen, 43, 0 | 59 << 8); sfb_gen(&igen, 53, 0);  /* low */
    sfb_u16(&ibag, 3); sfb_u16(&ibag, 0);
    sfb_gen(&igen, 43, 60 | 127 << 8); sfb_gen(&igen, 54, 1); sfb_gen(&igen, 58, 72); sfb_gen(&igen, 53, 1);   /* high, looped */
    sfb_u16(&ibag, 7); sfb_u16(&ibag, 0);
    sfb_gen(&igen, 17, (unsigned)(uint16_t)-500); sfb_gen(&igen, 53, 0);   /* pair: left */
    sfb_u16(&ibag, 9); sfb_u16(&ibag, 0);
    sfb_gen(&igen, 17, 500); sfb_gen(&igen, 53, 1);           /* right */
    sfb_u16(&ibag, 11); sfb_u16(&ibag, 0);
    sfb_gen(&igen, 0, 0);                                     /* the terminal gen */
    /* presets: "Test" (prog 5: bags 0 global, 1), "Other" (prog 1: bag 2), EOP */
    sfb_name(&phdr, "Test"); sfb_u16(&phdr, 5); sfb_u16(&phdr, 0); sfb_u16(&phdr, 0); sfb_u32(&phdr, 0); sfb_u32(&phdr, 0); sfb_u32(&phdr, 0);
    sfb_name(&phdr, "Other"); sfb_u16(&phdr, 1); sfb_u16(&phdr, 0); sfb_u16(&phdr, 2); sfb_u32(&phdr, 0); sfb_u32(&phdr, 0); sfb_u32(&phdr, 0);
    sfb_name(&phdr, "Pair"); sfb_u16(&phdr, 0); sfb_u16(&phdr, 1); sfb_u16(&phdr, 3); sfb_u32(&phdr, 0); sfb_u32(&phdr, 0); sfb_u32(&phdr, 0);
    sfb_name(&phdr, "EOP"); sfb_u16(&phdr, 0); sfb_u16(&phdr, 0); sfb_u16(&phdr, 4); sfb_u32(&phdr, 0); sfb_u32(&phdr, 0); sfb_u32(&phdr, 0);
    sfb_u16(&pbag, 0); sfb_u16(&pbag, 0);
    sfb_gen(&pgen, 52, 10);                                   /* Test's global: +10 ct */
    sfb_u16(&pbag, 1); sfb_u16(&pbag, 0);
    sfb_gen(&pgen, 41, 0);
    sfb_u16(&pbag, 2); sfb_u16(&pbag, 0);
    sfb_gen(&pgen, 43, 40 | 50 << 8); sfb_gen(&pgen, 41, 0); /* Other: keys 40-50 */
    sfb_u16(&pbag, 4); sfb_u16(&pbag, 0);
    sfb_gen(&pgen, 41, 1);                                    /* Pair: the second instrument */
    sfb_u16(&pbag, 5); sfb_u16(&pbag, 0);
    sfb_gen(&pgen, 0, 0);
    for (i = 0; i < 10; i++) { uint8_t z = 0; sfb_put(&pmod, &z, 1); sfb_put(&imod, &z, 1); }
    sfb_put(&sdta, "sdta", 4); sfb_chunk(&sdta, "smpl", &smpl);
    sfb_put(&pdta, "pdta", 4);
    sfb_chunk(&pdta, "phdr", &phdr); sfb_chunk(&pdta, "pbag", &pbag); sfb_chunk(&pdta, "pmod", &pmod); sfb_chunk(&pdta, "pgen", &pgen);
    sfb_chunk(&pdta, "inst", &inst); sfb_chunk(&pdta, "ibag", &ibag); sfb_chunk(&pdta, "imod", &imod); sfb_chunk(&pdta, "igen", &igen);
    sfb_chunk(&pdta, "shdr", &shdr);
    sfb_put(&riff, "sfbk", 4);
    { sfb_t info = {0}; sfb_put(&info, "INFO", 4); sfb_chunk(&riff, "LIST", &info); free(info.p); }
    sfb_chunk(&riff, "LIST", &sdta); sfb_chunk(&riff, "LIST", &pdta);
    sfb_chunk(&out, "RIFF", &riff);
    free(smpl.p); free(phdr.p); free(pbag.p); free(pgen.p); free(inst.p); free(ibag.p); free(igen.p); free(shdr.p); free(pmod.p);
    free(imod.p); free(sdta.p); free(pdta.p); free(riff.p);
    *n = out.n;
    return out.p;
}
