/* SPDX-License-Identifier: MPL-2.0 */
/* offline recorder: Fune's own UI and audio, FM-1 settings; frames (rgb24) and s16 stereo to files */
#include "draw.h"
#include "kreisel_engine.h"
#include "kreisel_song.h"
#include "kreisel_io.h"
#include "kreisel_audio.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
void fm1_official_plugins(void);
#define SR 44100
#define SPF 735            /* 60 UI frames a second; every 2nd is written: 30 fps */
static KApp a; static KAudio au;
typedef struct { double t; int page, track; } Cut;
static const Cut CUTS[] = {{0,K_PAGE_SONG,0},{5,K_PAGE_TRACKS,0},{9,K_PAGE_DRUM,0},{14,K_PAGE_ROLL,1},{18,K_PAGE_HOME,1},{27,K_PAGE_SOUND,2},{31,K_PAGE_ENV1,3},{35,K_PAGE_MIXER,0},{40,K_PAGE_HOME,0},{1e9,0,0}};
int main(int c, char **v) {
    static uint8_t b[65536]; static float s[SPF*2]; static uint8_t row[240*240*3];
    KCursorVisual cur = {0}; int f, ci = 0, i, clip = 0; float peak = 0; const int N = atoi(v[2]) * 60;
    FILE *q = fopen(v[1], "rb"), *fv = fopen("v.raw", "wb"), *fa = fopen("a.raw", "wb"); size_t n = fread(b, 1, sizeof b, q);
    (void)c; fm1_official_plugins();
    if (!ui_draw_init(k_profile_find("fm1"), K_THEME_DARK)) return 3;
    k_init(&a); i = k_song_load(&a, b, n); fprintf(stderr, "load %d name %s bpm %d tracks %d\n", i, a.song_name, (int)a.bpm, K_TRACKS); if (i) return 4;
    k_audio_init(&au, SR); k_audio_sync(&au, &a);
    for (f = 0; f < N; f++) {
        uint32_t ms = 1000 + (uint32_t)((uint64_t)f * 1000 / 60); double t = f / 60.0; KNoteEv ne;
        while (t >= CUTS[ci].t) { while (a.track != CUTS[ci].track) k_dispatch(&a, (KAction){K_ACT_TRACK_DELTA, a.track < CUTS[ci].track ? 1 : -1, 0, ms}); k_open_page(&a, (KPage)CUTS[ci].page); ci++; }
        if (f == 60) k_dispatch(&a, (KAction){K_ACT_PLAY, 0, 0, ms});
        /* the bass's Cut knob on HOME: down, then back up */
        if (t >= 19 && t < 22 && f % 6 == 0) k_dispatch(&a, (KAction){K_ACT_KNOB_TURN, 0, -1, ms});
        if (t >= 22.5 && t < 25.5 && f % 6 == 0) k_dispatch(&a, (KAction){K_ACT_KNOB_TURN, 0, 1, ms});
        k_tick(&a, ms); k_audio_sync(&au, &a);
        while (k_take_note(&a, &ne)) k_audio_note(&au, ne.track, ne.note, ne.vel, ne.vel > 0);
        k_audio_render(&au, s, SPF); k_audio_song_follow(&au, &a); k_audio_take_peaks(&au, &a, ms, 1);
        if (a.playing && au.current_step >= 0) { a.step = au.current_step; a.beat = (a.step / 4) & 3; }
        for (i = 0; i < SPF*2; i++) { float x = s[i]; int16_t y; if (x > peak) peak = x; if (-x > peak) peak = -x; if (x > 1) { x = 1; clip++; } if (x < -1) { x = -1; clip++; } y = (int16_t)(x * 32767); fwrite(&y, 2, 1, fa); }
        ui_draw(&a, &cur, ms);
        if (f % 2 == 0) { const GCanvas *cv = ui_draw_canvas(); for (i = 0; i < 240*240; i++) { uint32_t p = GPIX_RGB(cv->px[i]); row[3*i] = p >> 16; row[3*i+1] = p >> 8; row[3*i+2] = p; } fwrite(row, 1, sizeof row, fv); }
    }
    fprintf(stderr, "frames %d peak %.3f clipped %d playing %d\n", N, peak, clip, a.playing); fclose(fa); fclose(fv); return 0;
}
