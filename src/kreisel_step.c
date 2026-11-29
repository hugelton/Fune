/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* A step's own data: its locks (a value of the track for that step alone), its timing (a nudge in
 * twelfths of a step, a ratchet), a drum hit's strength, and the one gesture that edits them: a step held, the knobs turned.
 * Everything here is a core command: the FM-1's keys, a cursor's OK held, a test, reach the same functions. */
#include "kreisel.h"
#include <string.h>

/* a pool full: said, not silent (K8's shake, a drawn lock) */
static void refused(KApp *a) { k_balloon_show(&a->balloon, K_BALLOON_LOCKS_FULL, a->clock_ms); a->balloon.in_ms = a->clock_ms; }
static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static int sgn(int d) { return (d > 0) - (d < 0); }
static int ok_step(int t, int at, int lane) { return (unsigned)t < K_TRACKS && (unsigned)(at >> 4) < 4 && (unsigned)lane < K_LANES; }
static int lane_of(const KApp *a, int t, int lane) { return k_is_drum(a, t) ? lane & (K_LANES - 1) : 0; }

/* ---------------------------------------------------------------- what sounds --- */
int k_step_sounds(const KApp *a, int t, int at, int lane)
{
    int i;
    if (!ok_step(t, at, lane)) return 0;
    if (k_is_drum(a, t)) return (k_lanes(a, t, at >> 4)[lane] >> (at & 15)) & 1;
    for (i = 0; i < K_ROLL_NOTES; i++) if (a->roll[t][i].len && a->roll[t][i].at == at) return 1;
    return 0;
}

/* ---------------------------------------------------------------- locks --- */
int k_lock_find(const KApp *a, int t, int at, int lane, int k)
{
    int i;
    for (i = 0; i < a->n_locks; i++) {
        const KLock *l = &a->locks[i];
        if (l->track == t && l->at == at && l->lane == lane && l->k == k) return i;
    }
    return -1;
}
static void lock_drop(KApp *a, int i) { a->locks[i] = a->locks[--a->n_locks]; a->lock_gen++; }
int k_lock_set(KApp *a, int t, int at, int lane, int k, int v)
{
    int i;
    if (!ok_step(t, at, lane) || (unsigned)k >= K_LOCK_KS) return 0;
    lane = lane_of(a, t, lane);
    i = k_lock_find(a, t, at, lane, k);
    if (i >= 0) {
        if (a->locks[i].v == v) return 0;
        a->locks[i].v = (int16_t)v; a->lock_gen++;
        return 1;
    }
    if (a->n_locks >= K_LOCKS) k_locks_prune(a);   /* (full: the locks of steps that no longer sound give their places first) */
    if (a->n_locks >= K_LOCKS) { refused(a); return 0; }   /* still full: refused, nothing taken back (the count left says 0) */
    a->locks[a->n_locks++] = (KLock){(uint8_t)t, (uint8_t)at, (uint8_t)lane, (uint8_t)k, (int16_t)v};
    a->lock_gen++;
    return 1;
}
int k_lock_clear(KApp *a, int t, int at, int lane, int k)
{
    int i, n = 0;
    if (!ok_step(t, at, lane)) return 0;
    lane = lane_of(a, t, lane);
    for (i = a->n_locks - 1; i >= 0; i--) {
        const KLock *l = &a->locks[i];
        if (l->track == t && l->at == at && l->lane == lane && (k < 0 || l->k == k)) { lock_drop(a, i); n++; }
    }
    return n > 0;
}
int k_locks_at(const KApp *a, int t, int at, int lane)
{
    int i, n = 0;
    if (!ok_step(t, at, lane)) return 0;
    lane = lane_of(a, t, lane);
    for (i = 0; i < a->n_locks; i++) n += a->locks[i].track == t && a->locks[i].at == at && a->locks[i].lane == lane;
    return n;
}
int k_locks_free(const KApp *a) { return K_LOCKS - a->n_locks; }
int k_hitx_free(const KApp *a) { return K_HITX - a->n_hitx; }

