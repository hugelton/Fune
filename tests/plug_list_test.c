/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* The settings' Plugins list (K_WITH_PLUG_LIST), built with the switch on whatever the build's
 * own: SELECT the row, SAVE its menu (switch, erase), HOME back; erase asked (a dialog: SAVE yes, HOME no), only for an image that is
 * not live; nothing written while it plays; OCT only the octave. Each state drawn on the FM-1 and the Zero (no crash, no picture) */
#include "kreisel.h"
#include "draw.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#if K_WITH_PLUG_LIST
static KPlugRow rows[K_PLUGS_MAX];
static int nrows, erased, writes;
static int h_count(void *c) { (void)c; return nrows; }
static int h_row(void *c, int i, KPlugRow *o) { (void)c; if (i < 0 || i >= nrows) return -1; *o = rows[i]; return 0; }
static int h_set_on(void *c, int i, int on) { (void)c; if (i < 0 || i >= nrows || rows[i].refused) return -1; rows[i].on = (uint8_t)on; writes++; return 0; }
static int h_erase(void *c, int i)
{
    (void)c;
    if (i < 0 || i >= nrows || rows[i].live) return -1;
    memmove(&rows[i], &rows[i + 1], sizeof rows[0] * (size_t)(nrows - i - 1));
    nrows--; erased++; writes++;
    return 0;
}
static uint32_t h_room(void *c) { (void)c; return 200u * 1024u; }
static const KPlugHost HOST = {h_count, h_row, h_set_on, h_erase, h_room, 0};
static uint32_t now = 1000;
static void act(KApp *a, KActionType t, int x, int y) { k_dispatch(a, (KAction){t, x, y, now += 10}); }
static void home(KApp *a) { act(a, K_ACT_HOME_DOWN, 0, 0); act(a, K_ACT_HOME_UP, 0, 0); }
static void draw_all(KApp *a)
{
    static const char *PR[2] = {"fm1", "zero"};
    int pi;
    for (pi = 0; pi < 2; pi++) {
        const KProfile *p = k_profile_find(PR[pi]);
        KCursorVisual c = {0};
        assert(p && ui_draw_init(p, K_THEME_DARK));
        ui_draw(a, &c, now);
        ui_draw_shutdown();
    }
}
#endif

