/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* The link (kreisel_link.c): two apps with one song. The same actions, in either screen and whatever page and track each is on,
 * leave the same song (the CRC of the song file), and the link off changes nothing. */
#include "kreisel.h"
#include "kreisel_link.h"
#include "fixtures/fixture.h"
#include "kreisel_song.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static KApp A, B;
static KApp *peer;   /* where the sender hands an action */
static int sent, sets;
static void tx(KAction e, int track, int page)
{
    sent++;
    if (e.type == K_ACT_PARAM_SET) sets++;
    k_link_apply(peer, e, track, page, e.time_ms);
}
static struct { int kind, a, b, track; } show_ev[8];
static int shows, evs;
static void show_tx(int kind, int a, int b, int track) { if (shows < 8) { show_ev[shows].kind = kind; show_ev[shows].a = a; show_ev[shows].b = b; show_ev[shows].track = track; } shows++; }
static void ev_count(int kind, int a, int b, int track) { (void)kind; (void)a; (void)b; (void)track; evs++; }
static void act(KApp *a, KActionType t, int x, int y, unsigned ms) { k_dispatch(a, (KAction){t, x, y, ms}); }
static void same(const char *what)
{
    if (k_link_crc(&A) != k_link_crc(&B)) { fprintf(stderr, "link_test: %s: the songs differ (%04x %04x)\n", what, k_link_crc(&A), k_link_crc(&B)); assert(0); }
    assert(A.playing == B.playing);
}

