/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* The dialogs: every yes / no is SAVE (OK) and HOME (cancel); OCT+ / OCT- only the octave. */
#include "kreisel.h"
#include "kreisel_save.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint8_t mem[2][K_USER_PRESETS][K_SAVE_BUF];
static long len[2][K_USER_PRESETS];
static long m_read(void *c, int k, int s, uint8_t *b, size_t cap) { (void)c; if (len[k][s] > (long)cap) return -1; memcpy(b, mem[k][s], (size_t)len[k][s]); return len[k][s]; }
static int m_write(void *c, int k, int s, const uint8_t *b, size_t n) { (void)c; memcpy(mem[k][s], b, n); len[k][s] = (long)n; return 0; }
static int m_erase(void *c, int k, int s) { (void)c; len[k][s] = 0; return 0; }
static const KStore STORE = {m_read, m_write, m_erase, 0, 0, 0, 0};
static uint32_t now = 1000;
static void act(KApp *a, KActionType t, int x, int y) { k_dispatch(a, (KAction){t, x, y, now += 10}); }
static void home(KApp *a) { act(a, K_ACT_HOME_DOWN, 0, 0); act(a, K_ACT_HOME_UP, 0, 0); }   /* a short press */

int main(void)
{
    static KApp a;
    assert(k_store_set(&STORE) == 0);
    k_init(&a); k_tick(&a, now);
    {   /* SAVE page: SAVE opens the menu on Save, SAVE again saves; ALGORITHM turns the side; OCT the octave */
        a.bpm = 133;
        act(&a, K_ACT_SAVE, 0, 0); assert(a.save_open == 1 && !a.save_act);
        act(&a, K_ACT_OCTAVE_DELTA, 1, 0); assert(a.octave == 1 && a.save_open == 1 && !a.save_act);   /* (the octave, nothing else) */
        act(&a, K_ACT_TYPE_DELTA, 1, 0); assert(a.save_open == 2); act(&a, K_ACT_TYPE_DELTA, 1, 0); assert(a.save_open == 1);
        act(&a, K_ACT_SAVE, 0, 0); assert(a.save_act == K_SAVE_SAVE);
        act(&a, K_ACT_SAVE, 0, 0); assert(!a.save_open && k_save_used(K_STORE_SONG, 0));   /* SAVE, SAVE, SAVE: written */
        k_tick(&a, now += 600); k_tick(&a, now += 600);
    }
    k_open_page(&a, K_PAGE_STEP);
    {   /* Erase: asked (a dialog); HOME no, SAVE yes */
        act(&a, K_ACT_SAVE, 0, 0); act(&a, K_ACT_SAVE, 0, 0); assert(a.save_act == K_SAVE_SAVE);
        act(&a, K_ACT_FOCUS_PREV, 0, 0); act(&a, K_ACT_FOCUS_PREV, 0, 0); assert(a.save_act == K_SAVE_ERASE);
        act(&a, K_ACT_SAVE, 0, 0); assert(a.save_act == K_SAVE_SURE && k_asks(&a) == K_ASK_DIALOG);
        act(&a, K_ACT_FOCUS_NEXT, 0, 0); assert(a.save_act == K_SAVE_SURE);   /* (SELECT: nothing, a dialog) */
        { const int pg = a.page; home(&a); assert(a.save_open && !a.save_act && k_save_used(K_STORE_SONG, 0) && a.page == pg); }   /* HOME: no */
        act(&a, K_ACT_SAVE, 0, 0); act(&a, K_ACT_FOCUS_PREV, 0, 0); act(&a, K_ACT_FOCUS_PREV, 0, 0); act(&a, K_ACT_SAVE, 0, 0); assert(a.save_act == K_SAVE_SURE);
        {   /* HOME held long in a dialog: no settings; its release cancels */
            act(&a, K_ACT_HOME_DOWN, 0, 0); k_tick(&a, now += 2000); assert(!a.settings_open && a.save_act == K_SAVE_SURE);
            act(&a, K_ACT_HOME_UP, 0, 0); assert(!a.settings_open && !a.save_act && a.save_open);
        }
        act(&a, K_ACT_SAVE, 0, 0); act(&a, K_ACT_FOCUS_PREV, 0, 0); act(&a, K_ACT_FOCUS_PREV, 0, 0); act(&a, K_ACT_SAVE, 0, 0); act(&a, K_ACT_SAVE, 0, 0);
        assert(!k_save_used(K_STORE_SONG, 0));   /* SAVE: erased */
        home(&a); assert(!a.save_open);
    }
    {   /* Load with the song changed: a dialog; HOME keeps the song, SAVE (or PLAY) loads */
        a.bpm = 140; act(&a, K_ACT_SAVE, 0, 0); act(&a, K_ACT_SAVE, 0, 0); act(&a, K_ACT_SAVE, 0, 0); assert(k_save_used(K_STORE_SONG, 0));
        k_tick(&a, now += 600); k_tick(&a, now += 600);
        a.bpm = 90;
        act(&a, K_ACT_SAVE, 0, 0); act(&a, K_ACT_SAVE, 0, 0); act(&a, K_ACT_FOCUS_PREV, 0, 0);
        assert(a.save_act == K_SAVE_LOAD);
        act(&a, K_ACT_SAVE, 0, 0); assert(a.save_act == K_SAVE_LOAD_SURE && a.bpm == 90);
        home(&a); assert(!a.save_act && a.bpm == 90);
        act(&a, K_ACT_PLAY, 0, 0); assert(a.save_act == K_SAVE_LOAD_SURE && !a.playing);   /* PLAY (F3): the same question */
        act(&a, K_ACT_SAVE, 0, 0); assert(a.bpm == 140 && !a.save_open);
    }
    {   /* the tools: SAVE does it, HOME lets it go (not the mixer), OCT the octave */
        const int oct = a.octave;
        k_open_page(&a, K_PAGE_ROLL); act(&a, K_ACT_TOOLS, 0, 0); assert(a.tools_open && k_asks(&a) == K_ASK_DIALOG);
        act(&a, K_ACT_OCTAVE_DELTA, -1, 0); assert(a.tools_open && a.octave == oct - 1);
        home(&a); assert(!a.tools_open && a.page == K_PAGE_ROLL);
    }
    {   /* Clear all: a dialog; a knob or HOME says no (the settings stay), SAVE clears */
        act(&a, K_ACT_SETTINGS, 0, 0); a.settings_sel = K_SET_CLEAR;
        act(&a, K_ACT_SAVE, 0, 0); assert(a.set_ask && k_asks(&a) == K_ASK_DIALOG);
        home(&a); assert(!a.set_ask && a.settings_open);
        act(&a, K_ACT_SAVE, 0, 0); act(&a, K_ACT_PARAM_DELTA, 0, 2); assert(!a.set_ask && a.settings_open && a.bpm == 140);
        act(&a, K_ACT_SAVE, 0, 0); act(&a, K_ACT_SAVE, 0, 0); assert(!a.settings_open && a.bpm == 120);
    }
    {   /* Overwrite preset: OCT the octave, the question stays; HOME no */
        a.preset_slot[0] = 0; a.save_ask = 1;
        act(&a, K_ACT_OCTAVE_DELTA, 1, 0); assert(a.save_ask);
        { const int pg = a.page; home(&a); assert(!a.save_ask && a.page == pg); }
    }
    puts("dialogs ok");
    return 0;
}
