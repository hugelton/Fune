/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* Kreisel's SOUNDFONT (shown "SoundFont"): a preset of the track's .sf2 file (src/sample/k_sf2.h, through the Sampler's track files:
 * k_smp.h). Linux and macOS only (K_WITH_SAMPLES), never the FM-1. A key takes the preset's first zone its key and velocity fall
 * in, plays that zone's sample from its start at the key's pitch over the zone's root (the zone's tune and TUNE added), through
 * its loop while the key is held when the zone loops, else once to its end; at the zone's attenuation. The file's envelopes,
 * filters and modulators are not read: the host's ENV 1, LFO and this filter (RETRO's SVF) play instead. Stereo zones play their
 * two halves (the next zone that takes the key too, a stereo pair as SoundFonts write them) summed: a mono voice.
 * Its parameters, on P_E0 .. (k_smp.h KSF2_*): PRST (the preset: its place in the file's list, by bank and program), TUNE, CUT,
 * RES | TYPE, ENV, LEVEL, VEL.
 * The voice: its place in smpl as frames (s[0], ph[0] the fraction), s[1] s[2] the filter, s[3] the zone (-1 none), s[4] 1 once
 * it has run out, s[5] the zone's gain (Q15), s[6] a second zone sounding with it (-1 none), s[7] its place (ph[1] the fraction).
 * Read between its points with a Hermite cubic (k_interp.h). Integer only. */
static int32_t ksf2_gain(int cb)   /* attenuation, cB, as a Q15 gain: halved each 60 cB (6 dB), a line between */
{
    int32_t g;
    if (cb <= 0) return 32767;
    if (cb >= 900) return 0;
    g = 32767 >> (cb / 60);
    return g - g * (cb % 60) / 120;
}

static void ksf2_note_on(track_t *t, voice_t *v)
{
    const ksmp_bind_t *b = &ksmp_b[t - trk];
    const int z = b->sf ? k_sf2_zone(b->sf, (uint32_t)clamp(t->p[P_E0 + KSF2_PRST], 0, 1023), v->note, v->vel ? v->vel : 1) : -1;
    v->s[1] = v->s[2] = 0;
    v->s[3] = z;
    v->s[4] = z < 0;
    if (z < 0) return;
    v->s[0] = (int32_t)b->sf->zones[z].start;
    v->ph[0] = 0;
    v->s[5] = ksf2_gain(b->sf->zones[z].atten);
    v->s[6] = -1;
    {   /* the other half of a stereo pair: the next zone of the preset that takes this key and velocity too, its pan the other way */
        const KSf2Preset *P = &b->sf->presets[clamp(t->p[P_E0 + KSF2_PRST], 0, (int)b->sf->npresets - 1)];
        const KSf2Zone *a = &b->sf->zones[z];
        uint32_t i;
        for (i = (uint32_t)z + 1; i < P->zone0 + P->nzone; i++) {
            const KSf2Zone *c = &b->sf->zones[i];
            if (v->note >= c->lokey && v->note <= c->hikey && v->vel >= c->lovel && v->vel <= c->hivel && c->start != a->start &&
                (a->pan < 0) != (c->pan < 0) && a->pan && c->pan) { v->s[6] = (int32_t)i; v->s[7] = (int32_t)c->start; v->ph[1] = 0; break; }
        }
    }
}

/* one zone's samples into acc (n of them, at step), from *pos (frames << 16): how many it gave (n while it sounds, fewer once it
 * has run out) */
static uint32_t ksf2_zone_run(const KSf2 *f, const KSf2Zone *z, int64_t *pos, int64_t step, int32_t *acc, uint32_t n)
{
    const int64_t E16 = (int64_t)z->end << 16, LS16 = (int64_t)z->lstart << 16, LE16 = (int64_t)z->lend << 16;
    int64_t P = *pos;
    uint32_t i;
    for (i = 0; i < n; i++) {
        const int64_t i0 = P >> 16;
        const int32_t a0 = f->smpl[i0], a1 = i0 + 1 < (int64_t)z->end ? f->smpl[i0 + 1] : a0;
        const int32_t am = i0 > (int64_t)z->start ? f->smpl[i0 - 1] : a0, a2 = i0 + 2 < (int64_t)z->end ? f->smpl[i0 + 2] : a1;
        acc[i] += k_herm4(am, a0, a1, a2, (int32_t)((P >> 4) & 0xFFF));   /* (a Hermite cubic between points: k_interp.h) */
        P += step;
        if (z->loop && P >= LE16) { while (P >= LE16) P -= LE16 - LS16; }
        else if (P >= E16 - 65536) { *pos = P; return i + 1; }
    }
    *pos = P;
    return n;
}

/* the step a sample for zone z: the key over its root, its tune and TUNE, its rate */
static int64_t ksf2_step(const KSf2Zone *z, int tune, const vmod_t *m)
{
    const int32_t root16 = z->root * 16, cents = z->tune + tune;
    const int32_t oct = cents >= 0 ? cents / 1200 : -((-cents + 1199) / 1200), rest = cents - oct * 1200;
    uint32_t inc = cents_inc(m->pitch16 + oct * 192, rest, 0), inc0 = pitch_inc((uint32_t)root16);
    int64_t step;
    if (m->fine) inc += (uint32_t)((int32_t)(inc >> 12) * m->fine);
    step = (int64_t)((((uint64_t)inc << 16) / (inc0 ? inc0 : 1u)) * z->rate / FS);
    return step > (32 << 16) ? 32 << 16 : step;
}

static void ksf2_render(track_t *t, voice_t *v, int32_t *out, uint32_t n, const vmod_t *m)
{
    const int16_t *p = t->p + P_E0;
    const ksmp_bind_t *b = &ksmp_b[t - trk];
    const KSf2Zone *z;
    const int32_t res = clamp(p[KSF2_RES], 0, 127), fk = 8192 - res * 7600 / 127, vs = clamp(p[KSF2_VEL], 0, 127);
    const uint32_t ft = (uint32_t)clamp(p[KSF2_TYPE], 0, 2);
    const int32_t cut = (clamp(p[KSF2_CUT], 0, 127) << 8) + m->cutoff;
    const int32_t velc = v->vel ? (int32_t)((((127 - vs) * 127 + vs * (int32_t)v->vel) << 12) / (127 * (int32_t)v->vel)) : 4096;
    int32_t lev, ic1 = v->s[1], ic2 = v->s[2], acc[K_AUDIO_BLOCK];
    int64_t P;
    uint32_t i, got, got2 = 0;
    tsvf_t flt;
    if (v->s[4] || !b->sf || v->s[3] < 0 || (uint32_t)v->s[3] >= b->sf->nzones) { v->s[4] = 1; return; }
    z = &b->sf->zones[v->s[3]];
    lev = (int32_t)(((int64_t)clamp(p[KSF2_LEVEL], 0, 127) * 258 * v->s[5]) >> 15);
    if (n > K_AUDIO_BLOCK) n = K_AUDIO_BLOCK;
    memset(acc, 0, n * sizeof acc[0]);
    P = ((int64_t)v->s[0] << 16) | (int64_t)(v->ph[0] & 0xFFFFu);
    got = ksf2_zone_run(b->sf, z, &P, ksf2_step(z, clamp(p[KSF2_TUNE], -99, 99), m), acc, n);
    v->s[0] = (int32_t)(P >> 16); v->ph[0] = (uint32_t)(P & 0xFFFF);
    if (v->s[6] >= 0 && (uint32_t)v->s[6] < b->sf->nzones) {   /* the other half, at half each */
        const KSf2Zone *z2 = &b->sf->zones[v->s[6]];
        int64_t P2 = ((int64_t)v->s[7] << 16) | (int64_t)(v->ph[1] & 0xFFFFu);
        got2 = ksf2_zone_run(b->sf, z2, &P2, ksf2_step(z2, clamp(p[KSF2_TUNE], -99, 99), m), acc, n);
        if (got2 < n) v->s[6] = -1;
        v->s[7] = (int32_t)(P2 >> 16); v->ph[1] = (uint32_t)(P2 & 0xFFFF);
        for (i = 0; i < n; i++) acc[i] >>= 1;
    }
    if (got2 > got) got = got2;   /* (the longer half: the voice sounds while either does) */
    if (got < n) { v->s[4] = 1; n = got; }   /* (run out: nothing written after its end) */
    tsvf_coef(&flt, cut, res);
    for (i = 0; i < n; i++) {
        int32_t s = kanalog_tap(&flt, fk, mulq15(acc[i], lev), &ic1, &ic2, ft);
        if (velc != 4096) s = vel_mul(s, velc);
        out[i] += voice_amp(s, m, i);
    }
    v->s[1] = ic1; v->s[2] = ic2;
}

/* the keys sounding on track t (its voices' notes, for the screen): how many, at most max */
int k_audio_track_notes(int t, uint8_t *notes, int max)
{
    int k, n = 0;
    if (t < 0 || t >= NPART) return 0;
    for (k = 0; k < NVOICE && n < max; k++) if (trk[t].v[k].active && trk[t].v[k].stage && trk[t].v[k].stage < 3 && !trk[t].v[k].s[4]) notes[n++] = trk[t].v[k].note;
    return n;
}

static const engine_t ENG_KSF2 = {
    .name = "SoundFont",
    .page_title = {"PLAY", "TONE"},
    .note_on = ksf2_note_on,
    .render = ksf2_render,
    .sampled = 1,
};
