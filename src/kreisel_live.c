/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* Live FX, the keys and the knobs (kreisel_live.h). The sound plays it (kreisel_audio.c, k_audio_sync
 * hands it over): here only which effects play, how deep, at what rate, on which tracks. Never saved. */
#include "kreisel.h"
#include <string.h>

static const char *const NAME[LFX_COUNT] = {"Low", "High", "Swp", "Rpt", "Roll", "Stop", "Gate", "Crsh",
                                             "Thrw", "Echo", "Drop", "Kick", "Half", "Fill", "Wide", "Duck"};
const char *k_live_name(int k) { return k >= 0 && k < LFX_COUNT ? NAME[k] : ""; }
static int lclamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static void newest_put(KLive *l, int k, uint32_t ms)   /* effect k begun: the newest */
{
    if (!(l->on >> k & 1)) l->on_ms[k] = ms;
    if (l->newest[0] == k) return;
    l->newest[1] = l->newest[0] == k ? l->newest[1] : l->newest[0];
    l->newest[0] = (int8_t)k;
}
static void refresh(KLive *l)   /* what plays; the newest that stopped give way to the ones before */
{
    int i;
    l->on = (uint16_t)(l->keys | l->locked);
    for (i = 0; i < 2; i++) if (l->newest[i] >= 0 && !(l->on >> l->newest[i] & 1)) l->newest[i] = -1;
    if (l->newest[0] < 0 && l->newest[1] >= 0) { l->newest[0] = l->newest[1]; l->newest[1] = -1; }
    if (l->newest[1] < 0) {   /* (another still playing: second) */
        for (i = 0; i < LFX_COUNT; i++) if ((l->on >> i & 1) && i != l->newest[0]) { if (l->newest[0] < 0) l->newest[0] = (int8_t)i; else { l->newest[1] = (int8_t)i; break; } }
    }
}
void k_live_init(KApp *a)
{
    KLive *l = &a->live;
    const uint8_t page = l->page;
    memset(l, 0, sizeof *l);
    l->page = page;
    memset(l->color, 50, sizeof l->color);
    memset(l->mix, 100, sizeof l->mix);
    memset(l->depth, 80, sizeof l->depth);
    l->rate = LFX_R16; l->newest[0] = l->newest[1] = -1;
}
int k_live_key(KApp *a, int id, int down, int vel, uint32_t ms)
{
    KLive *l = &a->live;
    if (id < 0 || id > 26) return 0;
    if (!down) {   /* a release: ours when it went down as one (FX held then) */
        if (!(l->kdown >> id & 1)) return 0;
        l->kdown &= ~(1u << id);
        if (id < LFX_COUNT) { l->keys &= (uint16_t)~(1u << id); refresh(l); }
        return 1;
    }
    l->kdown |= 1u << id;
    l->used = 1;
    if (id >= LFX_KEY_RATE0) {   /* a black key: the rate, then the tracks */
        const int b = id - LFX_KEY_RATE0;
        if (b < LFX_RATES) l->rate = (int8_t)b;
        else if (b - LFX_RATES < LFX_TARGETS) l->target = (int8_t)(b - LFX_RATES);
        return 1;
    }
    if (l->locked >> id & 1) {   /* locked: once more and it is off (this press holds nothing) */
        l->locked &= (uint16_t)~(1u << id);
        l->kdown &= ~(1u << id);
        l->tap_ms[id] = 0;
        refresh(l);
        return 1;
    }
    if (l->tap_ms[id] && (uint32_t)(ms - l->tap_ms[id]) < LFX_LOCK_MS) { l->locked |= (uint16_t)(1u << id); l->tap_ms[id] = 0; }   /* twice: locked */
    else l->tap_ms[id] = ms ? ms : 1;
    l->depth[id] = (uint8_t)lclamp((vel > 0 ? vel : 100) * 100 / 127, 1, 100);
    l->keys |= (uint16_t)(1u << id);
    newest_put(l, id, ms);
    refresh(l);
    return 1;
}
int k_live_knob(KApp *a, int k, int d)
{
    KLive *l = &a->live;
    const int e = l->newest[0];
    l->used = 1;
    if (k == 1) {   /* K2: the rate, a step each few detents */
        l->kacc[1] = (int16_t)(l->kacc[1] + d);
        while (l->kacc[1] >= 4) { l->kacc[1] -= 4; if (l->rate < LFX_RATES - 1) l->rate++; }
        while (l->kacc[1] <= -4) { l->kacc[1] += 4; if (l->rate > 0) l->rate--; }
        return 1;
    }
    if (e < 0 || k < 0 || k > 3) return 1;
    if (k == 0) l->depth[e] = (uint8_t)lclamp(l->depth[e] + d, 1, 100);
    else if (k == 2) l->color[e] = (uint8_t)lclamp(l->color[e] + d, 0, 100);
    else l->mix[e] = (uint8_t)lclamp(l->mix[e] + d, 0, 100);
    return 1;
}
void k_live_fx_up(KApp *a)
{
    KLive *l = &a->live;
    l->keys = 0;   /* (the effects' keys still down: they stop too; their releases are still ours) */
    l->used = 0;
    refresh(l);
}
void k_live_set(KApp *a, int k, int on, int depth, int rate)
{
    KLive *l = &a->live;
    if (k < 0 || k >= LFX_COUNT) return;
    if (on) { l->keys |= (uint16_t)(1u << k); l->depth[k] = (uint8_t)lclamp(depth, 1, 100); if (rate >= 0 && rate < LFX_RATES) l->rate = (int8_t)rate; newest_put(l, k, a->clock_ms); }
    else l->keys &= (uint16_t)~(1u << k);
    refresh(l);
}
void k_live_lock(KApp *a, int k)
{
    KLive *l = &a->live;
    if (k < 0 || k >= LFX_COUNT) return;
    l->locked ^= (uint16_t)(1u << k);
    if (l->locked >> k & 1) newest_put(l, k, a->clock_ms);
    refresh(l);
}
void k_live_target(KApp *a, int t) { if (t >= 0 && t < LFX_TARGETS) a->live.target = (int8_t)t; }
int k_live_led(const KApp *a, int id, uint32_t ms)
{
    const KLive *l = &a->live;
    if (id < 0 || id > 26) return 0;
    if (id >= LFX_KEY_RATE0) {
        const int b = id - LFX_KEY_RATE0;
        return b < LFX_RATES ? l->rate == b : b - LFX_RATES < LFX_TARGETS && l->target == b - LFX_RATES;
    }
    if (l->keys >> id & 1) return 1;
    if (l->locked >> id & 1) return (ms / 250u) & 1u ? 0 : 1;   /* (locked: blinking) */
    return 0;
}
uint16_t k_live_tracks(const KApp *a)
{
    const int g = a->live.target;
    uint16_t m = 0;
    int t;
    for (t = 0; t < K_TRACKS; t++)
        if (g == LFX_T_ALL || (g >= LFX_T1 && g <= LFX_T4 && t == g - LFX_T1) || (g == LFX_T_NODRUM && !k_is_drum(a, t))) m |= (uint16_t)(1u << t);
    return m;
}