int main(void)
{
#if K_WITH_PLUG_LIST
    static KApp a;
    static const KPlugRow SOME[4] = {
        {"EPNO", K_UID('e','p','n','o'), 1, 0, 1, 1, 0, 24576}, {"Acid", K_UID('a','c','i','d'), 2, 0, 1, 1, 0, 12288},
        {0, K_UID('m','i','n','i'), 1, 0, 0, 0, 0, 8192}, {0, K_UID('e','n','s','m'), 2, 0, 1, 0, 1, 40960}};
    memcpy(rows, SOME, sizeof SOME); nrows = 4;
    k_plug_host_set(&HOST);
    k_init(&a); k_tick(&a, now);
    act(&a, K_ACT_SETTINGS, 0, 0); a.settings_sel = K_SET_PLUGINS;
    assert(!strcmp(k_setting_value(&a, K_SET_PLUGINS), "4"));
    act(&a, K_ACT_SAVE, 0, 0); assert(a.plugs_open && a.plugs_sel == 0 && a.plugs_act == K_PLUGS_LIST && k_asks(&a) == K_ASK_NONE);
    draw_all(&a);
    {   /* SAVE: the row's menu; HOME shuts it (the list stays); OCT the octave only */
        const int oct = a.octave;
        act(&a, K_ACT_SAVE, 0, 0); assert(a.plugs_act == K_PLUGS_MENU && a.plugs_mrow == K_PLUGS_M_SWITCH && k_asks(&a) == K_ASK_DIALOG);
        draw_all(&a);
        act(&a, K_ACT_OCTAVE_DELTA, 1, 0); assert(a.octave == oct + 1 && a.plugs_act == K_PLUGS_MENU && !writes);
        act(&a, K_ACT_OCTAVE_DELTA, -1, 0);
        home(&a); assert(a.plugs_open && a.plugs_act == K_PLUGS_LIST && a.settings_open && !writes);
    }
    {   /* switch EPNO off: SAVE, SAVE (from the next start: still live) */
        act(&a, K_ACT_SAVE, 0, 0); act(&a, K_ACT_SAVE, 0, 0); assert(!rows[0].on && rows[0].live && a.plugs_act == K_PLUGS_LIST && writes == 1);
        draw_all(&a);
    }
    {   /* erase a live one: the row dim, SAVE does nothing */
        act(&a, K_ACT_SAVE, 0, 0); act(&a, K_ACT_FOCUS_NEXT, 0, 0); assert(a.plugs_mrow == K_PLUGS_M_ERASE);
        draw_all(&a);
        act(&a, K_ACT_SAVE, 0, 0); assert(a.plugs_act == K_PLUGS_MENU && !erased);
        home(&a);
    }
    {   /* erase mini (off): asked; HOME no, SAVE yes; the rows after it move up */
        act(&a, K_ACT_FOCUS_NEXT, 0, 0); act(&a, K_ACT_FOCUS_NEXT, 0, 0); assert(a.plugs_sel == 2);
        act(&a, K_ACT_SAVE, 0, 0); act(&a, K_ACT_TYPE_DELTA, 1, 0); assert(a.plugs_mrow == K_PLUGS_M_ERASE);   /* (ALGORITHM turns the menu too) */
        act(&a, K_ACT_SAVE, 0, 0); assert(a.plugs_act == K_PLUGS_SURE && k_asks(&a) == K_ASK_DIALOG);
        draw_all(&a);
        act(&a, K_ACT_OCTAVE_DELTA, 1, 0); assert(a.plugs_act == K_PLUGS_SURE);   /* (OCT: the octave; the question stays) */
        act(&a, K_ACT_OCTAVE_DELTA, -1, 0);
        {   /* HOME held long in the dialog: no settings anew; its release says no */
            act(&a, K_ACT_HOME_DOWN, 0, 0); k_tick(&a, now += 2000); assert(a.plugs_open && a.plugs_act == K_PLUGS_SURE);
            act(&a, K_ACT_HOME_UP, 0, 0); assert(a.plugs_open && a.plugs_act == K_PLUGS_LIST && !erased);
        }
        act(&a, K_ACT_SAVE, 0, 0); act(&a, K_ACT_FOCUS_NEXT, 0, 0); act(&a, K_ACT_SAVE, 0, 0); assert(a.plugs_act == K_PLUGS_SURE);
        home(&a); assert(a.plugs_act == K_PLUGS_LIST && !erased && nrows == 4);
        act(&a, K_ACT_SAVE, 0, 0); act(&a, K_ACT_FOCUS_NEXT, 0, 0); act(&a, K_ACT_SAVE, 0, 0); act(&a, K_ACT_SAVE, 0, 0);
        assert(erased == 1 && nrows == 3 && rows[2].uid == K_UID('e','n','s','m') && a.plugs_act == K_PLUGS_LIST);
        draw_all(&a);
    }
    {   /* the refused one (ensm): its switch refused, shown red until the next key */
        act(&a, K_ACT_SAVE, 0, 0); act(&a, K_ACT_SAVE, 0, 0); assert(a.plugs_no_ms && a.plugs_act == K_PLUGS_LIST);
        draw_all(&a);
        act(&a, K_ACT_FOCUS_PREV, 0, 0); assert(!a.plugs_no_ms && a.plugs_sel == 1);
    }
    {   /* playing: nothing written (the picture: play, arrow, stop) */
        const int w = writes;
        act(&a, K_ACT_PLAY, 0, 0); assert(a.playing && a.plugs_open);
        act(&a, K_ACT_SAVE, 0, 0); act(&a, K_ACT_SAVE, 0, 0); assert(writes == w && a.plugs_no_ms);
        draw_all(&a);
        act(&a, K_ACT_SAVE, 0, 0); act(&a, K_ACT_FOCUS_NEXT, 0, 0); act(&a, K_ACT_FOCUS_PREV, 0, 0); act(&a, K_ACT_SAVE, 0, 0); assert(writes == w);
        act(&a, K_ACT_PLAY, 0, 0); assert(!a.playing);
    }
    {   /* HOME: back to the settings; again: they shut */
        home(&a); assert(!a.plugs_open && a.settings_open && a.settings_sel == K_SET_PLUGINS);
        home(&a); assert(!a.settings_open);
    }
    {   /* none */
        nrows = 0;
        act(&a, K_ACT_SETTINGS, 0, 0); a.settings_sel = K_SET_PLUGINS;
        assert(!strcmp(k_setting_value(&a, K_SET_PLUGINS), "None"));
        act(&a, K_ACT_SAVE, 0, 0); assert(a.plugs_open);
        act(&a, K_ACT_SAVE, 0, 0); assert(a.plugs_act == K_PLUGS_LIST);   /* (no row: no menu) */
        draw_all(&a);
    }
    k_plug_host_set(0);
    puts("plug list ok");
#else
    puts("plug list: built without K_WITH_PLUG_LIST");
#endif
    return 0;
}