/* ---------------------------------------------------------------- timing --- */
static int hitx_find(const KApp *a, int t, int at, int lane)
{
    int i;
    for (i = 0; i < a->n_hitx; i++) if (a->hitx[i].track == t && a->hitx[i].at == at && a->hitx[i].lane == lane) return i;
    return -1;
}
int k_step_fx(const KApp *a, int t, int at, int lane)
{
    int i;
    if (!ok_step(t, at, lane)) return 0;
    if (k_is_drum(a, t)) { i = hitx_find(a, t, at, lane); return i < 0 ? 0 : a->hitx[i].fx; }
    for (i = 0; i < K_ROLL_NOTES; i++) if (a->roll[t][i].len && a->roll[t][i].at == at) return a->roll[t][i].fx;
    return 0;
}
int k_step_fx_set(KApp *a, int t, int at, int lane, int fx)
{
    int i, n = 0;
    if (!ok_step(t, at, lane) || !k_step_sounds(a, t, at, lane)) return 0;
    fx &= 0x3F;
    if (!k_is_drum(a, t)) {
        for (i = 0; i < K_ROLL_NOTES; i++) if (a->roll[t][i].len && a->roll[t][i].at == at && a->roll[t][i].fx != fx) { a->roll[t][i].fx = (uint8_t)fx; n++; }
        return n > 0;
    }
    i = hitx_find(a, t, at, lane);
    if (i >= 0) {
        if (a->hitx[i].fx == fx) return 0;
        if (!fx) a->hitx[i] = a->hitx[--a->n_hitx];   /* (on time, one hit: not kept) */
        else a->hitx[i].fx = (uint8_t)fx;
        return 1;
    }
    if (!fx) return 0;
    if (a->n_hitx >= K_HITX) k_locks_prune(a);
    if (a->n_hitx >= K_HITX) { refused(a); return 0; }
    a->hitx[a->n_hitx++] = (KHitX){(uint8_t)t, (uint8_t)at, (uint8_t)lane, (uint8_t)fx};
    return 1;
}

/* ---------------------------------------------------------------- strength --- */
int k_lane_strength(const KApp *a, int t, int p, int lane, int s)
{
    if ((unsigned)t >= K_TRACKS || (unsigned)p >= 4 || (unsigned)lane >= K_LANES || (unsigned)s >= K_STEPS) return 1;
    return (a->lane_lv[t][p][lane][0] >> s & 1) ? 0 : (a->lane_lv[t][p][lane][1] >> s & 1) ? 2 : 1;
}
int k_lane_strength_set(KApp *a, int t, int p, int lane, int s, int v)
{
    uint16_t *w;
    uint16_t m;
    if ((unsigned)t >= K_TRACKS || (unsigned)p >= 4 || (unsigned)lane >= K_LANES || (unsigned)s >= K_STEPS) return 0;
    v = clampi(v, 0, 2);
    if (k_lane_strength(a, t, p, lane, s) == v) return 0;
    w = a->lane_lv[t][p][lane]; m = (uint16_t)(1u << s);
    w[0] = (uint16_t)(v == 0 ? w[0] | m : w[0] & ~m);
    w[1] = (uint16_t)(v == 2 ? w[1] | m : w[1] & ~m);
    return 1;
}

