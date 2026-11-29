/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
#include "kreisel_link.h"
#include "kreisel_save.h"
#include "kreisel_song.h"
#include <string.h>

static KLinkTx link_tx;
static uint8_t link_busy;
static KVal watch_snap[K_MAX_PARAMS];   /* k_link_watch: the page's values when an input began */
static int watch_on, watch_track, watch_page, watch_n;   /* inside one action (what it does by itself is not sent on) or one that came in */

static uint8_t link_drop_notes;   /* the notes an action over the link queued are not this side's to send on (k_link_drop_notes) */

static KLinkEvTx ev_tx;
static uint32_t held_note[4];   /* the notes (128 bits) the link turned on here and has not turned off */
static uint8_t held_bend, held_mod;   /* the tracks (bits) whose bend and mod the link moved off rest */
static uint8_t held_lane;
static uint32_t held_key;       /* ... the keys of the bed (K_ACT_KEY) an action over the link pressed */       /* ... the lanes struck */
void k_link_set_ev_tx(KLinkEvTx tx) { ev_tx = tx; }
/* what is played here, to be shown on the other screen (the FM-1's keys lit in the web app): a key of the bed, a note, a pad, bend, mod.
 * Sent whatever action it came in (a K_ACT_KEY that goes on as an action plays its note on the other side silently), but not what the
 * link itself brought in (the other screen lit that already). */
static KLinkEvTx show_tx;
static uint8_t link_remote;   /* inside k_link_event / k_link_apply */
void k_link_set_show_tx(KLinkEvTx tx) { show_tx = tx; }
void k_link_played(const KApp *a, int kind, int x, int y, int track)
{
    if (show_tx && !link_remote && kind != K_LINK_CC) show_tx(kind, x, y < 0 ? 0 : y, track < 0 ? a->track : track);
}
void k_link_emit(const KApp *a, int kind, int x, int y) { if (ev_tx && !link_busy) ev_tx(kind, x, y, a->track); k_link_played(a, kind, x, y, -1); }