int main(void)
{
    unsigned ms = 1000;
    k_init(&A); k_init(&B);
    assert(fixture_load(&A) == 0); assert(fixture_load(&B) == 0);
    same("the same song");
    /* link off: k_dispatch is the local one, nothing is sent */
    assert(!k_link_on());
    act(&A, K_ACT_PLAY, 0, 0, ms); act(&A, K_ACT_PLAY, 0, 0, ms + 10);
    assert(sent == 0);
    k_link_set_tx(tx);
    assert(k_link_on());

    /* A on the mixer's track 2, B on the sound page of track 0: a value turned in A reaches B's track 2 and B stays where it is */
    A.track = 2; k_open_page(&A, K_PAGE_MIXER);
    B.track = 0; k_open_page(&B, K_PAGE_SOUND);
    peer = &B;
    act(&A, K_ACT_PARAM_DELTA, 0, 5, ms += 10);   /* the level of the track in hand */
    assert(sets >= 1);
    same("a level turned in A");
    assert(B.track == 0 && B.page == K_PAGE_SOUND);
    /* and the other way, the two on other pages again */
    peer = &A;
    k_open_page(&A, K_PAGE_ARP);
    act(&B, K_ACT_PARAM_DELTA, 1, 3, ms += 10);
    same("a value turned in B");
    assert(A.track == 2 && A.page == K_PAGE_ARP);

    /* an action of the song's: PLAY, a scene, a step, from A, with B elsewhere */
    peer = &B;
    act(&A, K_ACT_PLAY, 0, 0, ms += 10);
    assert(A.playing == 1 && B.playing == 1);
    act(&A, K_ACT_PLAY, 0, 0, ms += 10);
    assert(B.playing == 0);
    k_open_page(&A, K_PAGE_STEP); A.track = 1;
    k_open_page(&B, K_PAGE_MIXER);
    act(&A, K_ACT_STEP_TOGGLE, 5, 0, ms += 10);
    act(&A, K_ACT_STEP_TOGGLE, 9, 0, ms += 10);
    same("steps toggled in A");
    assert(B.track == 0 && B.page == K_PAGE_MIXER);
    act(&A, K_ACT_SCENE, 0, 0, ms += 10);
    same("a scene");
    /* a name written in place (D2): a letter at a time, the song's and another track's preset's; B's screen stays */
    {
        const char *nm = "NIGHT RUN";
        int i;
        for (i = 0; nm[i]; i++) act(&A, K_ACT_NAME, 0, i << 8 | nm[i], ms += 1);
        act(&A, K_ACT_NAME, 0, i << 8, ms += 1);
        for (i = 0; "KEYS"[i]; i++) act(&A, K_ACT_NAME, 1 | 3 << 4, i << 8 | "keys"[i], ms += 1);
        act(&A, K_ACT_NAME, 1 | 3 << 4, 4 << 8, ms += 1);
        assert(!strcmp(A.song_name, "NIGHT RUN") && !strcmp(B.song_name, "NIGHT RUN"));
        assert(!strcmp(A.preset_name[3], "KEYS") && !strcmp(B.preset_name[3], "KEYS"));
        assert(k_name_char(&A, 0, 0, 2, '!') == 0 && !strcmp(A.song_name, "NIGHT RUN"));   /* (not a letter a name takes) */
        assert(B.track == 0 && B.page == K_PAGE_MIXER);
        same("names");
    }

    /* what only moves a screen is not sent */
    {   const int n = sent;
        act(&A, K_ACT_FOCUS_NEXT, 0, 0, ms += 10); act(&A, K_ACT_PAGE_MENU, 0, 0, ms += 10); act(&A, K_ACT_BACK, 0, 0, ms += 10);
        act(&A, K_ACT_TRACK_DELTA, 1, 0, ms += 10);
        assert(sent == n);
    }
    /* a key that came over the link plays on the side that pressed it: with k_link_drop_notes (the web page, which sends its
     * live notes on to the FM-1) the note is not queued again here (it sounded twice, 2026-11-21); without it, it is (the FM-1) */
    {   KNoteEv nv;
        const int tr = B.track;
        while (k_take_note(&B, &nv)) {}
        B.page = K_PAGE_HOME; B.track = 1;   /* (a synth track: the fixture's track 1 is a drum) */
        k_link_drop_notes(1);
        k_link_apply(&B, (KAction){K_ACT_KEY, 3, 1, 0}, B.track, K_PAGE_HOME, ms += 10);
        k_link_apply(&B, (KAction){K_ACT_KEY, 3, 0, 0}, B.track, K_PAGE_HOME, ms += 10);
        assert(!k_take_note(&B, &nv));
        k_link_drop_notes(0);
        k_link_apply(&B, (KAction){K_ACT_KEY, 3, 1, 0}, B.track, K_PAGE_HOME, ms += 10);
        assert(k_take_note(&B, &nv));
        k_link_apply(&B, (KAction){K_ACT_KEY, 3, 0, 0}, B.track, K_PAGE_HOME, ms += 10);
        while (k_take_note(&B, &nv)) {}
        B.track = tr;
    }
    /* what the link missed, the CRC shows: a change made behind it */
    k_link_set_tx(0);
    act(&A, K_ACT_STEP_TOGGLE, 3, 0, ms += 10);
    assert(k_link_crc(&A) != k_link_crc(&B));
    /* stuck notes: whatever the link turned on, k_link_release_all turns off, however the two screens moved between the press and the end */
    k_link_set_tx(0); k_link_set_ev_tx(0);
    k_init(&B); fixture_load(&B);
    {   int n; KNoteEv e;
        B.track = 0; B.octave = 0;
        k_link_event(&B, K_LINK_NOTE, 60, 100, 2, ms += 10);      /* a key down on track 3 */
        assert(B.midi_on[60] == 3 && k_link_held() == 1);
        B.track = 1; B.octave = 2; k_open_page(&B, K_PAGE_ROLL);   /* the screen moves: another track, octave and page */
        k_link_event(&B, K_LINK_NOTE, 64, 90, 1, ms += 10);
        k_link_event(&B, K_LINK_NOTE, 67, 90, 0, ms += 10);
        k_link_event(&B, K_LINK_LANE, 3, 100, 0, ms += 10);
        assert(k_link_held() == 4);
        k_link_event(&B, K_LINK_NOTE, 64, 0, 0, ms += 10);        /* one let go properly: the off finds its own track */
        assert(B.midi_on[64] == 0 && k_link_held() == 3);
        while (k_take_note(&B, &e)) {}
        k_link_release_all(&B, ms += 10);                         /* the cable pulled */
        assert(k_link_held() == 0);
        for (n = 0; n < 128; n++) assert(B.midi_on[n] == 0);
        {   int ons = 0, offs = 0;
            while (k_take_note(&B, &e)) { if (e.vel) ons++; else offs++; }
            assert(ons == 0 && offs >= 2);                         /* (the offs were sent to the sound) */
        }
        assert(B.track == 1 && B.octave == 2);                    /* and the screen is where it was */
    }
    /* bend and mod over the link: they reach the other side on the track they were moved on, and are put back with the rest when it ends */
    {   KApp C;
        k_init(&C); fixture_load(&C);
        k_link_set_ev_tx(0);
        C.track = 0;
        k_link_event(&C, K_LINK_BEND, 12000, 0, 2, ms += 10);
        k_link_event(&C, K_LINK_MOD, 90, 0, 1, ms += 10);
        assert(C.bend[2] == 12000 - 8192 && k_link_held() == 2);
        k_link_event(&C, K_LINK_CC, 7, 64, 3, ms += 10);   /* (a controller: no memory, nothing to put back) */
        assert(k_link_held() == 2);
        k_link_release_all(&C, ms += 10);
        assert(C.bend[2] == 0 && k_link_held() == 0 && C.track == 0);
        {   const KParamRef r = (C.track = 1, k_param_ref(&C, K_PAGE_HOME, 0));
            KParamProps p; assert(k_param_props(&C, r, &p)); assert(*k_param_at(&C, r) == p.lo); C.track = 0; }
    }
    /* a key of the bed pressed by an action over the link is let go too */
    k_link_set_tx(tx); peer = &B; k_link_set_ev_tx(0);
    k_open_page(&A, K_PAGE_MIXER);
    act(&A, K_ACT_KEY, 2, 1, ms += 10);
    assert(k_link_held() == 1);
    k_link_release_all(&B, ms += 10);
    assert(k_link_held() == 0 && !(B.keys_down & 4u));
    /* a track's sequence data alone: every kind of edit made in A, sent as one track's data, makes B's song the same, and B's sounds,
     * its transport and its page are not touched */
    {   static uint8_t sq[K_SEQ_BUF];
        int t, drum = -1, syn = -1;
        size_t n;
        k_init(&A); k_init(&B); fixture_load(&A); fixture_load(&B);
        for (t = 0; t < K_TRACKS; t++) { if (k_is_drum(&A, t)) drum = t; else if (syn < 0) syn = t; }
        assert(syn >= 0);
        A.track = syn;
        k_roll_add(&A, syn, A.pattern[syn] & 3, 7, 62, 3, 90); k_roll_add(&A, syn, 1, 7, 62, 3, 90); k_roll_add(&A, syn, 2, 3, 55, 2, 70);   /* roll notes */
        k_chance_set(&A, syn, 0, 4, 5);                                                /* a condition */
        k_open_page(&A, K_PAGE_STEP);
        k_hold(&A, 7); k_hold_turn(&A, 0, 3); k_hold_nudge(&A, 2); k_hold_ratchet(&A, 1); k_hold(&A, -1);   /* a lock, a nudge, a ratchet */
        assert(A.n_locks > 0);   /* (a lock was made) */
        n = k_track_seq_save(&A, syn, sq, sizeof sq);
        assert(n > 10 && n < sizeof sq);
        assert(k_link_crc(&A) != k_link_crc(&B));
        k_open_page(&B, K_PAGE_ARP); B.playing = 1; B.track = 2;
        assert(k_track_seq_load(&B, syn, sq, n) == K_SONG_OK);
        if (k_link_crc(&A) != k_link_crc(&B)) { fprintf(stderr, "link_test: a track's data: the songs differ\n"); assert(0); }
        assert(B.playing == 1 && B.page == K_PAGE_ARP && B.track == 2);
        sq[n / 2] ^= 0x10; assert(k_track_seq_load(&B, syn, sq, n) != K_SONG_OK); sq[n / 2] ^= 0x10;   /* a damaged one is refused whole */
        if (drum >= 0) {   /* a drum track: lanes and strengths */
            A.track = drum;
            k_lane_step_set(&A, drum, 2, 5, 1); k_lane_step_set(&A, drum, 4, 9, 1);
            k_lane_strength_set(&A, drum, A.pattern[drum] & 3, 2, 5, 2);
            n = k_track_seq_save(&A, drum, sq, sizeof sq);
            assert(n > 10 && k_track_seq_load(&B, drum, sq, n) == K_SONG_OK);
            if (k_link_crc(&A) != k_link_crc(&B)) { fprintf(stderr, "link_test: a drum track's data: the songs differ\n"); assert(0); }
        }
    }
    /* the FM-1's playing shown on the web app (2026-11-22): with a show sender set (the FM-1's console, `link on`) a key of the bed goes
     * out as the note it sounds (also inside the K_ACT_KEY action the link sends on), a drum key as its lane, a note in as itself; what
     * came in over the link is not sent back. The receiver's k_link_show lights it only: no song change, no sound, nothing sent. */
    {   int i, syn = -1, drum = -1;
        KNoteEv nv;
        k_init(&A); k_init(&B); fixture_load(&A); fixture_load(&B);
        for (i = 0; i < K_TRACKS; i++) { if (k_is_drum(&A, i)) { if (drum < 0) drum = i; } else if (syn < 0) syn = i; }
        assert(syn >= 0);
        peer = &B; k_link_set_tx(tx); k_link_set_ev_tx(0); k_link_set_show_tx(show_tx);
        A.track = syn; k_open_page(&A, K_PAGE_MIXER);
        shows = 0;
        act(&A, K_ACT_KEY, 2, 1, ms += 10);   /* a key of the bed down on A (the FM-1) */
        assert(shows == 1 && show_ev[0].kind == K_LINK_NOTE && show_ev[0].b > 0 && show_ev[0].track == syn);
        assert(show_ev[0].a == A.key_note[2]);
        act(&A, K_ACT_KEY, 2, 0, ms += 10);
        assert(shows == 2 && show_ev[1].kind == K_LINK_NOTE && show_ev[1].a == show_ev[0].a && show_ev[1].b == 0);
        k_note_in(&A, 61, 80); k_note_in(&A, 61, 0);   /* a note in (TRS MIDI) */
        assert(shows == 4 && show_ev[2].a == 61 && show_ev[2].b == 80 && show_ev[3].b == 0);
        k_bend_in(&A, 12000); k_mod_in(&A, 40);
        assert(shows == 6 && show_ev[4].kind == K_LINK_BEND && show_ev[4].a == 12000 && show_ev[5].kind == K_LINK_MOD && show_ev[5].a == 40);
        k_bend_in(&A, 8192); k_mod_in(&A, 0); shows = 0;
        if (drum >= 0) {
            A.track = drum;
            act(&A, K_ACT_KEY, K_STEPS + 2, 1, ms += 10); act(&A, K_ACT_KEY, K_STEPS + 2, 0, ms += 10);
            assert(shows == 2 && show_ev[0].kind == K_LINK_LANE && show_ev[0].a == 2 && show_ev[0].b > 0 && show_ev[1].b == 0);
            shows = 0;
        }
        /* what the link brought in is not sent back */
        k_link_event(&A, K_LINK_NOTE, 64, 100, syn, ms += 10); k_link_event(&A, K_LINK_NOTE, 64, 0, syn, ms += 10);
        k_link_apply(&A, (KAction){K_ACT_KEY, 4, 1, 0}, syn, K_PAGE_MIXER, ms += 10);
        k_link_apply(&A, (KAction){K_ACT_KEY, 4, 0, 0}, syn, K_PAGE_MIXER, ms += 10);
        k_link_release_all(&A, ms += 10);
        assert(shows == 0);
        k_link_set_show_tx(0);
        act(&A, K_ACT_KEY, 2, 1, ms += 10); act(&A, K_ACT_KEY, 2, 0, ms += 10);   /* no sender: nothing */
        assert(shows == 0);
        /* the web side: shown only */
        k_link_set_tx(0); peer = 0;
        k_init(&B); fixture_load(&B);
        while (k_take_note(&B, &nv)) {}
        {   const uint16_t crc = k_link_crc(&B);
            const int s0 = sent;
            k_link_set_tx(tx); k_link_set_ev_tx(ev_count);   /* (as the web page linked: anything sent would count) */
            k_link_show(K_LINK_NOTE, 60, 100, syn); k_link_show(K_LINK_NOTE, 64, 90, syn + 1);
            k_link_show(K_LINK_LANE, 3, 100, 0); k_link_show(K_LINK_BEND, 12000, 0, 0); k_link_show(K_LINK_MOD, 50, 0, 0);
            assert(k_link_shown_note(60) && k_link_shown_note(64) && !k_link_shown_note(62));
            assert(k_link_shown_lane(3) && !k_link_shown_lane(2));
            assert(k_link_shown_bend() == 12000 && k_link_shown_mod() == 50);
            assert(k_link_crc(&B) == crc && !k_take_note(&B, &nv) && sent == s0 && evs == 0 && k_link_held() == 0);
            for (i = 0; i < 128; i++) assert(B.midi_on[i] == 0);
            assert(B.bend[B.track] == 0);
            k_link_show(K_LINK_NOTE, 60, 0, syn); k_link_show(K_LINK_BEND, 8192, 0, 0); k_link_show(K_LINK_MOD, 0, 0, 0);
            assert(!k_link_shown_note(60) && k_link_shown_note(64) && k_link_shown_bend() < 0 && k_link_shown_mod() < 0);
            k_link_show_clear();   /* unlinked, resynced */
            assert(!k_link_shown_note(64) && !k_link_shown_lane(3));
            k_link_set_tx(0); k_link_set_ev_tx(0);
        }
    }
    {   /* the Link mark (KApp.link_mark): follows link on / off, a balloon once a change; a resync blinks it; the host quiet 3 s with
         * something held ends the link (k_link_quiet); a screen never linked keeps it 0 */
        KApp L;
        k_init(&L);
        assert(!L.link_mark && L.link_blink_ms == 0 && !k_link_mark_shown(&L, 5000));
        k_link_mark(&L, 0, 1000);   /* (off while off: nothing) */
        assert(!L.link_mark && L.balloon.kind == K_BALLOON_NONE);
        k_link_mark(&L, 1, 1000);
        assert(L.link_mark && L.balloon.kind == K_BALLOON_LINKED && k_link_mark_shown(&L, 1000));
        k_link_mark_resync(&L, 1200);   /* the first copy, the balloon up: no blink */
        assert(L.link_blink_ms == 0 && !k_link_blinking(&L, 1200));
        k_link_mark(&L, 1, 1300);   /* (on while on: the balloon not shown again) */
        assert(L.balloon.held_ms == 1000);
        {   /* a song loaded or CLEAR ALL while linked: the link goes on, the mark stays */
            static uint8_t sb[1 << 17]; const size_t sn = k_song_save(&A, sb, sizeof sb);
            assert(k_song_max_size() <= sizeof sb);
            assert(sn > 0 && k_song_load(&L, sb, sn) == K_SONG_OK && L.link_mark);
        }
        k_link_mark_resync(&L, 5000);   /* later: gone the first half, back the second, over at K_LINK_BLINK_MS */
        assert(k_link_blinking(&L, 5000) && !k_link_mark_shown(&L, 5000) && !k_link_mark_shown(&L, 5000 + K_LINK_BLINK_MS / 2 - 1));
        assert(k_link_mark_shown(&L, 5000 + K_LINK_BLINK_MS / 2) && k_link_blinking(&L, 5000 + K_LINK_BLINK_MS - 1));
        assert(!k_link_blinking(&L, 5000 + K_LINK_BLINK_MS) && k_link_mark_shown(&L, 6000));
        /* quiet: only with something the link holds, past 3 s */
        k_link_release_all(&L, 6000);
        assert(!k_link_quiet(10000));
        k_link_event(&L, K_LINK_NOTE, 60, 100, 0, 6000);
        assert(!k_link_quiet(3000) && k_link_quiet(3001));
        k_link_release_all(&L, 9001);   /* (the console's link_off: then the mark) */
        k_link_mark(&L, 0, 9001);
        assert(!L.link_mark && L.balloon.kind == K_BALLOON_UNLINKED && !k_link_mark_shown(&L, 9001) && L.link_blink_ms == 0);
        k_link_mark_resync(&L, 9500);   /* (not linked: nothing) */
        assert(L.link_blink_ms == 0);
        k_link_mark(&L, 0, 9600);   /* (off again: Unlinked not shown again) */
        assert(L.balloon.held_ms == 9001);
        /* the other end (the web page) links its core but never sets the mark */
        k_link_set_tx(tx); peer = &A;
        assert(k_link_on() && !B.link_mark && !A.link_mark);
        k_link_set_tx(0);
    }
    printf("link_test: OK (%d sent, %d values)\n", sent, sets);
    return 0;
}