/* ---------------------------------------------------------------- a step's data as a whole --- */
void k_step_forget(KApp *a, int t, int at, int lane)
{
    int i;
    if (!ok_step(t, at, lane)) return;
    lane = lane_of(a, t, lane);
    k_lock_clear(a, t, at, lane, -1);
    if ((i = hitx_find(a, t, at, lane)) >= 0) a->hitx[i] = a->hitx[--a->n_hitx];
    if (k_is_drum(a, t)) k_lane_strength_set(a, t, at >> 4, lane, at & 15, 1);
}
void k_locks_prune(KApp *a)
{
    int i;
    for (i = a->n_locks - 1; i >= 0; i--) {
        const KLock *l = &a->locks[i];
        if (!k_track_missing(a, l->track) && !k_step_sounds(a, l->track, l->at, l->lane)) lock_drop(a, i);
    }
    for (i = a->n_hitx - 1; i >= 0; i--) {
        const KHitX *h = &a->hitx[i];
        if (!k_track_missing(a, h->track) && !k_step_sounds(a, h->track, h->at, h->lane)) a->hitx[i] = a->hitx[--a->n_hitx];
    }
}
int k_step_copy(KApp *a, int t, int from, int to)
{
    const int p = (unsigned)t < K_TRACKS ? a->pattern[t] & 3 : 0;
    const int af = p << 4 | (from & 15), ao = p << 4 | (to & 15);
    const int drum = k_is_drum(a, t);
    const int lane = drum ? a->cur_lane[t] & (K_LANES - 1) : 0;
    int i, ok = 1;
    if ((unsigned)t >= K_TRACKS || (unsigned)from >= K_STEPS || (unsigned)to >= K_STEPS || from == to) return 0;
    k_step_forget(a, t, ao, lane);
    if (drum) {
        k_lane_step_set(a, t, lane, to, (k_lanes(a, t, p)[lane] >> from) & 1);
        k_lane_strength_set(a, t, p, lane, to, k_lane_strength(a, t, p, lane, from));
        if (k_step_sounds(a, t, ao, lane)) ok &= k_step_fx_set(a, t, ao, lane, k_step_fx(a, t, af, lane)) || !k_step_fx(a, t, af, lane);
    } else {
        k_roll_clear(a, t, p, to);
        for (i = 0; i < K_ROLL_NOTES; i++) {
            const KNote n = a->roll[t][i];
            if (n.len && n.at == af) {
                const int s = k_roll_add(a, t, p, to, n.note, n.len, n.vel);
                if (s < 0) ok = 0; else a->roll[t][s].fx = n.fx;
            }
        }
    }
    {   /* the locks: the source's again at the target (a full pool: as many as there is room for, and 0 said) */
        const int n0 = a->n_locks;
        for (i = 0; i < n0; i++) {
            const KLock l = a->locks[i];
            if (l.track == t && l.at == af && l.lane == lane) ok &= k_lock_set(a, t, ao, lane, l.k, l.v);
        }
    }
    {   /* the condition (the step's, every lane's) */
        const uint64_t m = (uint64_t)15u << (4 * to), c = (a->chance[t][p] >> (4 * from) & 15u) << (4 * to);
        a->chance[t][p] = (a->chance[t][p] & ~m) | c;
    }
    return ok;
}