/* the other screen's playing, shown only (the web app: lit keys, pads, the strips' positions); no sound, no song, nothing sent */
static uint32_t shown_note[4];
static uint8_t shown_lane;
static int16_t shown_bend = -1, shown_mod = -1;
void k_link_show(int kind, int x, int y, int track)
{
    (void)track;   /* (every track's: the FM-1's track in hand is its own screen's, not sent) */
    if (kind == K_LINK_NOTE && x >= 0 && x < 128) { if (y > 0) shown_note[x >> 5] |= 1u << (x & 31); else shown_note[x >> 5] &= ~(1u << (x & 31)); }
    else if (kind == K_LINK_LANE && x >= 0 && x < 8) { if (y > 0) shown_lane |= (uint8_t)(1u << x); else shown_lane &= (uint8_t)~(1u << x); }
    else if (kind == K_LINK_BEND) shown_bend = (int16_t)(x == 8192 || x < 0 || x > 16383 ? -1 : x);
    else if (kind == K_LINK_MOD) shown_mod = (int16_t)(x <= 0 || x > 127 ? -1 : x);
}
void k_link_show_clear(void) { memset(shown_note, 0, sizeof shown_note); shown_lane = 0; shown_bend = shown_mod = -1; }
int k_link_shown_note(int n) { return n >= 0 && n < 128 && (shown_note[n >> 5] >> (n & 31) & 1u); }
int k_link_shown_lane(int l) { return l >= 0 && l < 8 && (shown_lane >> l & 1); }
int k_link_shown_bend(void) { return shown_bend; }
int k_link_shown_mod(void) { return shown_mod; }
int k_link_held(void)
{
    int n = 0, i;
    for (i = 0; i < 4; i++) { uint32_t v = held_note[i]; while (v) { n += (int)(v & 1u); v >>= 1; } }
    for (i = 0; i < 8; i++) n += (held_lane >> i) & 1;
    for (i = 0; i < 27; i++) n += (held_key >> i) & 1;
    for (i = 0; i < 8; i++) n += ((held_bend >> i) & 1) + ((held_mod >> i) & 1);
    return n;
}
void k_link_event(KApp *a, int kind, int x, int y, int track, uint32_t ms)
{
    const uint8_t was = link_busy, rem = link_remote;
    const int t0 = a->track;
    (void)ms;
    link_busy = 1; link_remote = 1;
    if (track >= 0 && track < K_TRACKS) a->track = track;   /* (borrowed for a press; a release finds its own track) */
    if (kind == K_LINK_NOTE && x >= 0 && x < 128) {
        if (y > 0) held_note[x >> 5] |= 1u << (x & 31); else held_note[x >> 5] &= ~(1u << (x & 31));
        k_note_in(a, x, y);
    } else if (kind == K_LINK_LANE && x >= 0 && x < K_LANES) {
        if (y > 0) held_lane |= (uint8_t)(1u << x); else held_lane &= (uint8_t)~(1u << x);
        k_lane_hit(a, x, y);
    }
    else if (kind == K_LINK_BEND) {
        const uint8_t bit = (uint8_t)(1u << (a->track & 7));
        if (x != 8192) held_bend |= bit; else held_bend &= (uint8_t)~bit;
        k_bend_in(a, x);
    } else if (kind == K_LINK_MOD) {
        const uint8_t bit = (uint8_t)(1u << (a->track & 7));
        if (x != 0) held_mod |= bit; else held_mod &= (uint8_t)~bit;
        k_mod_in(a, x);
    } else if (kind == K_LINK_CC) k_cc_in(a, x, y);
    a->track = t0;
    link_busy = was; link_remote = rem; a->hist_mute--;
}
void k_link_release_all(KApp *a, uint32_t ms)
{
    int n;
    for (n = 0; n < 128; n++) if (held_note[n >> 5] >> (n & 31) & 1u) k_link_event(a, K_LINK_NOTE, n, 0, -1, ms);
    for (n = 0; n < K_LANES && n < 8; n++) if (held_lane >> n & 1) k_link_event(a, K_LINK_LANE, n, 0, -1, ms);
    for (n = 0; n < 27; n++) if (held_key >> n & 1) {   /* (a key of the bed let go: to the track it played) */
        const uint8_t was = link_busy, rem = link_remote;
        link_busy = 1; link_remote = 1;
        k_dispatch_local(a, (KAction){K_ACT_KEY, n, 0, ms});
        link_busy = was; link_remote = rem;
    }
    for (n = 0; n < K_TRACKS && n < 8; n++) {   /* (a bend off the middle, a mod off zero: back, on the track it was moved on) */
        if (held_bend >> n & 1) k_link_event(a, K_LINK_BEND, 8192, 0, n, ms);
        if (held_mod >> n & 1) k_link_event(a, K_LINK_MOD, 0, 0, n, ms);
    }
    memset(held_note, 0, sizeof held_note); held_lane = 0; held_key = 0; held_bend = held_mod = 0;
}
static void hist_sent(KApp *a, int t, int pg, int i, int v)   /* (D7: a value an undo put back, as a turn's: absolute) */
{
    if (link_tx && !link_busy && (unsigned)t < K_TRACKS && (unsigned)pg < K_PAGE_COUNT && (unsigned)i < K_MAX_PARAMS) link_tx((KAction){K_ACT_PARAM_SET, t << 16 | pg << 8 | i, v, a->clock_ms}, t, pg);
}
void k_link_set_tx(KLinkTx tx) { link_tx = tx; k_hist_set_tx(tx ? hist_sent : 0); }
void k_link_drop_notes(int on) { link_drop_notes = (uint8_t)(on != 0); }
/* one action applied here that the other side plays too (one it sent, or one this side sends): with link_drop_notes the live
 * notes it queued are taken back (the web page sends the queue's notes on to the FM-1, which played them already: twice, 2026-11-21) */
static void dispatch_shared(KApp *a, KAction e)
{
    const uint8_t w0 = a->note_w;
    k_dispatch_local(a, e);
    if (link_drop_notes) a->note_w = w0;
}
int k_link_on(void) { return link_tx != 0; }

int k_link_sends(KActionType t)
{
    switch (t) {
    case K_ACT_PARAM_DELTA: case K_ACT_KNOB_TURN: case K_ACT_VALUE_DELTA: case K_ACT_POINTER: return 1;   /* (a value, if one moved) */
    case K_ACT_PLAY: case K_ACT_REC: case K_ACT_STEP_TOGGLE: case K_ACT_LANE_SELECT: case K_ACT_KEY: case K_ACT_OCTAVE_DELTA:
    case K_ACT_SCENE: case K_ACT_SOUND_DELTA: case K_ACT_TYPE_DELTA: case K_ACT_MASTER_DELTA: case K_ACT_NAME: return 2;
    default: return 0;   /* the cursor, pages, sheets, the track in hand, HOME and GLO held, SAVE's overlay: this screen's own */
    }
}

