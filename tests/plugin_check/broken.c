/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* Deliberately broken plugins for tests/plugin_check_test.sh: one source, a defect picked by a macro (the CMake targets
 * kreisel_broken_*). Each must be refused or failed by fune-plugin-check with the message that names its defect. */
#include "kreisel_sdk.h"

#ifdef BROKEN_NOENTRY
int broken_unused(void) { return 0; }           /* a library that exports no kreisel_plugin() */
#else

static void note_on(track_t *t, voice_t *v) { (void)t; v->ph[0] = 0; }
static void render(track_t *t, voice_t *v, int32_t *out, uint32_t n, const vmod_t *m)
{
    uint32_t i, ph = v->ph[0];
    (void)t;
    for (i = 0; i < n; i++) {
#if defined(BROKEN_SILENT)
        (void)ph; (void)out; (void)m;              /* adds nothing */
#elif defined(BROKEN_LOUD)
        out[i] += 8 * voice_amp(32767, m, i);      /* a constant far over full scale: DC, and stuck at the top */
#else
        out[i] += voice_amp(mulq15(sine_i(ph), 20000), m, i);
        ph += m->inc;
#endif
    }
    v->ph[0] = ph;
}
static const engine_t DSP = {.name = "BRKN", .note_on = note_on, .render = render};

static const KEngine DESC = {
    .name = "BRKN",
#if defined(BROKEN_BADID)
    .uid = K_UID('B', 'A', 'D', '1'),               /* upper case only: Hugelton's */
#else
    .uid = K_UID('b', 'r', 'k', 'n'),
#endif
    .edit = {
        {"LVL", KF_PCT, 0, 127, 100, 0, 0},
#if defined(BROKEN_DUP)
        {"LVL", KF_PCT, 0, 127, 50, 0, 0},          /* the same label */
#else
        {"TONE", KF_PCT, 0, 127, 50, 0, 0},
#endif
    },
    .macro = {0, 1, 0, 1},
#if defined(BROKEN_MANY)
    .nparams = K_ENGINE_PARAMS + 1,                 /* one more than an engine may have */
#else
    .nparams = 2,
#endif
    .page2 = 2,
};
static const KPlugin REC = {sizeof(KPlugin), K_PLUGIN_ABI, 1, K_PLUG_SYNTH, &DESC, &DSP, FS, 0, 4,
#if defined(BROKEN_FLOAT)
                            K_NEED_FLOAT              /* it needs an FPU: the FM-1 has none */
#else
                            0
#endif
};
KREISEL_PLUGIN_EXPORT const KPlugin *kreisel_plugin(void) { return &REC; }
#endif