/* ---------------------------------------------------------------- the held step --- */
/* the DRUM engine's first ten values: the lane in hand's (kreisel_param.c eng_slot's DRUM_LANE) */
static const uint8_t DRUM_LANE[10] = {0, 4, K_LANE_PAN, 1, 2, 3, K_LANE_ENV + 3, K_LANE_ENV, K_LANE_ENV + 1, K_LANE_ENV + 2};
static int hold_page(const KApp *a) { return a->page == K_PAGE_STEP || a->page == K_PAGE_DRUM; }
int k_hold_cards(const KApp *a) { return k_params_visible(a); }
/* card c's item on the lock row: its page and index; 0 none */
static int row_item(const KApp *a, int c, KPage *pg, int *i)
{
    if (c < 0 || c >= k_hold_cards(a)) return 0;
    if (a->lock_page == K_PAGE_MIXER) { if (c > 1) return 0; *pg = K_PAGE_MIXER; *i = c; return 1; }
    *pg = a->lock_page == K_PAGE_EDIT ? K_PAGE_EDIT : K_PAGE_SOUND;
    *i = a->lock_win + c;
    return 1;
}
int k_hold_lock_k(const KApp *a, int c)
{
    const int t = a->track;
    const KEngine *e = k_engine_at(a->sound[t]);
    KPage pg;
    int i, k;
    if (k_is_drum(a, t) && c == 0) return -2;   /* a drum track's K1: the hit's strength */
    if (!row_item(a, c, &pg, &i) || k_track_missing(a, t)) return -1;
    if (pg == K_PAGE_MIXER) return i == 0 ? K_LOCK_LEVEL : K_LOCK_PAN;
    k = pg == K_PAGE_EDIT ? e->page2 + i : i;
    if (pg == K_PAGE_SOUND && k >= e->page2) return -1;   /* (SOUND past its half: EDIT's) */
    if (k < 0 || k >= e->nparams || k >= K_ENGINE_PARAMS || e->edit[k].fmt == KF_LINK_FENV) return -1;   /* (the host's ENV amount: not a step's) */
    return k;
}
/* the track's own value of lock k on lane `lane` (what a step without the lock plays) */
static int lock_base(const KApp *a, int t, int lane, int k)
{
    const KEngine *e = k_engine_at(a->sound[t]);
    if (k == K_LOCK_LEVEL) return a->params[t][K_PAGE_MIXER][0];
    if (k == K_LOCK_PAN) return a->params[t][K_PAGE_MIXER][1];
    if (k < 10 && e->uid == K_UID('D', 'R', 'U', 'M')) return a->lane_p[t][lane & (K_LANES - 1)][DRUM_LANE[k]];
    return k_lane_val(a, t, lane, k);
}
static KParamRef lock_ref(const KApp *a, int c)
{
    KPage pg = K_PAGE_SOUND;
    int i = 0;
    row_item(a, c, &pg, &i);
    return k_param_ref(a, pg, i);
}
static int hold_at(const KApp *a) { return (a->pattern[a->track] & 3) << 4 | (a->hold_step & 15); }
int k_hold_card(const KApp *a, int c, KParamRef *ref, int *locked, int *value, int *base)
{
    const int t = a->track, k = k_hold_lock_k(a, c), lane = a->cur_lane[t] & (K_LANES - 1);
    int i;
    if (a->hold_step < 0 || k == -1) return 0;
    if (ref) *ref = lock_ref(a, c);
    if (k == -2) {
        const int v = k_lane_strength(a, t, a->pattern[t] & 3, lane, a->hold_step);
        if (locked) *locked = v != 1;
        if (value) *value = v;
        if (base) *base = 1;
        return 1;
    }
    i = k_lock_find(a, t, hold_at(a), lane_of(a, t, lane), k);
    if (base) *base = lock_base(a, t, lane, k);
    if (locked) *locked = i >= 0;
    if (value) *value = i >= 0 ? a->locks[i].v : lock_base(a, t, lane, k);
    return 1;
}
void k_hold(KApp *a, int s)
{
    const int t = a->track;
    if (s >= 0) {
        if (!hold_page(a) || s >= K_STEPS) return;
        a->hold_step = (int8_t)s; a->hold_used = 0; a->hold_copied = 0;
        a->hold_lane = (uint8_t)(a->cur_lane[t] & (K_LANES - 1));
        a->hold_to = (int8_t)s; a->hold_row = 0;
        a->cur[t] = (KVal)s;   /* (the step in hand: PROB's card, the tools, after it is let go) */
        return;
    }
    if (a->hold_step < 0) return;
    s = a->hold_step;
    a->hold_step = -1; a->hold_grab = 0; a->hold_to = -1;
    if (a->hold_used || !hold_page(a)) return;   /* (turned, or copied: it stays as it is) */
    if (k_is_drum(a, t)) k_lane_step_toggle(a, t, a->cur_lane[t], s);
    else k_dispatch(a, (KAction){K_ACT_STEP_TOGGLE, s, 0, a->clock_ms});
}
int k_hold_turn(KApp *a, int c, int d)
{
    const int t = a->track, k = k_hold_lock_k(a, c), lane = a->cur_lane[t] & (K_LANES - 1);
    KParamProps p;
    KParamRef r;
    int v, at;
    if (a->hold_step < 0 || !d) return 0;
    a->hold_used = 1;
    at = hold_at(a);
    if (k == -2) {   /* the strength: weak, normal, strong (a step on) */
        if (!k_step_sounds(a, t, at, lane)) return 0;
        return k_lane_strength_set(a, t, at >> 4, lane, at & 15, k_lane_strength(a, t, at >> 4, lane, at & 15) + sgn(d));
    }
    if (k < 0 || !k_step_sounds(a, t, at, lane)) return 0;   /* (a step with nothing to play: no lock) */
    r = lock_ref(a, c);
    if (k < K_LOCK_LEVEL) { r.id = (uint8_t)(K_P_ENG + k); r.idx = (uint8_t)k; }
    if (!k_param_props(a, r, &p) || p.hi <= p.lo) return 0;
    if (!(p.flags & K_PF_COARSE) && (p.d.fmt == KF_ENUM || p.d.fmt == KF_MNOTE || p.hi - p.lo <= 60)) d = sgn(d);   /* (as k_ref_turn: few values, one a detent) */
    {
        const int i = k_lock_find(a, t, at, lane_of(a, t, lane), k);
        v = i >= 0 ? a->locks[i].v : lock_base(a, t, lane, k);
    }
    v = p.d.fmt == KF_ONOFF && p.hi - p.lo > 1 ? (d > 0 ? p.hi : p.lo) : clampi(v + d, p.lo, p.hi);
    return k_lock_set(a, t, at, lane, k, v);
}
int k_hold_reset(KApp *a, int c)
{
    const int t = a->track, k = k_hold_lock_k(a, c), lane = a->cur_lane[t] & (K_LANES - 1);
    if (a->hold_step < 0) return 0;
    a->hold_used = 1;
    if (k == -2) return k_lane_strength_set(a, t, a->pattern[t] & 3, lane, a->hold_step, 1);
    return k >= 0 && k_lock_clear(a, t, hold_at(a), lane, k);
}
int k_hold_nudge(KApp *a, int d)
{
    const int t = a->track, lane = a->cur_lane[t] & (K_LANES - 1), at = a->hold_step >= 0 ? hold_at(a) : 0;
    int fx;
    if (a->hold_step < 0 || !d) return 0;
    a->hold_used = 1;
    fx = k_step_fx(a, t, at, lane);
    return k_step_fx_set(a, t, at, lane, K_FX_MAKE(clampi(K_FX_NUDGE(fx) + d, K_NUDGE_MIN, K_NUDGE_MAX), K_FX_RATCHET(fx)));
}
int k_hold_ratchet(KApp *a, int d)
{
    const int t = a->track, lane = a->cur_lane[t] & (K_LANES - 1), at = a->hold_step >= 0 ? hold_at(a) : 0;
    int fx;
    if (a->hold_step < 0 || !d) return 0;
    a->hold_used = 1;
    fx = k_step_fx(a, t, at, lane);
    return k_step_fx_set(a, t, at, lane, K_FX_MAKE(K_FX_NUDGE(fx), clampi(K_FX_RATCHET(fx) + sgn(d), 1, 4)));
}
int k_hold_copy(KApp *a, int to)
{
    if (a->hold_step < 0 || to == a->hold_step) return 0;
    a->hold_used = 1;
    return k_step_copy(a, a->track, a->hold_step, to);
}

/* ---------------------------------------------------------------- conditions --- */
int k_cond_pass(int c, unsigned pass)
{
    switch (c) {
    case K_COND_1_2: return (pass & 1u) == 0;
    case K_COND_2_2: return (pass & 1u) == 1;
    case K_COND_1_4: case K_COND_2_4: case K_COND_3_4: case K_COND_4_4: return (int)(pass & 3u) == c - K_COND_1_4;
    case K_COND_FIRST: return pass == 0;
    case K_COND_NOT_FIRST: return pass != 0;
    case K_COND_FILL: return 0;   /* (Fill: the sound says, while Live FX's Fill plays: kreisel_audio.c) */
    case K_COND_NOT_FILL: return 1;
    default: return 1;   /* (always, the chances: their own dice) */
    }
}
