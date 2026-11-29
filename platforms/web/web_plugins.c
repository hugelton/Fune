/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* The official plugins (extern/fune-plugins), built into the browser: a browser has no loader, so a song from an FM-1 that
 * plays EPNO or ACID would show "No plugin". Each plugin's source is compiled on its own (platforms/web/build.sh), its
 * kreisel_plugin renamed kplug_<name>; this file registers them. The screen's module and the worklet's both call it, in the
 * same order, so a track's engine index means the same in both (as the built-in engines do). Each plugin keeps its own licence
 * (its folder's LICENSE: MPL-2.0, or MIT for ACID and MACRO). MINI is not here: it is GPL-3.0, and linked in it would make the
 * whole module GPL; a song with MINI still shows "No plugin" in the browser. */
#include "kreisel_plugin.h"
#include "web_plugins.h"

const KPlugin *kplug_epiano(void);
const KPlugin *kplug_acid(void);
const KPlugin *kplug_macro(void);
const KPlugin *kplug_ensemble(void);
const KPlugin *kplug_vector(void);

static const KPlugin *(*const official[])(void) = {kplug_epiano, kplug_acid, kplug_macro, kplug_ensemble, kplug_vector};

int kw_official_plugins(void)
{
    static int done, n;
    unsigned i;
    if (done) return n;
    done = 1;
    for (i = 0; i < sizeof official / sizeof official[0]; i++)
        if (k_plugin_register(official[i]()) >= 0) n++;
    return n;
}
