/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
#ifndef KREISEL_LINK_H
#define KREISEL_LINK_H
/* The link between two screens that hold one song: the FM-1 and the web app. Each runs the same core.
 * With a sender set (k_link_set_tx) every action that changes the song is handed on, and what arrives (k_link_apply) is put in
 * without being handed back. Two forms go out:
 *   a value turned: K_ACT_PARAM_SET, absolute (track, page, the page's item, the value), so the other screen may be on any page
 *   an action whose meaning is the song's (PLAY, a scene, a step, a key, the engine, ...): the action itself with the sender's
 *   track and page, which the receiver borrows for that one action and then gives back
 * What only moves a screen (the cursor, the page, a sheet, the track in hand) is not sent. Whatever this misses (a tool's result,
 * a plugin, a timer) the CRC puts right: k_link_crc is the song file's own CRC-16, each side compares it once a second and the
 * one that follows takes the other's song again (the console's songget). With no sender set k_dispatch is k_dispatch_local and
 * nothing here runs. */
#include <stdint.h>
#include "kreisel.h"

/* the sender: the action as it went into this screen (a K_ACT_PARAM_SET, or the action), and the track and page it was given in */
typedef void (*KLinkTx)(KAction e, int track, int page);
void k_link_set_tx(KLinkTx tx);   /* 0: the link is off */
void k_link_drop_notes(int on);   /* 1 (the web page): live notes queued by a shared action (sent or applied) are dropped, the other side plays them */
int k_link_on(void);
/* Live input that is no action: a key's note, a pad's hit (bend and mod, below). The platform sets a sender (k_link_set_ev_tx); the core calls
 * it from k_note_in and k_lane_hit with what was given (the raw note, not the sound's pitch, so the other side maps it as its own keys). The
 * other side puts one in with k_link_event, which REMEMBERS what the link turned on, so that k_link_release_all (the link switched off,
 * the cable pulled, the host silent, any doubt) turns every one of them off: a note cannot be left sounding by the link. */
typedef void (*KLinkEvTx)(int kind, int a, int b, int track);
void k_link_set_ev_tx(KLinkEvTx tx);
/* The other way, to be SHOWN only (the FM-1's keys lit in the web app, 2026-11-22): with a show sender set (the FM-1's console, `link on`)
 * what is played here (a key of the bed as the note it sounds, a pad's lane, a note in, bend, mod) goes out as it is played, also
 * inside an action the link sends (the other side plays that silently); what the link brought in is not sent back. The receiver puts
 * it in with k_link_show, which touches no song and no sound: it only remembers what is lit (k_link_shown_*) until it is let go or
 * k_link_show_clear (unlinked, resynced). Every track's is shown. */
void k_link_set_show_tx(KLinkEvTx tx);
void k_link_show(int kind, int a, int b, int track);
void k_link_show_clear(void);
int k_link_shown_note(int note);   /* 1: lit by the other screen */
int k_link_shown_lane(int lane);
int k_link_shown_bend(void);       /* 0..16383 while off the middle, -1 at rest */
int k_link_shown_mod(void);        /* 1..127, -1 at zero */
void k_link_event(KApp *app, int kind, int a, int b, int track, uint32_t ms);
void k_link_release_all(KApp *app, uint32_t ms);   /* what k_link_event turned on is turned off */
int k_link_held(void);                              /* how many things the link holds on now */
/* an action from the other screen, in its track and page; time the receiver's own. Not sent on. */
void k_link_apply(KApp *app, KAction e, int track, int page, uint32_t ms);
void k_link_watch(const KApp *app);                  /* an input begins: the page's values noted (nothing with the link off) */
void k_link_watch_end(const KApp *app, uint32_t ms);  /* ... ends: a value set without an action goes out as K_ACT_PARAM_SET */
uint16_t k_link_crc(const KApp *app);   /* the CRC-16 a song file made of the app now ends in; 0 when it cannot be made */
int k_link_sends(KActionType t);        /* 0: only moves a screen; 1: a value; 2: an action sent as it is */
/* The mark that says "linked" on the screen that makes the sound (the FM-1): the platform says when its
 * link begins and ends, the core keeps it (KApp.link_mark) and shows the balloon Linked or Unlinked once per change. While linked,
 * the song taken again by the other side (the CRC's resync) blinks the mark once. k_link_quiet: the host silent for quiet_ms with
 * something the link turned on still held: the link ends (3 s). */
void k_link_mark(KApp *app, int on, uint32_t ms);
void k_link_mark_resync(KApp *app, uint32_t ms);
#define K_LINK_BLINK_MS 300u   /* the resync's blink: the mark gone for the first half */
int k_link_mark_shown(const KApp *app, uint32_t now_ms);   /* 1: draw the mark now (linked, and not in the blink's gap) */
int k_link_blinking(const KApp *app, uint32_t now_ms);     /* the blink not over yet: draw again */
int k_link_quiet(uint32_t quiet_ms);
#define K_LINK_PROTO 2   /* the line format (a T A B TRACK PAGE; 2: the e lines, kreisel_link.h's show) and the action numbers; both sides say theirs, and must agree */
#endif
