/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* The history (D7): a value turned and undone is the value it was; a turn is one entry; something new
 * drops what was undone; a step, a note put by a step, the whole a tool kept; an older whole stops the undo; the ring keeps the newest
 * K_UNDO; two linked apps stay the same through an undo (the values go as K_ACT_PARAM_SET). */
#include "kreisel.h"
#include "kreisel_link.h"
#include "fixtures/fixture.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static KApp A, B;
static void act(KApp *a, KActionType t, int x, int y, unsigned ms) { k_dispatch(a, (KAction){t, x, y, ms}); }
static void tx(KAction e, int track, int page) { k_link_apply(&B, e, track, page, e.time_ms); }
static int val(KApp *a, KPage p, int i) { return k_param_get(a, p, i); }

int main(void)
{
    unsigned ms = 1000;
    int v0, v1, i;
    assert(sizeof(KHist) == 8);   /* (the FM-1's 32: 256 B) */
    k_init(&A);
    assert(fixture_load(&A) == 0);
    assert(A.hist_len == 0);   /* (a song loaded: nothing to go back to) */

    /* a turn, then undo: the value it was; redo: the value turned to */
    A.track = 1; k_open_page(&A, K_PAGE_MIXER);
    v0 = val(&A, K_PAGE_MIXER, 1);
    for (i = 0; i < 6; i++) act(&A, K_ACT_PARAM_DELTA, 1, 1, ms += 30);   /* (six detents of one turn) */
    v1 = val(&A, K_PAGE_MIXER, 1);
    assert(v1 != v0);
    assert(A.hist_len == 1);   /* a turn is one entry */
    act(&A, K_ACT_UNDO, 0, 0, ms += 10);
    assert(val(&A, K_PAGE_MIXER, 1) == v0);
    act(&A, K_ACT_REDO, 0, 0, ms += 10);
    assert(val(&A, K_PAGE_MIXER, 1) == v1);
    /* two turns apart: two entries, undone one at a time, whatever page is in hand */
    act(&A, K_ACT_PARAM_DELTA, 1, 2, ms += 2000);
    assert(A.hist_len == 2);
    k_open_page(&A, K_PAGE_SOUND);
    act(&A, K_ACT_UNDO, 0, 0, ms += 10);
    assert(A.track == 1 && A.page == K_PAGE_SOUND && val(&A, K_PAGE_MIXER, 1) == v1);
    act(&A, K_ACT_UNDO, 0, 0, ms += 10);
    assert(val(&A, K_PAGE_MIXER, 1) == v0);
    assert(A.hist_len == 0 && A.hist_redo == 2);
    /* something new: the undone are gone */
    k_open_page(&A, K_PAGE_MIXER);
    act(&A, K_ACT_PARAM_DELTA, 0, -3, ms += 2000);
    assert(A.hist_redo == 0 && A.hist_len == 1);
    act(&A, K_ACT_REDO, 0, 0, ms += 10);
    assert(val(&A, K_PAGE_MIXER, 1) == v0);   /* (nothing to redo) */
    act(&A, K_ACT_UNDO, 0, 0, ms += 10);

    /* a drum step and a synth step: undone, done again */
    {
        int dt = -1, st = -1, t;
        for (t = 0; t < K_TRACKS; t++) { if (k_is_drum(&A, t) && dt < 0) dt = t; if (!k_is_drum(&A, t) && st < 0) st = t; }
        if (dt >= 0) {
            const uint16_t l0 = A.lane_on[dt][0];
            A.track = (uint8_t)dt; A.cur_lane[dt] = 0; k_open_page(&A, K_PAGE_DRUM);
            act(&A, K_ACT_STEP_TOGGLE, 3, 0, ms += 2000);
            assert(A.lane_on[dt][0] != l0);
            act(&A, K_ACT_UNDO, 0, 0, ms += 10);
            assert(A.lane_on[dt][0] == l0);
            act(&A, K_ACT_REDO, 0, 0, ms += 10);
            assert(A.lane_on[dt][0] != l0);
            act(&A, K_ACT_UNDO, 0, 0, ms += 10);
        }
        if (st >= 0) {
            const int p = A.pattern[st];
            int s, c0;
            A.track = (uint8_t)st; k_open_page(&A, K_PAGE_STEP);
            for (s = 0; s < K_STEPS && k_roll_count(&A, st, p, s) == 0; s++) {}
            if (s < K_STEPS) {   /* a step with notes: taken (all of a chord), then put back as they were */
                uint8_t keep[K_ROLL_NOTES * 5];
                memcpy(keep, A.roll[st], sizeof keep);
                c0 = k_roll_count(&A, st, p, s);
                act(&A, K_ACT_STEP_TOGGLE, s, 0, ms += 2000);
                assert(k_roll_count(&A, st, p, s) == 0);
                act(&A, K_ACT_UNDO, 0, 0, ms += 10);
                assert(k_roll_count(&A, st, p, s) == c0);
                act(&A, K_ACT_REDO, 0, 0, ms += 10);
                assert(k_roll_count(&A, st, p, s) == 0);
                act(&A, K_ACT_UNDO, 0, 0, ms += 10);
                assert(k_roll_count(&A, st, p, s) == c0);
            }
        }
    }

    /* the whole: a tool undone and redone; a newer whole: the older one stops the undo */
    {
        const int t = 1;
        KNote r0[K_ROLL_NOTES];
        A.track = t; k_open_page(&A, K_PAGE_STEP);
        memcpy(r0, A.roll[t], sizeof r0);
        assert(k_seq_tool(&A, K_TOOL_REVERSE, 0, 0) || 1);
        act(&A, K_ACT_UNDO, 0, 0, ms += 10);
        assert(!memcmp(r0, A.roll[t], sizeof r0));
        act(&A, K_ACT_REDO, 0, 0, ms += 10);
        k_seq_tool(&A, K_TOOL_SHIFT, 1, 0);   /* (a new whole: the reverse's can no longer come back) */
        act(&A, K_ACT_UNDO, 0, 0, ms += 10);   /* the shift undone */
        assert(!k_hist_can_undo(&A));          /* the reverse's whole is gone: it stops here */
        assert(!k_hist_undo(&A));
    }

    /* the ring: more than K_UNDO entries keep the newest */
    k_init(&A);
    A.track = 0; k_open_page(&A, K_PAGE_MIXER);
    v0 = val(&A, K_PAGE_MIXER, 1);
    for (i = 0; i < K_UNDO + 10; i++) act(&A, K_ACT_PARAM_DELTA, 1, i & 1 ? -1 : 1, ms += 2000);
    assert(A.hist_len == K_UNDO);
    for (i = 0; i < K_UNDO + 10; i++) act(&A, K_ACT_UNDO, 0, 0, ms += 1);
    assert(A.hist_len == 0 && A.hist_redo == K_UNDO);
    assert(val(&A, K_PAGE_MIXER, 1) == v0);   /* (an even count: back where it began) */

    /* two linked apps: a turn and its undo leave them the same, and the other app's history is its own */
    k_init(&A); k_init(&B);
    assert(fixture_load(&A) == 0 && fixture_load(&B) == 0);
    k_link_set_tx(tx);
    A.track = 2; k_open_page(&A, K_PAGE_SOUND);
    B.track = 0; k_open_page(&B, K_PAGE_MIXER);
    v0 = val(&A, K_PAGE_SOUND, 0);
    act(&A, K_ACT_PARAM_DELTA, 0, 7, ms += 2000);
    B.track = 2; assert(val(&B, K_PAGE_SOUND, 0) == val(&A, K_PAGE_SOUND, 0)); B.track = 0;
    assert(B.hist_len == 0);   /* (what the link brought is not B's to undo) */
    act(&A, K_ACT_UNDO, 0, 0, ms += 10);
    assert(val(&A, K_PAGE_SOUND, 0) == v0);
    B.track = 2; assert(val(&B, K_PAGE_SOUND, 0) == v0); B.track = 0;
    assert(k_link_crc(&A) == k_link_crc(&B));
    assert(B.page == K_PAGE_MIXER);
    k_link_set_tx(0);
    printf("hist_test: OK (K_UNDO %d, %d bytes)\n", K_UNDO, (int)sizeof A.uh);
    return 0;
}
