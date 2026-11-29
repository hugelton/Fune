/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
#ifndef KREISEL_TEST_FIXTURE_H
#define KREISEL_TEST_FIXTURE_H
/* A song for the tests that want one with notes, scenes, a chain and effects: tests/fixtures/coldwire.krs (COLDWIRE, the
 * original electro sketch of examples/; a copy, so the tests keep their input when the example changes). Read from the source
 * tree (K_FIXTURE_DIR, set by CMakeLists.txt); never compiled into an app: Fune starts with an empty song (2026-11-22) */
#include <stdio.h>
#include "kreisel.h"
#include "kreisel_song.h"
#ifndef K_FIXTURE_DIR
#define K_FIXTURE_DIR "tests/fixtures"
#endif
#define K_FIXTURE_NAME "COLDWIRE"
static int fixture_load(KApp *a)   /* 0, or -1 (not found, does not read) */
{
    static unsigned char buf[16384];
    size_t n;
    FILE *f = fopen(K_FIXTURE_DIR "/coldwire.krs", "rb");
    if (!f) { fprintf(stderr, "fixture: %s/coldwire.krs not found\n", K_FIXTURE_DIR); return -1; }
    n = fread(buf, 1, sizeof buf, f);
    fclose(f);
    return k_song_load(a, buf, n) == K_SONG_OK ? 0 : -1;
}
#endif