void k_dispatch(KApp *a, KAction e)
{
    KVal before[K_MAX_PARAMS];
    int t, pg, n, i, sent = 0, kind;
    if (!link_tx || link_busy || (kind = k_link_sends(e.type)) == 0) { k_dispatch_local(a, e); return; }
    t = a->track; pg = a->page;
    n = k_page_count(a, (KPage)pg);
    if (n > K_MAX_PARAMS) n = K_MAX_PARAMS;
    if (kind == 1) for (i = 0; i < n; i++) before[i] = (KVal)k_param_get(a, (KPage)pg, i);
    link_busy = 1;
    if (kind == 2) dispatch_shared(a, e); else k_dispatch_local(a, e);
    link_busy = 0;
    if (kind == 1) {
        if (a->track != t || (int)a->page != pg) return;   /* (it moved the screen, not a value) */
        for (i = 0; i < n; i++) {
            const int v = k_param_get(a, (KPage)pg, i);
            if (v != before[i]) { link_tx((KAction){K_ACT_PARAM_SET, t << 16 | pg << 8 | i, v, e.time_ms}, t, pg); sent++; if (watch_on && watch_track == t && watch_page == pg && i < watch_n) watch_snap[i] = (KVal)v; }
        }
        (void)sent;
    } else link_tx(e, t, pg);
}

void k_link_apply(KApp *a, KAction e, int track, int page, uint32_t ms)
{
    const uint8_t was = link_busy, rem = link_remote;
    const int t0 = a->track, p0 = a->page;
    e.time_ms = ms;
    link_busy = 1; link_remote = 1; a->hist_mute++;   /* (the other screen's: in its history, not here) */
    if (e.type == K_ACT_PARAM_SET) {
        const int t = (e.a >> 16) & 255, pg = (e.a >> 8) & 255, i = e.a & 255;
        if (t < K_TRACKS && pg < K_PAGE_COUNT && i < K_MAX_PARAMS) {
            a->track = (uint8_t)t;
            k_param_set(a, (KPage)pg, i, e.b);
            a->track = (uint8_t)t0;
        }
    } else if (e.type < K_ACT_COUNT && track >= 0 && track < K_TRACKS && page >= 0 && page < K_PAGE_COUNT && k_link_sends(e.type) == 2) {
        a->track = (uint8_t)track; a->page = (KPage)page;
        dispatch_shared(a, e);
        a->track = (uint8_t)t0; a->page = (KPage)p0;
        if (e.type == K_ACT_KEY && e.a >= 0 && e.a < 27) { if (e.b) held_key |= 1u << e.a; else held_key &= ~(1u << e.a); }
    }
    link_busy = was; link_remote = rem;
}

uint16_t k_link_crc(const KApp *a)
{
    static uint8_t buf[K_SAVE_BUF];
    const size_t n = k_song_save(a, buf, sizeof buf);
    return n >= 2 ? (uint16_t)(buf[n - 2] | buf[n - 1] << 8) : 0;
}

/* Some pointer paths (a fader dragged, a card slid) set a value themselves and not through an action: a platform wraps such an input
 * in k_link_watch / k_link_watch_end, and what changed on the page in hand goes out as K_ACT_PARAM_SET too */
void k_link_watch(const KApp *a)
{
    int i;
    if (!link_tx) { watch_on = 0; return; }
    watch_track = a->track; watch_page = a->page;
    watch_n = k_page_count(a, (KPage)watch_page);
    if (watch_n > K_MAX_PARAMS) watch_n = K_MAX_PARAMS;
    for (i = 0; i < watch_n; i++) watch_snap[i] = (KVal)k_param_get(a, (KPage)watch_page, i);
    watch_on = 1;
}
void k_link_watch_end(const KApp *a, uint32_t ms)
{
    int i;
    if (!watch_on) return;
    watch_on = 0;
    if (!link_tx || a->track != watch_track || (int)a->page != watch_page) return;
    for (i = 0; i < watch_n; i++) {
        const int v = k_param_get(a, (KPage)watch_page, i);
        if (v != watch_snap[i]) link_tx((KAction){K_ACT_PARAM_SET, watch_track << 16 | watch_page << 8 | i, v, ms}, watch_track, watch_page);
    }
}

/* the Link mark (kreisel_link.h) */
void k_link_mark(KApp *a, int on, uint32_t ms)
{
    on = on != 0;
    if (on == a->link_mark) return;
    a->link_mark = (uint8_t)on;
    a->link_blink_ms = 0;
    k_balloon_show(&a->balloon, on ? K_BALLOON_LINKED : K_BALLOON_UNLINKED, ms);
}
void k_link_mark_resync(KApp *a, uint32_t ms)
{
    if (!a->link_mark) return;
    if ((a->balloon.kind == K_BALLOON_LINKED) && k_balloon_active(&a->balloon, ms)) return;   /* (the first copy, just linked: the balloon says it) */
    a->link_blink_ms = ms ? ms : 1u;
}
int k_link_blinking(const KApp *a, uint32_t now) { return a->link_mark && a->link_blink_ms && now - a->link_blink_ms < K_LINK_BLINK_MS; }
int k_link_mark_shown(const KApp *a, uint32_t now) { return a->link_mark && !(k_link_blinking(a, now) && now - a->link_blink_ms < K_LINK_BLINK_MS / 2u); }
int k_link_quiet(uint32_t quiet_ms) { return quiet_ms > 3000u && k_link_held() > 0; }
