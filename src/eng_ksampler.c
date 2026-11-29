/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* Kreisel's SAMPLER (shown "Sampler"): one recorded sound across the keys. Linux and macOS only (K_WITH_SAMPLES): the FM-1 has
 * no room for samples, and this file is not in its build. The sound is the track's sample (src/sample/k_smp.h), handed to the
 * audio by k_audio_sync; a song keeps its path, never its frames. It plays from START to END, forward or reversed, once or in a
 * loop (forward, or back and forth from LPST to END), at the key's pitch over ROOT (KEY off: always at ROOT's); then the SVF
 * of RETRO (its three taps), the host's ENV 1 (the amplitude, and to the filter with ENV), LEVEL and VEL as the other engines.
 * Its parameters, on P_E0 .. (k_smp.h KSMP_*, and k_smp_span: where START, END and the loop fall):
 *   SOUND  STRT, END, LOOP (OFF FWD PING), LPST (of START .. END) | SFIN, EFIN (START and END finer), MODE (KEYS SLICE AUTO), SLCS
 *   EDIT   ROOT, TUNE (cents), DIR (FWD REV), KEY | CUT, RES, TYPE (LP BP HP), ENV (ENV 1 -> the filter, the host's) | LEVEL, VEL
 * The voice: its place in the sample as frames << 16 (s[0] the frame, ph[0] the fraction), s[1] s[2] the filter, s[3] the way
 * it goes (+1 / -1), s[4] 1 once it has run out, s[5] s[6] its slice (MODE SLICE / AUTO: START and END of the slice its key took
 * at the note's start), s[7] 1 when it plays a slice. MODE SLICE cuts START .. END in SLCS equal parts, AUTO at the sound's
 * strongest hits (k_slice.h): the keys from ROOT up play them in turn, each once (no loop) at TUNE, DIR still turns it round.
 * Read between its points with a Hermite cubic (k_interp.h); a forward loop crossfades its last ~23 ms into what comes before
 * LPST (KSMP_XF), a one-shot or a slice fades over its last 128 frames (KSMP_TAIL): no click at a seam or an END mid-sound.
 * Integer only, as every engine (the position's step: once a block). */
typedef struct { const int16_t *f; uint32_t n, rate; int ch; const uint32_t *on; const uint16_t *ost; int non; const KSf2 *sf; } ksmp_bind_t;
static ksmp_bind_t ksmp_b[NPART];      /* each part's sample (k_audio_sync sets it, under the platform's lock) */

typedef struct { int64_t s, e, l; int loop, rev; } ksmp_span_t;
static int ksmp_span(const track_t *t, const ksmp_bind_t *b, ksmp_span_t *r)   /* where it plays, in frames */
{
    const int16_t *p = t->p + P_E0;
    if (!b->f || !k_smp_span(b->n, p[KSMP_STRT], p[KSMP_END], p[KSMP_LPST], p[KSMP_SFIN], p[KSMP_EFIN], &r->s, &r->e, &r->l)) return 0;
    r->loop = clamp(p[KSMP_LOOP], 0, 2);
    r->rev = p[KSMP_DIR] != 0;
    return 1;
}

typedef struct { int64_t s, e, b[K_SLICE_MAX + 1]; const int16_t *f; const uint32_t *on; uint32_t len; int want, non, n; } ksmp_cut_t;
static ksmp_cut_t ksmp_cut[NPART];     /* each part's slices as last cut (the audio thread's own) */

/* the slice key `note` plays, in frames (MODE SLICE / AUTO), from the span r */
static void ksmp_slice(const track_t *t, const ksmp_bind_t *b, const ksmp_span_t *r, int note, int64_t *s, int64_t *e)
{
    const int16_t *p = t->p + P_E0;
    const int mode = clamp(p[KSMP_MODE], 0, 2);
    const int want = clamp(p[KSMP_SLCS], 2, K_SLICE_MAX);
    const uint32_t *on = mode == KSMP_AUTO ? b->on : 0;
    ksmp_cut_t *c = &ksmp_cut[t - trk];
    int k;
    if (c->f != b->f || c->len != b->n || c->s != r->s || c->e != r->e || c->want != want || c->on != on || c->non != b->non) {   /* (cut again only when it changed:
                                                                                                    AUTO's pick is the costly part) */
        c->n = k_slice_bounds(r->s, r->e, want, on, b->ost, b->non, c->b);
        c->f = b->f; c->len = b->n; c->s = r->s; c->e = r->e; c->want = want; c->on = on; c->non = b->non;
    }
    k = k_slice_of(note, clamp(p[KSMP_ROOT], 0, 127), c->n);
    *s = c->b[k];
    *e = c->b[k + 1] > c->b[k] + 1 ? c->b[k + 1] : c->b[k] + 2;
}

static void ksmp_note_on(track_t *t, voice_t *v)
{
    ksmp_span_t r;
    const ksmp_bind_t *b = &ksmp_b[t - trk];
    int64_t at;
    v->s[1] = v->s[2] = 0;
    v->s[4] = !ksmp_span(t, b, &r);
    v->s[7] = 0;
    if (v->s[4]) return;
    if (clamp(t->p[P_E0 + KSMP_MODE], 0, 2) != KSMP_KEYS) {   /* a slice: its own START and END, kept for the note */
        int64_t s0, e0;
        ksmp_slice(t, b, &r, v->note, &s0, &e0);
        v->s[5] = (int32_t)s0; v->s[6] = (int32_t)e0; v->s[7] = 1;
        r.s = s0; r.e = e0;
    }
    at = r.rev ? r.e - 1 : r.s;
    v->s[0] = (int32_t)at;
    v->ph[0] = 0;
    v->s[3] = r.rev ? -1 : 1;
}

static inline int32_t ksmp_at(const ksmp_bind_t *b, int64_t i)   /* frame i (mono: a stereo file's two halves) */
{
    if (i < 0) i = 0;
    if (i >= (int64_t)b->n) i = (int64_t)b->n - 1;
    return b->ch == 2 ? ((int32_t)b->f[2 * i] + b->f[2 * i + 1]) >> 1 : b->f[i];
}
/* the sound at P (frames << 16), between its points a Hermite cubic (k_interp.h; a line dulled the top and left images) */
static inline int32_t ksmp_read(const ksmp_bind_t *b, int64_t P)
{
    const int64_t i = P >> 16;
    return k_herm4(ksmp_at(b, i - 1), ksmp_at(b, i), ksmp_at(b, i + 1), ksmp_at(b, i + 2), (int32_t)((P >> 4) & 0xFFF));
}
#define KSMP_XF 1024      /* a forward loop's crossfade, frames at most (~23 ms): its last part blends into what comes before LPST */
#define KSMP_TAIL 128     /* a one-shot's (or a slice's) last frames fade to 0 (~3 ms): its END mid-sound no click */

static void ksmp_render(track_t *t, voice_t *v, int32_t *out, uint32_t n, const vmod_t *m)
{
    const int16_t *p = t->p + P_E0;
    const ksmp_bind_t *b = &ksmp_b[t - trk];
    ksmp_span_t r;
    const int32_t root16 = clamp(p[KSMP_ROOT], 0, 127) * 16, tune = clamp(p[KSMP_TUNE], -99, 99), res = clamp(p[KSMP_RES], 0, 127);
    const uint32_t ft = (uint32_t)clamp(p[KSMP_TYPE], 0, 2);
    const int32_t fk = 8192 - res * 7600 / 127, lev = clamp(p[KSMP_LEVEL], 0, 127) * 258, vs = clamp(p[KSMP_VEL], 0, 127);
    const int32_t cut = (clamp(p[KSMP_CUT], 0, 127) << 8) + m->cutoff;
    const int32_t velc = v->vel ? (int32_t)((((127 - vs) * 127 + vs * (int32_t)v->vel) << 12) / (127 * (int32_t)v->vel)) : 4096;
    int64_t P, step, E16, L16, S16, XF16;
    int32_t ic1 = v->s[1], ic2 = v->s[2], dir = v->s[3] < 0 ? -1 : 1;
    uint32_t i, inc, inc0;
    tsvf_t flt;
    if (v->s[4] || !ksmp_span(t, b, &r)) { v->s[4] = 1; return; }
    if (v->s[7]) {   /* a slice: once, its own span, at ROOT's pitch (KEY's off, so to speak) */
        r.s = v->s[5]; r.e = v->s[6] <= (int32_t)b->n ? v->s[6] : (int32_t)b->n;
        if (r.e <= r.s + 1) { v->s[4] = 1; return; }
        r.l = r.s; r.loop = 0;
    }
    {   /* the step a sample, frames << 16: the note over ROOT (KEY off: ROOT's own, the host's bends and glides kept), its rate */
        const int32_t p16 = p[KSMP_KEY] && !v->s[7] ? m->pitch16 : m->pitch16 - (int32_t)v->note * 16 + root16;
        inc = cents_inc(p16, tune, 0);
        if (m->fine) inc += (uint32_t)((int32_t)(inc >> 12) * m->fine);
        inc0 = pitch_inc((uint32_t)root16);
        step = (int64_t)((((uint64_t)inc << 16) / (inc0 ? inc0 : 1u)) * b->rate / FS);
        if (step > (32 << 16)) step = 32 << 16;   /* (five octaves over the file's own: enough) */
    }
    tsvf_coef(&flt, cut, res);
    P = ((int64_t)v->s[0] << 16) | (int64_t)(v->ph[0] & 0xFFFFu);
    S16 = r.s << 16; E16 = r.e << 16; L16 = (r.loop ? r.l : r.s) << 16;
    {   /* the loop's crossfade: X frames before END blend into the X before LPST (reversed: X after LPST into the X after END), as
         * long as there is room */
        int64_t x = (E16 - L16) >> 17;
        const int64_t room = dir > 0 ? L16 >> 16 : (int64_t)b->n - (E16 >> 16);
        if (x > room) x = room;
        if (x > KSMP_XF) x = KSMP_XF;
        XF16 = r.loop == 1 && x >= 16 ? x << 16 : 0;
    }
    for (i = 0; i < n; i++) {
        int32_t s = ksmp_read(b, P);
        if (XF16 && dir > 0 && P > E16 - XF16 && P < E16) {   /* (in the crossfade: towards what plays after the turn) */
            const int32_t w = (int32_t)((P - (E16 - XF16)) / (XF16 >> 15));   /* Q15 */
            s += (int32_t)(((int64_t)(ksmp_read(b, P - (E16 - L16)) - s) * w) >> 15);
        } else if (XF16 && dir < 0 && P >= L16 && P < L16 + XF16) {
            const int32_t w = (int32_t)((L16 + XF16 - P) / (XF16 >> 15));
            s += (int32_t)(((int64_t)(ksmp_read(b, P + (E16 - L16)) - s) * w) >> 15);
        }
        if (!r.loop) {   /* a one-shot's last frames: down to 0 at its end (forward END, reversed START) */
            const int64_t left = dir > 0 ? (E16 - P) >> 16 : (P - S16) >> 16;
            if (left < KSMP_TAIL) s = (int32_t)(s * (left < 0 ? 0 : left) / KSMP_TAIL);
        }
        s = kanalog_tap(&flt, fk, mulq15(s, lev), &ic1, &ic2, ft);
        if (velc != 4096) s = vel_mul(s, velc);
        out[i] += voice_amp(s, m, i);
        P += dir * step;
        if (dir > 0 && P >= E16) {   /* the end: round again, back, or out */
            if (r.loop == 1) { while (P >= E16) P -= E16 - L16; }
            else if (r.loop == 2) { P = 2 * E16 - P - 1; dir = -1; if (P < L16) P = L16; }
            else { v->s[4] = 1; break; }
        } else if (dir < 0 && P < L16) {   /* the start (reversed, or a loop's way back) */
            if (r.loop == 2) { P = 2 * L16 - P; dir = 1; if (P >= E16) P = E16 - 1; }
            else if (r.loop == 1) { while (P < L16) P += E16 - L16; }
            else { v->s[4] = 1; break; }
        }
        if (P < S16 && dir < 0 && !r.loop) { v->s[4] = 1; break; }
    }
    v->s[0] = (int32_t)(P >> 16);
    v->ph[0] = (uint32_t)(P & 0xFFFF);
    v->s[1] = ic1; v->s[2] = ic2; v->s[3] = dir;
}

static const engine_t ENG_KSAMPLER = {
    .name = "Sampler",
    .page_title = {"PLAY", "PITCH"},
    .note_on = ksmp_note_on,
    .render = ksmp_render,
    .sampled = 1,
};
