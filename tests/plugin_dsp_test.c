/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* The outside plugins' DSP as the brush-up of 2026-11-26 left it (area D), measured the way
 * tools/plugin_meas.c measures them (included here: its setup, play, the HF burst after an event, the energy off the harmonics):
 *   MACRO   MORF's top half moves the sound (the host's SHP is centred on 64 << 8: version 2 sat half a turn up), HARM moves it at
 *           MORF's default
 *   ACID    a note struck again while it sounds starts from where the last was: no burst over 6 kHz (version 1: +31 dB)
 *   EPNO    the same: a retrigger no brighter than a note from silence, + 6 dB (version 1: +18 dB over it)
 *   MINI    the Whistle preset (the filter's own ringing, every source off) sounds: its ladder's states keep small steps
 *   VECTOR  X from corner to corner within 3 dB (its waves at one loudness and one phase: version 2 fell 12 dB)
 *   ENSEMBLE DRV bends: the crest factor falls (version 2: not at all), the level rises under 6 dB
 *   FLAT    a retrigger keeps the filter (no burst), its sub band-limited, DTN from 0 to a little without a level step
 *   FM2     ratio 4 at INDEX 127 high up stays under Nyquist; ENV on the index ramps (no burst at a note's start)
 *   kreisel_plugin_dsp_test ACID.so ENSEMBLE.so EPIANO.so MINI.so MACRO.so VECTOR.so FLAT.so FM2.so   (ctest gives them) */
#define PLUGIN_MEAS_NO_MAIN
#include "../tools/plugin_meas.c"
#include <assert.h>

static int bad;
static void check(int ok, const char *what, double got)
{
    printf("  %-58s %8.1f  %s\n", what, got, ok ? "ok" : "FAILS");
    if (!ok) bad++;
}
static void use(const char *path)
{
    eng = k_plugin_load_file(path);
    assert(eng >= K_ENGINE_COUNT);
    E = k_engine_at(eng);
    printf("%s (version %d)\n", E->name, k_plugin_at(eng)->version);
}
static int ovs(const char *set, int *ov) { return parse_set(set, ov); }
/* a note's held part: rms (dB) and the energy over 3.5 x the note (dB of all) */
static void held(const char *set, int note, double *rms, double *hf)
{
    int ov[34], n = ovs(set, ov);
    Fig f;
    setup(ov, n);
    note_hz = 440.0 * pow(2.0, (note - 69) / 12.0);
    play(note, 100, SR, SR + SR / 10);
    f = measure(SR, SR + SR / 10);
    *rms = f.rms; *hf = f.hf;
}
/* the burst over 6 kHz after the same note struck again at once, and after a note from silence (dB over the held sound's) */
static void retrig(const char *set, int note, double *on, double *re)
{
    int ov[34], n = ovs(set, ov);
    const int t = SR / 2;
    ov[n * 2] = 203; ov[n * 2 + 1] = 0;
    setup(ov, n + 1);
    play(note, 100, t, 2 * t);
    highpass(2 * t);
    *on = burst(0, t / 2, t - 64);
    setup(ov, n + 1);
    k_audio_note(&au, 0, note, 100, 1); render(0, t);
    k_audio_note(&au, 0, note, 0, 0); k_audio_note(&au, 0, note, 100, 1); render(t, t);
    highpass(2 * t);
    *re = burst(t, t / 2, t - 64);
}
static double alias_at(const char *set, int note)
{
    int ov[34], n = ovs(set, ov);
    setup(ov, n);
    play(note, 100, SR, SR + SR / 10);
    spectrum(L + SR / 4);
    return off_harm(note, 1, 1);
}

int main(int argc, char **argv)
{
    static const KDeviceCaps desk = {44100u, 1u << 20, 2000u, 6u, 1u};
    double a, b, c, d;
    int i, p;
    assert(argc == 9);
    k_plugin_set_caps(&desk);

    use(argv[1]);   /* ACID */
    retrig("", 36, &a, &b);
    check(b < 10.0, "retrigger: burst over 6 kHz (dB), under 10", b);

    use(argv[2]);   /* ENSEMBLE */
    {
        int ov[34], n = ovs("BASS=0 CELLO=127 VIOLA=0 VLN=0 ENS=0 DTN=0 TONE=127", ov);
        double r0, p0, r1, p1;
        setup(ov, n); play(60, 100, SR, SR + SR / 10); r0 = db(win_rms(SR / 10, SR * 8 / 10));
        for (p0 = 0, i = SR / 10; i < SR; i++) if (fabs(L[i]) > p0) p0 = fabs(L[i]);
        ov[n * 2] = find_param("DRV"); ov[n * 2 + 1] = 127;
        setup(ov, n + 1); play(60, 100, SR, SR + SR / 10); r1 = db(win_rms(SR / 10, SR * 8 / 10));
        for (p1 = 0, i = SR / 10; i < SR; i++) if (fabs(L[i]) > p1) p1 = fabs(L[i]);
        check(db(p1 * p1) - r1 < db(p0 * p0) - r0 - 0.5, "DRV 127: crest factor down by 0.5 dB at least", (db(p0 * p0) - r0) - (db(p1 * p1) - r1));
        check(r1 - r0 < 6.0, "DRV 127: level up under 6 dB", r1 - r0);
    }

    use(argv[3]);   /* EPNO */
    retrig("", 60, &a, &b);
    check(b < a + 6.0, "retrigger: burst no more than a fresh note's + 6 dB", b - a);

    use(argv[4]);   /* MINI */
    for (p = 0; p < k_plugin_preset_count(E->uid); p++)
        if (!strcmp(k_plugin_preset(E->uid, p)->name, "Whistle")) break;
    assert(p < k_plugin_preset_count(E->uid));
    preset_at = p;
    setup_p(0, 0);
    play(60, 100, SR, SR + SR / 10);
    preset_at = -1;
    a = db(win_rms(SR / 2, SR));
    check(a > -40.0, "Whistle preset (oscillators off, the filter ringing) dBFS", a);

    use(argv[5]);   /* MACRO */
    held("MODL=Pair DCAY=127 MORF=64", 60, &a, &c);
    held("MODL=Pair DCAY=127 MORF=127", 60, &b, &d);
    check(fabs(c - d) > 2.0 || fabs(a - b) > 2.0, "MORF 64 against 127: dB apart (highs or level)", fabs(c - d) > fabs(a - b) ? fabs(c - d) : fabs(a - b));
    held("MODL=Pair DCAY=127 HARM=0", 60, &a, &c);
    held("MODL=Pair DCAY=127 HARM=127", 60, &b, &d);
    check(fabs(c - d) > 1.0 || fabs(a - b) > 1.0, "HARM 0 against 127 at MORF's default: dB apart", fabs(c - d) > fabs(a - b) ? fabs(c - d) : fabs(a - b));

    use(argv[6]);   /* VECTOR */
    {
        double lo = 1e9, hi = -1e9, r, h;
        static const char *const XS[] = {"X=0", "X=32", "X=64", "X=96", "X=127"};
        for (i = 0; i < 5; i++) { held(XS[i], 60, &r, &h); if (r < lo) lo = r; if (r > hi) hi = r; }
        check(hi - lo < 3.0, "X 0 .. 127 at Y 64: the level's spread (dB), under 3", hi - lo);
    }

    use(argv[7]);   /* FLAT */
    retrig("WAVE=Tri", 60, &a, &b);
    check(b < 6.0, "retrigger (the triangle): burst over 6 kHz (dB), under 6", b);
    {   /* (the sub an octave down: its own harmonics) */
        int ov[34], n = ovs("DTN=0 SUB=127 CUT=127 RES=0", ov);
        setup(ov, n); play(60, 100, SR, SR + SR / 10); spectrum(L + SR / 4);
        a = off_harm(60, 0.5, 0.5);
    }
    check(a < -50.0, "the sub at C4: off its harmonics (dB), under -50", a);
    held("DTN=0", 60, &a, &c);
    held("DTN=4", 60, &b, &d);
    check(fabs(a - b) < 1.0, "DTN 0 against 4: level step (dB), under 1", fabs(a - b));

    use(argv[8]);   /* FM2 */
    a = alias_at("RATIO=4 INDEX=127 ENV=0", 84);
    check(a < -40.0, "ratio 4, INDEX 127, C6: off the harmonics (dB), under -40", a);
    retrig("", 60, &a, &b);
    check(a < 6.0, "ENV on the index: a note's start, burst (dB), under 6", a);

    printf(bad ? "kreisel plugin dsp test: %d FAIL\n" : "kreisel plugin dsp test: OK\n", bad);
    return bad != 0;
}
