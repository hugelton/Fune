/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* Kreisel's FORMANT (shown "Formant"): a sung vowel. built in on every device, the FM-1 too (2026-11-21; it began as the desktop's). A glottal source (a falling saw, polyBLEP, softened by TONE, breath noise mixed by BRTH) through three formant band-passes
 * (Chamberlin state-variable filters, in parallel, each at unity gain at its centre) whose centres, widths and levels come from
 * a tenor's five vowels A E I O U, VOWL morphing across them; SHFT moves all three (a smaller or a larger throat), RES narrows or
 * widens them. Each note can glide from VOWL to VOW2 over MOVE (0: it stays at VOWL), so a note says "ai" or "wa". The host's
 * SHAPE modulation (LFO, ENV) moves the vowel too (its FLT is not read: K_NOMOD_FILTER). VIB and VRAT: the voice's own vibrato.
 * The LFO page offers its own targets (K_LFO_OWN, a bipolar depth each, all at once): Vowel (the host's shape modulation), Pitch and
 * Level (the host's), and Shift, Res, Breath, Tone, which the host passes as the values after the engine's own (KFMT_L_*).
 * Its parameters, on P_E0 .. (k_smp.h KFMT_*):
 *   SOUND  VOWL, SHFT (st), RES, BRTH | TONE, VIB, VRAT, LEVEL
 *   EDIT   VOW2, MOVE, VEL, FADE (the host reads FADE: the attack and the release of the voice's envelope, K_NO_AMP_PAGE; the engine does not)
 * The voice: ph[0] the glottis, ph[1] the vibrato, ph[2] the TONE filter's state; s[0..5] the three filters (low, band), s[6] the
 * noise (xorshift), s[7] the glide (0 .. 65535). The screen reads where the vowel is (k_audio_formant_state). Integer only. */
enum { KFMT_A, KFMT_E, KFMT_I, KFMT_O, KFMT_U, KFMT_NV };
static const int16_t KFMT_F[KFMT_NV][3] = {{650, 1080, 2650}, {400, 1700, 2600}, {290, 1870, 2800}, {400, 800, 2600}, {350, 600, 2700}};
static const int16_t KFMT_BW[KFMT_NV][3] = {{80, 90, 120}, {70, 80, 100}, {40, 90, 100}, {70, 80, 100}, {40, 60, 100}};
static const int16_t KFMT_G[KFMT_NV][3] = {{32767, 16422, 14636}, {32767, 6538, 8231}, {32767, 5827, 4125}, {32767, 10362, 8231},
                                           {32767, 3277, 4628}};   /* (0, -6, -7 dB ... as Q15) */

_Static_assert(KFMT_NPARAMS == 12 && KFMT_NPARAMS <= K_ENGINE_PARAMS, "the Formant's values (k_formant.h)");
static KFormantState kfmt_ui[NPART];   /* where the last voice rendered is (the screen's picture) */

/* the three formants at vowel position pos (0 .. 127 << 8), shifted by sh16 (1/16 semitones): centres (Hz), widths, levels */
static void kfmt_at(int32_t pos, int32_t sh16, int32_t *f, int32_t *bw, int32_t *g)
{
    const int32_t tq = kfmt_div127(clamp(pos, 0, 127 << 8) * 64);   /* (pos * 4 * 4096 / (127 << 8)) */
    int32_t i = tq >> 12, fr = tq & 4095, k;
    const uint32_t r0 = pitch_inc(1024), r1 = pitch_inc((uint32_t)clamp(1024 + sh16, 0, 2047));
    if (i >= KFMT_NV - 1) { i = KFMT_NV - 2; fr = 4096; }
    for (k = 0; k < 3; k++) {
        const int32_t a = KFMT_F[i][k] + (((KFMT_F[i + 1][k] - KFMT_F[i][k]) * fr) >> 12);
        f[k] = clamp((int32_t)((int64_t)k_umul((uint32_t)a, r1) / (r0 ? r0 : 1)), 80, FS / 5);
        bw[k] = KFMT_BW[i][k] + (((KFMT_BW[i + 1][k] - KFMT_BW[i][k]) * fr) >> 12);
        g[k] = KFMT_G[i][k] + (((KFMT_G[i + 1][k] - KFMT_G[i][k]) * fr) >> 12);
    }
}

static void kfmt_note_on(track_t *t, voice_t *v)
{
    int k;
    for (k = 0; k < 6; k++) v->s[k] = 0;
    v->s[6] = (int32_t)(0x9E3779B9u ^ ((uint32_t)v->note * 2654435761u) ^ (uint32_t)v->age);
    v->s[7] = 0;
    v->ph[0] = 0; v->ph[1] = 0x40000000u; v->ph[2] = 0;
    (void)t;
}

/* x * 2^31 / FS and x * 2^32 / (100 FS) as 32-bit sums (x < 2^14 and x < 1024): the quotient of the constant plus the remainder's share */
#define KFMT_PH_Q ((uint32_t)((1ull << 31) / FS))
#define KFMT_PH_R ((uint32_t)((1ull << 31) % FS))
#define KFMT_VR_D (100u * FS)
#define KFMT_VR_Q ((uint32_t)((1ull << 32) / KFMT_VR_D))
#define KFMT_VR_R ((uint32_t)((1ull << 32) % KFMT_VR_D))

#ifdef K_FORMANT_REF64   /* the filters as they were, in 64-bit products (the FM-1's cost reference, tests/formant_golden_test.c) */
#define KFMT_Q15(a, b) ((int32_t)(k_smul((int32_t)(a), (b)) >> 15))
#define KFMT_OUT(bp0, bp1, bp2, q, g) ((int32_t)((((k_smul(bp0, q[0]) >> 15) * g[0]) + ((k_smul(bp1, q[1]) >> 15) * g[1]) + ((k_smul(bp2, q[2]) >> 15) * g[2])) >> 14))
#else
#define KFMT_Q15(a, b) kfmt_q15((uint32_t)(a), (b))
#define KFMT_OUT(bp0, bp1, bp2, q, g) kfmt_mix3(KFMT_Q15(q[0], bp0), KFMT_Q15(q[1], bp1), KFMT_Q15(q[2], bp2), (uint32_t)g[0], (uint32_t)g[1], (uint32_t)g[2])
#endif

static void kfmt_render(track_t *t, voice_t *v, int32_t *out, uint32_t n, const vmod_t *m)
{
    const int16_t *p = t->p + P_E0;
    /* the LFO's depths (the LFO page's own targets, K_LFO_OWN; Vowel, Pitch and Level are the host's: m->shape, m->pitch16, m->amp1): the
     * LFO's value now, times each depth (-64 .. 63), moves Res, Breath, Tone by up to the whole range and Shift by up to a little under an octave */
    const int32_t lfo = mulq15(t->lfo_val, t->lfo_fade), ld_sh = p[KFMT_L_SHFT], ld_res = p[KFMT_L_RES], ld_br = p[KFMT_L_BRTH], ld_tn = p[KFMT_L_TONE];
    const int32_t vs = clamp(p[KFMT_VEL], 0, 127), lev = clamp(p[KFMT_LEVEL], 0, 127) * 258, brth = clamp(p[KFMT_BRTH] + ((lfo * ld_br) >> 14), 0, 127);
    const int32_t velc = v->vel ? (int32_t)((((127 - vs) * 127 + vs * (int32_t)v->vel) << 12) / (127 * (int32_t)v->vel)) : 4096;
    const int32_t tone = 1500 + kfmt_div127(clamp(p[KFMT_TONE] + ((lfo * ld_tn) >> 14), 0, 127) * 31000);
    const int32_t wsc = 512 - kfmt_div127(clamp(p[KFMT_RES] + ((lfo * ld_res) >> 14), 0, 127) * 384);   /* the widths x2 .. x0.5 (Q8) */
    int32_t f[3], bw[3], g[3], fc[3], q[3], pos, vib16, k;
    int32_t lo0 = v->s[0], bp0 = v->s[1], lo1 = v->s[2], bp1 = v->s[3], lo2 = v->s[4], bp2 = v->s[5], lp = (int32_t)v->ph[2];
    uint32_t inc, ph = v->ph[0], rng = (uint32_t)v->s[6], i;
    {   /* the vowel: VOWL, gliding to VOW2 over MOVE, the host's SHAPE about it */
        const int32_t mv = clamp(p[KFMT_MOVE], 0, 127), a = clamp(p[KFMT_VOWL], 0, 127) << 8, b = clamp(p[KFMT_VOW2], 0, 127) << 8;
        if (mv) {
            const uint32_t len = (uint32_t)mv * (uint32_t)FS / 64u;   /* (127: ~2 s) */
            v->s[7] = clamp(v->s[7] + (int32_t)((65536u * n) / (len ? len : 1u)), 0, 65535);
            pos = a + k_mulsh(b - a, v->s[7], 16);
        } else pos = a;
        pos = clamp(pos + (m->shape - (64 << 8)), 0, 127 << 8);
    }
    kfmt_at(pos, clamp(p[KFMT_SHFT], -12, 12) * 16 + ((lfo * ld_sh * 3) >> 15), f, bw, g);   /* (the host's FLT not read: its ENV 1 would move the vowel) */
    for (k = 0; k < 3; k++) {   /* the band-passes: f = 2 sin(pi fc / FS), q = width / centre */
        const uint32_t fu = (uint32_t)f[k];
        fc[k] = 2 * sine_i(fu * KFMT_PH_Q + fu * KFMT_PH_R / FS);
        q[k] = clamp(bw[k] * wsc * 128 / f[k], 500, 40000);
    }
    kfmt_ui[t - trk].vowel = pos;
    for (k = 0; k < 3; k++) { kfmt_ui[t - trk].f[k] = f[k]; kfmt_ui[t - trk].bw[k] = bw[k] * wsc >> 8; kfmt_ui[t - trk].g[k] = g[k]; }
    {   /* the pitch: the host's, the vibrato on it */
        const uint32_t vx = 50u + (uint32_t)kfmt_div127(clamp(p[KFMT_VRAT], 0, 127) * 850), vr = vx * KFMT_VR_Q + vx * KFMT_VR_R / KFMT_VR_D;
        vib16 = (kfmt_div127(sine_i(v->ph[1]) * clamp(p[KFMT_VIB], 0, 127) * 16)) >> 15;
        v->ph[1] += vr * n;
        inc = pitch_inc((uint32_t)clamp(m->pitch16 + vib16, 0, 2047));
        if (m->fine) inc += (uint32_t)((int32_t)(inc >> 12) * m->fine);
    }
    for (i = 0; i < n; i++) {
        int32_t src, x, s;
        src = -osc_saw(ph, inc);                       /* the glottis: a falling saw */
        ph += inc;
        lp += KFMT_Q15(tone, src - lp);
        rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
        x = kfmt_div127(lp * (127 - brth * 3 / 4) + ((int32_t)(rng >> 16) - 32768) * brth / 2);
        {   /* three band-passes in parallel (Chamberlin): low += f band; high = x - low - q band; band += f high */
            int32_t hi;
            lo0 += KFMT_Q15(fc[0], bp0); hi = x - lo0 - KFMT_Q15(q[0], bp0); bp0 += KFMT_Q15(fc[0], hi);
            lo1 += KFMT_Q15(fc[1], bp1); hi = x - lo1 - KFMT_Q15(q[1], bp1); bp1 += KFMT_Q15(fc[1], hi);
            lo2 += KFMT_Q15(fc[2], bp2); hi = x - lo2 - KFMT_Q15(q[2], bp2); bp2 += KFMT_Q15(fc[2], hi);
            s = KFMT_OUT(bp0, bp1, bp2, q, g);   /* (x2 over the band-passes' unity: about the other engines' level) */
        }
        s = softclip(mulq15(s, lev));
        if (velc != 4096) s = vel_mul(s, velc);
        out[i] += voice_amp(s, m, i);
    }
    v->ph[0] = ph; v->ph[2] = (uint32_t)lp; v->s[6] = (int32_t)rng;
    v->s[0] = lo0; v->s[1] = bp0; v->s[2] = lo1; v->s[3] = bp1; v->s[4] = lo2; v->s[5] = bp2;
}

static const engine_t ENG_KFORMANT = {
    .name = "Formant",
    .page_title = {"VOICE", "THROAT"},
    .note_on = kfmt_note_on,
    .render = kfmt_render,
};

/* the vowel of track t's last voice (0 .. 127 << 8), its formants and how loud it is now (Q15, the loudest voice): how many voices
 * sound (0: none, and st as the last voice left it) */
int k_audio_formant_state(int t, KFormantState *st)
{
    int k, n = 0;
    int32_t a = 0;
    if (t < 0 || t >= NPART) return 0;
    for (k = 0; k < NVOICE; k++) if (trk[t].v[k].active) { n++; if (trk[t].v[k].env_out > a) a = trk[t].v[k].env_out; }
    *st = kfmt_ui[t];
    st->amp = n ? a : 0;
    return n;
}

/* the formants of a vowel position and a shift with no voice (the screen before a note) */
void k_formant_shape(int32_t vowel, int32_t shift_st, int32_t res, KFormantState *st)
{
    int k;
    const int32_t wsc = 512 - clamp(res, 0, 127) * 384 / 127;
    kfmt_at(vowel, clamp(shift_st, -12, 12) * 16, st->f, st->bw, st->g);
    for (k = 0; k < 3; k++) st->bw[k] = st->bw[k] * wsc >> 8;
    st->vowel = clamp(vowel, 0, 127 << 8);
    st->amp = 0;
}
