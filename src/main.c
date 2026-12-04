/* SPDX-License-Identifier: GPL-3.0-only
 * SLOOPBOX - a gamepad groovebox for the R36S (ArkOS), built on the SLOOP engine.
 * SLOOP: https://github.com/isod89/sloop-fm1 (GPL-3.0), after Felucca by Leo Kuroshita / Hügelton Instruments.
 * AMB-1: https://github.com/charlesvestal/fm1-amb (MPL-2.0), Charles Vestal.
 * This file: the SDL2 host (audio, input, screens, step sequencer UI, tracks, patterns, projects).
 * Up to 16 tracks: four SLOOP engine instances (sb_inst.c, 3 synth parts + 1 drum track each) and the AMB-1 track. */
#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <unistd.h>
#include <errno.h>
#include "engine.c"          /* the types, the parameter tables and the pure helpers (this copy plays nothing) */
#include "sb_api.h"
#include "amb_bridge.h"
#include "tn_bridge.h"
#include "smp_load.h"
#ifdef SB_FONT
#include SB_FONT
#elif defined(SB_CLASSIC)
#include "font_classic.h"
#else
#include "font.h"
#endif

/* this file's own engine copy is never played: what touches an instance goes through its sb_api_t */
#define trk use_PT_not_trk
#define song use_the_api_not_song
#define TDRUM use_PT_not_TDRUM
#define is_drum use_ph_is_drum
#define track_desc use_api_track_desc
#define lock_desc use_api_lock_desc
#define lock_set use_api_lock_set
#define track_empty use_api_track_empty
#define steps_clear use_api_steps_clear
#define input_on use_api_note_on
#define input_off use_api_note_off
#define drum_on use_api_drum_hit
#define drum_kit use_kit_of
#define trk_silent use_mute_state
#define fill_held use_api_set_fill

#define SW 640
#define SH 480
#define APP_VERSION "0.13.2"

/* ------------------------------------------------------------------ colours --- */
typedef struct { uint8_t r, g, b; } rgb_t;
#ifdef SB_THEME
#include SB_THEME
#elif defined(SB_CLASSIC)
static const rgb_t C_BG = {14, 15, 20}, C_PANEL = {26, 28, 36}, C_GRID = {38, 41, 52}, C_GRID2 = {52, 56, 70},
                   C_TXT = {226, 228, 236}, C_DIM = {120, 124, 140}, C_CUR = {255, 255, 255}, C_PLAY = {255, 214, 64},
                   C_RED = {240, 80, 80}, C_GREEN = {90, 220, 120}, C_BLACKKEY = {20, 21, 28};
static const rgb_t PAL[8] = {{255, 140, 60}, {70, 200, 255}, {210, 110, 255}, {170, 230, 70},
                             {255, 100, 150}, {80, 230, 200}, {250, 200, 80}, {140, 150, 255}};
#else
/* MONOLITH's LCD, in colour (Game & Watch): a sage LCD lighter in the middle, dark green ink casting a shadow on the
 * reflector (SB_LCD), the tracks as coloured overlays, a dark header with a black display strip */
#define SB_LCD 1
static rgb_t C_BG = {176, 186, 158}, C_PANEL = {167, 178, 148}, C_GRID = {169, 179, 150}, C_GRID2 = {148, 159, 130},
                   C_TXT = {26, 34, 24}, C_DIM = {80, 92, 70}, C_CUR = {14, 20, 12}, C_PLAY = {222, 64, 50},
                   C_RED = {204, 48, 40}, C_GREEN = {40, 112, 52}, C_BLACKKEY = {166, 176, 147}, C_SHADOW = {150, 161, 132},
                   C_HDR = {77, 78, 83}, C_HDRBTN = {44, 44, 48}, C_HDRTXT = {224, 224, 216}, C_STRIP = {10, 10, 12},
                   C_TITLE = {250, 190, 60}, C_BEZEL = {117, 31, 40}, C_GHOST = {166, 177, 148}, C_HGHOST = {38, 36, 30};
static rgb_t PAL[8] = {{206, 70, 34}, {34, 92, 178}, {190, 112, 8}, {36, 116, 54},
                             {180, 52, 142}, {16, 118, 138}, {128, 90, 16}, {104, 64, 166}};
#endif

/* ------------------------------------------------------------------- render --- */
static SDL_Renderer *ren;
static SDL_Texture *font_s, *font_l;

static void col(rgb_t c) { SDL_SetRenderDrawColor(ren, c.r, c.g, c.b, 255); }
static void cola(rgb_t c, uint8_t a) { SDL_SetRenderDrawColor(ren, c.r, c.g, c.b, a); }
static rgb_t mix(rgb_t a, rgb_t b, int t) /* t 0..256 */
{
    rgb_t o = {(uint8_t)(a.r + ((b.r - a.r) * t >> 8)), (uint8_t)(a.g + ((b.g - a.g) * t >> 8)), (uint8_t)(a.b + ((b.b - a.b) * t >> 8))};
    return o;
}
static int ui_theme;                             /* FILE > THEME: 0 LCD, 1 DARK, 2 BEAT & BARDS, 3 PARCHMENT, 4 BLACK LCD (segment.cfg theme) */
#define THEME_LCD() (ui_theme == 0 || ui_theme == 4)   /* (an LCD: its shadows, its glow) */
#ifdef SB_LCD
static int sb_noshadow, sb_shoff = 2;            /* (sb_shoff: how far below the shadow falls; deeper on the intro) */
static int lum(rgb_t c) { return (c.r * 3 + c.g * 6 + c.b) / 10; }
#endif
static void fill(int x, int y, int w, int h, rgb_t c)
{
    if (w <= 0 || h <= 0) return;
#ifdef SB_LCD
    {   /* a segment (dark or coloured: far from the LCD's grey) casts its shadow down-right */
        if (!sb_noshadow && THEME_LCD() && abs(lum(c) - lum(C_BG)) > 30 && w < 400 && h < 300) {
            SDL_Rect sr = {x + sb_shoff, y + sb_shoff, w, h};
            col(C_SHADOW);
            SDL_RenderFillRect(ren, &sr);
        }
    }
#endif
    SDL_Rect r = {x, y, w, h};
    col(c);
    SDL_RenderFillRect(ren, &r);
}
static void frame(int x, int y, int w, int h, rgb_t c)
{
    SDL_Rect r = {x, y, w, h};
    col(c);
    SDL_RenderDrawRect(ren, &r);
}
static void frame2(int x, int y, int w, int h, rgb_t c) { frame(x, y, w, h, c); frame(x + 1, y + 1, w - 2, h - 2, c); }
static void blend_fill(int x, int y, int w, int h, rgb_t c, uint8_t a)
{
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
    cola(c, a);
    SDL_Rect r = {x, y, w, h};
    SDL_RenderFillRect(ren, &r);
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_NONE);
}
static SDL_Texture *font_tex(const unsigned char *bits, int w, int h)
{
    SDL_Texture *t = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, 95 * w, h);
    uint32_t *px = malloc(sizeof(uint32_t) * 95 * w * h);
    for (int g = 0; g < 95; g++)
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++)
                px[y * 95 * w + g * w + x] = (uint32_t)bits[(g * h + y) * w + x] << 24 | 0xFFFFFFu;
    SDL_UpdateTexture(t, 0, px, 95 * w * 4);
    SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
    free(px);
    return t;
}
static int text_at(int x, int y, const char *s, rgb_t c, int big)
{
    SDL_Texture *t = big ? font_l : font_s;
    int w = big ? FONT_L_W : FONT_S_W, h = big ? FONT_L_H : FONT_S_H;
#ifdef SB_LCD
    {   /* the shadow of the characters on the reflector */
        if (!sb_noshadow && THEME_LCD() && abs(lum(c) - lum(C_BG)) > 30) {
            SDL_SetTextureColorMod(t, C_SHADOW.r, C_SHADOW.g, C_SHADOW.b);
            int sx = x, o = big ? sb_shoff : (sb_shoff + 1) / 2;
            for (const char *q = s; *q; q++, sx += w) {
                int g = (unsigned char)*q;
                if (g < 32 || g > 126) g = '?';
                SDL_Rect src = {(g - 32) * w, 0, w, h}, dst = {sx + o, y + o, w, h};
                SDL_RenderCopy(ren, t, &src, &dst);
            }
        }
    }
#endif
    SDL_SetTextureColorMod(t, c.r, c.g, c.b);
    for (; *s; s++, x += w) {
        int g = (unsigned char)*s;
        if (g < 32 || g > 126) g = '?';
        SDL_Rect src = {(g - 32) * w, 0, w, h}, dst = {x, y, w, h};
        SDL_RenderCopy(ren, t, &src, &dst);
    }
    return x;
}
static int text_w(const char *s, int big) { return (int)strlen(s) * (big ? FONT_L_W : FONT_S_W); }
static void text_c(int cx, int y, const char *s, rgb_t c, int big) { text_at(cx - text_w(s, big) / 2, y, s, c, big); }
static void text_r(int rx, int y, const char *s, rgb_t c, int big) { text_at(rx - text_w(s, big), y, s, c, big); }

#ifdef SB_LCD
static int iclamp(int v, int a, int b);
/* a seven-segment digit, the unlit segments faint as on an LCD (d < 0: all unlit) */
static void seg7(int x, int y, int w, int h, int t, int d, rgb_t on, rgb_t off)
{
    static const uint8_t M[10] = {0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F};
    uint8_t m = d >= 0 && d <= 9 ? M[d] : 0;
    int hh = (h - t) / 2;
    const int R[7][4] = {{x + t, y, w - 2 * t, t},           {x + w - t, y + t, t, hh - t},     {x + w - t, y + hh + t, t, hh - t},
                         {x + t, y + 2 * hh, w - 2 * t, t},   {x, y + hh + t, t, hh - t},        {x, y + t, t, hh - t},
                         {x + t, y + hh, w - 2 * t, t}};
    int keep = sb_noshadow, sh = !keep && THEME_LCD() && abs(lum(on) - lum(C_BG)) > 30;
    sb_noshadow = 1;                           /* (a one-pixel shadow: the segments are thin) */
    for (int k = 0; k < 7; k++) if (!(m >> k & 1)) fill(R[k][0], R[k][1], R[k][2], R[k][3], off);
    int so = sb_shoff > 2 ? sb_shoff : 1;
    if (sh) for (int k = 0; k < 7; k++) if (m >> k & 1) fill(R[k][0] + so, R[k][1] + so, R[k][2], R[k][3], C_SHADOW);
    for (int k = 0; k < 7; k++) if (m >> k & 1) fill(R[k][0], R[k][1], R[k][2], R[k][3], on);
    sb_noshadow = keep;
}
/* n on nd digits, right-aligned at rx (leading digits unlit) */
static void seg7_num(int rx, int y, int n, int nd, int w, int h, int t, int gap, rgb_t on, rgb_t off)
{
    for (int i = 0; i < nd; i++) {
        int x = rx - (i + 1) * (w + gap) + gap;
        int d = (n > 0 || i == 0) ? n % 10 : -1;
        seg7(x, y, w, h, t, d, on, off);
        n /= 10;
    }
}
/* MONOLITH's meters: ticks rising left to right, the lit ones in colour, the rest faint */
static void meter(int x, int y, int w, int h, int v, int lo, int hi, rgb_t on)
{
    int n = w / 6;
    if (n < 2 || hi <= lo) return;
    int z = lo < 0 && hi > 0 ? (0 - lo) * (n - 1) / (hi - lo) : 0, p = (iclamp(v, lo, hi) - lo) * (n - 1) / (hi - lo);
    int keep = sb_noshadow;
    if (h < 8) sb_noshadow = 1;                 /* (small ones: no shadow) */
    for (int i = 0; i < n; i++) {
        int th = h / 3 + (h - h / 3) * i / (n - 1), lit = (i >= (p < z ? p : z) && i <= (p < z ? z : p)) && (p != z || i == p);
        fill(x + i * 6, y + h - th, 4, th, lit ? on : C_GHOST);
    }
    sb_noshadow = keep;
}
/* an icon, pixel art scaled by sc: '#' ink, anything else clear */
static void icon(int x, int y, const char *const *rows, int nr, int sc, rgb_t c)
{
    for (int r = 0; r < nr; r++)
        for (int k = 0; rows[r][k]; k++)
            if (rows[r][k] != '.') fill(x + k * sc, y + r * sc, sc, sc, c);
}
static const char *const ICON_SYN[9] = {"############", "#.#.#.#.##.#", "############", "#.##.##.##.#", "#.##.##.##.#",
                                        "#.##.##.##.#", "#..#..#..#.#", "#..#..#..#.#", "############"};
static const char *const ICON_DRM[9] = {"..########..", ".#........#.", "############", "#.#..#..#..#", ".#.##.##.##.",
                                        "#.#..#..#..#", "############", ".#........#.", "..########.."};
static const char *const ICON_AMB[9] = {"....###.....", "..##...##...", ".#.......##.", "#..........#", "#..........#",
                                        ".##########.", "............", ".#...#...#..", "#...#...#..."};
#endif

/* ------------------------------------------------------------------ helpers --- */
static const char *const NOTE_N[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
static void note_name(char *o, int n) { sprintf(o, "%s%d", NOTE_N[((n % 12) + 12) % 12], n / 12 - 1); }
static int iclamp(int v, int a, int b) { return v < a ? a : v > b ? b : v; }

static void fmt_param(char *o, const param_desc_t *d, int v)
{
    char val[24] = "";
    const char *unit = "";
    if (d->fmt == F_ENUM && d->names) {
        snprintf(o, 32, "%s", d->names[iclamp(v, d->min, d->max) - d->min]);
        return;
    }
    if (d->fmt == F_INT && d->names) {
        int n = 0, range = d->max - d->min + 1;
        while (d->names[n]) n++;
        snprintf(o, 32, "%s", n ? d->names[iclamp((v - d->min) * n / range, 0, n - 1)] : "?");
        return;
    }
    param_format(d, v, val, &unit);
    snprintf(o, 32, "%s%s", val, unit ? unit : "");
}
static int turn(const param_desc_t *d, int v, int steps)
{
    if (d->fmt == F_INT && d->names) return names_turn(d, v, steps);
    return iclamp(v + steps, d->min, d->max);
}

/* ------------------------------------------------------------------ tracks --- */
#define NINST 1                           /* one SLOOP engine: 12 synth parts + 4 drum tracks */
#define NPHYS NTRK                        /* its 16 tracks: phys = track index (NPART.. : the drum tracks) */
#define PH_AMB NPHYS                      /* the AMB-1 track */
#define MAXTR 16
enum { TT_SYN, TT_DRM, TT_AMB };
static const sb_api_t *const IN[NINST] = {&sb_api_0};
static int ntr;                           /* active tracks, in the user's order */
static uint8_t trp[MAXTR];                /* their slots */
static uint8_t umute[NPHYS + 1], usolo[NPHYS + 1];
static int amb_level = 100, amb_pan = 0;
static volatile int amb_active;

static int ph_type(int ph) { return ph == PH_AMB ? TT_AMB : (ph >= NPART ? TT_DRM : TT_SYN); }
static const sb_api_t *ph_api(int ph) { (void)ph; return IN[0]; }
static uint32_t ph_k(int ph) { return (uint32_t)ph; }
static track_t *PT(int ph) { return ph >= NPHYS ? 0 : &IN[0]->tracks[ph]; }
static int tr_index_of(int ph)
{
    for (int i = 0; i < ntr; i++) if (trp[i] == ph) return i;
    return -1;
}
static int ph_used(int ph) { return tr_index_of(ph) >= 0; }
static rgb_t tr_col(int i) { return PAL[i % 8]; }
static uint32_t kit_of(int ph) { return (uint32_t)iclamp(PT(ph)->p[P_E0], 0, DRUM_KITS - 1); }
static void tr_label(char *o, int i)           /* "S1", "D2", "AMB" */
{
    int ph = trp[i], ty = ph_type(ph), n = 0;
    if (ty == TT_AMB) { strcpy(o, "AMB"); return; }
    for (int j = 0; j <= i; j++) if (ph_type(trp[j]) == ty) n++;
    sprintf(o, "%c%d", ty == TT_DRM ? 'D' : 'S', n);
}
static void tr_sound_name(char *o, int ph, int maxc)
{
    if (ph_type(ph) != TT_AMB) {
        int ch, lo;
        ph_api(ph)->get_midi(ph_k(ph), &ch, &lo);
        if (ch && !lo) { snprintf(o, 40, "MIDI %d", ch); return; }
    }
    if (ph_type(ph) == TT_AMB) snprintf(o, 40, "%s", ab_piece_name(ab_piece_cur()));
    else if (ph_type(ph) == TT_DRM) snprintf(o, 40, "%s", DRUM_KIT_NAMES[kit_of(ph)]);
    else {
        const track_t *t = PT(ph);
        const engine_t *e = ENGINES[t->eng_req % NENGINES];
        snprintf(o, 40, "%s", e->npresets ? e->presets[t->preset % e->npresets].name : e->name);
    }
    if ((int)strlen(o) > maxc) o[maxc] = 0;
}

/* ------------------------------------------------------------------- audio --- */
static SDL_AudioDeviceID adev;
static volatile uint32_t cpu_pct;
static void lock(void) { if (adev) SDL_LockAudioDevice(adev); }
static void unlock(void) { if (adev) SDL_UnlockAudioDevice(adev); }
static int playing(void) { return IN[0]->playing(); }
static int g_get(uint32_t id) { return IN[0]->get_g(id); }
static int g_drum(uint32_t id) { return id == G_DRLVL || id == G_DRREV || id == G_DRDLY; }   /* each drum track its own */
static void g_set(uint32_t id, int v) { for (int i = 0; i < NINST; i++) IN[i]->set_g(id, v); if (id == G_BPM) ab_set(ab_param_id(AB_TEMPO), v); }
static int gd_which(uint32_t id) { return id == G_DRLVL ? 0 : id == G_DRREV ? 1 : 2; }
static int gd_get(int ph, uint32_t id) { return IN[0]->drum_g((uint32_t)(ph - NPART), (uint32_t)gd_which(id)); }
static void gd_set(int ph, uint32_t id, int v) { IN[0]->drum_g_set((uint32_t)(ph - NPART), (uint32_t)gd_which(id), v); }
static int master_vol = 96;                   /* 0..127 */
static void master_apply(void) { for (int i = 0; i < NINST; i++) IN[i]->set_master((uint32_t)master_vol * 3072u / 96u); }
static void transport(int on)
{
    for (int i = 0; i < NINST; i++) IN[i]->play(on);
    ab_clock(on ? AB_CLK_START : AB_CLK_STOP);
    ab_play(on);
}
static void panic_all(void)
{
    for (int i = 0; i < NINST; i++) IN[i]->panic();
    ab_play(0);
    ab_clock(AB_CLK_STOP);
}
/* mute / solo across the 16 tracks: written into each track's MUTE */
static void mutes_apply(void)
{
    int any = 0;
    for (int i = 0; i < ntr; i++) any |= usolo[trp[i]];
    for (int ph = 0; ph < NPHYS; ph++) {
        int on = ph_used(ph) && !umute[ph] && (!any || usolo[ph]);
        PT(ph)->p[P_MUTE] = (int16_t)!on;
    }
}
static int amb_audible(void)
{
    int any = 0;
    for (int i = 0; i < ntr; i++) any |= usolo[trp[i]];
    return amb_active && !umute[PH_AMB] && (!any || usolo[PH_AMB]);
}

/* --------------------------------------------------------------- patterns --- */
#define NPAT 8
#define NCHAIN 16
typedef struct {
    union { step_t step[NSTEP]; dstep_t dstep[NSTEP]; } s;
    int8_t micro[NSTEP];
    plock_t lock[NLOCK];
    uint8_t fill[NSTEP / 4];
    int16_t pp[4];                       /* P_SLEN .. P_SGATE */
    uint8_t prob[NSTEP], tcond[NSTEP];   /* each step's chance and loop condition */
} trkpat_t;
typedef struct { trkpat_t t[NPHYS]; } pattern_t;
static pattern_t pats[NPAT], clip;
static int clip_ok;
static volatile int pat_cur, pat_queue = -1;
static int8_t chain[NCHAIN];
static volatile int chain_on, chain_pos, chain_bars_left;

static void pat_empty(pattern_t *p)
{
    memset(p, 0, sizeof *p);
    for (int ph = 0; ph < NPHYS; ph++) {
        trkpat_t *t = &p->t[ph];
        if (ph_type(ph) == TT_SYN)
            for (int i = 0; i < NSTEP; i++) t->s.step[i].time = ST_REST;
        for (int i = 0; i < NLOCK; i++) t->lock[i].step = LOCK_FREE;
        for (int i = 0; i < 4; i++) t->pp[i] = TP[P_SLEN + i].def;
    }
}
static void pat_store(int n)                     /* the tracks -> pats[n] (audio locked) */
{
    for (int ph = 0; ph < NPHYS; ph++) {
        trkpat_t *p = &pats[n].t[ph];
        track_t *t = PT(ph);
        memcpy(&p->s, t->step, sizeof p->s);
        memcpy(p->micro, t->micro, sizeof p->micro);
        memcpy(p->lock, t->lock, sizeof p->lock);
        memcpy(p->fill, t->fill, sizeof p->fill);
        memcpy(p->prob, t->prob, sizeof p->prob);
        memcpy(p->tcond, t->tcond, sizeof p->tcond);
        for (int i = 0; i < 4; i++) p->pp[i] = t->p[P_SLEN + i];
    }
}
static void pat_load_one(int n, int ph)
{
    const trkpat_t *p = &pats[n].t[ph];
    track_t *t = PT(ph);
    locks_restore(t);
    memcpy(t->step, &p->s, sizeof p->s);
    memcpy(t->micro, p->micro, sizeof p->micro);
    memcpy(t->lock, p->lock, sizeof p->lock);
    memcpy(t->fill, p->fill, sizeof p->fill);
    memcpy(t->prob, p->prob, sizeof p->prob);
    memcpy(t->tcond, p->tcond, sizeof p->tcond);
    for (int i = 0; i < 4; i++) t->p[P_SLEN + i] = p->pp[i];
}
static void pat_load(int n) { for (int ph = 0; ph < NPHYS; ph++) pat_load_one(n, ph); }
static int pat_is_empty(int n)
{
    if (n == pat_cur) {
        for (int i = 0; i < ntr; i++)
            if (trp[i] < NPHYS && !ph_api(trp[i])->tempty(ph_k(trp[i]))) return 0;
        return 1;
    }
    for (int i = 0; i < ntr; i++) {
        int ph = trp[i];
        if (ph >= NPHYS) continue;
        for (int s = 0; s < NSTEP; s++) {
            if (ph_type(ph) == TT_DRM) { if (dstep_mask(&pats[n].t[ph].s.dstep[s])) return 0; }
            else if (pats[n].t[ph].s.step[s].time == ST_NOTE && pats[n].t[ph].s.step[s].n) return 0;
        }
    }
    return 1;
}
static void pat_switch(int n)                    /* audio locked */
{
    if (n == pat_cur) return;
    pat_store(pat_cur);
    pat_load(n);
    pat_cur = n;
}
static int pat_bars(void)                         /* bars a pattern takes in the chain: its longest track */
{
    uint32_t u = BEAT_U * 4u;
    for (int i = 0; i < ntr; i++) {
        if (trp[i] >= NPHYS) continue;
        const track_t *t = PT(trp[i]);
        uint32_t v = trk_len(t) * div_units(trk_div(t));
        if (v > u) u = v;
    }
    int b = (int)((u + BEAT_U * 4 - 1) / (BEAT_U * 4));
    return b < 1 ? 1 : b;
}
static int chain_next(int pos)
{
    for (int i = 1; i <= NCHAIN; i++) {
        int j = (pos + i) % NCHAIN;
        if (chain[j] >= 0) return j;
    }
    return pos;
}

static uint64_t clk_units(void)
{
    uint32_t b, p;
    IN[0]->clock(&b, &p);
    return (uint64_t)b * BEAT_U + p;
}
/* The audio: chunks of NBLK blocks. Instance 0 renders first and plans the chunk (the bar line, a pattern switch
 * and the block it falls in, AMB-1's clock ticks); instances 1..3 then render it on their own threads (the R36S
 * has four cores) while AMB-1 renders here; then the mix. The UI's lock (the audio device's) covers the workers:
 * they only run inside the callback. */
#define NBLK 16
#define CHUNK (NBLK * SB_CTL)
static int16_t ibuf[NINST][CHUNK * 2];
static struct { int blk, from, to; } plan;
static uint8_t plan_ticks[NBLK];
static SDL_sem *w_go[NINST], *w_done[NINST];
static int use_threads;
static void pat_switch_inst(int i, int from, int to)       /* one instance's tracks: from -> to (the others follow) */
{
    for (int k = 0; k < NTRK; k++) {
        int ph = i * NTRK + k;   /* (one instance: all 16) */
        trkpat_t *p = &pats[from].t[ph];
        track_t *t = PT(ph);
        memcpy(&p->s, t->step, sizeof p->s);
        memcpy(p->micro, t->micro, sizeof p->micro);
        memcpy(p->lock, t->lock, sizeof p->lock);
        memcpy(p->fill, t->fill, sizeof p->fill);
        memcpy(p->prob, t->prob, sizeof p->prob);
        memcpy(p->tcond, t->tcond, sizeof p->tcond);
        for (int q = 0; q < 4; q++) p->pp[q] = t->p[P_SLEN + q];
        pat_load_one(to, ph);
    }
}
static void inst_chunk(int i)
{
    for (int b = 0; b < NBLK; b++) {
        if (b == plan.blk) pat_switch_inst(i, plan.from, plan.to);
        IN[i]->render(ibuf[i] + b * SB_CTL * 2);
    }
}
static int worker(void *arg)
{
    int i = (int)(intptr_t)arg;
    for (;;) {
        SDL_SemWait(w_go[i]);
        inst_chunk(i);
        SDL_SemPost(w_done[i]);
    }
    return 0;
}
/* MIDI OUT on the host: the packets with when to send them, written by a thread to every USB MIDI port that takes them */
static Uint32 splash_until;                      /* the start screen, until then */
static int midi_out_delay = 25;                  /* ms (segment.cfg midi_out_delay): the external gear in time with the console */
static struct { uint32_t pkt; Uint32 due; } mo_host[1024];
static volatile uint32_t mo_hw, mo_hr;
static void mo_host_push(uint32_t pkt, Uint32 due)
{
    if (mo_hw - mo_hr >= 1024u) return;
    mo_host[mo_hw % 1024u].pkt = pkt;
    mo_host[mo_hw % 1024u].due = due;
    __atomic_store_n(&mo_hw, mo_hw + 1u, __ATOMIC_RELEASE);
}
static void render_chunk(int16_t *out)
{
    static int16_t ab[CHUNK * 2];
    plan.blk = -1;
    if (pat_queue >= 0 && !playing()) {            /* stopped: at once */
        pat_switch(pat_queue);
        pat_queue = -1;
    }
    IN[0]->chunk_begin();
    for (int b = 0; b < NBLK; b++) {
        uint32_t beat, pos;
        IN[0]->clock(&beat, &pos);
        int pl = playing();
        int bar = pl && beat % 4 == 3 && pos + (uint32_t)SB_CTL * (uint32_t)g_get(G_BPM) >= BEAT_U;   /* in this block */
        if (bar && chain_on && --chain_bars_left <= 0) {
            chain_pos = chain_next(chain_pos);
            if (chain[chain_pos] >= 0) pat_queue = chain[chain_pos];
            chain_bars_left = -1;
        }
        if (bar && pat_queue >= 0 && plan.blk < 0) {
            plan.blk = b; plan.from = pat_cur; plan.to = pat_queue;
            pat_switch_inst(0, plan.from, plan.to);
        }
        if (chain_on && chain_bars_left < 0) chain_bars_left = pat_bars();
        uint64_t u0 = clk_units();
        IN[0]->render(ibuf[0] + b * SB_CTL * 2);
        {   /* MIDI OUT: what the block sent, stamped for when its sound will be heard (the audio's latency) */
            uint32_t pkt;
            Uint32 due = SDL_GetTicks() + (Uint32)midi_out_delay + (Uint32)(b * SB_CTL * 1000 / SB_FS);
            while (IN[0]->midi_out_pop(&pkt)) mo_host_push(pkt, due);
        }
        uint64_t u1 = clk_units();
        plan_ticks[b] = (uint8_t)(pl && u1 > u0 ? (u1 * 24u / BEAT_U - u0 * 24u / BEAT_U) : 0);
    }
    IN[0]->chunk_end();
    if (use_threads) for (int i = 1; i < NINST; i++) SDL_SemPost(w_go[i]);
    else {
        for (int i = 1; i < NINST; i++) {
            int keep = plan.blk;
            inst_chunk(i);
            plan.blk = keep;
        }
    }
    memset(ab, 0, sizeof ab);
    if (amb_active) {
        int lv = amb_audible() ? amb_level : 0;
        for (int b = 0; b < NBLK; b++) {
            for (int k = 0; k < plan_ticks[b] && k < 8; k++) ab_clock(AB_CLK_TICK);
            ab_render_add(ab + b * SB_CTL * 2, SB_CTL, lv, amb_pan);
        }
    }
    if (use_threads) for (int i = 1; i < NINST; i++) SDL_SemWait(w_done[i]);
    if (plan.blk >= 0) { pat_cur = plan.to; pat_queue = -1; }
    for (int j = 0; j < CHUNK * 2; j++) {           /* the mix, a soft knee over 24000 */
        int32_t x = ab[j], a;
        for (int i = 0; i < NINST; i++) x += ibuf[i][j];
        a = x < 0 ? -x : x;
        if (a > 24000) { a = 24000 + (a - 24000) / 4; if (a > 32767) a = 32767; x = x < 0 ? -a : a; }
        out[j] = (int16_t)x;
    }
}
static volatile Uint32 audio_cb_t;               /* the audio callback's last run (a lost output: reopened) */
static void audio_cb(void *u, Uint8 *stream, int len)
{
    audio_cb_t = SDL_GetTicks();
    static int16_t out[CHUNK * 2];
    static int have = 0;
    int16_t *dst = (int16_t *)stream;
    int frames = len / 4;
    Uint64 t0 = SDL_GetPerformanceCounter();
    (void)u;
    while (frames > 0) {
        if (!have) { render_chunk(out); have = CHUNK; }
        int n = have < frames ? have : frames;
        memcpy(dst, out + (CHUNK - have) * 2, n * 4);
        dst += n * 2;
        frames -= n;
        have -= n;
    }
    double el = (double)(SDL_GetPerformanceCounter() - t0) / SDL_GetPerformanceFrequency();
    double budget = (double)(len / 4) / SB_FS;
    uint32_t p = (uint32_t)(el * 100.0 / budget);
    cpu_pct = (cpu_pct * 7 + p) / 8;
}
static void threads_start(void)
{
    IN[0]->threads_start();                   /* the engine spreads its tracks over the cores itself */
    use_threads = 0;
    if (NINST < 2) return;
    use_threads = SDL_GetCPUCount() > 1 && !getenv("SLOOPBOX_NOTHREADS");
    if (!use_threads) return;
    for (int i = 1; i < NINST; i++) {
        w_go[i] = SDL_CreateSemaphore(0);
        w_done[i] = SDL_CreateSemaphore(0);
        if (!SDL_CreateThread(worker, "sloopbox-inst", (void *)(intptr_t)i)) { use_threads = 0; return; }
    }
}

/* ------------------------------------------------------------- track list --- */
static int tr_add(int ty)                       /* -> the new track's index, -1 no room (audio locked) */
{
    if (ntr >= MAXTR) return -1;
    int ph = -1;
    if (ty == TT_AMB) ph = ph_used(PH_AMB) ? -1 : PH_AMB;
    else
        for (int i = 0; i < NPHYS && ph < 0; i++) if (ph_type(i) == ty && !ph_used(i)) ph = i;
    if (ph < 0) return -1;
    trp[ntr++] = (uint8_t)ph;
    umute[ph] = usolo[ph] = 0;
    if (ph == PH_AMB) {
        amb_active = 1;
        if (playing()) { ab_clock(AB_CLK_START); ab_play(1); }
    } else {
        const sb_api_t *a = ph_api(ph);
        a->sclear(ph_k(ph));
        if (ty == TT_SYN) { static const uint8_t E[4] = {0, 1, 4, 10}; a->set_engine(ph_k(ph), E[ph % 4]); }
    }
    mutes_apply();
    return ntr - 1;
}
static void tr_remove(int i)                    /* (audio locked) */
{
    if (i < 0 || i >= ntr) return;
    int ph = trp[i];
    for (int j = i; j < ntr - 1; j++) trp[j] = trp[j + 1];
    ntr--;
    if (ph == PH_AMB) { amb_active = 0; ab_panic(); }
    else {
        ph_api(ph)->set_midi(ph_k(ph), 0, 1);
        ph_api(ph)->sclear(ph_k(ph));
        for (int p = 0; p < NPAT; p++) {         /* gone from every pattern */
            trkpat_t *t = &pats[p].t[ph];
            memset(t, 0, sizeof *t);
            if (ph_type(ph) == TT_SYN) for (int s = 0; s < NSTEP; s++) t->s.step[s].time = ST_REST;
            for (int l = 0; l < NLOCK; l++) t->lock[l].step = LOCK_FREE;
            for (int q = 0; q < 4; q++) t->pp[q] = TP[P_SLEN + q].def;
        }
    }
    mutes_apply();
}

/* ------------------------------------------------------------------ project --- */
static char base_dir[512] = "./", proj_dir[600];
/* ---- user samples (SD card: samples/), into SLOOP's slots USR1..4 */
static char smp_dir[600], slot_name[4][SMPL_NAME];
static uint8_t chop_user[3];                     /* USR1..3: slices placed by hand (saved in the project) */
static void toast(const char *s);
static void lock(void);
static void unlock(void);
static int smp_slot_load(int k, const char *entry, int quiet)   /* (main thread: the conversion out of the audio lock) */
{
    static uint8_t *img;
    char msg[64];
    if (!img) img = malloc(4u << 20);
    if (!img || k < 0 || k > 3) return 0;
    uint32_t len = smpl_build(smp_dir, entry, img, 4u << 20, msg, sizeof msg);
    if (!len) { if (!quiet) toast(msg); return 0; }
    lock();
    int ok = IN[0]->user_slot((uint32_t)k, img, len);
    unlock();
    if (ok) snprintf(slot_name[k], SMPL_NAME, "%s", entry);
    if (ok && k < 3) chop_user[k] = 0;
    if (!quiet || !ok) toast(ok ? msg : "THE SLOT REFUSED IT");
    return ok;
}
static void smp_slot_clear(int k)
{
    lock();
    IN[0]->user_slot((uint32_t)k, 0, 0);
    unlock();
    slot_name[k][0] = 0;
}
#define PRJ_MAGIC 0x58424C53u   /* "SLBX" */
#define PRJ_VER 3u
#define NPROJ 8
#define AB_MAXP 64

static int proj_save(const char *path)
{
    FILE *f = fopen(path, "wb");
    if (!f) return 0;
    lock();
    pat_store(pat_cur);
    uint32_t h[6] = {PRJ_MAGIC, PRJ_VER, G_COUNT, P_COUNT, (uint32_t)ab_nparams(), sizeof(pattern_t)};
    fwrite(h, sizeof h, 1, f);
    int16_t g[G_COUNT];
    for (int i = 0; i < G_COUNT; i++) g[i] = (int16_t)g_get((uint32_t)i);
    fwrite(g, sizeof g, 1, f);
    int32_t misc[8] = {master_vol, ntr, pat_cur, chain_on, amb_level, amb_pan, ab_piece_cur(), (int32_t)ab_pool_get()};
    fwrite(misc, sizeof misc, 1, f);
    fwrite(trp, sizeof trp, 1, f);
    fwrite(umute, sizeof umute, 1, f);
    fwrite(usolo, sizeof usolo, 1, f);
    fwrite(chain, sizeof chain, 1, f);
    int16_t dg[NDRUMT][3];
    for (int i = 0; i < NDRUMT; i++) for (int w = 0; w < 3; w++) dg[i][w] = (int16_t)IN[0]->drum_g((uint32_t)i, (uint32_t)w);
    fwrite(dg, sizeof dg, 1, f);
    for (int ph = 0; ph < NPHYS; ph++) {
        track_t *t = PT(ph);
        fwrite(&t->eng_req, 1, 1, f);
        fwrite(&t->preset, 1, 1, f);
        fwrite(t->p, sizeof t->p, 1, f);
    }
    int16_t ap[AB_MAXP] = {0};
    for (int i = 0; i < ab_nparams() && i < AB_MAXP; i++) ap[i] = (int16_t)ab_get(i);
    fwrite(ap, sizeof ap, 1, f);
    fwrite(pats, sizeof pats, 1, f);
    uint32_t sm = 0x4C504D53u;                  /* "SMPL": the user samples, by their names in samples/ */
    fwrite(&sm, 4, 1, f);
    fwrite(slot_name, sizeof slot_name, 1, f);
    uint32_t mm = 0x4F44494Du;                  /* "MIDO": each track's MIDI OUT channel and own sound */
    uint8_t mch[NPHYS], mlo[NPHYS];
    for (int ph = 0; ph < NPHYS; ph++) { int c, l; ph_api(ph)->get_midi(ph_k(ph), &c, &l); mch[ph] = (uint8_t)c; mlo[ph] = (uint8_t)l; }
    uint32_t cm = 0x504F4843u;                  /* "CHOP": the slices placed by hand, per slot */
    fwrite(&cm, 4, 1, f);
    for (int u = 0; u < 3; u++) {
        uint32_t pos[32] = {0}, len = 0;
        int32_t n = chop_user[u] ? IN[0]->chop_get((uint32_t)u, pos, 32, &len) : 0;
        fwrite(&n, 4, 1, f);
        fwrite(pos, sizeof pos, 1, f);
    }
    fwrite(&mm, 4, 1, f);
    fwrite(mch, sizeof mch, 1, f);
    fwrite(mlo, sizeof mlo, 1, f);
    unlock();
    fclose(f);
    return 1;
}
static int proj_load(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    uint32_t h[6];
    static int16_t g[G_COUNT], p[NPHYS][P_COUNT], ap[AB_MAXP];
    static pattern_t np[NPAT];
    static uint8_t eng[NPHYS], pre[NPHYS], ntrp[MAXTR], nm[NPHYS + 1], ns[NPHYS + 1];
    int32_t misc[8];
    int8_t ch[NCHAIN];
    int16_t dg[NDRUMT][3];
    int ok = fread(h, sizeof h, 1, f) == 1 && h[0] == PRJ_MAGIC && h[1] == PRJ_VER && h[2] == G_COUNT && h[3] == P_COUNT &&
             h[4] == (uint32_t)ab_nparams() && h[5] == sizeof(pattern_t);
    ok = ok && fread(g, sizeof g, 1, f) == 1 && fread(misc, sizeof misc, 1, f) == 1 && fread(ntrp, sizeof ntrp, 1, f) == 1 &&
         fread(nm, sizeof nm, 1, f) == 1 && fread(ns, sizeof ns, 1, f) == 1 && fread(ch, sizeof ch, 1, f) == 1 && fread(dg, sizeof dg, 1, f) == 1;
    for (int ph = 0; ok && ph < NPHYS; ph++)
        ok = fread(&eng[ph], 1, 1, f) == 1 && fread(&pre[ph], 1, 1, f) == 1 && fread(p[ph], sizeof p[ph], 1, f) == 1;
    ok = ok && fread(ap, sizeof ap, 1, f) == 1 && fread(np, sizeof np, 1, f) == 1;
    static char sn[4][SMPL_NAME];
    uint32_t sm = 0;
    int have_sn = ok && fread(&sm, 4, 1, f) == 1 && sm == 0x4C504D53u && fread(sn, sizeof sn, 1, f) == 1;
    static uint32_t cpos[3][32];
    int32_t cn[3] = {0, 0, 0};
    uint32_t cm = 0;
    int have_ch = have_sn && fread(&cm, 4, 1, f) == 1 && cm == 0x504F4843u;
    for (int u = 0; u < 3 && have_ch; u++) have_ch = fread(&cn[u], 4, 1, f) == 1 && fread(cpos[u], sizeof cpos[u], 1, f) == 1;
    static uint8_t mch[NPHYS], mlo[NPHYS];
    uint32_t mm = 0;
    int have_mo = have_ch && fread(&mm, 4, 1, f) == 1 && mm == 0x4F44494Du && fread(mch, sizeof mch, 1, f) == 1 && fread(mlo, sizeof mlo, 1, f) == 1;
    fclose(f);
    if (!ok || misc[1] < 1 || misc[1] > MAXTR) return 0;
    lock();
    transport(0);
    panic_all();
    for (int i = 0; i < G_COUNT; i++)
        if (i != G_SYNC && i != G_MIDI) g_set((uint32_t)i, iclamp(g[i], GP[i].min, GP[i].max));
    master_vol = iclamp(misc[0], 0, 127);
    master_apply();
    for (int i = 0; i < NDRUMT; i++) {
        IN[0]->drum_g_set((uint32_t)i, 0, iclamp(dg[i][0], GP[G_DRLVL].min, GP[G_DRLVL].max));
        IN[0]->drum_g_set((uint32_t)i, 1, iclamp(dg[i][1], GP[G_DRREV].min, GP[G_DRREV].max));
        IN[0]->drum_g_set((uint32_t)i, 2, iclamp(dg[i][2], GP[G_DRDLY].min, GP[G_DRDLY].max));
    }
    ntr = misc[1];
    memcpy(trp, ntrp, sizeof trp);
    memcpy(umute, nm, sizeof umute);
    memcpy(usolo, ns, sizeof usolo);
    memcpy(chain, ch, sizeof chain);
    for (int ph = 0; ph < NPHYS; ph++) ph_api(ph)->sound_load(ph_k(ph), eng[ph], pre[ph], p[ph]);
    memcpy(pats, np, sizeof pats);
    pat_cur = iclamp(misc[2], 0, NPAT - 1);
    pat_queue = -1;
    chain_on = 0;
    pat_load(pat_cur);
    amb_active = tr_index_of(PH_AMB) >= 0;
    amb_level = iclamp(misc[4], 0, 127);
    amb_pan = iclamp(misc[5], -64, 63);
    ab_piece(misc[6]);
    for (int i = 0; i < ab_nparams() && i < AB_MAXP; i++) ab_set(i, ap[i]);
    ab_pool((uint32_t)misc[7]);
    ab_set(ab_param_id(AB_TEMPO), g_get(G_BPM));
    for (int ph = 0; ph < NPHYS; ph++) ph_api(ph)->set_midi(ph_k(ph), have_mo ? mch[ph] : 0, have_mo ? mlo[ph] : 1);
    mutes_apply();
    unlock();
    for (int k = 0; k < 4 && have_sn; k++) {    /* the project's samples (from samples/ again) */
        sn[k][SMPL_NAME - 1] = 0;
        if (!strcmp(sn[k], slot_name[k])) continue;
        if (!sn[k][0]) smp_slot_clear(k);
        else if (!smp_slot_load(k, sn[k], 1)) { char m[80]; snprintf(m, sizeof m, "MISSING SAMPLE: %.40s", sn[k]); toast(m); }
    }
    for (int u = 0; u < 3; u++) {               /* the slices placed by hand */
        lock();
        if (have_ch && cn[u] > 0 && cn[u] <= 32 && slot_name[u][0]) chop_user[u] = IN[0]->chop_set((uint32_t)u, cpos[u], cn[u]) > 0;
        else if (chop_user[u]) { IN[0]->chop_set((uint32_t)u, 0, 0); chop_user[u] = 0; }
        unlock();
    }
    return 1;
}
static void proj_path(char *o, int slot) { snprintf(o, 700, "%sproject%d.sbx", proj_dir, slot + 1); }
static int proj_exists(int slot)
{
    char p[700];
    proj_path(p, slot);
    FILE *f = fopen(p, "rb");
    if (f) fclose(f);
    return f != 0;
}

/* -------------------------------------------------------------------- input --- */
enum { B_UP, B_DOWN, B_LEFT, B_RIGHT, B_A, B_B, B_X, B_Y, B_L1, B_R1, B_L2, B_R2, B_SEL, B_START, B_N };
enum { EV_PRESS, EV_REPEAT, EV_RELEASE };
static const char *const BTN_NAME[B_N] = {"up", "down", "left", "right", "a", "b", "x", "y", "l1", "r1", "l2", "r2", "select", "start"};
static uint8_t bmask[B_N];                    /* per source bit: 1 keys, 2 controller, 4 raw joystick, 8 stick, 16 hat, 32 axis */
static Uint32 bnext[B_N];
static int raw_map[B_N] = {8, 9, 10, 11, 1, 0, 2, 3, 4, 5, 6, 7, 12, 13};   /* R36S/ArkOS raw joystick guess (cfg) */
static int layout_xbox;                        /* 0: Nintendo labels (R36S: A right, B bottom) */
static int audio_out_cfg;                      /* segment.cfg audio_out: 0 the system's output (else the console's), 1 always the console's */
static int face_map[4] = {-1, -1, -1, -1};
static int face_cfg;                           /* face_map came from segment.cfg (BUTTON SETUP): it wins over es_input.cfg */     /* BUTTON SETUP: SDL's A, B, X, Y -> our button (segment.cfg btn_*) */
static void cfg_set(const char *key, int v)     /* one setting of segment.cfg changed (the others as they were); written
                                                  * in place: renaming over a file can fail on the SD card's exFAT */
{
    char path[700], line[256], k[64];
    static char buf[16384];
    size_t n = 0;
    int done = 0, d;
    snprintf(path, sizeof path, "%ssegment.cfg", base_dir);
    FILE *f = fopen(path, "r");
    while (f && fgets(line, sizeof line, f)) {
        if (line[0] != '#' && sscanf(line, " %63[^= ] = %d", k, &d) == 2 && !strcmp(k, key)) {
            snprintf(line, sizeof line, "%s = %d\n", key, v);
            done = 1;
        }
        size_t l = strlen(line);
        if (n + l < sizeof buf) { memcpy(buf + n, line, l); n += l; }
    }
    if (f) fclose(f);
    if (!done) n += (size_t)snprintf(buf + n, sizeof buf - n, "%s = %d\n", key, v);
    FILE *o = fopen(path, "w");
    if (!o) { fprintf(stderr, "cfg: cannot write %s\n", path); return; }
    fwrite(buf, 1, n, o);
    fclose(o);
    sync();
}
static char last_raw[64] = "-";
static int held(int b) { return bmask[b] != 0; }
static void handle(int b, int ev);
static void undo_check_hook(void);
static void btn_set(int b, int src, int down)
{
    if (b < 0 || b >= B_N) return;
    int was = bmask[b] != 0;
    if (down) bmask[b] |= (uint8_t)src; else bmask[b] &= (uint8_t)~src;
    int is = bmask[b] != 0;
    if (is && !was && splash_until && (Sint32)(splash_until - SDL_GetTicks()) > 0) { splash_until = 0; return; }   /* (the start screen) */
    if (is == was) return;                      /* nothing pressed or let go (the sticks send motion all the time):
                                                 * never take the audio lock for it */
    lock();                                     /* (a recursive mutex: the handlers may lock again) */
    if (is && !was) {
        bnext[b] = SDL_GetTicks() + 280;
        handle(b, EV_PRESS);
    } else if (!is && was) {
        handle(b, EV_RELEASE);
    }
    undo_check_hook();
    unlock();
}
static void repeat_poll(void)
{
    Uint32 now = SDL_GetTicks();
    for (int b = B_UP; b <= B_RIGHT; b++)
        if (held(b) && (Sint32)(now - bnext[b]) >= 0) {
            bnext[b] = now + 55;
            lock();
            handle(b, EV_REPEAT);
            undo_check_hook();
            unlock();
        }
}
static void cfg_load(void)
{
    char path[700];
    snprintf(path, sizeof path, "%ssegment.cfg", base_dir);
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[128];
    while (fgets(line, sizeof line, f)) {
        char k[64];
        int v;
        if (line[0] == '#' || sscanf(line, " %63[^= ] = %d", k, &v) != 2) continue;
        if (!strcmp(k, "layout_xbox")) layout_xbox = v;
        if (!strncmp(k, "btn_", 4) && v >= 0 && v < 4) {   /* btn_a = 1: SDL's button 1 (B) is our A */
            static const char FN[4] = {'a', 'b', 'x', 'y'};
            static const int FB[4] = {B_A, B_B, B_X, B_Y};
            for (int i = 0; i < 4; i++) if (k[4] == FN[i] && !k[5]) { face_map[v] = FB[i]; face_cfg = 1; }
        }
        if (!strcmp(k, "audio_out")) audio_out_cfg = v;
        if (!strcmp(k, "midi_out_delay")) midi_out_delay = iclamp(v, 0, 200);
        if (!strcmp(k, "theme")) ui_theme = iclamp(v, 0, 4);
        if (!strcmp(k, "buttons_set") && v) face_cfg = 1;
        if (!strcmp(k, "audio_cores") && !getenv("SLOOPBOX_CORES")) { char c[16]; snprintf(c, sizeof c, "%d", v); setenv("SLOOPBOX_CORES", c, 1); }
        for (int b = 0; b < B_N; b++) {
            char n[32];
            snprintf(n, sizeof n, "raw_%s", BTN_NAME[b]);
            if (!strcmp(k, n)) raw_map[b] = v;
        }
    }
    fclose(f);
}

/* EmulationStation's button setup (es_input.cfg: the console's own, made at the first start of ArkOS): which joystick
 * button is A, B, X, Y. With the pad's SDL binding it maps SDL's A/B/X/Y to the right ones, so the labels match
 * without BUTTON SETUP (which wins when it was done) */
static int es_btn[4] = {-1, -1, -1, -1};          /* joystick button of a, b, x, y in es_input.cfg */
static void es_input_load(const char *devname)
{
    static const char *const PATHS[] = {"/home/ark/.emulationstation/es_input.cfg", "/root/.emulationstation/es_input.cfg",
                                        "/etc/emulationstation/es_input.cfg", "/opt/system/Tools/es_input.cfg", 0};
    static const char NM[4] = {'a', 'b', 'x', 'y'};
    char home[300];
    const char *hp = getenv("HOME");
    snprintf(home, sizeof home, "%s/.emulationstation/es_input.cfg", hp ? hp : "/root");
    for (int pi = -1; PATHS[pi + 1] || pi < 0; pi++) {
        FILE *f = fopen(pi < 0 ? home : PATHS[pi], "r");
        if (!f) continue;
        char ln[512];
        int in = 0, best = 0, got[4] = {-1, -1, -1, -1};
        while (fgets(ln, sizeof ln, f)) {
            if (strstr(ln, "<inputConfig")) {
                in = strstr(ln, "type=\"joystick\"") != 0;
                if (in && devname && devname[0] && strstr(ln, devname)) best = 1;
                for (int i = 0; i < 4 && in; i++) got[i] = -1;
            } else if (strstr(ln, "</inputConfig>")) {
                if (in && got[0] >= 0 && got[1] >= 0 && (es_btn[0] < 0 || best)) memcpy(es_btn, got, sizeof got);
                if (best) break;
                in = 0;
            } else if (in) {
                char *nm = strstr(ln, "name=\""), *ty = strstr(ln, "type=\"button\""), *id = strstr(ln, "id=\"");
                if (nm && ty && id && nm[7] == '"')
                    for (int i = 0; i < 4; i++) if (nm[6] == NM[i]) got[i] = atoi(id + 4);
            }
        }
        fclose(f);
        if (es_btn[0] >= 0) { fprintf(stderr, "buttons: es_input.cfg %s: a=%d b=%d x=%d y=%d\n", pi < 0 ? home : PATHS[pi], es_btn[0], es_btn[1], es_btn[2], es_btn[3]); return; }
    }
    fprintf(stderr, "buttons: no es_input.cfg found\n");
}
static void es_map_controller(SDL_GameController *gc)   /* SDL's A/B/X/Y -> the labels es_input.cfg gives their buttons */
{
    static const int FB[4] = {B_A, B_B, B_X, B_Y};
    if (!gc) return;
    es_input_load(SDL_GameControllerName(gc));
    if (face_cfg || es_btn[0] < 0) return;
    int m[4] = {-1, -1, -1, -1}, ok = 1;
    for (int sb = SDL_CONTROLLER_BUTTON_A; sb <= SDL_CONTROLLER_BUTTON_Y; sb++) {
        SDL_GameControllerButtonBind bd = SDL_GameControllerGetBindForButton(gc, (SDL_GameControllerButton)sb);
        if (bd.bindType != SDL_CONTROLLER_BINDTYPE_BUTTON) { ok = 0; break; }
        for (int i = 0; i < 4; i++) if (es_btn[i] == bd.value.button) m[sb] = FB[i];
        if (m[sb] < 0) ok = 0;
    }
    if (!ok) { fprintf(stderr, "buttons: es_input.cfg does not cover the pad's A/B/X/Y, keeping the default\n"); return; }
    memcpy(face_map, m, sizeof m);
    fprintf(stderr, "buttons: from es_input.cfg (SDL A->%s B->%s X->%s Y->%s)\n", BTN_NAME[m[0]], BTN_NAME[m[1]], BTN_NAME[m[2]], BTN_NAME[m[3]]);
}
static void es_map_raw(void)                       /* raw joystick mode: A/B/X/Y straight from es_input.cfg */
{
    static const int FB[4] = {B_A, B_B, B_X, B_Y};
    es_input_load(0);
    if (face_cfg) return;
    for (int i = 0; i < 4; i++) if (es_btn[i] >= 0) raw_map[FB[i]] = es_btn[i];
}
static int gc_button(int sdlb)
{
    switch (sdlb) {
    case SDL_CONTROLLER_BUTTON_DPAD_UP: return B_UP;
    case SDL_CONTROLLER_BUTTON_DPAD_DOWN: return B_DOWN;
    case SDL_CONTROLLER_BUTTON_DPAD_LEFT: return B_LEFT;
    case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: return B_RIGHT;
    case SDL_CONTROLLER_BUTTON_A: case SDL_CONTROLLER_BUTTON_B: case SDL_CONTROLLER_BUTTON_X: case SDL_CONTROLLER_BUTTON_Y:
        if (face_map[sdlb] >= 0) return face_map[sdlb];   /* (BUTTON SETUP) */
        break;
    default: break;
    }
    switch (sdlb) {
    case SDL_CONTROLLER_BUTTON_A: return layout_xbox ? B_A : B_B;      /* south */
    case SDL_CONTROLLER_BUTTON_B: return layout_xbox ? B_B : B_A;      /* east */
    case SDL_CONTROLLER_BUTTON_X: return layout_xbox ? B_X : B_Y;      /* west */
    case SDL_CONTROLLER_BUTTON_Y: return layout_xbox ? B_Y : B_X;      /* north */
    case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: return B_L1;
    case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: return B_R1;
    case SDL_CONTROLLER_BUTTON_BACK: return B_SEL;
    case SDL_CONTROLLER_BUTTON_START: return B_START;
    default: return -1;
    }
}
static int key_button(SDL_Keycode k)
{
    switch (k) {
    case SDLK_UP: return B_UP;
    case SDLK_DOWN: return B_DOWN;
    case SDLK_LEFT: return B_LEFT;
    case SDLK_RIGHT: return B_RIGHT;
    case SDLK_x: return B_A;
    case SDLK_z: return B_B;
    case SDLK_s: return B_X;
    case SDLK_a: return B_Y;
    case SDLK_q: return B_L1;
    case SDLK_w: return B_R1;
    case SDLK_1: return B_L2;
    case SDLK_2: return B_R2;
    case SDLK_BACKSPACE: case SDLK_RSHIFT: return B_SEL;
    case SDLK_RETURN: return B_START;
    default: return -1;
    }
}

/* --------------------------------------------------------------------- UI --- */
enum { SCR_SEQ, SCR_LIVE, SCR_FX, SCR_SOUND, SCR_MIX, SCR_TRACKS, SCR_PAT, SCR_FILE, SCR_N };
static const char *const SCR_NAME[SCR_N] = {"SEQ", "LIVE", "FX", "SOUND", "MIX", "TRACKS", "PATTERN", "FILE"};
static struct {
    int scr, k;                                 /* screen, selected track (index in trp) */
    int step[NPHYS + 1];                        /* step cursor per slot */
    int note[NPHYS], top[NPHYS], last_note[NPHYS];
    int lane[NPHYS];                            /* drum cursor lane */
    int grab, grab_head, grab_len;              /* A held on a note: its head step, its length */
    int grab_moved, grab_fresh;
    int snd_row[NPHYS + 1], snd_top[NPHYS + 1];
    int mix_row, mix_col, mix_top, mix_global, gl_row;
    int tr_row;
    int pat_row, pat_col;
    int file_row;
    int browse, browse_n, browse_row, browse_top, browse_slot;   /* FILE: the samples/ browser */
    int bsetup, bs_got[4];                                      /* FILE: BUTTON SETUP, its step (1..4) */
    int menu, menu_row, menu_top;
    int amb_cur;                                /* AMB garden cursor: pitch class offset 0..11 */
    int chop_edit, chop_sel, chop_moved;       /* SOUND: the CHOP view's slices edited by hand */
    int fx_btn;                                 /* FX: the button holding a punch-in (-1 none) */
    int amb_page, amb_knob;                     /* AMB: the page (as on the FM-1), the knob picked on it */
    int confirm;
    Uint32 confirm_t;
    char toast[80];
    Uint32 toast_t;
    int aud_ph, aud_note;
    Uint32 aud_off;
    int quit, dirty, fill;
    Uint32 sel_t;                               /* SELECT went down then; sel_used: a combo since (no help card) */
    int sel_used;
    int live_oct, live_rec;                     /* LIVE: octave, recording */
    int live_note[8], live_start[8];            /* the note each of the 8 buttons sounds, and the step it began on */
    int live_down;                              /* buttons down (step entry advances when they are all up) */
} ui;

static int CP(void) { return trp[iclamp(ui.k, 0, ntr - 1)]; }  /* the current track's slot */
static track_t *CT(void) { return PT(CP()); }

static void toast(const char *s)
{
    snprintf(ui.toast, sizeof ui.toast, "%s", s);
    ui.toast_t = SDL_GetTicks() + 1600;
}
static int confirm(int id, const char *what)
{
    Uint32 now = SDL_GetTicks();
    if (ui.confirm == id && now - ui.confirm_t < 2500) {
        ui.confirm = 0;
        return 1;
    }
    ui.confirm = id;
    ui.confirm_t = now;
    char m[80];
    snprintf(m, sizeof m, "%s: press again", what);
    toast(m);
    return 0;
}

int confirm_fn(int id, const char *what) { return confirm(id, what); }
static void audition_end(void)
{
    if (ui.aud_note) {
        ph_api(ui.aud_ph)->note_off(ph_k(ui.aud_ph), (uint32_t)ui.aud_note);
        ui.aud_note = 0;
    }
}
static void audition(int ph, int note, int ms)
{
    audition_end();
    if (ph >= NPHYS) return;
    if (ph_type(ph) == TT_DRM) { ph_api(ph)->drum_hit(ph_k(ph), (uint32_t)note, 100); return; }
    if (playing() && ms && ms < 1000) return;     /* while playing, steps are heard anyway */
    ph_api(ph)->note_on(ph_k(ph), (uint32_t)note, 100);
    ui.aud_ph = ph;
    ui.aud_note = note;
    ui.aud_off = ms ? SDL_GetTicks() + (Uint32)ms : 0xFFFFFFFFu;
}

/* -------------------------------------------- notes with their own length --- */
static int poly(const track_t *t) { return t->p[P_VOICE] == V_POLY; }
static void st_remove(step_t *st, int k)          /* note k out of the step (its level, ratchet, going-on bit) */
{
    uint32_t c;
    for (int j = k; j + 1 < st->n; j++) st->note[j] = st->note[j + 1];
    st->lvl = (uint8_t)((st->lvl & ((1u << (2u * k)) - 1u)) | ((st->lvl >> (2u * k + 2u)) << (2u * k)));
    st->rat = (uint8_t)((st->rat & ((1u << (2u * k)) - 1u)) | ((st->rat >> (2u * k + 2u)) << (2u * k)));
    c = (st->flags & SF_CONT_ALL) / SF_CONT0;
    c = (c & ((1u << k) - 1u)) | ((c >> (k + 1u)) << k);
    st->flags = (uint8_t)((st->flags & ~SF_CONT_ALL) | c * SF_CONT0);
    st->n--;
    if (!st->n) { memset(st, 0, sizeof *st); st->time = ST_REST; }
}
static int st_find(const step_t *st, int note)
{
    if (st->time != ST_NOTE) return -1;
    for (int i = 0; i < st->n && i < 4; i++) if (st->note[i] == note) return i;
    return -1;
}
/* the step a note covering step s starts at, -1 none */
static int note_head(const track_t *t, int s, int note)
{
    for (int j = s; j >= 0; j--) {
        const step_t *st = &t->step[j];
        if (st->time == ST_NOTE) {
            int i = st_find(st, note);
            if (i < 0) return -1;
            if (!(st->flags & SF_CONT(i))) return j;
        } else if (st->time != ST_TIE) return -1;
    }
    return -1;
}
static int note_len(const track_t *t, int h, int note)
{
    uint8_t n = (uint8_t)note;
    return (int)span_len(t, (uint32_t)h, &n, 1);
}
/* a new note at step s (one step long); 0 no room */
static int note_add(track_t *t, int s, int note)
{
    step_t *st = &t->step[s];
    if (!poly(t)) {                               /* MONO / LEGATO: one note a step */
        uint8_t vel = st->time == ST_NOTE && st->vel ? st->vel : 100;
        memset(st, 0, sizeof *st);
        st->time = ST_NOTE; st->vel = vel; st->n = 1; st->note[0] = (uint8_t)note;
        return 1;
    }
    if (st->time == ST_TIE) {                     /* inside an older held chain: its notes go on through here */
        uint8_t held[4];
        uint32_t nh = chain_notes(t, (uint32_t)s, held);
        memset(st, 0, sizeof *st);
        st->time = ST_NOTE; st->vel = 100;
        for (uint32_t i = 0; i < nh && i < 3; i++) { st->note[st->n] = held[i]; st->flags |= (uint8_t)SF_CONT(st->n); st->n++; }
        if ((uint32_t)s + 1 < trk_len(t)) chain_end(t, (uint32_t)s + 1, held, nh < 3 ? nh : 3);
    }
    if (st->time != ST_NOTE || !st->n) { uint8_t vel = st->vel ? st->vel : 100; memset(st, 0, sizeof *st); st->time = ST_NOTE; st->vel = vel; }
    if (st_find(st, note) >= 0) return 1;
    if (st->n >= 4) return 0;
    /* TIE steps after this one carried its notes as they were: they keep only those (not the new one) */
    if ((uint32_t)s + 1 < trk_len(t) && t->step[s + 1].time == ST_TIE) {
        uint8_t keep[4];
        memcpy(keep, st->note, 4);
        chain_end(t, (uint32_t)s + 1, keep, st->n);
    }
    if (!st->vel) st->vel = 100;
    st->note[st->n++] = (uint8_t)note;
    return 1;
}
static void note_del(track_t *t, int h, int note)
{
    uint8_t n = (uint8_t)note;
    span_set(t, (uint32_t)h, &n, 1, 1);
    int i = st_find(&t->step[h], note);
    if (i >= 0) st_remove(&t->step[h], i);
}
static int note_set_len(track_t *t, int h, int note, int want)    /* -> the length it got */
{
    uint8_t n = (uint8_t)note;
    if (want < 1) want = 1;
    if (!poly(t)) {                               /* MONO: TIE steps after its step */
        int len = (int)trk_len(t), cur = 1;
        while (h + cur < len && t->step[h + cur].time == ST_TIE) cur++;
        while (cur < want && h + cur < len && (t->step[h + cur].time == ST_REST)) {
            memset(&t->step[h + cur], 0, sizeof(step_t)); t->step[h + cur].time = ST_TIE; cur++;
        }
        while (cur > want) { cur--; memset(&t->step[h + cur], 0, sizeof(step_t)); t->step[h + cur].time = ST_REST; }
        return cur;
    }
    return (int)span_set(t, (uint32_t)h, &n, 1, (uint32_t)want);
}

/* ----------------------------------------------------------- SOUND lists --- */
typedef struct { const char *sec; int id; } prow_t;   /* id: P_*, -1 ENGINE, -2 PRESET, -3 master, -100 - G_* */
#define R_ENGINE (-1)
#define R_PRESET (-2)
#define R_MASTER (-3)
#define R_MIDICH (-4)                        /* the track's MIDI OUT channel */
#define R_LOCAL (-5)                         /* its own sound on / off (off: a MIDI track) */
#define R_G(g) (-100 - (g))
static const prow_t SYN_ROWS[] = {
    {"MIDI", R_MIDICH}, {"MIDI", R_LOCAL}, {"SND", R_ENGINE}, {"SND", R_PRESET},
    {"ENG", P_E0}, {"ENG", P_E1}, {"ENG", P_E2}, {"ENG", P_E3}, {"ENG", P_E4}, {"ENG", P_E5}, {"ENG", P_E6}, {"ENG", P_E7},
    {"ENV", P_ATK}, {"ENV", P_DEC}, {"ENV", P_SUS}, {"ENV", P_REL}, {"ENV>", P_ED_FLT}, {"ENV>", P_ED_PIT}, {"ENV>", P_ED_SHP},
    {"ENV", P_ESYNC},
    {"FILT", P_TFLT}, {"FILT", P_FTYPE},
    {"VOICE", P_VOICE}, {"VOICE", P_GLIDE}, {"VOICE", P_DETUNE},
    {"LFO", P_LRATE}, {"LFO", P_LWAVE}, {"LFO", P_LSYNC}, {"LFO>", P_LD_PIT}, {"LFO>", P_LD_FLT}, {"LFO>", P_LD_SHP},
    {"LFO>", P_LD_AMP}, {"LFO", P_LFADE}, {"LFO", P_LTRIG}, {"LFO", P_LPOL},
    {"FX", P_DIST}, {"FX", P_CHOR}, {"FX", P_DLY}, {"FX", P_REV},
    {"INS", P_ITYPE}, {"INS", P_IA}, {"INS", P_IB}, {"INS", P_IC}, {"INS", P_IMIX},
    {"SLCR", P_SLCR}, {"SLCR", P_SLPAT}, {"SLCR", P_SLRATE}, {"SLCR", P_SLDEPTH},
    {"ARP", P_AMODE}, {"ARP", P_ARATE}, {"ARP", P_AOCT}, {"ARP", P_AGATE}, {"ARP", P_ASWING}, {"ARP", P_APROB},
    {"KEY", P_TRANS}, {"KEY", P_ROOT}, {"KEY", P_SCALE}, {"KEY", P_CHORD}, {"KEY", P_STRUM},
    {"SEQ", P_SLEN}, {"SEQ", P_SDIV}, {"SEQ", P_SSWING}, {"SEQ", P_SGATE},
    {"MIX", P_LEVEL}, {"MIX", P_PAN},
};
static const prow_t DRM_ROWS[] = {
    {"MIDI", R_MIDICH}, {"MIDI", R_LOCAL}, {"KIT", P_E0}, {"DRUM", R_G(G_DRLVL)}, {"DRUM", R_G(G_DRREV)}, {"DRUM", R_G(G_DRDLY)},
    {"SEQ", P_SLEN}, {"SEQ", P_SDIV}, {"SEQ", P_SSWING}, {"SEQ", P_SGATE},
};
static const prow_t GL_ROWS[] = {
    {"TEMPO", R_G(G_BPM)}, {"TEMPO", R_G(G_SWING)},
    {"DELAY", R_G(G_DTIME)}, {"DELAY", R_G(G_DFDBK)}, {"DELAY", R_G(G_DCOLOR)}, {"DELAY", R_G(G_DMIX)},
    {"REVERB", R_G(G_RSIZE)}, {"REVERB", R_G(G_RDAMP)},
    {"CHORUS", R_G(G_CRATE)}, {"CHORUS", R_G(G_CDEPTH)},
    {"MASTER", R_G(G_FILT)}, {"MASTER", R_G(G_DUST)}, {"MASTER", R_G(G_DUCK)}, {"MASTER", R_MASTER},
};
#define NSYN_ROWS ((int)NELEM(SYN_ROWS))
#define NDRM_ROWS ((int)NELEM(DRM_ROWS))
#define NGL_ROWS ((int)NELEM(GL_ROWS))
static const param_desc_t MASTER_DESC = {"VOL", F_PCT, 0, 127, 96, 0, 0};

static const param_desc_t *row_desc(int ph, int id)
{
    if (id <= -100) return &GP[-100 - id];
    if (id == R_MASTER) return &MASTER_DESC;
    return ph_api(ph)->tdesc(ph_k(ph), (uint32_t)id);
}
static int row_get(int ph, int id)
{
    if (id <= -100) return g_drum((uint32_t)(-100 - id)) && ph < NPHYS ? gd_get(ph, (uint32_t)(-100 - id)) : g_get((uint32_t)(-100 - id));
    if (id == R_MASTER) return master_vol;
    return PT(ph)->p[id];
}
static void row_set(int ph, int id, int v)        /* audio locked */
{
    if (id <= -100) {
        if (g_drum((uint32_t)(-100 - id)) && ph < NPHYS) gd_set(ph, (uint32_t)(-100 - id), v);
        else g_set((uint32_t)(-100 - id), v);
        return;
    }
    if (id == R_MASTER) { master_vol = v; master_apply(); return; }
    PT(ph)->p[id] = (int16_t)v;
    ph_api(ph)->param_changed(ph_k(ph), (uint32_t)id);
}
static int row_shown(int ph, int id)
{
    const track_t *t = PT(ph);
    if (id >= P_E0 && id <= P_E7 && ph_type(ph) == TT_SYN) {
        const param_desc_t *d = row_desc(ph, id);
        return d->label && d->label[0] && strcmp(d->label, "-") && d->max > d->min;
    }
    if (id == P_FTYPE) return t->eng_req == 0;
    return 1;
}
static int rows_of(int ph, const prow_t **out)
{
    static prow_t buf[128];
    const prow_t *rows = ph_type(ph) == TT_DRM ? DRM_ROWS : SYN_ROWS;
    int n = ph_type(ph) == TT_DRM ? NDRM_ROWS : NSYN_ROWS, m = 0;
    for (int i = 0; i < n; i++) if (row_shown(ph, rows[i].id)) buf[m++] = rows[i];
    *out = buf;
    return m;
}
static void row_label(char *o, int ph, const prow_t *r)
{
    if (r->id == R_ENGINE) { strcpy(o, "ENGINE"); return; }
    if (r->id == R_PRESET) { strcpy(o, "PRESET"); return; }
    if (r->id == R_MIDICH) { strcpy(o, "MIDI OUT"); return; }
    if (r->id == R_LOCAL) { strcpy(o, "SOUND"); return; }
    const param_desc_t *d = row_desc(ph, r->id);
    if (!strcmp(r->sec, "ENG") || !strcmp(r->sec, "KIT")) snprintf(o, 32, "%s", d->label);
    else snprintf(o, 32, "%s %s", r->sec, d->label);
}
static void row_value(char *o, int ph, const prow_t *r)
{
    const track_t *t = PT(ph);
    if (r->id == R_MIDICH || r->id == R_LOCAL) {
        int ch, lo;
        ph_api(ph)->get_midi(ph_k(ph), &ch, &lo);
        if (r->id == R_MIDICH) { if (ch) snprintf(o, 32, "CH %d", ch); else strcpy(o, "OFF"); }
        else strcpy(o, lo ? "ON" : "OFF (MIDI only)");
        return;
    }
    if (r->id == R_ENGINE) { snprintf(o, 32, "%s", N_ENGNAME[t->eng_req % NENGINES]); return; }
    if (r->id == R_PRESET) {
        const engine_t *e = ENGINES[t->eng_req % NENGINES];
        snprintf(o, 32, "%s", e->npresets ? e->presets[t->preset % e->npresets].name : "-");
        return;
    }
    fmt_param(o, row_desc(ph, r->id), row_get(ph, r->id));
}
static void row_turn(int ph, const prow_t *r, int steps)
{
    lock();
    const track_t *t = PT(ph);
    if (r->id == R_MIDICH || r->id == R_LOCAL) {
        int ch, lo;
        ph_api(ph)->get_midi(ph_k(ph), &ch, &lo);
        if (r->id == R_MIDICH) ch = iclamp(ch + (steps > 0 ? 1 : -1), 0, 16);
        else lo = steps > 0;
        ph_api(ph)->set_midi(ph_k(ph), ch, lo);
        unlock();
        ui.dirty = 1;
        return;
    }
    if (r->id == R_ENGINE) {
        int e = ((int)t->eng_req + (steps > 0 ? 1 : -1) + NENGINES) % NENGINES;
        ph_api(ph)->set_engine(ph_k(ph), (uint32_t)e);
        mutes_apply();
    } else if (r->id == R_PRESET) {
        const engine_t *e = ENGINES[t->eng_req % NENGINES];
        if (e->npresets) ph_api(ph)->apply_preset(ph_k(ph), (uint32_t)(((int)t->preset + (steps > 0 ? 1 : -1) + e->npresets) % e->npresets));
        mutes_apply();
    } else {
        const param_desc_t *d = row_desc(ph, r->id);
        row_set(ph, r->id, turn(d, row_get(ph, r->id), steps));
    }
    unlock();
    ui.dirty = 1;
}

/* AMB-1's SOUND list: PIECE, ROOT, MODE, then its parameters (TEMPO follows the project, MIDI is off) */
#define AR_PIECE (-1)
#define AR_MODE (-2)
static int amb_rows[80], amb_nrows;
static void amb_rows_build(void)
{
    amb_nrows = 0;
    amb_rows[amb_nrows++] = AR_PIECE;
    amb_rows[amb_nrows++] = ab_param_id(AB_ROOT);
    amb_rows[amb_nrows++] = AR_MODE;
    for (int i = 0; i < ab_nparams(); i++)
        if (i != ab_param_id(AB_TEMPO) && i != ab_param_id(AB_MIDI) && i != ab_param_id(AB_ROOT) && i != ab_param_id(AB_MODE))
            amb_rows[amb_nrows++] = i;
}
static void amb_row_text(int r, char *lab, char *val)
{
    if (r == AR_PIECE) { strcpy(lab, "PIECE"); snprintf(val, 32, "%s", ab_piece_name(ab_piece_cur())); return; }
    if (r == AR_MODE) { strcpy(lab, "MODE (scale)"); snprintf(val, 32, "%s", ab_mode_name(ab_get(ab_param_id(AB_MODE)))); return; }
    snprintf(lab, 32, "%s", ab_param_name(r));
    char b[16] = "";
    ab_text(r, ab_get(r), b);
    snprintf(val, 32, "%s", b);
}
static void amb_row_turn(int r, int steps)
{
    lock();
    if (r == AR_PIECE) {
        ab_piece(ab_piece_cur() + (steps > 0 ? 1 : -1));
        ab_set(ab_param_id(AB_TEMPO), g_get(G_BPM));
    } else if (r == AR_MODE) {
        int m = ((ab_get(ab_param_id(AB_MODE)) + (steps > 0 ? 1 : -1)) % ab_nmodes() + ab_nmodes()) % ab_nmodes();
        ab_set(ab_param_id(AB_MODE), m);
        ab_pool(ab_mode_pool(m));
    } else ab_set(r, ab_get(r) + steps);
    unlock();
    ui.dirty = 1;
}

/* --------------------------------------------------------------- step menu --- */
/* ------------------------------------------------------------------ undo --- */
/* The whole edit state (every track's pattern data and sound) after the last change; a change pushes the state before
 * it. Changes within 0.7 s of each other are one step (a value turned a few clicks). A pattern switch starts over. */
typedef struct {
    trkpat_t t[NPHYS];
    int16_t p[NPHYS][P_COUNT];
    uint8_t eng[NPHYS], pre[NPHYS];
} snap_t;
#define NUNDO 32
static snap_t undo_st[NUNDO], redo_st[NUNDO], snap_cur, snap_tmp;
static int undo_n, redo_n, undo_ok, undo_pat = -1;
static Uint32 undo_t;
static void snap_take(snap_t *sn)
{
    memset(sn, 0, sizeof *sn);
    for (int ph = 0; ph < NPHYS; ph++) {
        const track_t *t = PT(ph);
        trkpat_t *p = &sn->t[ph];
        memcpy(&p->s, t->step, sizeof p->s);
        memcpy(p->micro, t->micro, sizeof p->micro);
        memcpy(p->lock, t->lock, sizeof p->lock);
        memcpy(p->fill, t->fill, sizeof p->fill);
        memcpy(p->prob, t->prob, sizeof p->prob);
        memcpy(p->tcond, t->tcond, sizeof p->tcond);
        memcpy(sn->p[ph], t->p, sizeof t->p);
        for (uint32_t i = 0; i < t->lk_n && i < NLOCK; i++) sn->p[ph][t->lk_param[i]] = t->lk_base[i];   /* (a lock playing: its base) */
        sn->p[ph][P_MUTE] = 0;
        sn->eng[ph] = t->eng_req;
        sn->pre[ph] = t->preset;
    }
}
static void snap_apply(const snap_t *sn)
{
    for (int ph = 0; ph < NPHYS; ph++) {
        track_t *t = PT(ph);
        const trkpat_t *p = &sn->t[ph];
        locks_restore(t);
        memcpy(t->step, &p->s, sizeof p->s);
        memcpy(t->micro, p->micro, sizeof p->micro);
        memcpy(t->lock, p->lock, sizeof p->lock);
        memcpy(t->fill, p->fill, sizeof p->fill);
        memcpy(t->prob, p->prob, sizeof p->prob);
        memcpy(t->tcond, p->tcond, sizeof p->tcond);
        int16_t q[P_COUNT];
        memcpy(q, sn->p[ph], sizeof q);
        q[P_MUTE] = t->p[P_MUTE];
        if (memcmp(q, t->p, sizeof q) || sn->eng[ph] != t->eng_req || sn->pre[ph] != t->preset) {
            if (sn->eng[ph] != t->eng_req || sn->pre[ph] != t->preset) ph_api(ph)->sound_load(ph_k(ph), sn->eng[ph], sn->pre[ph], q);
            else memcpy(t->p, q, sizeof q);
        }
    }
    mutes_apply();
}
static void undo_reset(void) { undo_ok = 0; undo_n = redo_n = 0; }
static void undo_check(void)                    /* after each button: did it change something? */
{
    snap_take(&snap_tmp);
    if (!undo_ok || undo_pat != pat_cur) { snap_cur = snap_tmp; undo_ok = 1; undo_pat = pat_cur; undo_n = redo_n = 0; return; }
    if (!memcmp(&snap_tmp, &snap_cur, sizeof snap_tmp)) return;
    Uint32 now = SDL_GetTicks();
    if (!(undo_n && now - undo_t < 700)) {
        if (undo_n == NUNDO) { memmove(&undo_st[0], &undo_st[1], sizeof(snap_t) * (NUNDO - 1)); undo_n--; }
        undo_st[undo_n++] = snap_cur;
    }
    redo_n = 0;
    snap_cur = snap_tmp;
    undo_t = now;
}
static void toast(const char *s);
static void do_undo(int redo)
{
    snap_t *from = redo ? redo_st : undo_st, *to = redo ? undo_st : redo_st;
    int *nf = redo ? &redo_n : &undo_n, *nt = redo ? &undo_n : &redo_n;
    if (!*nf) { toast(redo ? "NOTHING TO REDO" : "NOTHING TO UNDO"); return; }
    if (*nt == NUNDO) { memmove(&to[0], &to[1], sizeof(snap_t) * (NUNDO - 1)); (*nt)--; }
    to[(*nt)++] = snap_cur;
    snap_cur = from[--*nf];
    snap_apply(&snap_cur);
    undo_t = 0;
    char m[32];
    sprintf(m, "%s (%d left)", redo ? "REDO" : "UNDO", *nf);
    toast(m);
}

static void undo_check_hook(void) { undo_check(); }

/* --------------------------------------------------------- copy / paste --- */
typedef struct {
    int type, n, whole;                  /* TT_SYN / TT_DRM; steps; a whole track (with LEN, DIV, SWING, GATE) */
    union { step_t s[NSTEP]; dstep_t d[NSTEP]; } st;
    int8_t micro[NSTEP];
    uint8_t fc[NSTEP], prob[NSTEP], tcond[NSTEP];
    int nl;
    plock_t lk[NLOCK];                   /* step: relative to the first */
    int16_t pp[4];
} clip_t;
static clip_t sclip;
static int sclip_ok;
static void clip_copy(int ph, int a, int n, int whole)
{
    track_t *t = PT(ph);
    memset(&sclip, 0, sizeof sclip);
    sclip.type = ph_type(ph);
    sclip.n = n;
    sclip.whole = whole;
    for (int i = 0; i < n; i++) {
        int s = (a + i) % NSTEP;
        if (sclip.type == TT_DRM) sclip.st.d[i] = t->dstep[s]; else sclip.st.s[i] = t->step[s];
        sclip.micro[i] = t->micro[s];
        sclip.fc[i] = (uint8_t)step_fill(t, (uint32_t)s);
        sclip.prob[i] = t->prob[s];
        sclip.tcond[i] = t->tcond[s];
    }
    for (int k = 0; k < NLOCK; k++) {
        const plock_t *l = &t->lock[k];
        if (l->step == LOCK_FREE) continue;
        int r = ((int)l->step - a + NSTEP) % NSTEP;
        if (r < n) { sclip.lk[sclip.nl] = *l; sclip.lk[sclip.nl].step = (uint8_t)r; sclip.nl++; }
    }
    for (int i = 0; i < 4; i++) sclip.pp[i] = t->p[P_SLEN + i];
    sclip_ok = 1;
}
static int clip_paste(int ph, int a)            /* 0: nothing fitting */
{
    track_t *t = PT(ph);
    if (!sclip_ok || sclip.type != ph_type(ph)) return 0;
    if (sclip.whole) { ph_api(ph)->sclear(ph_k(ph)); for (int i = 0; i < 4; i++) t->p[P_SLEN + i] = sclip.pp[i]; a = 0; }
    for (int i = 0; i < sclip.n; i++) {
        int s = (a + i) % NSTEP;
        if (sclip.type == TT_DRM) t->dstep[s] = sclip.st.d[i]; else t->step[s] = sclip.st.s[i];
        t->micro[s] = sclip.micro[i];
        step_fill_set(t, (uint32_t)s, sclip.fc[i]);
        t->prob[s] = sclip.prob[i];
        t->tcond[s] = sclip.tcond[i];
        lock_del(t, (uint32_t)s, P_COUNT);
    }
    int lost = 0;
    for (int k = 0; k < sclip.nl; k++)
        if (!ph_api(ph)->lset(ph_k(ph), (uint32_t)((a + sclip.lk[k].step) % NSTEP), sclip.lk[k].param, sclip.lk[k].val)) lost++;
    if (lost) toast("SOME LOCKS DID NOT FIT (24)");
    return 1;
}
static void track_shift(int ph, int d)          /* the whole pattern one step later (+1) or earlier (-1), round */
{
    track_t *t = PT(ph);
    int len = (int)trk_len(t);
    static step_t s0[NSTEP];
    static int8_t m0[NSTEP];
    static uint8_t f0[NSTEP], p0[NSTEP], c0[NSTEP];
    memcpy(s0, t->step, sizeof s0);
    memcpy(m0, t->micro, sizeof m0);
    memcpy(p0, t->prob, sizeof p0);
    memcpy(c0, t->tcond, sizeof c0);
    for (int i = 0; i < len; i++) f0[i] = (uint8_t)step_fill(t, (uint32_t)i);
    for (int i = 0; i < len; i++) {
        int j = ((i + d) % len + len) % len;
        t->step[j] = s0[i];
        t->micro[j] = m0[i];
        t->prob[j] = p0[i];
        t->tcond[j] = c0[i];
        step_fill_set(t, (uint32_t)j, f0[i]);
    }
    locks_restore(t);
    for (int k = 0; k < NLOCK; k++)
        if (t->lock[k].step != LOCK_FREE && t->lock[k].step < len) t->lock[k].step = (uint8_t)(((t->lock[k].step + d) % len + len) % len);
}
static void page_transpose(int ph, int a, int d)  /* the notes starting on the page a..a+15, d semitones */
{
    track_t *t = PT(ph);
    for (int s = a; s < a + 16 && s < NSTEP; s++) {
        step_t *st = &t->step[s];
        if (st->time != ST_NOTE) continue;
        for (int i = 0; i < st->n && i < 4; i++) st->note[i] = (uint8_t)iclamp(st->note[i] + d, 0, 127);
    }
}
/* Euclid on a drum lane: k hits spread over the track's length, turned by rot (Bjorklund's pattern, as AMB-1's) */
static int euc_k[NPHYS], euc_r[NPHYS];
static void euclid_apply(int ph, int lane)
{
    track_t *t = PT(ph);
    int n = (int)trk_len(t), k = iclamp(euc_k[ph], 0, n);
    for (int i = 0; i < n; i++) {
        int on = k && ((i * k) % n) < k;                  /* the even spread (Bresenham), = Bjorklund up to rotation */
        int s = ((i + euc_r[ph]) % n + n) % n;
        if (on) { if (!dstep_has(&t->dstep[s], (uint32_t)lane)) dstep_set(&t->dstep[s], (uint32_t)lane, LV_NORM, 0); }
        else dstep_clr(&t->dstep[s], (uint32_t)lane);
    }
}

/* --------------------------------------------------------------- step menu --- */
enum { M_VEL = 1000, M_LVL, M_RAT, M_NUDGE, M_COND, M_PROB, M_TCOND, M_EUC_K, M_EUC_R, M_TRANSP,
       A_COPY_STEP, A_PASTE_STEP, A_COPY_PAGE, A_PASTE_PAGE, A_COPY_TRK, A_PASTE_TRK, A_CLEAR_PAGE, A_SHIFT };
#define M_ACT(r) ((r) >= A_COPY_STEP)
static int menu_rows[96], menu_n;
static void menu_build(void)
{
    int ph = CP();
    int drm = ph_type(ph) == TT_DRM;
    menu_n = 0;
    if (ph >= NPHYS) return;
    menu_rows[menu_n++] = drm ? M_LVL : M_VEL;
    menu_rows[menu_n++] = M_RAT;
    menu_rows[menu_n++] = M_NUDGE;
    menu_rows[menu_n++] = M_PROB;
    menu_rows[menu_n++] = M_TCOND;
    menu_rows[menu_n++] = M_COND;
    if (drm) { menu_rows[menu_n++] = M_EUC_K; menu_rows[menu_n++] = M_EUC_R; }
    else menu_rows[menu_n++] = M_TRANSP;
    menu_rows[menu_n++] = A_COPY_STEP;
    menu_rows[menu_n++] = A_PASTE_STEP;
    menu_rows[menu_n++] = A_COPY_PAGE;
    menu_rows[menu_n++] = A_PASTE_PAGE;
    menu_rows[menu_n++] = A_COPY_TRK;
    menu_rows[menu_n++] = A_PASTE_TRK;
    menu_rows[menu_n++] = A_CLEAR_PAGE;
    menu_rows[menu_n++] = A_SHIFT;
    for (int i = 0; i < NSYN_ROWS; i++) {
        int id = SYN_ROWS[i].id;
        if (id >= 0 && p_lockable((uint32_t)id) && id != P_ED_FX && row_shown(ph, id) && (!drm || id == P_E0 || id == P_SGATE))
            menu_rows[menu_n++] = id;
    }
}
static int menu_first_lock(void) { for (int i = 0; i < menu_n; i++) if (menu_rows[i] < M_VEL) return i; return menu_n; }
static const char *const COND_N[] = {"ALWAYS", "FILL", "NO FILL"};
static const char *const LVL_N[] = {"NORMAL", "GHOST", "SOFT", "HARD"};
/* the loop conditions in turn: none, 1:2 2:2, 1:3 2:3 3:3, 1:4 .. 4:4, 1:8 .. 8:8 */
static const uint8_t TCOND_L[] = {0, 0x12, 0x22, 0x13, 0x23, 0x33, 0x14, 0x24, 0x34, 0x44, 0x18, 0x28, 0x38, 0x48, 0x58, 0x68, 0x78, 0x88};
static int lvl_rank(int l) { static const int R[4] = {2, 0, 1, 3}; return R[l & 3]; }
static int lvl_of_rank(int r) { static const int L[4] = {LV_GHOST, LV_SOFT, LV_NORM, LV_HARD}; return L[iclamp(r, 0, 3)]; }
static const char *sec_of(int id)
{
    for (int i = 0; i < NSYN_ROWS; i++) if (SYN_ROWS[i].id == id) return SYN_ROWS[i].sec;
    return "";
}
static void menu_label_value(int row, char *lab, char *val)
{
    int ph = CP();
    track_t *t = PT(ph);
    int st = ui.step[ph], ln = ui.lane[ph], page = st / 16 * 16;
    val[0] = 0;
    switch (row) {
    case M_VEL: strcpy(lab, "VELOCITY"); sprintf(val, "%d", t->step[st].vel); return;
    case M_LVL: sprintf(lab, "LEVEL %s", LANE_NAME[ln]); strcpy(val, LVL_N[dstep_lvl(&t->dstep[st], (uint32_t)ln)]); return;
    case M_RAT: {
        strcpy(lab, "RATCHET");
        int r = ph_type(ph) == TT_DRM ? (int)dstep_rat(&t->dstep[st], (uint32_t)ln) : (t->step[st].rat & 3);
        sprintf(val, "x%d", r + 1);
        return;
    }
    case M_NUDGE: strcpy(lab, "NUDGE"); sprintf(val, "%+d", t->micro[st]); return;
    case M_PROB: strcpy(lab, "CHANCE"); if (t->prob[st] && t->prob[st] < 100) sprintf(val, "%d%%", t->prob[st]); else strcpy(val, "100%"); return;
    case M_TCOND: strcpy(lab, "PLAY ON PASS"); if (t->tcond[st]) sprintf(val, "%d:%d", t->tcond[st] >> 4, t->tcond[st] & 15); else strcpy(val, "EVERY"); return;
    case M_COND: strcpy(lab, "FILL CONDITION"); strcpy(val, COND_N[step_fill(t, (uint32_t)st) % 3]); return;
    case M_EUC_K: sprintf(lab, "EUCLID %s HITS", LANE_NAME[ln]); sprintf(val, "%d / %d", euc_k[ph], (int)trk_len(t)); return;
    case M_EUC_R: strcpy(lab, "EUCLID TURN"); sprintf(val, "%+d", euc_r[ph]); return;
    case M_TRANSP: sprintf(lab, "TRANSPOSE PAGE %d", page / 16 + 1); strcpy(val, "< >"); return;
    case A_COPY_STEP: strcpy(lab, "COPY STEP"); strcpy(val, "A"); return;
    case A_PASTE_STEP: strcpy(lab, "PASTE STEP"); strcpy(val, sclip_ok && sclip.type == ph_type(ph) ? "A" : "-"); return;
    case A_COPY_PAGE: sprintf(lab, "COPY PAGE (steps %d-%d)", page + 1, page + 16); strcpy(val, "A"); return;
    case A_PASTE_PAGE: strcpy(lab, "PASTE AT THIS PAGE"); strcpy(val, sclip_ok && sclip.type == ph_type(ph) ? "A" : "-"); return;
    case A_COPY_TRK: strcpy(lab, "COPY TRACK"); strcpy(val, "A"); return;
    case A_PASTE_TRK: strcpy(lab, "PASTE TRACK"); strcpy(val, sclip_ok && sclip.type == ph_type(ph) && sclip.whole ? "A" : "-"); return;
    case A_CLEAR_PAGE: strcpy(lab, "CLEAR PAGE"); strcpy(val, "A x2"); return;
    case A_SHIFT: strcpy(lab, "SHIFT TRACK  (< earlier  later >)"); strcpy(val, "< >"); return;
    }
    const param_desc_t *d = row_desc(ph, row);
    const char *sec = sec_of(row);
    if (!strcmp(sec, "ENG") || ph_type(ph) == TT_DRM) sprintf(lab, "LOCK %s", ph_type(ph) == TT_DRM && row == P_E0 ? "KIT" : d->label);
    else sprintf(lab, "LOCK %s %s", sec, d->label);
    int k = lock_find(t, (uint32_t)st, (uint32_t)row, 0);
    if (k < 0) strcpy(val, "--");
    else fmt_param(val, d, t->lock[k].val);
}
static void menu_action(int row)                /* A on an action row */
{
    int ph = CP();
    track_t *t = PT(ph);
    int st = ui.step[ph], page = st / 16 * 16, len = (int)trk_len(t);
    switch (row) {
    case A_COPY_STEP: clip_copy(ph, st, 1, 0); toast("STEP COPIED"); break;
    case A_PASTE_STEP: toast(clip_paste(ph, st) ? "PASTED" : "NOTHING TO PASTE HERE"); break;
    case A_COPY_PAGE: clip_copy(ph, page, 16, 0); toast("PAGE COPIED"); break;
    case A_PASTE_PAGE: toast(clip_paste(ph, page) ? "PASTED" : "NOTHING TO PASTE HERE"); break;
    case A_COPY_TRK: clip_copy(ph, 0, NSTEP, 1); toast("TRACK COPIED"); break;
    case A_PASTE_TRK:
        if (!(sclip_ok && sclip.whole && sclip.type == ph_type(ph))) { toast("COPY A TRACK FIRST"); break; }
        clip_paste(ph, 0); toast("TRACK PASTED");
        break;
    case A_CLEAR_PAGE: {
        extern int confirm_fn(int id, const char *what);
        if (!confirm_fn(900 + ph, "CLEAR PAGE")) break;
        for (int s = page; s < page + 16 && s < len; s++) {
            if (ph_type(ph) == TT_DRM) memset(&t->dstep[s], 0, sizeof t->dstep[s]);
            else { memset(&t->step[s], 0, sizeof t->step[s]); t->step[s].time = ST_REST; }
            t->micro[s] = 0; t->prob[s] = 0; t->tcond[s] = 0;
            step_fill_set(t, (uint32_t)s, 0);
            lock_del(t, (uint32_t)s, P_COUNT);
        }
        toast("PAGE CLEARED");
        break;
    }
    }
    ui.dirty = 1;
}
static void menu_turn(int row, int steps)
{
    int ph = CP();
    track_t *t = PT(ph);
    int st = ui.step[ph], page = st / 16 * 16;
    uint32_t ln = (uint32_t)ui.lane[ph];
    lock();
    switch (row) {
    case M_VEL: { step_t *s = &t->step[st]; s->vel = (uint8_t)iclamp(s->vel + steps * 4, 1, 127); break; }
    case M_LVL: { dstep_t *s = &t->dstep[st]; if (dstep_has(s, ln)) dstep_set(s, ln, (uint32_t)lvl_of_rank(lvl_rank((int)dstep_lvl(s, ln)) + steps), dstep_rat(s, ln)); break; }
    case M_RAT:
        if (ph_type(ph) == TT_DRM) {
            dstep_t *s = &t->dstep[st];
            if (dstep_has(s, ln)) dstep_set(s, ln, dstep_lvl(s, ln), (uint32_t)iclamp((int)dstep_rat(s, ln) + steps, 0, 3));
        } else {
            step_t *s = &t->step[st];
            int r = iclamp((s->rat & 3) + steps, 0, 3);
            s->rat = (uint8_t)(r | r << 2 | r << 4 | r << 6);
        }
        break;
    case M_NUDGE: t->micro[st] = (int8_t)iclamp(t->micro[st] + steps, MICRO_MIN, MICRO_MAX); break;
    case M_PROB: {
        int v = t->prob[st] ? t->prob[st] : 100;
        v = iclamp(v + (steps > 0 ? 5 : -5) * (abs(steps) > 1 ? 4 : 1), 5, 100);
        t->prob[st] = (uint8_t)(v >= 100 ? 0 : v);
        break;
    }
    case M_TCOND: {
        int n = (int)sizeof TCOND_L, i = 0;
        while (i < n && TCOND_L[i] != t->tcond[st]) i++;
        if (i == n) i = 0;
        t->tcond[st] = TCOND_L[((i + (steps > 0 ? 1 : -1)) % n + n) % n];
        break;
    }
    case M_COND: step_fill_set(t, (uint32_t)st, (uint32_t)((step_fill(t, (uint32_t)st) % 3 + 3 + (steps > 0 ? 1 : -1)) % 3)); break;
    case M_EUC_K: euc_k[ph] = iclamp(euc_k[ph] + (steps > 0 ? 1 : -1), 0, (int)trk_len(t)); euclid_apply(ph, (int)ln); break;
    case M_EUC_R: euc_r[ph] += steps > 0 ? 1 : -1; euclid_apply(ph, (int)ln); break;
    case M_TRANSP: page_transpose(ph, page, steps > 0 ? 1 : -1); break;
    case A_SHIFT: track_shift(ph, steps > 0 ? 1 : -1); break;
    default:
        if (M_ACT(row)) break;
        {
            const param_desc_t *d = ph_api(ph)->ldesc(ph_k(ph), (uint32_t)row);
            int k = lock_find(t, (uint32_t)st, (uint32_t)row, 0);
            int base = k >= 0 ? t->lock[k].val : t->p[row];
            if (!ph_api(ph)->lset(ph_k(ph), (uint32_t)st, (uint32_t)row, turn(d, base, steps)))
                toast("No free lock (24 per track)");
        }
    }
    unlock();
    ui.dirty = 1;
}

/* ------------------------------------------------------------- the actions --- */
static void move_step(int ph, int d)
{
    int len = (int)trk_len(PT(ph));
    ui.step[ph] = ((ui.step[ph] + d) % len + len) % len;
}
static void piano_follow(int ph)
{
    const int rows = 21;
    if (ui.note[ph] < ui.top[ph] - rows + 1) ui.top[ph] = ui.note[ph] + rows - 1;
    if (ui.note[ph] > ui.top[ph]) ui.top[ph] = ui.note[ph];
}
static void span_toast(int got, int want)
{
    if (got >= want) return;
    static const char *const W[4] = {"A NOTE IS IN THE WAY", "4 NOTES ALREADY THERE", "MONO SOUND", "END OF THE PATTERN"};
    toast(W[span_why & 3]);
}

/* the next note up (dir 1) or down (-1): in the track's scale when it has one (SOUND > KEY SCALE, ROOT) */
static int scale_next(const track_t *t, int note, int dir)
{
    uint32_t m = SCALE_MASK[t->p[P_SCALE] % NELEM(SCALE_MASK)];
    int root = t->p[P_ROOT];
    if (!t->p[P_SCALE] || !(m & 0xFFFu)) return iclamp(note + dir, 0, 127);
    for (int i = 0; i < 12; i++) {
        note += dir;
        if (note < 0 || note > 127) return iclamp(note, 0, 127);
        if ((m >> (((note - root) % 12 + 12) % 12)) & 1u) return note;
    }
    return iclamp(note, 0, 127);
}
static void seq_synth(int b, int ev)
{
    int ph = CP();
    track_t *t = PT(ph);
    int st = ui.step[ph];
    int dir = b == B_UP ? 1 : b == B_DOWN ? -1 : b == B_RIGHT ? 2 : b == B_LEFT ? -2 : 0;
    if (dir && ev != EV_RELEASE) {
        if (held(B_B)) {                                     /* B + dir: velocity / this note's length */
            int h = note_head(t, st, ui.note[ph]);
            if (h < 0) return;
            if (dir == 1 || dir == -1) {
                step_t *hs = &t->step[h];
                hs->vel = (uint8_t)iclamp(hs->vel + dir * 8, 1, 127);
                char m[40]; sprintf(m, "VELOCITY %d", hs->vel); toast(m);
            } else {
                int cur = note_len(t, h, ui.note[ph]), want = cur + dir / 2;
                int got = note_set_len(t, h, ui.note[ph], want);
                if (dir > 0) span_toast(got, want);
                char m[40]; sprintf(m, "LENGTH %d", got); toast(m);
            }
            ui.dirty = 1;
            return;
        }
        if (held(B_A) && ui.grab) {                          /* A + dir: move the note (with its length) */
            int nn = ui.note[ph], nh = ui.grab_head;
            if (dir == 1 || dir == -1) nn = scale_next(t, nn, dir);
            else nh = iclamp(nh + dir / 2, 0, (int)trk_len(t) - 1);
            if (nn == ui.note[ph] && nh == ui.grab_head) return;
            note_del(t, ui.grab_head, ui.note[ph]);
            if (!note_add(t, nh, nn)) {                      /* no room there: back where it was */
                note_add(t, ui.grab_head, ui.note[ph]);
                note_set_len(t, ui.grab_head, ui.note[ph], ui.grab_len);
                toast("NO ROOM THERE");
                return;
            }
            note_set_len(t, nh, nn, ui.grab_len);
            ui.step[ph] += nh - ui.grab_head;
            ui.grab_head = nh;
            ui.note[ph] = ui.last_note[ph] = nn;
            ui.grab_moved = 1;
            piano_follow(ph);
            if (dir == 1 || dir == -1) audition(ph, nn, 180);
            ui.dirty = 1;
            return;
        }
        if (dir == 1 || dir == -1) { ui.note[ph] = scale_next(t, ui.note[ph], dir); piano_follow(ph); }
        else move_step(ph, dir / 2);
        return;
    }
    if (b == B_A && ev == EV_PRESS) {
        int h = note_head(t, st, ui.note[ph]);
        if (h >= 0) {
            ui.grab = 1; ui.grab_fresh = 0; ui.grab_head = h; ui.grab_len = note_len(t, h, ui.note[ph]);
        } else {
            if (!note_add(t, st, ui.note[ph])) { toast("4 NOTES ALREADY THERE"); return; }
            ui.grab = 1; ui.grab_fresh = 1; ui.grab_head = st; ui.grab_len = 1;
            ui.last_note[ph] = ui.note[ph];
            ui.dirty = 1;
        }
        ui.grab_moved = 0;
        audition(ph, ui.note[ph], 200);
    } else if (b == B_A && ev == EV_RELEASE) {
        if (ui.grab && !ui.grab_moved && !ui.grab_fresh) { note_del(t, ui.grab_head, ui.note[ph]); ui.dirty = 1; }
        ui.grab = 0;
    } else if (b == B_Y && ev == EV_PRESS) {
        int h = note_head(t, st, ui.note[ph]);
        if (h < 0) h = t->step[st].time == ST_NOTE && t->step[st].n ? st : -1;
        if (h >= 0) {
            step_t *hs = &t->step[h];
            int f = ((hs->flags & 3) + 1) & 3;
            hs->flags = (uint8_t)((hs->flags & ~3u) | (uint32_t)f);
            static const char *const FN[4] = {"PLAIN", "ACCENT", "SLIDE", "ACCENT + SLIDE"};
            toast(FN[f]);
            ui.dirty = 1;
        }
    } else if ((b == B_L2 || b == B_R2) && ev == EV_PRESS) {
        ui.note[ph] = iclamp(ui.note[ph] + (b == B_R2 ? 12 : -12), 0, 127);
        piano_follow(ph);
    }
}

static void seq_drum(int b, int ev)
{
    int ph = CP();
    track_t *t = PT(ph);
    int st = ui.step[ph];
    int dir = b == B_UP ? 1 : b == B_DOWN ? -1 : b == B_RIGHT ? 2 : b == B_LEFT ? -2 : 0;
    uint32_t l = (uint32_t)ui.lane[ph];
    if (dir && ev != EV_RELEASE) {
        if (held(B_B)) {
            dstep_t *s = &t->dstep[st];
            if (!dstep_has(s, l)) return;
            if (dir == 1 || dir == -1) dstep_set(s, l, (uint32_t)lvl_of_rank(lvl_rank((int)dstep_lvl(s, l)) + dir), dstep_rat(s, l));
            else dstep_set(s, l, dstep_lvl(s, l), (uint32_t)iclamp((int)dstep_rat(s, l) + dir / 2, 0, 3));
            char m[48];
            sprintf(m, "%s  x%d", LVL_N[dstep_lvl(s, l)], (int)dstep_rat(s, l) + 1);
            toast(m);
            ui.dirty = 1;
            return;
        }
        if (dir == 1 || dir == -1) ui.lane[ph] = iclamp(ui.lane[ph] - dir, 0, DRUM_LANES - 1);
        else {
            move_step(ph, dir / 2);
            if (held(B_A)) {                                   /* A + left / right: paint */
                dstep_set(&t->dstep[ui.step[ph]], (uint32_t)ui.lane[ph], LV_NORM, 0);
                ui.dirty = 1;
            }
        }
        return;
    }
    dstep_t *s = &t->dstep[st];
    if (b == B_A && ev == EV_PRESS) {
        if (dstep_has(s, l)) dstep_clr(s, l);
        else { dstep_set(s, l, LV_NORM, 0); if (!playing()) ph_api(ph)->drum_hit(ph_k(ph), l, 100); }
        ui.dirty = 1;
    } else if (b == B_Y && ev == EV_PRESS && dstep_has(s, l)) {
        dstep_set(s, l, (uint32_t)lvl_of_rank((lvl_rank((int)dstep_lvl(s, l)) + 1) % 4), dstep_rat(s, l));
        toast(LVL_N[dstep_lvl(s, l)]);
        ui.dirty = 1;
    } else if ((b == B_L2 || b == B_R2) && ev == EV_PRESS) {
        move_step(ph, b == B_R2 ? 16 : -16);
    }
}

/* AMB-1's pages, as on the FM-1: four knobs each (an AMB-1 parameter, or the tempo / the piece); NOTES: the scale */
enum { AK_TEMPO = -1, AK_PIECE = -2 };
#define AMB_NPAGE 8
static const char *const AMB_PAGE[AMB_NPAGE] = {"GARDEN", "PAD", "BELLS", "BASS", "PULSE", "SPACE", "SETUP", "NOTES"};
static const int AMB_KP[AMB_NPAGE - 1][4] = {{AK_TEMPO, 5, 15, 6}, {0, 13, 12, 22}, {1, 4, 14, 21}, {2, 23, 24, 25},
                                             {3, 7, 26, 27}, {8, 9, 10, 11}, {AK_PIECE, 19, 20, 16}};
static const char *const AMB_KN[AMB_NPAGE - 1][4] = {{"TEMPO", "EVOLVE", "MOTION", "DRIFT"}, {"LEVEL", "SWELL", "BRIGHT", "COLOUR"},
                                                     {"LEVEL", "DENSITY", "TONE", "OCTAVE"}, {"LEVEL", "OCTAVE", "GLIDE", "FIFTH"},
                                                     {"LEVEL", "HITS", "SWING", "HATS"}, {"ECHO", "ECHO TIME", "REVERB", "SIZE"},
                                                     {"PIECE", "ROOT", "MODE", "TUNE"}};
static void amb_knob_get(int id, int *v, int *lo, int *hi, char *txt)
{
    if (id == AK_TEMPO) { *v = g_get(G_BPM); *lo = GP[G_BPM].min; *hi = GP[G_BPM].max; sprintf(txt, "%d", *v); return; }
    if (id == AK_PIECE) { *v = ab_piece_cur(); *lo = 0; *hi = ab_npieces() - 1; snprintf(txt, 16, "%s", ab_piece_name(*v)); return; }
    *v = ab_get(id); *lo = ab_param_lo(id); *hi = ab_param_hi(id);
    if (id == ab_param_id(AB_MODE)) { snprintf(txt, 16, "%s", ab_mode_name(*v)); return; }
    if (id == ab_param_id(AB_ROOT)) { snprintf(txt, 16, "%s", ab_note_name(*v)); return; }
    txt[0] = 0;
    ab_text(id, *v, txt);
}
static void amb_knob_turn(int id, int d)
{
    int v, lo, hi;
    char t[24];
    amb_knob_get(id, &v, &lo, &hi, t);
    int n = iclamp(v + d, lo, hi);
    if (n == v) return;
    if (id == AK_TEMPO) g_set(G_BPM, n);
    else if (id == AK_PIECE) { ab_piece(n); ab_set(ab_param_id(AB_TEMPO), g_get(G_BPM)); }
    else if (id == ab_param_id(AB_MODE)) { ab_set(id, n); ab_pool(ab_mode_pool(n)); }
    else ab_set(id, n);
    ui.dirty = 1;
}
static void seq_amb(int b, int ev)                       /* the garden */
{
    if (ev == EV_RELEASE) return;
    int pg = ui.amb_page;
    if ((b == B_L2 || b == B_R2) && ev == EV_PRESS) ui.amb_page = (pg + (b == B_R2 ? 1 : AMB_NPAGE - 1)) % AMB_NPAGE;
    else if (pg == AMB_NPAGE - 1) {                      /* NOTES: the scale */
        if (b == B_LEFT || b == B_RIGHT) ui.amb_cur = (ui.amb_cur + (b == B_RIGHT ? 1 : 11)) % 12;
        else if (b == B_A && ev == EV_PRESS) {
            if (ui.amb_cur == 0) { toast("THE ROOT STAYS"); return; }
            ab_pool(ab_pool_get() ^ (1u << ui.amb_cur));
            ui.dirty = 1;
        } else if (b == B_UP || b == B_DOWN) {
            int r = ab_param_id(AB_ROOT);
            ab_set(r, (ab_get(r) + (b == B_UP ? 1 : 11)) % 12);
            ui.dirty = 1;
        }
    } else if (b == B_LEFT || b == B_RIGHT) ui.amb_knob = (ui.amb_knob + (b == B_RIGHT ? 1 : 3)) % 4;
    else if (b == B_UP || b == B_DOWN) {
        int id = AMB_KP[pg][ui.amb_knob], big = held(B_A) && id != AK_PIECE;
        amb_knob_turn(id, (b == B_UP ? 1 : -1) * (big ? 10 : 1));
        if (id == AK_PIECE) toast(ab_piece_name(ab_piece_cur()));
    }
    if (ev != EV_PRESS) return;
    if (b == B_Y) { ab_next(); toast("NEXT CHORD"); }
    else if (b == B_X) { ab_freeze(!ab_frozen()); toast(ab_frozen() ? "FREEZE" : "THAW"); }
    else if (b == B_B) { if (confirm(700, "REGROW")) { ab_regrow(); toast("REGROWN"); } }
}

/* LIVE: seven buttons play the scale's seven degrees (or seven drum sounds), B records, L2 / R2 the octave.
 * Recording while playing: a note goes in at the step it began on, as long as it was held; stopped: step entry */
static const int LIVE_BTN[7] = {B_LEFT, B_UP, B_RIGHT, B_DOWN, B_Y, B_X, B_A};
static const int LIVE_LANE[7] = {0, 2, 3, 4, 5, 7, 10};
static int live_degree_note(const track_t *t, int d)
{
    static const int MAJOR[7] = {0, 2, 4, 5, 7, 9, 11};
    int pcs[12], n = 0;
    uint32_t m = SCALE_MASK[t->p[P_SCALE] % NELEM(SCALE_MASK)];
    if (t->p[P_SCALE] && (m & 0xFFFu)) { for (int i = 0; i < 12; i++) if ((m >> i) & 1u) pcs[n++] = i; }
    else { for (int i = 0; i < 7; i++) pcs[i] = MAJOR[i]; n = 7; }
    return iclamp(48 + 12 * ui.live_oct + t->p[P_ROOT] + 12 * (d / n) + pcs[d % n], 0, 127);
}
static void live_input(int b, int ev)
{
    int ph = CP();
    if (ph >= NPHYS || ev == EV_REPEAT) return;
    track_t *t = PT(ph);
    int drm = ph_type(ph) == TT_DRM, len = (int)trk_len(t);
    if (b == B_B) { if (ev == EV_PRESS) { ui.live_rec = !ui.live_rec; toast(ui.live_rec ? "REC ON" : "REC OFF"); } return; }
    if ((b == B_L2 || b == B_R2) && ev == EV_PRESS) { ui.live_oct = iclamp(ui.live_oct + (b == B_R2 ? 1 : -1), -3, 4); return; }
    int i = 0;
    while (i < 7 && LIVE_BTN[i] != b) i++;
    if (i == 7) return;
    int pos = ph_api(ph)->position(ph_k(ph)), pl = playing() && pos >= 0;
    if (ev == EV_PRESS) {
        ui.live_down++;
        if (drm) {
            ph_api(ph)->drum_hit(ph_k(ph), (uint32_t)LIVE_LANE[i], 100);
            if (ui.live_rec) {
                int st = pl ? pos : ui.step[ph];
                if (!dstep_has(&t->dstep[st], (uint32_t)LIVE_LANE[i])) dstep_set(&t->dstep[st], (uint32_t)LIVE_LANE[i], LV_NORM, 0);
                ui.dirty = 1;
            }
            return;
        }
        int note = live_degree_note(t, i);
        ui.live_note[i] = note;
        ui.live_start[i] = pl ? pos : ui.step[ph];
        ph_api(ph)->note_on(ph_k(ph), (uint32_t)note, 100);
        ui.last_note[ph] = note;
        return;
    }
    /* release */
    if (ui.live_down > 0) ui.live_down--;
    if (!drm) {
        int note = ui.live_note[i];
        ph_api(ph)->note_off(ph_k(ph), (uint32_t)note);
        if (ui.live_rec && note) {
            int st = ui.live_start[i], L = 1;
            if (pl) L = ((pos - st) % len + len) % len + 1;
            if (note_add(t, st, note)) note_set_len(t, st, note, L);
            else toast("4 NOTES ALREADY THERE");
            ui.dirty = 1;
        }
        ui.live_note[i] = 0;
    }
    if (ui.live_rec && !pl && !ui.live_down) move_step(ph, 1);   /* step entry: the next step */
}

static SDL_AudioSpec audio_want;
static int rk817_card(void);
static void audio_open(int console)              /* the output: the system's (the console's own when asked, or when the
                                                  * system's fails: a USB keyboard can make the system's default a card
                                                  * with no output, the MPK Mini shows as a USB "sound card") */
{
    SDL_AudioSpec have;
    int rc = rk817_card();
    char dv[32];
    if (adev) { SDL_CloseAudioDevice(adev); adev = 0; }
    if (console && rc >= 0) { snprintf(dv, sizeof dv, "plughw:%d,0", rc); setenv("AUDIODEV", dv, 1); }
    adev = SDL_OpenAudioDevice(0, 0, &audio_want, &have, 0);
    if (!adev && rc >= 0 && !console) {
        fprintf(stderr, "audio: the default output failed (%s), the console's own instead\n", SDL_GetError());
        snprintf(dv, sizeof dv, "plughw:%d,0", rc);
        setenv("AUDIODEV", dv, 1);
        adev = SDL_OpenAudioDevice(0, 0, &audio_want, &have, 0);
    }
    if (!adev) { fprintf(stderr, "audio: %s\n", SDL_GetError()); return; }
    fprintf(stderr, "audio: %s, device %s, %d Hz, %d ch, %d frames\n", SDL_GetCurrentAudioDriver(),
            getenv("AUDIODEV") ? getenv("AUDIODEV") : "default", have.freq, have.channels, have.samples);
    audio_cb_t = SDL_GetTicks();
    SDL_PauseAudioDevice(adev, 0);
}
/* ---- the system volume (the console's volume buttons, ArkOS's ALSA mixer): read with amixer, by a thread */
static volatile int sys_vol = -1;
static volatile Uint32 sys_vol_t;                /* when it last changed (the header's meter pops up) */
static void *vol_thread(void *arg)
{
    (void)arg;
    static const char *const VOLCTL[] = {"Playback", "Master", "PCM", "Speaker", "Headphone", "DAC", 0};
    int ci = -1, last = -1;
    for (;;) {
        for (int i = ci < 0 ? 0 : ci; VOLCTL[i] && (ci < 0 || i == ci); i++) {
            char cmd[96], ln[256];
            snprintf(cmd, sizeof cmd, "amixer -M sget '%s' 2>/dev/null", VOLCTL[i]);
            FILE *f = popen(cmd, "r");
            if (!f) break;
            int v = -1;
            while (fgets(ln, sizeof ln, f)) {
                char *a = strchr(ln, '[');
                if (a && strchr(a, '%') && v < 0) v = atoi(a + 1);
            }
            pclose(f);
            if (v >= 0) {
                ci = i;
                if (v != last && last >= 0) sys_vol_t = SDL_GetTicks();
                last = v;
                sys_vol = v;
                break;
            }
        }
        usleep(ci < 0 ? 5000000 : 300000);
    }
    return 0;
}
static int rk817_card(void)                      /* the console's own sound card (its index), -1 none */
{
    FILE *f = fopen("/proc/asound/cards", "r");
    char ln[160];
    int c = -1;
    while (f && fgets(ln, sizeof ln, f))
        if (strstr(ln, "rk817") || strstr(ln, "rockchip")) { c = atoi(ln); break; }
    if (f) fclose(f);
    return c;
}

/* ---- USB MIDI in (a keyboard on the OTG port: ALSA's raw MIDI, /dev/snd/midiC*D*). A thread reads it and plays at
 * once, under the audio lock: the notes on the track picked (a drum track: notes 36.. = its lanes, the MPK's pads),
 * recorded as LIVE records them when REC is on (LIVE screen, B); the knobs (CC 1..8, or 70..77) turn the track's
 * ENG settings 1..8 (AMB-1: the knobs of its page) */
static volatile int midi_on;                     /* a MIDI device is open */
static char midi_name[48];
static volatile int midi_toast_req;              /* (the thread asks the UI to show midi_name) */
static int midi_held[128], midi_start[128], midi_ph[128], midi_down;
static volatile Uint32 midi_lane_t[16];         /* (LIVE: the pads lit as they are hit) */
static void sbx_midi_note(int note, int vel)         /* (audio locked) */
{
    int ph = CP();
    if (ph >= NPHYS || note < 0 || note > 127) return;
    track_t *t = PT(ph);
    int drm = ph_type(ph) == TT_DRM, len = (int)trk_len(t);
    int pos = ph_api(ph)->position(ph_k(ph)), pl = playing() && pos >= 0;
    if (vel > 0) {
        if (drm) {
            int lane = note >= 36 && note < 36 + DRUM_LANES ? note - 36 : note % DRUM_LANES;
            ph_api(ph)->drum_hit(ph_k(ph), (uint32_t)lane, (uint32_t)vel);
            ui.lane[ph] = lane;
            midi_lane_t[lane & 15] = SDL_GetTicks() | 1;
            if (ui.live_rec) {
                int st = pl ? pos : ui.step[ph];
                if (!dstep_has(&t->dstep[st], (uint32_t)lane)) dstep_set(&t->dstep[st], (uint32_t)lane, vel > 110 ? LV_HARD : LV_NORM, 0);
                ui.dirty = 1;
                if (!pl) move_step(ph, 1);
            }
            return;
        }
        if (midi_held[note]) ph_api(midi_ph[note])->note_off(ph_k(midi_ph[note]), (uint32_t)note);
        else midi_down++;
        midi_held[note] = 1;
        midi_ph[note] = ph;
        midi_start[note] = pl ? pos : ui.step[ph];
        ph_api(ph)->note_on(ph_k(ph), (uint32_t)note, (uint32_t)vel);
        ui.last_note[ph] = note;
        return;
    }
    if (!midi_held[note]) return;                /* (a drum lane, or not ours) */
    int hp = midi_ph[note];
    midi_held[note] = 0;
    if (midi_down > 0) midi_down--;
    ph_api(hp)->note_off(ph_k(hp), (uint32_t)note);
    if (ui.live_rec && hp == ph && !drm) {
        int st = midi_start[note], L = 1;
        if (pl) L = ((pos - st) % len + len) % len + 1;
        if (note_add(t, st, note)) note_set_len(t, st, note, L);
        ui.dirty = 1;
        if (!pl && !midi_down) move_step(ph, 1);   /* step entry: the next step once every key is up */
    }
}
static void sbx_midi_cc(int cc, int val)           /* (audio locked) */
{
    int k = cc >= 1 && cc <= 8 ? cc - 1 : cc >= 70 && cc <= 77 ? cc - 70 : -1, ph = CP();
    if (k < 0 || ph > NPHYS) return;
    if (ph == PH_AMB) {
        if (k >= 4 || ui.amb_page >= AMB_NPAGE - 1) return;
        int id = AMB_KP[ui.amb_page][k], v, lo, hi;
        char t[24];
        amb_knob_get(id, &v, &lo, &hi, t);
        amb_knob_turn(id, lo + (hi - lo) * val / 127 - v);
        ui.amb_knob = k;
        return;
    }
    if (ph_type(ph) != TT_SYN) return;
    const param_desc_t *d = row_desc(ph, P_E0 + k);
    if (!d->label || !d->label[0] || d->max <= d->min) return;
    row_set(ph, P_E0 + k, d->min + (d->max - d->min) * val / 127);
    ui.dirty = 1;
}
static void midi_byte(uint8_t b)                 /* a byte from the device: running status, notes and CCs */
{
    static uint8_t st, d[2];
    static int n;
    if (b >= 0xF8) return;                        /* (realtime: clock, start... not followed) */
    if (b & 0x80) { st = b < 0xF0 ? b : 0; n = 0; return; }
    if (!st) return;
    d[n++] = b;
    int need = (st & 0xE0) == 0xC0 ? 1 : 2;
    if (n < need) return;
    n = 0;
    lock();
    switch (st & 0xF0) {
    case 0x90: sbx_midi_note(d[0], d[1]); break;
    case 0x80: sbx_midi_note(d[0], 0); break;
    case 0xB0: sbx_midi_cc(d[0], d[1]); break;
    default: break;
    }
    undo_check_hook();
    unlock();
}
static int midi_open(char *name, int nlen)       /* the first raw MIDI port there is (SLOOPBOX_MIDI_DEV: a given one) */
{
    const char *fix = getenv("SLOOPBOX_MIDI_DEV");
    if (fix) { snprintf(name, (size_t)nlen, "MIDI"); return open(fix, O_RDONLY | O_NONBLOCK); }
    for (int c = 0; c < 8; c++)
        for (int dv = 0; dv < 4; dv++) {
            char p[64];
            snprintf(p, sizeof p, "/dev/snd/midiC%dD%d", c, dv);
            int fd = open(p, O_RDONLY | O_NONBLOCK);
            if (fd < 0) continue;
            char ip[64], id[64] = "";
            snprintf(ip, sizeof ip, "/sys/class/sound/card%d/id", c);
            FILE *f = fopen(ip, "r");
            if (f) { if (fgets(id, sizeof id, f)) id[strcspn(id, "\n")] = 0; fclose(f); }
            snprintf(p, sizeof p, "/proc/asound/card%d/usbid", c);
            char ln[128] = "";
            snprintf(ip, sizeof ip, "/proc/asound/cards");
            if ((f = fopen(ip, "r"))) {            /* the card's long name: "AKAI MPK Mini Mk II at ..." */
                char want[8];
                snprintf(want, sizeof want, "%2d [", c);
                while (fgets(ln, sizeof ln, f))
                    if (!strncmp(ln, want, 4) && fgets(ln, sizeof ln, f)) {
                        char *a = ln;
                        while (*a == ' ') a++;
                        char *at = strstr(a, " at ");
                        if (at) *at = 0;
                        a[strcspn(a, "\n")] = 0;
                        snprintf(id, sizeof id, "%s", a);
                        break;
                    }
                fclose(f);
            }
            snprintf(name, (size_t)nlen, "%s", id[0] ? id : "MIDI");
            return fd;
        }
    return -1;
}
static volatile int midi_out_n;                  /* ports MIDI OUT goes to */
static void *midi_out_thread(void *arg)            /* MIDI OUT: due packets to every raw MIDI port open for writing */
{
    (void)arg;
    int fds[16], nfd = 0;
    Uint32 scan = 0;
    for (;;) {
        Uint32 now = SDL_GetTicks();
        if ((Sint32)(now - scan) >= 0) {           /* (re)scan the ports every 2 s */
            for (int i = 0; i < nfd; i++) close(fds[i]);
            nfd = 0;
            const char *fix = getenv("SLOOPBOX_MIDI_OUT");
            if (fix) { int fd = open(fix, O_WRONLY | O_NONBLOCK); if (fd >= 0) fds[nfd++] = fd; }
            else
                for (int c = 0; c < 8; c++)
                    for (int dv = 0; dv < 4 && nfd < 16; dv++) {
                        char p[64];
                        snprintf(p, sizeof p, "/dev/snd/midiC%dD%d", c, dv);
                        int fd = open(p, O_WRONLY | O_NONBLOCK);
                        if (fd >= 0) fds[nfd++] = fd;
                    }
            midi_out_n = nfd;
            scan = now + 2000;
        }
        while (__atomic_load_n(&mo_hw, __ATOMIC_ACQUIRE) != mo_hr && (Sint32)(now - mo_host[mo_hr % 1024u].due) >= 0) {
            uint32_t pkt = mo_host[mo_hr % 1024u].pkt;
            mo_hr++;
            uint8_t m[3] = {(uint8_t)(pkt >> 8), (uint8_t)(pkt >> 16), (uint8_t)(pkt >> 24)};
            int cin = pkt & 15, len = cin == 0x8 || cin == 0x9 || cin == 0xA || cin == 0xB || cin == 0xE ? 3 : cin == 0xC || cin == 0xD ? 2 : 1;
            for (int i = 0; i < nfd; i++)
                if (write(fds[i], m, (size_t)len) < 0 && errno != EAGAIN) { close(fds[i]); fds[i] = fds[--nfd]; i--; }
        }
        usleep(1000);
    }
    return 0;
}
static void *midi_thread(void *arg)
{
    (void)arg;
    for (;;) {
        int fd = midi_open(midi_name, sizeof midi_name);
        if (fd < 0) { midi_on = 0; usleep(1000000); continue; }
        midi_on = 1;
        midi_toast_req = 1;
        for (;;) {
            struct pollfd pf = {fd, POLLIN, 0};
            int r = poll(&pf, 1, 1000);
            if (r < 0) break;
            if (r == 0) continue;
            if (pf.revents & (POLLERR | POLLHUP | POLLNVAL)) break;
            uint8_t buf[64];
            ssize_t n = read(fd, buf, sizeof buf);
            if (n <= 0) { if (n < 0 && errno == EAGAIN) continue; break; }
            for (ssize_t i = 0; i < n; i++) midi_byte(buf[i]);
        }
        close(fd);
        midi_on = 0;
        midi_toast_req = 2;
        lock();                                   /* (unplugged: no note left hanging) */
        for (int nt = 0; nt < 128; nt++)
            if (midi_held[nt]) { ph_api(midi_ph[nt])->note_off(ph_k(midi_ph[nt]), (uint32_t)nt); midi_held[nt] = 0; }
        midi_down = 0;
        unlock();
        usleep(500000);
    }
    return 0;
}

/* the CHOP view of track ph: its user slot (0..2), -1 none (no SLICE, no CHOP kit, or BREAK) */
static int chop_slot(int ph)
{
    uint8_t pk[1];
    uint16_t st[32];
    int ns;
    uint32_t pl;
    if (ph == PH_AMB) return -1;
    int r = ph_api(ph)->slice_view(ph_k(ph), pk, 1, st, &ns, &pl);
    return r >= 2 ? r - 2 : -1;
}
static void chop_hear(int ph, int j)
{
    if (ph_type(ph) == TT_DRM) { audition(ph, j, 400); return; }
    const track_t *t = PT(ph);
    audition(ph, 60 + t->p[P_ROOT] + j - t->p[P_E2], 600);
}
static void chop_input(int ph, int u, int b, int ev)
{
    uint32_t pos[33], len = 0;
    int n = IN[0]->chop_get((uint32_t)u, pos, 32, &len), j = iclamp(ui.chop_sel, 0, n > 0 ? n - 1 : 0), ch = 0;
    if (n <= 0) { ui.chop_edit = 0; return; }
    if (ev == EV_RELEASE) {
        if (b == B_A) audition_end();
        return;
    }
    if (b == B_LEFT || b == B_RIGHT) {
        if (held(B_A)) {                              /* move the start of slice j */
            int64_t d = (int64_t)len / (held(B_B) ? 60 : 600) * (b == B_RIGHT ? 1 : -1);
            int64_t lo = j ? pos[j - 1] + 80 : 0, hi = j + 1 < n ? (int64_t)pos[j + 1] - 80 : (int64_t)len - 80;
            int64_t x = (int64_t)pos[j] + d;
            pos[j] = (uint32_t)(x < lo ? lo : x > hi ? hi : x);
            ch = 1;
            ui.chop_moved = 1;
        } else ui.chop_sel = iclamp(j + (b == B_RIGHT ? 1 : -1), 0, n - 1);
    } else if (b == B_A && ev == EV_PRESS) { ui.chop_moved = 0; chop_hear(ph, j); }
    else if (b == B_X && ev == EV_PRESS) {            /* split slice j in two */
        if (n >= 32) { toast("32 SLICES AT MOST"); return; }
        uint32_t e = j + 1 < n ? pos[j + 1] : len, mid = pos[j] + (e - pos[j]) / 2;
        if (e - pos[j] < 400) { toast("TOO SHORT TO SPLIT"); return; }
        memmove(&pos[j + 2], &pos[j + 1], sizeof pos[0] * (size_t)(n - j - 1));
        pos[j + 1] = mid;
        n++;
        ui.chop_sel = j + 1;
        ch = 1;
    } else if (b == B_B && ev == EV_PRESS && !held(B_A)) {   /* remove the start of slice j (it joins the one before) */
        if (n <= 1) return;
        memmove(&pos[j], &pos[j + 1], sizeof pos[0] * (size_t)(n - j - 1));
        n--;
        ui.chop_sel = iclamp(j - 1, 0, n - 1);
        ch = 1;
    } else if (b == B_L2 && ev == EV_PRESS) {
        if (!confirm(800, "BACK TO THE ONSETS FOUND")) return;
        IN[0]->chop_set((uint32_t)u, 0, 0);
        chop_user[u] = 0;
        ui.chop_sel = 0;
        toast("SLICES: AS FOUND");
        ui.dirty = 1;
        return;
    } else if ((b == B_Y || b == B_UP || b == B_DOWN) && ev == EV_PRESS) { ui.chop_edit = 0; return; }
    if (!ch) return;
    IN[0]->chop_set((uint32_t)u, pos, n);
    chop_user[u] = 1;
    if (ph_type(ph) == TT_SYN && PT(ph)->p[P_E1] != 4) {   /* SLICE plays the slices by hand on DIV AUTO */
        PT(ph)->p[P_E1] = 4;
        ph_api(ph)->param_changed(ph_k(ph), P_E1);
        toast("DIV: AUTO (your slices)");
    }
    ui.dirty = 1;
}
static void sound_input(int b, int ev)
{
    int ph = CP();
    {
        int u = chop_slot(ph);
        if (u < 0) ui.chop_edit = 0;
        else if (ui.chop_edit) { chop_input(ph, u, b, ev); return; }
        else if (b == B_Y && ev == EV_PRESS) { ui.chop_edit = 1; ui.chop_sel = 0; return; }
    }
    if (ev == EV_RELEASE) {
        if (b == B_X) audition_end();
        return;
    }
    if (ph == PH_AMB) {
        int *row = &ui.snd_row[ph];
        amb_rows_build();
        if (b == B_UP || b == B_DOWN) {
            if (held(B_A)) { amb_row_turn(amb_rows[*row], b == B_UP ? 8 : -8); return; }
            *row = iclamp(*row + (b == B_DOWN ? 1 : -1), 0, amb_nrows - 1);
        } else if (b == B_LEFT || b == B_RIGHT) amb_row_turn(amb_rows[*row], (b == B_RIGHT ? 1 : -1) * (held(B_B) ? 8 : 1));
        return;
    }
    const prow_t *rows;
    int n = rows_of(ph, &rows);
    int *row = &ui.snd_row[ph];
    *row = iclamp(*row, 0, n - 1);
    if (b == B_UP || b == B_DOWN) {
        if (held(B_A)) { row_turn(ph, &rows[*row], b == B_UP ? 8 : -8); return; }
        *row = iclamp(*row + (b == B_DOWN ? 1 : -1), 0, n - 1);
    } else if (b == B_LEFT || b == B_RIGHT) {
        row_turn(ph, &rows[*row], (b == B_RIGHT ? 1 : -1) * (held(B_B) ? 8 : 1));
    } else if ((b == B_L2 || b == B_R2) && ev == EV_PRESS) {   /* jump section */
        int i = *row;
        const char *sec = rows[i].sec;
        if (b == B_R2) { while (i < n - 1 && !strcmp(rows[i].sec, sec)) i++; }
        else {
            if (i > 0 && strcmp(rows[i - 1].sec, sec)) i--;
            sec = rows[i].sec;
            while (i > 0 && !strcmp(rows[i - 1].sec, sec)) i--;
        }
        *row = i;
    } else if (b == B_X && ev == EV_PRESS) {
        if (ph_type(ph) == TT_DRM) ph_api(ph)->drum_hit(ph_k(ph), (uint32_t)ui.lane[ph], 100);
        else audition(ph, ui.last_note[ph], 0);
    }
}

/* MIX: a row per track, its columns; R2 toggles the global panel */
enum { MC_LVL, MC_PAN, MC_FILT, MC_REV, MC_DLY, MC_MUTE, MC_SOLO, MC_N };
static const char *const MC_NAME[MC_N] = {"LEVEL", "PAN", "FILTER", "REVERB", "DELAY", "MUTE", "SOLO"};
static int mix_cell_get(int ph, int c, char *txt)
{
    track_t *t = PT(ph);
    int ty = ph_type(ph);
    int v = 0;
    const param_desc_t *d = 0;
    txt[0] = 0;
    switch (c) {
    case MC_LVL:
        if (ty == TT_AMB) { v = amb_level; sprintf(txt, "%d", v); return v; }
        if (ty == TT_DRM) { d = &GP[G_DRLVL]; v = gd_get(ph, G_DRLVL); } else { d = &TP[P_LEVEL]; v = t->p[P_LEVEL]; }
        break;
    case MC_PAN:
        if (ty == TT_AMB) { v = amb_pan; sprintf(txt, "%+d", v); return v; }
        if (ty == TT_DRM) { strcpy(txt, "-"); return 0; }
        d = &TP[P_PAN]; v = t->p[P_PAN]; break;
    case MC_FILT: if (ty != TT_SYN) { strcpy(txt, "-"); return 0; } d = &TP[P_TFLT]; v = t->p[P_TFLT]; break;
    case MC_REV:
        if (ty == TT_AMB) { strcpy(txt, "-"); return 0; }
        if (ty == TT_DRM) { d = &GP[G_DRREV]; v = gd_get(ph, G_DRREV); } else { d = &TP[P_REV]; v = t->p[P_REV]; }
        break;
    case MC_DLY:
        if (ty == TT_AMB) { strcpy(txt, "-"); return 0; }
        if (ty == TT_DRM) { d = &GP[G_DRDLY]; v = gd_get(ph, G_DRDLY); } else { d = &TP[P_DLY]; v = t->p[P_DLY]; }
        break;
    case MC_MUTE: strcpy(txt, umute[ph] ? "MUTED" : "on"); return umute[ph];
    case MC_SOLO: strcpy(txt, usolo[ph] ? "SOLO" : "-"); return usolo[ph];
    }
    if (d) fmt_param(txt, d, v);
    return v;
}
static void mix_cell_turn(int ph, int c, int steps)     /* audio locked */
{
    track_t *t = PT(ph);
    int ty = ph_type(ph);
    switch (c) {
    case MC_LVL:
        if (ty == TT_AMB) amb_level = iclamp(amb_level + steps, 0, 127);
        else if (ty == TT_DRM) gd_set(ph, G_DRLVL, turn(&GP[G_DRLVL], gd_get(ph, G_DRLVL), steps));
        else row_set(ph, P_LEVEL, turn(&TP[P_LEVEL], t->p[P_LEVEL], steps));
        break;
    case MC_PAN:
        if (ty == TT_AMB) amb_pan = iclamp(amb_pan + steps, -64, 63);
        else if (ty == TT_SYN) row_set(ph, P_PAN, turn(&TP[P_PAN], t->p[P_PAN], steps));
        break;
    case MC_FILT: if (ty == TT_SYN) row_set(ph, P_TFLT, turn(&TP[P_TFLT], t->p[P_TFLT], steps)); break;
    case MC_REV:
        if (ty == TT_DRM) gd_set(ph, G_DRREV, turn(&GP[G_DRREV], gd_get(ph, G_DRREV), steps));
        else if (ty == TT_SYN) row_set(ph, P_REV, turn(&TP[P_REV], t->p[P_REV], steps));
        break;
    case MC_DLY:
        if (ty == TT_DRM) gd_set(ph, G_DRDLY, turn(&GP[G_DRDLY], gd_get(ph, G_DRDLY), steps));
        else if (ty == TT_SYN) row_set(ph, P_DLY, turn(&TP[P_DLY], t->p[P_DLY], steps));
        break;
    }
    ui.dirty = 1;
}
static void mix_input(int b, int ev)
{
    if (ev == EV_RELEASE) return;
    if (b == B_R2 && ev == EV_PRESS) { ui.mix_global = !ui.mix_global; return; }
    int dir = b == B_UP ? 1 : b == B_DOWN ? -1 : 0;
    if (ui.mix_global) {
        if (held(B_A) && (dir || b == B_LEFT || b == B_RIGHT)) { row_turn(trp[0], &GL_ROWS[ui.gl_row], dir ? dir : (b == B_RIGHT ? 8 : -8)); return; }
        if (b == B_LEFT || b == B_RIGHT) { row_turn(trp[0], &GL_ROWS[ui.gl_row], b == B_RIGHT ? 1 : -1); return; }
        if (dir) ui.gl_row = iclamp(ui.gl_row - dir, 0, NGL_ROWS - 1);
        return;
    }
    int ph = trp[iclamp(ui.mix_row, 0, ntr - 1)];
    if (held(B_A) && (dir || b == B_LEFT || b == B_RIGHT)) {
        mix_cell_turn(ph, ui.mix_col, dir ? dir : (b == B_RIGHT ? 8 : -8));
        return;
    }
    if (dir) ui.mix_row = iclamp(ui.mix_row - dir, 0, ntr - 1);
    else if (b == B_LEFT || b == B_RIGHT) ui.mix_col = iclamp(ui.mix_col + (b == B_RIGHT ? 1 : -1), 0, MC_N - 1);
    else if (b == B_A && ev == EV_PRESS && (ui.mix_col == MC_MUTE || ui.mix_col == MC_SOLO)) {
        if (ui.mix_col == MC_MUTE) umute[ph] ^= 1; else usolo[ph] ^= 1;
        mutes_apply();
        ui.dirty = 1;
    }
}

/* TRACKS: the list, then the add rows */
static void tracks_input(int b, int ev)
{
    if (ev == EV_RELEASE) return;
    int nrows = ntr + 4;
    if (b == B_UP || b == B_DOWN) {
        int d = b == B_DOWN ? 1 : -1;
        if (held(B_Y) && ui.tr_row < ntr) {                      /* Y + up / down: move the track */
            int j = ui.tr_row + d;
            if (j < 0 || j >= ntr) return;
            uint8_t x = trp[j]; trp[j] = trp[ui.tr_row]; trp[ui.tr_row] = x;
            if (ui.k == ui.tr_row) ui.k = j; else if (ui.k == j) ui.k = ui.tr_row;
            ui.tr_row = j;
            ui.dirty = 1;
            return;
        }
        ui.tr_row = iclamp(ui.tr_row + d, 0, nrows - 1);
        return;
    }
    if (ev != EV_PRESS) return;
    if (ui.tr_row < ntr) {
        if (b == B_A) { ui.k = ui.tr_row; ui.scr = SCR_SEQ; }
        else if (b == B_X) {
            if (ntr <= 1) { toast("ONE TRACK STAYS"); return; }
            if (!confirm(800 + ui.tr_row, "REMOVE TRACK")) return;
            tr_remove(ui.tr_row);
            if (ui.k >= ntr) ui.k = ntr - 1;
            if (ui.tr_row >= ntr + 4) ui.tr_row = ntr + 3;
            toast("TRACK REMOVED");
            ui.dirty = 1;
        }
    } else if (b == B_A) {
        int ty = ui.tr_row - ntr;                                  /* 0 synth, 1 drums, 2 AMB-1, 3 MIDI */
        int i = tr_add(ty == 0 || ty == 3 ? TT_SYN : ty == 1 ? TT_DRM : TT_AMB);
        if (i >= 0 && ty == 3) {                                   /* a MIDI track: a synth part, its own sound off, a free channel */
            int used[17] = {0}, ch = 1, c, l;
            for (int j = 0; j < ntr; j++) if (ph_type(trp[j]) != TT_AMB) { ph_api(trp[j])->get_midi(ph_k(trp[j]), &c, &l); used[c] = 1; }
            while (ch < 16 && used[ch]) ch++;
            ph_api(trp[i])->set_midi(ph_k(trp[i]), ch, 0);
        }
        if (i < 0) toast(ntr >= MAXTR ? "16 TRACKS ALREADY" : ty == 0 ? "12 SYNTHS AT MOST" : ty == 1 ? "4 DRUM TRACKS AT MOST" : "ONE AMB-1 TRACK");
        else { char m[40], l[8]; tr_label(l, i); sprintf(m, "TRACK %s ADDED", l); toast(m); ui.tr_row = ntr + ty; ui.dirty = 1; }
    }
}

static void pat_queue_go(int p)
{
    if (playing()) pat_queue = p;
    else { pat_switch(p); pat_queue = -1; }
}
static void pattern_input(int b, int ev)
{
    if (ev == EV_RELEASE) return;
    int dir = b == B_UP ? -1 : b == B_DOWN ? 1 : 0;
    if (ui.pat_row < 2) {
        int slot = ui.pat_row * 4 + ui.pat_col;
        if (dir) {
            ui.pat_row = iclamp(ui.pat_row + dir, 0, 2);
            if (ui.pat_row == 2) ui.pat_col = 0;
        } else if (b == B_LEFT || b == B_RIGHT) ui.pat_col = iclamp(ui.pat_col + (b == B_RIGHT ? 1 : -1), 0, 3);
        else if (b == B_A && ev == EV_PRESS) pat_queue_go(slot);
        else if (b == B_Y && ev == EV_PRESS) {
            pat_store(pat_cur); clip = pats[slot]; clip_ok = 1;
            char m[32]; sprintf(m, "PATTERN %c COPIED", 'A' + slot); toast(m);
        } else if (b == B_X && ev == EV_PRESS && clip_ok) {
            if (confirm(100 + slot, "PASTE")) {
                pat_store(pat_cur); pats[slot] = clip; if (slot == pat_cur) pat_load(slot);
                toast("PASTED"); ui.dirty = 1;
            }
        }
    } else {
        int cc = ui.pat_col;
        if (b == B_UP && !held(B_A)) { ui.pat_row = 1; ui.pat_col = iclamp(ui.pat_col / 4, 0, 3); return; }
        if (b == B_LEFT || b == B_RIGHT) {
            if (held(B_A)) chain[cc] = (int8_t)iclamp(chain[cc] + (b == B_RIGHT ? 1 : -1), -1, NPAT - 1);
            else cc = iclamp(cc + (b == B_RIGHT ? 1 : -1), 0, NCHAIN - 1);
        } else if ((b == B_UP || b == B_DOWN) && held(B_A)) {
            chain[cc] = (int8_t)iclamp(chain[cc] + (b == B_UP ? 1 : -1), -1, NPAT - 1);
        } else if (b == B_Y && ev == EV_PRESS) {
            chain_on = !chain_on;
            if (chain_on) {
                chain_pos = chain[cc] >= 0 ? cc : chain_next(cc);
                if (chain[chain_pos] >= 0) { if (!playing()) pat_switch(chain[chain_pos]); else pat_queue = chain[chain_pos]; }
                chain_bars_left = -1;
            }
            toast(chain_on ? "CHAIN ON" : "CHAIN OFF");
        }
        ui.pat_col = cc;
    }
}

static void project_new(void)
{
    transport(0);
    panic_all();
    for (int i = 0; i < NINST; i++) IN[i]->init();
    for (int ph = 0; ph < NPHYS; ph++) IN[0]->set_midi((uint32_t)ph, 0, 1);
    for (int i = 0; i < NPAT; i++) pat_empty(&pats[i]);
    pat_cur = 0; pat_queue = -1; chain_on = 0;
    memset(chain, -1, sizeof chain); chain[0] = 0;
    memset(umute, 0, sizeof umute); memset(usolo, 0, sizeof usolo);
    ntr = 4; trp[0] = 0; trp[1] = 1; trp[2] = 2; trp[3] = NPART;   /* S1 S2 S3 D1 */
    amb_active = 0;
    g_set(G_BPM, 120);
    master_vol = 96; master_apply();
    ab_init();
    ab_set(ab_param_id(AB_TEMPO), 120);
    mutes_apply();
    for (int ph = 0; ph < NPHYS; ph++) {
        ui.note[ph] = ui.last_note[ph] = ph == 0 ? 36 : 60;
        ui.top[ph] = ui.note[ph] + 12;
        ui.step[ph] = 0;
    }
    ui.k = 0;
}

/* FILE's rows: the projects, NEW, the four sample slots, BUTTON SETUP, INPUT TEST, QUIT */
#define FR_NEW NPROJ
#define FR_USR (NPROJ + 1)
#define FR_BTN (NPROJ + 5)
#define FR_INPUT (NPROJ + 6)
#define FR_THEME (NPROJ + 7)                 /* THEME: L/R */
#define FR_GAME (NPROJ + 8)                  /* PLAY BEAT & BARDS (src/bards.c) */
static void bd_start(void);
static void theme_apply(int n);
static const char *const THEME_NAME[5] = {"LCD", "DARK", "BEAT & BARDS", "PARCHMENT", "BLACK LCD"};
static const int THEME_ORDER[5] = {0, 4, 1, 2, 3};   /* (the order L/R goes through them) */
#define FR_QUIT (NPROJ + 9)
#define FR_N (NPROJ + 10)
static char bnames[128][SMPL_NAME];
static const int BS_BTN[4] = {B_A, B_B, B_X, B_Y};
static const char *const BS_WHERE[4] = {"RIGHT", "BOTTOM", "TOP", "LEFT"};
static int bs_map[4];                            /* (the setup going on: SDL button of A, B, X, Y) */
static void bsetup_take(int btn, int raw)        /* a button pressed during BUTTON SETUP */
{
    static const char *const RAWK[4] = {"raw_a", "raw_b", "raw_x", "raw_y"}, *const BTNK[4] = {"btn_a", "btn_b", "btn_x", "btn_y"};
    int st = ui.bsetup - 1;
    if (!raw && btn == SDL_CONTROLLER_BUTTON_START) { ui.bsetup = 0; toast("BUTTON SETUP CANCELLED"); return; }
    if (!raw && btn > SDL_CONTROLLER_BUTTON_Y) return;           /* (only the four face buttons) */
    for (int i = 0; i < st; i++) if (bs_map[i] == btn) return;   /* (already given to another) */
    bs_map[st] = btn;
    if (++ui.bsetup <= 4) return;
    ui.bsetup = 0;
    for (int i = 0; i < 4; i++) {
        if (raw) { raw_map[BS_BTN[i]] = bs_map[i]; cfg_set(RAWK[i], bs_map[i]); }
        else { face_map[bs_map[i]] = BS_BTN[i]; cfg_set(BTNK[i], bs_map[i]); }
    }
    cfg_set("buttons_set", 1);
    face_cfg = 1;
    memset(bmask, 0, sizeof bmask);
    toast("BUTTONS SAVED (segment.cfg)");
}
static void file_input(int b, int ev)
{
    if (ev == EV_RELEASE) return;
    if (ui.browse) {                              /* the samples/ browser */
        if (b == B_UP || b == B_DOWN) ui.browse_row = iclamp(ui.browse_row + (b == B_DOWN ? 1 : -1), 0, ui.browse_n ? ui.browse_n - 1 : 0);
        else if (b == B_B && ev == EV_PRESS) ui.browse = 0;
        else if (b == B_A && ev == EV_PRESS && ui.browse_n) {
            unlock();                             /* (the conversion takes a moment: not under the audio lock) */
            if (smp_slot_load(ui.browse_slot, bnames[ui.browse_row], 0)) ui.browse = 0;
            lock();
        }
        return;
    }
    if (b == B_UP || b == B_DOWN) ui.file_row = iclamp(ui.file_row + (b == B_DOWN ? 1 : -1), 0, FR_N - 1);
    else if (ui.file_row < NPROJ && (b == B_A || b == B_X) && ev == EV_PRESS) {
        char p[700];
        proj_path(p, ui.file_row);
        if (b == B_A) {
            if (proj_exists(ui.file_row) && !confirm(200 + ui.file_row, "OVERWRITE")) return;
            toast(proj_save(p) ? "SAVED" : "SAVE FAILED");
            ui.dirty = 0;
        } else {
            if (!proj_exists(ui.file_row)) { toast("EMPTY SLOT"); return; }
            if (!confirm(300 + ui.file_row, "LOAD")) return;
            unlock();
            int ok = proj_load(p);
            lock();
            toast(ok ? "LOADED" : "LOAD FAILED (older format?)");
            ui.k = 0;
        }
    } else if (ui.file_row == FR_NEW && b == B_A && ev == EV_PRESS) {
        if (!confirm(400, "NEW PROJECT")) return;
        project_new();
        toast("NEW PROJECT");
    } else if (ui.file_row >= FR_USR && ui.file_row < FR_USR + 4 && ev == EV_PRESS) {
        int k = ui.file_row - FR_USR;
        if (b == B_A) {
            ui.browse_n = smpl_list(smp_dir, bnames, 128);
            ui.browse_row = ui.browse_top = 0;
            for (int i = 0; i < ui.browse_n; i++) if (!strcmp(bnames[i], slot_name[k])) ui.browse_row = i;
            ui.browse_slot = k;
            ui.browse = 1;
        } else if (b == B_X && slot_name[k][0]) {
            if (!confirm(600 + k, "EMPTY THE SLOT")) return;
            unlock();
            smp_slot_clear(k);
            lock();
            toast("SLOT EMPTIED");
        }
    } else if (ui.file_row == FR_BTN && b == B_A && ev == EV_PRESS) {
        ui.bsetup = 1;
    } else if (ui.file_row == FR_THEME && (b == B_LEFT || b == B_RIGHT || b == B_A) && ev == EV_PRESS) {
        int o = 0;
        for (int i = 0; i < 5; i++) if (THEME_ORDER[i] == ui_theme) o = i;
        theme_apply(THEME_ORDER[(o + (b == B_LEFT ? 4 : 1)) % 5]);
        cfg_set("theme", ui_theme);
    } else if (ui.file_row == FR_GAME && b == B_A && ev == EV_PRESS) {
        bd_start();
    } else if (ui.file_row == FR_QUIT && b == B_A && ev == EV_PRESS) {
        if (confirm(500, "QUIT")) ui.quit = 1;
    }
}

/* FX: PUNCH-IN effects (SLOOP's punch.c), pocket-operator style: hold a button, the whole mix goes through the
 * effect; let go, it comes back. Eight buttons, four banks: none, L2, R2, L2+R2 held */
static void draw_footer2(const char *l1, const char *l2);
static const int FX_BTN[8] = {B_LEFT, B_UP, B_RIGHT, B_DOWN, B_Y, B_X, B_A, B_B};
static int fx_bank(void) { return (held(B_L2) ? 1 : 0) + (held(B_R2) ? 2 : 0); }
static void fx_input(int b, int ev)
{
    int slot = -1;
    for (int i = 0; i < 8; i++) if (FX_BTN[i] == b) slot = i;
    if (slot < 0) return;
    if (ev == EV_PRESS) {
        int fx = fx_bank() * 8 + slot;
        if (fx >= 27) return;
        IN[0]->punch(fx);
        ui.fx_btn = b;
    } else if (ev == EV_RELEASE && ui.fx_btn == b) {
        IN[0]->punch(-1);
        ui.fx_btn = -1;
    }
}
static void draw_fx(void)
{
    static const char *const BANK[4] = {"LOOPS / TAPE", "FILTERS (L2)", "KILLS / TAPE (R2)", "MORE (L2+R2)"};
    int bank = fx_bank(), cur = IN[0]->punch_cur();
    text_at(12, 56, "PUNCH-IN FX", C_PLAY, 0);
    text_r(SW - 12, 56, "hold a button: the whole mix goes through it", C_DIM, 0);
    for (int k = 0; k < 4; k++) {                        /* the banks */
        int x = 12 + k * 156;
        fill(x, 78, 150, 20, k == bank ? C_HDRBTN : C_GHOST);
        text_c(x + 75, 80, BANK[k], k == bank ? C_HDRTXT : C_DIM, 0);
    }
    /* the eight buttons, where they are on the console: the d-pad, then Y X A B */
    static const int PX[8] = {-62, 0, 62, 0, -62, 0, 62, 0}, PY[8] = {0, -48, 0, 48, 0, -48, 0, 48};
    for (int i = 0; i < 8; i++) {
        int fx = bank * 8 + i, cx = (i < 4 ? 168 : 472) + PX[i], cy = 196 + PY[i];
        int on = fx == cur && fx < 27;
        const char *nm = fx < 27 ? IN[0]->punch_name(fx) : "";
        fill(cx - 52, cy - 20, 104, 40, on ? C_PLAY : fx < 27 ? C_PANEL : C_GHOST);
        if (on || fx < 27) frame2(cx - 52, cy - 20, 104, 40, on ? C_TXT : C_GRID2);
        text_c(cx, cy - 8, nm, on ? C_BG : C_TXT, 0);
    }
    text_c(168, 268, "d-pad", C_DIM, 0);
    text_c(472, 268, "Y  X  A  B", C_DIM, 0);
    /* all of them: the one playing lit */
    for (int fx = 0; fx < 27; fx++) {
        int x = 12 + (fx % 8) * 78, y = 300 + (fx / 8) * 26, on = fx == cur;
        fill(x, y, 74, 22, on ? C_PLAY : fx / 8 == bank ? C_GRID2 : C_GHOST);
        char nm[16];
        snprintf(nm, sizeof nm, "%.9s", IN[0]->punch_name(fx));
        text_c(x + 37, y + 3, nm, on ? C_BG : fx / 8 == bank ? C_TXT : C_DIM, 0);
    }
    draw_footer2("hold a button: punch in   L2 / R2 / both held: the other banks   START play",
                 "loops and stutters follow the tempo   L1/R1 track   SELECT+L/R screen");
}

#include "bards.c"                        /* BEAT & BARDS: the game (FILE > PLAY BEAT & BARDS) */
/* the themes: every colour of the screen, the tracks' colours; BEAT & BARDS and PARCHMENT take the game's font too */
static void theme_apply(int n)
{
    static const rgb_t T[5][BD_NVARS + 8] = {
        {{176, 186, 158}, {167, 178, 148}, {169, 179, 150}, {148, 159, 130}, {26, 34, 24}, {80, 92, 70}, {14, 20, 12},
         {222, 64, 50}, {204, 48, 40}, {40, 112, 52}, {166, 176, 147}, {150, 161, 132}, {77, 78, 83}, {44, 44, 48},
         {224, 224, 216}, {10, 10, 12}, {250, 190, 60}, {117, 31, 40}, {166, 177, 148}, {38, 36, 30},
         {206, 70, 34}, {34, 92, 178}, {190, 112, 8}, {36, 116, 54}, {180, 52, 142}, {16, 118, 138}, {128, 90, 16}, {104, 64, 166}},
        {{14, 15, 20}, {26, 28, 36}, {38, 41, 52}, {52, 56, 70}, {226, 228, 236}, {120, 124, 140}, {255, 255, 255},
         {255, 214, 64}, {240, 80, 80}, {90, 220, 120}, {20, 21, 28}, {8, 8, 12}, {24, 26, 33}, {38, 41, 52},
         {226, 228, 236}, {6, 6, 9}, {255, 214, 64}, {60, 64, 82}, {30, 32, 42}, {34, 34, 40},
         {255, 140, 60}, {70, 200, 255}, {210, 110, 255}, {170, 230, 70}, {255, 100, 150}, {80, 230, 200}, {250, 200, 80}, {140, 150, 255}},
        {{23, 19, 15}, {34, 29, 24}, {44, 38, 31}, {64, 56, 46}, {233, 223, 196}, {140, 130, 108}, {250, 242, 220},
         {214, 170, 80}, {196, 44, 38}, {150, 180, 110}, {30, 26, 21}, {23, 19, 15}, {23, 19, 15}, {40, 34, 28},
         {233, 223, 196}, {10, 9, 7}, {214, 170, 80}, {233, 223, 196}, {30, 26, 21}, {44, 38, 31},
         {233, 223, 196}, {196, 44, 38}, {214, 170, 80}, {170, 160, 136}, {222, 120, 90}, {150, 180, 110}, {200, 190, 160}, {180, 100, 70}},
        {{233, 223, 196}, {222, 211, 182}, {214, 202, 172}, {190, 177, 146}, {23, 19, 15}, {110, 98, 80}, {10, 9, 7},
         {163, 25, 27}, {163, 25, 27}, {60, 96, 48}, {218, 206, 176}, {205, 193, 163}, {23, 19, 15}, {44, 38, 31},
         {233, 223, 196}, {10, 9, 7}, {214, 170, 80}, {163, 25, 27}, {222, 211, 182}, {40, 34, 28},
         {163, 25, 27}, {40, 70, 120}, {150, 100, 20}, {50, 100, 50}, {120, 40, 100}, {20, 100, 110}, {110, 80, 30}, {80, 60, 130}},
        /* BLACK LCD: a negative display (a Casio's black face), light segments casting their shadow, a gunmetal case */
        {{30, 33, 37}, {37, 40, 45}, {35, 38, 43}, {56, 60, 66}, {214, 218, 216}, {128, 134, 136}, {246, 248, 246},
         {120, 210, 232}, {236, 92, 82}, {122, 212, 142}, {35, 38, 42}, {12, 13, 15}, {84, 86, 90}, {52, 54, 58},
         {226, 229, 230}, {8, 9, 11}, {232, 234, 236}, {140, 144, 150}, {40, 43, 48}, {28, 28, 32},
         {238, 124, 84}, {104, 172, 242}, {232, 184, 84}, {124, 204, 112}, {222, 114, 194}, {92, 204, 204}, {204, 174, 112}, {172, 144, 242}}};
    static SDL_Texture *seg_font;
    n = iclamp(n, 0, 4);
    for (int i = 0; i < BD_NVARS; i++) *BD_PAL_VARS[i] = T[n][i];
    for (int i = 0; i < 8; i++) ((rgb_t *)PAL)[i] = T[n][BD_NVARS + i];
    if (!seg_font) seg_font = font_s;
    if (n == 2 || n == 3) { bd_gfx_init(); if (bd_tfs) font_s = bd_tfs; }
    else font_s = seg_font;
    ui_theme = n;
}
static void handle(int b, int ev)
{
    if (bd_handle(b, ev)) return;              /* (the game: its page and its keys first) */
    /* step menu (modal) */
    if (ui.menu) {
        if (ev == EV_RELEASE) return;
        if (b == B_B || (b == B_X && ev == EV_PRESS)) { ui.menu = 0; return; }
        if (b == B_UP || b == B_DOWN) {
            if (held(B_A)) { menu_turn(menu_rows[ui.menu_row], b == B_UP ? 8 : -8); return; }
            ui.menu_row = iclamp(ui.menu_row + (b == B_DOWN ? 1 : -1), 0, menu_n - 1);
        } else if (b == B_LEFT || b == B_RIGHT) menu_turn(menu_rows[ui.menu_row], b == B_RIGHT ? 1 : -1);
        else if (b == B_A && ev == EV_PRESS && M_ACT(menu_rows[ui.menu_row]) && menu_rows[ui.menu_row] != A_SHIFT) menu_action(menu_rows[ui.menu_row]);
        else if ((b == B_L2 || b == B_R2) && ev == EV_PRESS) {           /* jump: the step's values / edit / locks */
            int fl = menu_first_lock(), ea = 0;
            for (int i = 0; i < menu_n; i++) if (menu_rows[i] == A_COPY_STEP) ea = i;
            int r = ui.menu_row;
            if (b == B_R2) r = r < ea ? ea : r < fl ? fl : r;
            else r = r >= fl ? ea : 0;
            ui.menu_row = iclamp(r, 0, menu_n - 1);
        } else if (b == B_Y && ev == EV_PRESS && menu_rows[ui.menu_row] < M_VEL) {
            lock_del(CT(), (uint32_t)ui.step[CP()], (uint32_t)menu_rows[ui.menu_row]);
            ui.dirty = 1;
        }
        return;
    }
    /* SELECT combos */
    if (b == B_SEL) {
        if (ev == EV_PRESS) { ui.sel_t = SDL_GetTicks(); ui.sel_used = 0; }
        if (ev == EV_RELEASE && ui.fill) { ui.fill = 0; for (int i = 0; i < NINST; i++) IN[i]->set_fill(0); }
        return;
    }
    if (held(B_SEL) && ev != EV_RELEASE) {
        ui.sel_used = 1;
        switch (b) {
        case B_LEFT: case B_RIGHT: if (ev == EV_PRESS) { audition_end(); ui.grab = 0; if (ui.scr == SCR_FX) { IN[0]->punch(-1); ui.fx_btn = -1; } ui.scr = (ui.scr + (b == B_RIGHT ? 1 : SCR_N - 1)) % SCR_N; } break;
        case B_UP: case B_DOWN:
            g_set(G_BPM, iclamp(g_get(G_BPM) + (b == B_UP ? 1 : -1), GP[G_BPM].min, GP[G_BPM].max));
            { char m[32]; sprintf(m, "BPM %d", g_get(G_BPM)); toast(m); }
            break;
        case B_L1: case B_R1: if (ev == EV_PRESS) pat_queue_go((pat_cur + (b == B_R1 ? 1 : NPAT - 1)) % NPAT); break;
        case B_A: if (ev == EV_PRESS) { umute[CP()] ^= 1; mutes_apply(); toast(umute[CP()] ? "MUTE" : "UNMUTE"); } break;
        case B_B: if (ev == EV_PRESS) { usolo[CP()] ^= 1; mutes_apply(); toast(usolo[CP()] ? "SOLO" : "SOLO OFF"); } break;
        case B_X:
            if (ev == EV_PRESS && CP() < NPHYS && confirm(600 + ui.k, "CLEAR TRACK")) {
                ph_api(CP())->sclear(ph_k(CP())); toast("TRACK CLEARED"); ui.dirty = 1;
            }
            break;
        case B_Y: if (ev == EV_PRESS) { ui.fill = 1; for (int i = 0; i < NINST; i++) IN[i]->set_fill(1); } break;
        case B_L2: if (ev == EV_PRESS) do_undo(0); break;
        case B_R2: if (ev == EV_PRESS) do_undo(1); break;
        case B_START: if (ev == EV_PRESS && confirm(500, "QUIT")) ui.quit = 1; break;
        default: break;
        }
        return;
    }
    if (b == B_Y && ev == EV_RELEASE && ui.fill) { ui.fill = 0; for (int i = 0; i < NINST; i++) IN[i]->set_fill(0); }
    if (b == B_START && ev == EV_PRESS) {
        if (playing()) transport(0);
        else { if (chain_on) chain_bars_left = -1; transport(1); }
        return;
    }
    if ((b == B_L1 || b == B_R1) && ev == EV_PRESS && ui.scr != SCR_TRACKS) {
        audition_end();
        ui.grab = 0;
        ui.k = (ui.k + (b == B_R1 ? 1 : ntr - 1)) % ntr;
        if (ui.scr == SCR_MIX) ui.mix_row = ui.k;
        return;
    }
    switch (ui.scr) {
    case SCR_SEQ:
        if (CP() == PH_AMB) { seq_amb(b, ev); break; }
        if (b == B_X && ev == EV_PRESS) { menu_build(); ui.menu = 1; ui.menu_row = 0; ui.menu_top = 0; return; }
        if (ph_type(CP()) == TT_DRM) seq_drum(b, ev); else seq_synth(b, ev);
        break;
    case SCR_LIVE: live_input(b, ev); break;
    case SCR_FX: fx_input(b, ev); break;
    case SCR_SOUND: sound_input(b, ev); break;
    case SCR_MIX: mix_input(b, ev); break;
    case SCR_TRACKS: tracks_input(b, ev); break;
    case SCR_PAT: pattern_input(b, ev); break;
    case SCR_FILE: file_input(b, ev); break;
    }
}

/* ------------------------------------------------------------------ drawing --- */
static Uint32 now_ms;
static void draw_header(void)
{
#ifdef SB_LCD
    sb_noshadow = 1;                            /* MONOLITH's header: dark, a black display strip, dark buttons */
    fill(0, 0, SW, 26, C_HDR);
    fill(0, 26, SW, 2, C_BEZEL);
    fill(2, 2, 142, 22, C_STRIP);
    fill(7, 7, 5, 12, C_TITLE);
    text_at(18, 1, "SEGMENT", C_TITLE, 1);
    int x = 148;
    for (int i = 0; i < SCR_N; i++) {
        int w = text_w(SCR_NAME[i], 0) + 8;
        fill(x, 3, w, 20, i == ui.scr ? C_BG : C_HDRBTN);
        text_at(x + 4, 5, SCR_NAME[i], i == ui.scr ? C_TXT : C_HDRTXT, 0);
        x += w + 2;
    }
    char s[64];
    sprintf(s, "%c", 'A' + pat_cur);
    int px = x + 4;
    int bl = pat_queue >= 0 && (now_ms / 200) % 2;
    fill(px, 3, 20, 20, bl ? C_PLAY : C_HDRBTN);
    text_c(px + 10, 5, s, bl ? C_STRIP : C_HDRTXT, 0);
    fill(px + 24, 3, 36, 20, C_STRIP);
    seg7_num(px + 57, 6, g_get(G_BPM), 3, 9, 14, 2, 2, C_TITLE, C_HGHOST);
    {   /* the volume (the console's buttons): a speaker and its percent; the audio load instead when it runs high */
        int vx = px + 64;
        if (cpu_pct > 80) { sprintf(s, "CPU%2u", cpu_pct > 99 ? 99 : cpu_pct); text_at(vx, 5, s, C_PLAY, 0); }
        else if (sys_vol >= 0) {
            fill(vx, 10, 3, 6, C_HDRTXT);
            for (int i = 0; i < 4; i++) fill(vx + 3 + i, 9 - i, 1, 8 + 2 * i, C_HDRTXT);
            sprintf(s, "%d", sys_vol);
            text_at(vx + 10, 5, s, C_HDRTXT, 0);
        }
    }
    if (ui.fill) text_at(px + 102, 5, "F", C_TITLE, 0);
    if (playing()) { for (int i = 0; i < 7; i++) fill(SW - 18 + i * 2, 6 + i, 2, 14 - i * 2, C_TITLE); }
    else fill(SW - 18, 7, 12, 12, C_HDRTXT);
    sb_noshadow = 0;
#else
    fill(0, 0, SW, 26, C_PANEL);
    text_at(6, 5, "SEGMENT", C_PLAY, 0);
    int x = 76;
    for (int i = 0; i < SCR_N; i++) {
        int w = text_w(SCR_NAME[i], 0) + 10;
        if (i == ui.scr) fill(x, 3, w, 20, C_GRID2);
        text_at(x + 5, 5, SCR_NAME[i], i == ui.scr ? C_TXT : C_DIM, 0);
        x += w + 1;
    }
    char s[64];
    sprintf(s, "%c", 'A' + pat_cur);
    int px = 466;
    int bl = pat_queue >= 0 && (now_ms / 200) % 2;
    fill(px, 3, 20, 20, bl ? C_PLAY : C_GRID2);
    text_c(px + 10, 5, s, bl ? C_BG : C_TXT, 0);
    sprintf(s, "%3d", g_get(G_BPM));
    text_at(492, 5, s, C_TXT, 0);
    text_at(518, 5, "BPM", C_DIM, 0);
    sprintf(s, "%2u%%", cpu_pct > 99 ? 99 : cpu_pct);
    text_at(552, 5, s, cpu_pct > 80 ? C_RED : C_DIM, 0);
    if (ui.fill) text_at(580, 5, "F", C_PLAY, 0);
    if (playing()) { for (int i = 0; i < 7; i++) fill(608 + i * 2, 6 + i, 2, 14 - i * 2, C_GREEN); }
    else fill(608, 7, 12, 12, C_DIM);
#endif
}
static void draw_tracks(void)
{
    const int y = 28, w = 80, vis = 8;
    int first = ui.k - vis / 2;
    if (first > ntr - vis) first = ntr - vis;
    if (first < 0) first = 0;
    for (int j = 0; j < vis && first + j < ntr; j++) {
        int i = first + j, ph = trp[i], x = j * w;
        rgb_t c = tr_col(i);
        int sel = i == ui.k;
        fill(x + 1, y, w - 2, 22, sel ? mix(C_PANEL, c, 70) : C_PANEL);
        fill(x + 1, y + 20, w - 2, 2, sel ? c : mix(C_PANEL, c, 90));
        char l[8], nm[40];
        tr_label(l, i);
        tr_sound_name(nm, ph, 6);
        text_at(x + 3, y + 3, l, c, 0);
        text_at(x + 3 + text_w(l, 0) + 3, y + 3, nm, sel ? C_TXT : C_DIM, 0);
        int muted = ph == PH_AMB ? !amb_audible() : PT(ph)->p[P_MUTE];
        if (muted) fill(x + w - 7, y + 3, 4, 14, C_RED);
        else if (usolo[ph]) fill(x + w - 7, y + 3, 4, 14, C_PLAY);
    }
    if (first > 0) text_at(0, y + 3, "<", C_PLAY, 0);
    if (first + vis < ntr) text_r(SW, y + 3, ">", C_PLAY, 0);
}
static void draw_footer2(const char *l1, const char *l2)
{
    fill(0, SH - 38, SW, 38, C_PANEL);
#ifdef SB_LCD
    fill(0, SH - 38, SW, 2, C_BEZEL);
#else
    fill(0, SH - 38, SW, 1, C_GRID2);
#endif
    text_at(6, SH - 36, l1, C_TXT, 0);
    text_at(6, SH - 19, l2, C_DIM, 0);
}
static void draw_info(const char *s) { text_at(6, SH - 64, s, C_TXT, 0); }

static void draw_steps_bar(int ph, int x0, int cw, int y)
{
    track_t *t = PT(ph);
    int len = (int)trk_len(t), page = ui.step[ph] / 16, pages = (len + 15) / 16, pos = ph_api(ph)->position(ph_k(ph));
    for (int i = 0; i < 16; i++) {
        int s = page * 16 + i;
        if (s >= len) break;
        char n[4];
        sprintf(n, "%d", s + 1);
        rgb_t c = i % 4 == 0 ? C_TXT : C_DIM;
        if (s == pos) { fill(x0 + i * cw + 1, y, cw - 2, 14, C_PLAY); c = C_BG; }
#ifdef SB_LCD
        (void)n;
        seg7_num(x0 + i * cw + cw / 2 + 9, y - 1, s + 1, 2, 8, 15, 2, 2, c, s == pos ? mix(C_PLAY, C_TXT, 50) : C_GHOST);
#else
        text_c(x0 + i * cw + cw / 2, y - 1, n, c, 0);
#endif
        if (step_locked(t, (uint32_t)s)) fill(x0 + i * cw + cw - 6, y + 1, 4, 4, C_RED);
        if (step_fill(t, (uint32_t)s) % 3) fill(x0 + i * cw + 2, y + 1, 4, 4, step_fill(t, (uint32_t)s) % 3 == FC_FILL ? C_GREEN : C_DIM);
    }
    if (pages > 1)
        for (int p = 0; p < pages; p++) {
            rgb_t c = p == page ? tr_col(ui.k) : (pos >= 0 && pos / 16 == p ? C_PLAY : C_GRID2);
            fill(500 + p * 34, SH - 60, 30, 8, c);
        }
}

static void draw_piano(void)
{
    int ph = CP();
    track_t *t = PT(ph);
    const int x0 = 48, cw = 37, y0 = 72, rh = 16, rows = 21;
    int len = (int)trk_len(t), page = ui.step[ph] / 16, pos = ph_api(ph)->position(ph_k(ph));
    uint32_t smask = SCALE_MASK[t->p[P_SCALE] % NELEM(SCALE_MASK)];
    int root = t->p[P_ROOT];
    rgb_t tc = tr_col(ui.k);
    draw_steps_bar(ph, x0, cw, 56);
    for (int r = 0; r < rows; r++) {
        int n = ui.top[ph] - r, y = y0 + r * rh;
        int pc = ((n - root) % 12 + 12) % 12;
        int black = (n % 12 == 1 || n % 12 == 3 || n % 12 == 6 || n % 12 == 8 || n % 12 == 10);
        rgb_t bg = black ? C_BLACKKEY : C_GRID;
        if (t->p[P_SCALE] && !((smask >> pc) & 1u)) bg = mix(bg, C_BG, 160);
        fill(x0, y, cw * 16, rh - 1, bg);
        char nm[8];
        note_name(nm, n);
        fill(0, y, x0 - 2, rh - 1, black ? C_BLACKKEY : C_GRID2);
        text_at(4, y, nm, n == ui.note[ph] ? tc : (n % 12 == 0 ? C_TXT : C_DIM), 0);
    }
    for (int i = 0; i <= 16; i++) fill(x0 + i * cw - (i % 4 == 0 ? 1 : 0), y0, i % 4 == 0 ? 2 : 1, rows * rh, C_BG);
    if (pos >= 0 && pos / 16 == page) blend_fill(x0 + (pos % 16) * cw, y0, cw, rows * rh, C_PLAY, 40);
    /* the notes, each with its own length */
    for (int s = 0; s < len; s++) {
        const step_t *st = &t->step[s];
        if (st->time != ST_NOTE || !st->n) continue;
        for (int j = 0; j < st->n && j < 4; j++) {
            if (st->flags & SF_CONT(j)) continue;
            int n = st->note[j], r = ui.top[ph] - n;
            if (r < 0 || r >= rows) continue;
            int L = note_len(t, s, n);
            int a = s, e = s + L - 1;                        /* on this page: */
            if (e < page * 16 || a >= page * 16 + 16) continue;
            int ca = a < page * 16 ? page * 16 : a, ce = e >= page * 16 + 16 ? page * 16 + 15 : e;
            int x = x0 + (ca % 16) * cw + (ca == a ? 2 : 0), x2 = x0 + (ce % 16) * cw + cw - (ce == e ? 3 : 0);
            int y = y0 + r * rh + 1;
            int v = st->vel ? st->vel : 100;
            rgb_t c = mix(mix(C_GRID, tc, 110), tc, v * 2);
            fill(x, y, x2 - x, rh - 3, c);
            if (L > 1) fill(x + cw - 2, y + rh / 2 - 2, x2 - x - cw + 2, 1, mix(c, C_BG, 120));   /* a held note's line */
            if (ca == a) {
                fill(x, y, 3, rh - 3, mix(c, C_TXT, 140));
                if (st->flags & SF_ACCENT) fill(x + 4, y + 1, 4, 4, C_TXT);
                if (st->flags & SF_SLIDE) fill(x + cw - 9, y + rh - 7, 6, 3, C_TXT);
                if (st->rat & 3) { char rr[4]; sprintf(rr, "%d", (st->rat & 3) + 1); text_r(x + cw - 4, y - 2, rr, C_BG, 0); }
            }
        }
    }
    int cr = ui.top[ph] - ui.note[ph];
    if (cr >= 0 && cr < rows) frame2(x0 + (ui.step[ph] % 16) * cw, y0 + cr * rh - 1, cw, rh + 1, ui.grab ? C_PLAY : C_CUR);
    char info[160], nn[8];
    note_name(nn, ui.note[ph]);
    int h = note_head(t, ui.step[ph], ui.note[ph]);
    if (h >= 0) {
        const step_t *hs = &t->step[h];
        sprintf(info, "%s  STEP %02d  LENGTH %d  VEL %d%s%s%s", nn, h + 1, note_len(t, h, ui.note[ph]), hs->vel,
                (hs->flags & SF_ACCENT) ? "  ACC" : "", (hs->flags & SF_SLIDE) ? "  SLIDE" : "", poly(t) ? "" : "  MONO");
    } else sprintf(info, "%s  STEP %02d", nn, ui.step[ph] + 1);
    draw_info(info);
    draw_footer2("A note/del  A+pad move  B+L/R length  B+U/D vel  Y accent/slide  X step menu",
                 "L2/R2 octave  L1/R1 track  START play  SEL+L2/R2 undo/redo  hold SELECT: help");
}

static void draw_drums(void)
{
    int ph = CP();
    track_t *t = PT(ph);
    const int x0 = 72, cw = 35, y0 = 72, rh = 21;
    int len = (int)trk_len(t), page = ui.step[ph] / 16, pos = ph_api(ph)->position(ph_k(ph));
    rgb_t tc = tr_col(ui.k);
    draw_steps_bar(ph, x0, cw, 56);
    for (int l = 0; l < DRUM_LANES; l++) {
        int y = y0 + l * rh;
        fill(0, y, x0 - 2, rh - 1, l == ui.lane[ph] ? mix(C_GRID2, tc, 60) : C_GRID2);
        if ((uint32_t)t->p[P_E0] >= DRUM_CHOP && (uint32_t)t->p[P_E0] < DRUM_MEL) {   /* a CHOP kit: the lanes are slices */
            char sl[12];
            sprintf(sl, "slice %d", l + 1);
            text_at(4, y + 3, sl, l == ui.lane[ph] ? C_TXT : C_DIM, 0);
        } else
            text_at(4, y + 3, LANE_SHORT[l], l == ui.lane[ph] ? C_TXT : C_DIM, 0);
        for (int i = 0; i < 16; i++) {
            int s = page * 16 + i, x = x0 + i * cw;
            if (s >= len) { fill(x + 1, y, cw - 2, rh - 1, C_BG); continue; }
            const dstep_t *d = &t->dstep[s];
            rgb_t bg = (i / 4) % 2 ? C_GRID : mix(C_GRID, C_GRID2, 128);
            if (s == pos) bg = mix(bg, C_PLAY, 60);
            fill(x + 1, y, cw - 2, rh - 1, bg);
            if (dstep_has(d, (uint32_t)l)) {
                int lv = (int)dstep_lvl(d, (uint32_t)l), rat = (int)dstep_rat(d, (uint32_t)l);
                static const int SHADE[4] = {200, 70, 130, 256};
                rgb_t c = mix(C_GRID, tc, SHADE[lv]);
                if (lv == LV_HARD) c = mix(tc, C_TXT, 90);
                if (rat) {
                    int sw = (cw - 6) / (rat + 1);
                    for (int q = 0; q <= rat; q++) fill(x + 3 + q * sw, y + 3, sw - 2, rh - 7, c);
                } else fill(x + 3, y + 3, cw - 6, rh - 7, c);
            }
        }
    }
    frame2(x0 + (ui.step[ph] % 16) * cw, y0 + ui.lane[ph] * rh - 1, cw, rh + 1, C_CUR);
    char info[120];
    const dstep_t *d = &t->dstep[ui.step[ph]];
    int ln = ui.lane[ph];
    if (dstep_has(d, (uint32_t)ln))
        sprintf(info, "STEP %02d  %s  %s  x%d", ui.step[ph] + 1, LANE_NAME[ln], LVL_N[dstep_lvl(d, (uint32_t)ln)], (int)dstep_rat(d, (uint32_t)ln) + 1);
    else sprintf(info, "STEP %02d  %s", ui.step[ph] + 1, LANE_NAME[ln]);
    draw_info(info);
    draw_footer2("A hit  A+L/R paint  Y level  B+U/D level  B+L/R ratchet  X step menu",
                 "L2/R2 page  L1/R1 track  START play  SEL+L2/R2 undo/redo  hold SELECT: help");
}

/* a knob as on the FM-1 and MONOLITH: ticks on a 270-degree arc, the lit ones up to the value */
static void knob(int cx, int cy, int r, int v, int lo, int hi, rgb_t on)
{
    const int n = 21;
    int p = hi > lo ? (iclamp(v, lo, hi) - lo) * (n - 1) / (hi - lo) : 0;
    for (int i = 0; i < n; i++) {
        float a = (135.0f + 270.0f * i / (n - 1)) * 3.14159265f / 180.0f;
        int x = cx + (int)lrintf(cosf(a) * r), y = cy + (int)lrintf(sinf(a) * r), sz = i <= p ? 4 : 3;
        fill(x - sz / 2, y - sz / 2, sz, sz, i <= p ? on : C_GHOST);
    }
    float a = (135.0f + 270.0f * p / (n - 1)) * 3.14159265f / 180.0f;
    fill(cx + (int)lrintf(cosf(a) * (r - 8)) - 2, cy + (int)lrintf(sinf(a) * (r - 8)) - 2, 5, 5, C_TXT);
}
/* a loop as a ring of dots: the steps with a note are bigger, the one playing is marked */
static void ring(int cx, int cy, int r, int n, int pos, rgb_t c, int (*has)(int, int), int which, float glow)
{
    for (int i = 0; i < n; i++) {
        float a = (-90.0f + 360.0f * i / n) * 3.14159265f / 180.0f;
        int x = cx + (int)lrintf(cosf(a) * r), y = cy + (int)lrintf(sinf(a) * r), on = has(which, i);
        if (i == pos) {
            int sz = 9 + (int)(4 * (glow > 1 ? 1 : glow));
            fill(x - sz / 2 - 1, y - sz / 2 - 1, sz + 2, sz + 2, C_TXT);
            fill(x - sz / 2 + 1, y - sz / 2 + 1, sz - 2, sz - 2, on ? c : C_BG);
        } else if (on) fill(x - 4, y - 3, 9, 7, c);
        else fill(x - 1, y - 1, 3, 3, mix(C_GRID2, C_TXT, 50));
    }
}
static int amb_bell_has(int l, int i) { return ab_loop_note(l, i) >= 0; }
static int amb_drum_has(int d, int i) { return (ab_drum_pat(d) >> i) & 1u; }
static void draw_amb(void)                               /* the garden, as AMB-1's own screen */
{
    static const rgb_t LAYER[4] = {{48, 128, 66}, {34, 92, 178}, {146, 106, 26}, {26, 34, 24}};
    char s[64], cn[24];
    int root = ab_get(ab_param_id(AB_ROOT)), pg = ui.amb_page;
    /* the title: the piece in a dark pill, the key, the state, the tempo */
    sprintf(s, "%s", ab_piece_name(ab_piece_cur()));
    int pw = text_w(s, 0) + 14;
    fill(10, 56, pw, 20, C_HDRBTN);
    text_at(17, 58, s, C_HDRTXT, 0);
    sprintf(s, "%s %s", ab_note_name(root), ab_mode_name(ab_get(ab_param_id(AB_MODE))));
    text_at(pw + 20, 58, s, C_TXT, 0);
    const char *st = ab_frozen() ? "FROZEN" : ab_playing() ? "GROWING" : "RESTING";
    text_r(SW - 64, 58, st, ab_frozen() ? C_PLAY : ab_playing() ? C_GREEN : C_DIM, 0);
    fill(SW - 54, 62, 8, 8, ab_playing() ? C_GREEN : C_GRID2);
    sprintf(s, "%d", g_get(G_BPM));
    text_r(SW - 12, 58, s, C_TXT, 0);
    /* the layers: their level (the setting), lit by what they play now */
    static const char *const LN[4] = {"PAD", "BEL", "BAS", "PUL"};
    float act[4] = {ab_pad_level(), 0, ab_bass_level(), 0};
    for (int l = 0; l < ab_nloops(); l++) act[1] = fmaxf(act[1], ab_loop_glow(l));
    for (int d = 0; d < ab_ndrums(); d++) act[3] = fmaxf(act[3], ab_drum_glow(d));
    for (int i = 0; i < 4; i++) {
        int x = 18 + i * 26, y0 = 90, h = 210, lv = ab_get(i), lh = h * lv / 100;
        fill(x, y0, 16, h, C_GHOST);
        fill(x, y0 + h - lh, 16, lh, mix(C_BG, LAYER[i], 150));
        int ah = (int)(lh * fminf(act[i], 1.0f));
        fill(x + 4, y0 + h - ah, 8, ah, LAYER[i]);
        text_at(x - 2, y0 + h + 6, LN[i], C_DIM, 0);
    }
    /* the garden: the bell loops as rings round the chord */
    const int gx = 300, gy = 196;
    for (int l = 0; l < ab_nloops(); l++)
        ring(gx, gy, 52 + l * 24, ab_loop_len(l), ab_loop_pos(l), mix(C_BG, LAYER[1], 120 + 34 * l), amb_bell_has, l, ab_loop_glow(l));
    ab_chord_name(cn);
    int big = strlen(cn) <= 5;
    text_c(gx, gy - (big ? 12 : 8), cn, ab_frozen() ? C_PLAY : C_TXT, big);
    int dw = 50, dd = (int)(dw * fminf(ab_drift(), 1.0f));
    fill(gx - dw / 2, gy + 16, dw, 3, C_GHOST);
    fill(gx - dw / 2, gy + 16, dd, 3, C_DIM);
    /* the pulse: small rings on the right */
    static const char *const DN[3] = {"thump", "hat", "open"};
    for (int d = 0; d < ab_ndrums() && d < 3; d++) {
        int cy = 104 + d * 76;
        ring(SW - 50, cy, 26, ab_drum_n(d), ab_drum_pos(d), LAYER[3], amb_drum_has, d, ab_drum_glow(d));
        text_r(SW - 84, cy - 8, DN[d], C_DIM, 0);
    }
    /* the page: its name, its dots, then its knobs (or the scale) */
    int ly = 322;
    fill(10, ly, SW - 20, 2, C_GRID2);
    text_r(SW - 18 - AMB_NPAGE * 9, ly + 6, AMB_PAGE[pg], C_PLAY, 0);
    for (int i = 0; i < AMB_NPAGE; i++) fill(SW - 14 - (AMB_NPAGE - i) * 9, ly + 12, 5, 5, i == pg ? C_PLAY : C_GHOST);
    if (pg == AMB_NPAGE - 1) {
        uint32_t pool = ab_pool_get();
        for (int i = 0; i < 12; i++) {
            int x = 14 + i * 51, y = 352, on = (pool >> i) & 1u, pc = (root + i) % 12;
            int blk = (pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10);
            fill(x, y, 46, 50, on ? mix(C_BG, LAYER[0], 170) : blk ? C_GRID2 : C_GHOST);
            if (i == ui.amb_cur) frame2(x - 2, y - 2, 50, 54, C_CUR);
            text_c(x + 23, y + 17, ab_note_name(pc), on ? C_TXT : C_DIM, 0);
        }
        text_at(14, 410, "A: this note in / out of the scale   U/D: the root", C_DIM, 0);
    } else
        for (int k = 0; k < 4; k++) {
            int id = AMB_KP[pg][k], v, lo, hi, x = 10 + k * 155, sel = k == ui.amb_knob;
            char t[24];
            amb_knob_get(id, &v, &lo, &hi, t);
            if (sel) fill(x, ly + 26, 150, 90, C_PANEL);
            text_c(x + 75, ly + 30, AMB_KN[pg][k], sel ? C_TXT : C_DIM, 0);
            knob(x + 40, ly + 72, 22, v, lo, hi, pg >= 1 && pg <= 4 ? LAYER[pg - 1] : C_GREEN);
            text_c(x + 104, ly + 64, t, C_TXT, 0);
        }
    draw_footer2(pg == AMB_NPAGE - 1 ? "L/R note  A in/out  U/D root  L2/R2 page  Y next chord  X freeze"
                                     : "L/R knob  U/D turn (A held: x10)  L2/R2 page  Y next chord  X freeze",
                 "B x2 regrow  START play (it grows)  L1/R1 track  SOUND: every setting");
}

static void draw_menu(void)
{
    const int x = 120, y = 60, w = 400, rh = 22, vis = 15;
    char lab[64], val[32], ttl[64], l[8];
    if (ui.menu_row < ui.menu_top) ui.menu_top = ui.menu_row;
    if (ui.menu_row >= ui.menu_top + vis) ui.menu_top = ui.menu_row - vis + 1;
    int h = 34 + vis * rh + 8;
    rgb_t tc = tr_col(ui.k);
    fill(x - 2, y - 2, w + 4, h + 4, tc);
    fill(x, y, w, h, C_PANEL);
    tr_label(l, ui.k);
    sprintf(ttl, "%s  STEP %d", l, ui.step[CP()] + 1);
    text_at(x + 10, y + 8, ttl, tc, 0);
    text_r(x + w - 10, y + 8, "B close", C_DIM, 0);
    for (int i = 0; i < vis && ui.menu_top + i < menu_n; i++) {
        int r = ui.menu_top + i, yy = y + 34 + i * rh;
        menu_label_value(menu_rows[r], lab, val);
        if (r == ui.menu_row) fill(x + 4, yy - 2, w - 8, rh, C_GRID2);
        if (menu_rows[r] == A_COPY_STEP || (r == menu_first_lock() && r)) fill(x + 8, yy - 4, w - 16, 1, C_GRID2);
        text_at(x + 12, yy, lab, r == ui.menu_row ? C_TXT : C_DIM, 0);
        rgb_t vc = !strcmp(val, "--") || !strcmp(val, "-") ? C_GRID2 : menu_rows[r] < M_VEL ? C_RED : M_ACT(menu_rows[r]) ? C_GREEN : C_TXT;
        text_r(x + w - 14, yy, val, vc, 0);
    }
}

static int list_y0 = 60, list_vis = 16;          /* (the CHOP view takes the top of SOUND) */
static void draw_list(int n, int *row, int *top, void (*get)(int, char *, char *, int *, int *, int *), rgb_t tc)
{
    const int y0 = list_y0, rh = 22, vis = list_vis;
    *row = iclamp(*row, 0, n - 1);
    if (*row < *top) *top = *row;
    if (*row >= *top + vis) *top = *row - vis + 1;
    char lab[64], val[40];
    for (int i = 0; i < vis && *top + i < n; i++) {
        int r = *top + i, y = y0 + i * rh, v = 0, lo = 0, hi = 0;
        get(r, lab, val, &v, &lo, &hi);
        if (r == *row) fill(4, y - 2, SW - 8, rh, C_GRID2);
        text_at(14, y, lab, r == *row ? C_TXT : C_DIM, 0);
#ifdef SB_LCD
        if (hi > lo) meter(230, y + 1, 222, 14, v, lo, hi, tc);
        if (0) {
#else
        if (hi > lo) {
#endif
            int bw = 220, bx = 230;
            fill(bx, y + 5, bw, 6, C_GRID);
            int z = lo < 0 ? bx + bw * (0 - lo) / (hi - lo) : bx;
            int p = bx + bw * (iclamp(v, lo, hi) - lo) / (hi - lo);
            fill(p < z ? p : z, y + 5, abs(p - z) + 1, 6, tc);
        }
        text_r(SW - 16, y, val, r == *row ? tc : C_TXT, 0);
    }
    if (n > vis) fill(SW - 5, y0 + (vis * rh - 2) * *top / n, 3, (vis * rh - 2) * vis / n, C_GRID2);
}
static const prow_t *snd_rows;
static int snd_ph;
static void snd_get(int r, char *lab, char *val, int *v, int *lo, int *hi)
{
    const prow_t *pr = &snd_rows[r];
    row_label(lab, snd_ph, pr);
    row_value(val, snd_ph, pr);
    if (pr->id >= 0 || pr->id <= -100) {
        const param_desc_t *d = row_desc(snd_ph, pr->id);
        if (d->max > d->min && d->fmt != F_ENUM && !(d->fmt == F_INT && d->names)) { *v = row_get(snd_ph, pr->id); *lo = d->min; *hi = d->max; }
    }
}
static void amb_get(int r, char *lab, char *val, int *v, int *lo, int *hi)
{
    int id = amb_rows[r];
    amb_row_text(id, lab, val);
    if (id >= 0 && id != ab_param_id(AB_ROOT)) { *v = ab_get(id); *lo = ab_param_lo(id); *hi = ab_param_hi(id); }
}
static void draw_sound(void)
{
    int ph = CP();
    rgb_t tc = tr_col(ui.k);
    if (ph == PH_AMB) {
        amb_rows_build();
        draw_list(amb_nrows, &ui.snd_row[ph], &ui.snd_top[ph], amb_get, tc);
        draw_footer2("U/D select  L/R value  B+L/R x8  A+U/D coarse",
                     "PIECE loads a whole recipe  MODE sets the notes  L1/R1 track");
        return;
    }
    snd_ph = ph;
    int n = rows_of(ph, &snd_rows);
    {   /* SLICE: the CHOP view, the material cut into its slices, the ones playing lit */
        static uint8_t pk[300];
        uint16_t st[32];
        int ns = 0;
        uint32_t pl = 0;
        int sv = ph_api(ph)->slice_view(ph_k(ph), pk, 300, st, &ns, &pl);
        if (sv) {
            const int x0 = 20, y0 = 60, w = 600, h = 74, mid = y0 + h / 2;
            fill(x0 - 10, y0 - 4, w + 20, h + 40, C_PANEL);
            for (int j = 0; j < ns; j++) {
                int a = x0 + st[j] * w / 1024, b = x0 + (j + 1 < ns ? st[j + 1] : 1024) * w / 1024;
                fill(a, y0, b - a, h, (pl >> j) & 1u ? mix(C_PANEL, C_PLAY, 110) : j & 1 ? mix(C_PANEL, C_GRID2, 70) : C_PANEL);
            }
            for (int i = 0; i < 300; i++) {
                int hh = pk[i] * (h / 2 - 3) / 255;
                fill(x0 + i * 2, mid - hh, 2, 2 * hh + 1, C_TXT);
            }
            int lastx = -99;
            for (int j = 0; j < ns; j++) {
                int a = x0 + st[j] * w / 1024;
                int selm = ui.chop_edit && j == iclamp(ui.chop_sel, 0, ns - 1);
                fill(a - (selm ? 1 : 0), y0 - 2, selm ? 4 : 2, h + 4, selm ? C_TXT : tc);
                if (selm) { fill(a - 5, y0 - 6, 11, 5, C_TXT); fill(a - 5, y0 + h + 1, 11, 5, C_TXT); }
                if (a - lastx >= 16) { char nb[4]; sprintf(nb, "%d", j + 1); text_at(a + 3, y0 + h + 2, nb, (pl >> j) & 1u ? C_PLAY : C_DIM, 0); lastx = a; }
            }
            char nm0[8], nm1[8], info[96];
            int base = 60 + PT(ph)->p[P_ROOT] - (ph_type(ph) == TT_SYN ? PT(ph)->p[P_E2] : 0);
            note_name(nm0, base);
            note_name(nm1, base + ns - 1);
            int u = sv - 2;
            const char *who = u >= 0 && chop_user[u] ? "by hand" : u >= 0 ? "found" : "BREAK";
            if (ph_type(ph) == TT_DRM) snprintf(info, sizeof info, "%d slices (%s): lane n = slice n", ns, who);
            else snprintf(info, sizeof info, "%d slices (%s): keys %s to %s", ns, who, nm0, nm1);
            text_at(x0, y0 + h + 19, ui.chop_edit ? "CHOP EDIT" : u >= 0 ? "Y: edit the slices" : "", ui.chop_edit ? C_PLAY : C_DIM, 0);
            text_r(x0 + w, y0 + h + 19, info, C_TXT, 0);
            list_y0 = 178;
            list_vis = 11;
        }
    }
    draw_list(n, &ui.snd_row[ph], &ui.snd_top[ph], snd_get, tc);
    list_y0 = 60;
    list_vis = 16;
    if (ui.chop_edit)
        draw_footer2("L/R pick a slice  A hear  A+L/R move its start (B too: x10)  X split  B remove",
                     "L2 x2 back to the onsets found  Y or U/D: done");
    else
        draw_footer2("U/D select  L/R value  B+L/R x8  A+U/D coarse  L2/R2 section  X hear",
                     "L1/R1 track  SEL+L2/R2 undo/redo  hold SELECT: help");
}

static void draw_mix(void)
{
    if (ui.mix_global) {
        fill(4, 54, SW - 8, 400, C_PANEL);
        text_at(12, 60, "GLOBAL", C_PLAY, 0);
        char lab[48], val[32];
        for (int i = 0; i < NGL_ROWS; i++) {
            int y = 84 + i * 24;
            const prow_t *r = &GL_ROWS[i];
            if (ui.gl_row == i) fill(8, y - 3, SW - 16, 22, C_GRID2);
            snprintf(lab, sizeof lab, "%s %s", r->sec, row_desc(trp[0], r->id)->label);
            fmt_param(val, row_desc(trp[0], r->id), row_get(trp[0], r->id));
            text_at(16, y, lab, C_DIM, 0);
            text_r(SW - 16, y, val, C_TXT, 0);
        }
        draw_footer2("U/D select  L/R or A+U/D change", "R2 back to the tracks  SEL+L2/R2 undo/redo");
        return;
    }
    const int x0 = 96, cw = 77, y0 = 76, rh = 24, vis = 15;
    if (ui.mix_row < ui.mix_top) ui.mix_top = ui.mix_row;
    if (ui.mix_row >= ui.mix_top + vis) ui.mix_top = ui.mix_row - vis + 1;
    for (int c = 0; c < MC_N; c++) text_c(x0 + c * cw + cw / 2, 56, MC_NAME[c], C_DIM, 0);
    for (int j = 0; j < vis && ui.mix_top + j < ntr; j++) {
        int i = ui.mix_top + j, ph = trp[i], y = y0 + j * rh;
        char l[8], nm[40], v[32];
        tr_label(l, i);
        tr_sound_name(nm, ph, 6);
        fill(2, y - 2, x0 - 6, rh - 2, i == ui.k ? mix(C_PANEL, tr_col(i), 60) : C_PANEL);
        text_at(6, y, l, tr_col(i), 0);
        text_at(6 + text_w(l, 0) + 4, y, nm, C_DIM, 0);
        for (int c = 0; c < MC_N; c++) {
            int x = x0 + c * cw;
            int val = mix_cell_get(ph, c, v);
            int sel = ui.mix_row == i && ui.mix_col == c;
            fill(x + 1, y - 2, cw - 2, rh - 2, sel ? C_GRID2 : C_PANEL);
#ifdef SB_LCD
            if (c == MC_LVL && strcmp(v, "-")) meter(x + 4, y + rh - 9, cw - 6, 5, iclamp(val, 0, 127), 0, 127, tr_col(i));
#else
            if (c == MC_LVL && strcmp(v, "-")) fill(x + 3, y + rh - 7, (cw - 6) * iclamp(val, 0, 127) / 127, 2, tr_col(i));
#endif
            rgb_t tcol = (c == MC_MUTE && val) ? C_RED : (c == MC_SOLO && val) ? C_PLAY : C_TXT;
            text_c(x + cw / 2, y, v, strcmp(v, "-") ? tcol : C_GRID2, 0);
        }
    }
    draw_footer2("pad select  hold A + U/D change (A+L/R x8)  A on MUTE / SOLO toggles",
                 "R2 global: tempo, swing, delay, reverb, master  L1/R1 track");
}

static void draw_tracks_screen(void)
{
    text_at(12, 56, "TRACKS", C_PLAY, 0);
    char s[96], l[8], nm[40];
    int nsyn = 0, ndrm = 0;
    for (int i = 0; i < ntr; i++) { if (ph_type(trp[i]) == TT_SYN) nsyn++; else if (ph_type(trp[i]) == TT_DRM) ndrm++; }
    sprintf(s, "%d / 16   synths %d/12  drums %d/4  AMB-1 %d/1", ntr, nsyn, ndrm, amb_active);
    text_r(SW - 12, 56, s, C_DIM, 0);
    const int vis = 15, rh = 24;
    int nrows = ntr + 4, top = ui.tr_row - vis + 1;
    if (top < 0) top = 0;
    for (int j = 0; j < vis && top + j < nrows; j++) {
        int r = top + j, y = 80 + j * rh;
        if (r == ui.tr_row) fill(6, y - 3, SW - 12, rh - 2, C_GRID2);
        if (r < ntr) {
            int ph = trp[r];
            tr_label(l, r);
            tr_sound_name(nm, ph, 20);
            static const char *const TN[3] = {"SYNTH", "DRUMS", "AMB-1"};
#ifdef SB_LCD
            {
                const char *const *ic = ph_type(ph) == TT_SYN ? ICON_SYN : ph_type(ph) == TT_DRM ? ICON_DRM : ICON_AMB;
                icon(14, y - 1, ic, 9, 2, tr_col(r));
            }
            text_at(48, y, l, tr_col(r), 0);
            text_at(92, y, TN[ph_type(ph)], C_DIM, 0);
            text_at(156, y, nm, C_TXT, 0);
            if (r == ui.k) text_at(346, y, "<", C_PLAY, 0);
#else
            text_at(16, y, l, tr_col(r), 0);
            text_at(70, y, TN[ph_type(ph)], C_DIM, 0);
            text_at(140, y, nm, C_TXT, 0);
            if (r == ui.k) text_at(330, y, "<", C_PLAY, 0);
#endif
            if (r == ui.tr_row) text_r(SW - 16, y, "A open  X remove  Y+U/D move", C_DIM, 0);
        } else {
            static const char *const AN[4] = {"+ ADD SYNTH TRACK", "+ ADD DRUM TRACK", "+ ADD AMB-1 (generative ambient)", "+ ADD MIDI TRACK (to a USB synth)"};
            text_at(16, y, AN[r - ntr], C_GREEN, 0);
        }
    }
    draw_footer2("A add (on the + rows) or open  X x2 remove  Y + U/D move the track",
                 "16 tracks at most: 12 synths, 4 drum tracks, 1 AMB-1");
}

static void draw_pattern(void)
{
    text_at(12, 58, "PATTERNS", C_PLAY, 0);
    for (int i = 0; i < NPAT; i++) {
        int r = i / 4, c = i % 4, x = 12 + c * 154, y = 80 + r * 96, w = 146, h = 86;
        int sel = ui.pat_row == r && ui.pat_col == c;
        rgb_t bg = i == pat_cur ? mix(C_PANEL, C_GREEN, 70) : C_PANEL;
        if (pat_queue == i && (now_ms / 200) % 2) bg = mix(C_PANEL, C_PLAY, 120);
        fill(x, y, w, h, bg);
        if (sel) { frame2(x - 2, y - 2, w + 4, h + 4, C_CUR); }
        char s[4] = {(char)('A' + i), 0};
        text_at(x + 10, y + 8, s, i == pat_cur ? C_GREEN : C_TXT, 1);
        text_at(x + 10, y + 60, pat_is_empty(i) ? "empty" : "", C_DIM, 0);
        if (i == pat_cur) text_r(x + w - 8, y + 10, playing() ? "PLAYING" : "ACTIVE", C_GREEN, 0);
        if (pat_queue == i) text_r(x + w - 8, y + 30, "NEXT", C_PLAY, 0);
    }
    text_at(12, 286, "CHAIN", C_PLAY, 0);
    text_at(70, 286, chain_on ? "ON" : "OFF", chain_on ? C_GREEN : C_DIM, 0);
    for (int i = 0; i < NCHAIN; i++) {
        int x = 12 + i * 38, y = 308, sel = ui.pat_row == 2 && ui.pat_col == i;
        fill(x, y, 34, 34, chain_on && chain_pos == i ? mix(C_PANEL, C_GREEN, 90) : C_PANEL);
        if (sel) frame(x - 1, y - 1, 36, 36, C_CUR);
        char s[4] = {chain[i] >= 0 ? (char)('A' + chain[i]) : '-', 0};
        text_c(x + 17, y + 6, s, chain[i] >= 0 ? C_TXT : C_GRID2, 1);
    }
    text_at(12, 360, "A play/queue pattern   Y copy   X paste", C_DIM, 0);
    text_at(12, 380, "chain: hold A + pad set   Y chain on/off", C_DIM, 0);
    text_at(12, 400, "SELECT + L1/R1: previous / next pattern anywhere", C_DIM, 0);
    draw_footer2("A play / queue  Y copy  X x2 paste    chain: A + pad set, Y on/off",
                 "they switch on the next bar  SEL+L1/R1 prev/next pattern anywhere");
}

static void draw_file(void)
{
    text_at(12, 56, "PROJECTS", C_PLAY, 0);
    for (int i = 0; i < FR_N; i++) {
        int y = 76 + i * 19;
        if (ui.file_row == i) fill(8, y - 2, 404, 18, C_GRID2);
        char s[160];
        if (i < NPROJ) {
            sprintf(s, "PROJECT %d", i + 1);
            text_at(16, y, s, C_TXT, 0);
            text_at(150, y, proj_exists(i) ? "saved" : "empty", proj_exists(i) ? C_GREEN : C_DIM, 0);
            if (ui.file_row == i) text_at(250, y, "A save  X load", C_DIM, 0);
        } else if (i == FR_NEW) text_at(16, y, "NEW PROJECT", C_TXT, 0);
        else if (i < FR_USR + 4) {
            int k = i - FR_USR;
            sprintf(s, "SAMPLE USR%d", k + 1);
            text_at(16, y, s, C_TXT, 0);
            snprintf(s, 30, "%s", slot_name[k][0] ? slot_name[k] : "empty");
            text_at(128, y, s, slot_name[k][0] ? C_GREEN : C_DIM, 0);
            if (ui.file_row == i) text_r(406, y, slot_name[k][0] ? "A pick  X empty" : "A pick", C_DIM, 0);
        } else if (i == FR_BTN) text_at(16, y, "BUTTON SETUP (A, B, X, Y)", C_TXT, 0);
        else if (i == FR_INPUT) text_at(16, y, "INPUT TEST (press anything)", C_DIM, 0);
        else if (i == FR_THEME) {
            text_at(16, y, "THEME", C_TXT, 0);
            text_at(128, y, THEME_NAME[ui_theme], C_PLAY, 0);
            if (ui.file_row == i) text_r(406, y, "< L/R >", C_DIM, 0);
        }
        else if (i == FR_GAME) { text_at(16, y, "PLAY BEAT & BARDS", C_PLAY, 0); text_at(176, y, "four bards, a journey, a song", C_DIM, 0); }
        else text_at(16, y, "QUIT  (or SELECT + START)", C_TXT, 0);
    }
    fill(420, 56, 214, 380, C_PANEL);
    text_at(428, 62, "INPUT", C_PLAY, 0);
    for (int b = 0; b < B_N; b++) {
        int y = 84 + b * 19;
        text_at(428, y, BTN_NAME[b], held(b) ? C_PLAY : C_DIM, 0);
        if (held(b)) fill(520, y + 4, 10, 10, C_PLAY);
    }
    text_at(428, 356, "raw:", C_DIM, 0);
    text_at(428, 374, last_raw, C_TXT, 0);
    char v[64];
    sprintf(v, "SEGMENT %s", APP_VERSION);
    text_at(428, 410, v, C_DIM, 0);
    if (ui.browse) {                              /* the samples/ browser */
        const int x = 60, y = 70, w = 520, h = 360, vis = 14;
        fill(x - 2, y - 2, w + 4, h + 4, C_TXT);
        fill(x, y, w, h, C_BG);
        char t[64];
        sprintf(t, "SAMPLES  >  USR%d", ui.browse_slot + 1);
        text_at(x + 12, y + 8, t, C_PLAY, 0);
        text_r(x + w - 12, y + 8, "A load  B close", C_DIM, 0);
        if (!ui.browse_n) {
            text_at(x + 12, y + 50, "No .wav here yet. On the SD card, put them in", C_TXT, 0);
            text_at(x + 12, y + 70, "ports/segment/samples/", C_GREEN, 0);
            text_at(x + 12, y + 100, "One .wav: an instrument (its pitch on C4).", C_DIM, 0);
            text_at(x + 12, y + 120, "A folder of .wav: a kit, one per key from C2.", C_DIM, 0);
        }
        if (ui.browse_row < ui.browse_top) ui.browse_top = ui.browse_row;
        if (ui.browse_row >= ui.browse_top + vis) ui.browse_top = ui.browse_row - vis + 1;
        for (int i = 0; i < vis && ui.browse_top + i < ui.browse_n; i++) {
            int r = ui.browse_top + i, yy = y + 36 + i * 22;
            const char *n = bnames[r];
            int dir = n[strlen(n) - 1] == '/';
            if (r == ui.browse_row) fill(x + 6, yy - 3, w - 12, 21, C_GRID2);
            char nm[64];
            snprintf(nm, sizeof nm, "%.56s", n);
            text_at(x + 14, yy, dir ? "KIT" : "WAV", dir ? C_PLAY : C_DIM, 0);
            text_at(x + 52, yy, nm, r == ui.browse_row ? C_TXT : C_DIM, 0);
            if (!strcmp(n, slot_name[ui.browse_slot])) text_r(x + w - 14, yy, "loaded", C_GREEN, 0);
        }
    }
    if (ui.bsetup) {                              /* BUTTON SETUP: which button where */
        const int x = 120, y = 110, w = 400, h = 250, cx = x + w / 2, cy = y + 150;
        fill(x - 2, y - 2, w + 4, h + 4, C_TXT);
        fill(x, y, w, h, C_BG);
        int st = ui.bsetup - 1;
        char t[80];
        text_at(x + 12, y + 8, "BUTTON SETUP", C_PLAY, 0);
        sprintf(t, "Press the %s face button (%c)", BS_WHERE[st], BTN_NAME[BS_BTN[st]][0] - 32);
        text_c(cx, y + 40, t, C_TXT, 0);
        static const int DX[4] = {50, 0, 0, -50}, DY[4] = {0, 46, -46, 0};
        for (int i = 0; i < 4; i++) {
            rgb_t c = i == st ? C_PLAY : i < st ? C_GREEN : C_GHOST;
            fill(cx + DX[i] - 16, cy + DY[i] - 16, 32, 32, c);
            char l[4] = {(char)(BTN_NAME[BS_BTN[i]][0] - 32), 0};
            text_c(cx + DX[i], cy + DY[i] - 8, l, i <= st ? C_BG : C_DIM, 0);
        }
        text_c(cx, y + h - 22, "START: cancel", C_DIM, 0);
    }
    draw_footer2(ui.browse ? "U/D choose  A load into the slot  B close" : "A save/pick  X load/empty (twice to confirm)  BUTTON SETUP",
                 "GPL-3.0  SLOOP isod89, Felucca L.Kuroshita, AMB-1 C.Vestal");
}

static void draw_live(void)
{
    int ph = CP();
    rgb_t tc = tr_col(ui.k);
    char s[96], l[8];
    tr_label(l, ui.k);
    if (ph >= NPHYS) {
        text_c(SW / 2, 200, "AMB-1 plays itself: see SEQ", C_DIM, 0);
        draw_footer2("L1/R1 another track", "");
        return;
    }
    track_t *t = PT(ph);
    int drm = ph_type(ph) == TT_DRM, pos = ph_api(ph)->position(ph_k(ph));
    sprintf(s, "LIVE  %s  %s", l, drm ? "drums" : "notes of the scale");
    text_at(12, 58, s, tc, 0);
    if (!drm) { sprintf(s, "OCTAVE %+d", ui.live_oct); text_at(300, 58, s, C_TXT, 0); }
    fill(520, 54, 110, 24, ui.live_rec ? C_RED : C_PANEL);
    text_c(575, 58, ui.live_rec ? "REC" : "rec off", ui.live_rec ? C_BG : C_DIM, 0);
    static const char *const DN[7] = {"kick", "snare", "clap", "hat", "open", "rim", "tom"};
    char nm[7][12];
    for (int i = 0; i < 7; i++) { if (drm) strcpy(nm[i], DN[i]); else note_name(nm[i], live_degree_note(t, i)); }
    if (midi_on && !drm) {                       /* a MIDI keyboard: a piano, the keys held lit */
        static int base[NPHYS];
        int lo = 128, hi = -1;
        for (int n = 0; n < 128; n++) if (midi_held[n] && midi_ph[n] == ph) { lo = n < lo ? n : lo; hi = n > hi ? n : hi; }
        if (!base[ph]) base[ph] = 48;
        if (hi >= 0 && (lo < base[ph] || hi >= base[ph] + 36)) base[ph] = iclamp((lo / 12) * 12 - (hi - lo > 24 ? 0 : 12), 0, 92);
        const int x0 = 12, y0 = 96, ww = 29, wh = 150, bw = 18, bh = 94;
        static const int WH[7] = {0, 2, 4, 5, 7, 9, 11};
        for (int w = 0; w < 21; w++) {
            int n = base[ph] + (w / 7) * 12 + WH[w % 7], on = n < 128 && midi_held[n] && midi_ph[n] == ph;
            fill(x0 + w * ww, y0, ww - 2, wh, on ? tc : C_PANEL);
            if (w % 7 == 0) { char nn[8]; note_name(nn, n); text_c(x0 + w * ww + ww / 2 - 1, y0 + wh - 22, nn, on ? C_BG : C_DIM, 0); }
        }
        for (int w = 0; w < 21; w++) {
            int pc = WH[w % 7];
            if (pc == 4 || pc == 11) continue;
            int n = base[ph] + (w / 7) * 12 + pc + 1, on = n < 128 && midi_held[n] && midi_ph[n] == ph;
            fill(x0 + w * ww + ww - bw / 2 - 1, y0, bw, bh, on ? mix(tc, C_TXT, 90) : C_TXT);
        }
        char held_s[96] = "";
        int nh = 0;
        for (int n = 0; n < 128 && nh < 8; n++)
            if (midi_held[n] && midi_ph[n] == ph) { char nn[8]; note_name(nn, n); strcat(held_s, nn); strcat(held_s, " "); nh++; }
        snprintf(s, sizeof s, "MIDI  %.30s", midi_name);
        text_at(12, 264, s, C_GREEN, 0);
        text_r(SW - 12, 264, nh ? held_s : "play the keys", nh ? C_TXT : C_DIM, 0);
    } else if (midi_on && drm) {                 /* the pads: the lanes, lit as they are hit */
        for (int l = 0; l < 16; l++) {
            int x = 12 + (l % 8) * 77, y = 100 + (l / 8) * 78, on = midi_lane_t[l] && (Sint32)(now_ms - midi_lane_t[l]) < 160;
            fill(x, y, 72, 70, on ? tc : C_PANEL);
            frame(x, y, 72, 70, C_GRID2);
            char ln[12];
            sprintf(ln, "%d", l + 1);
            text_at(x + 4, y + 3, ln, on ? C_BG : C_DIM, 0);
            text_c(x + 36, y + 30, LANE_SHORT[l], on ? C_BG : C_TXT, 0);
        }
        snprintf(s, sizeof s, "MIDI  %.30s  (notes C2.. = lanes 1..16)", midi_name);
        text_at(12, 264, s, C_GREEN, 0);
    }
    /* the d-pad (LEFT UP RIGHT DOWN = 1 2 3 4) and the face buttons (Y X A = 5 6 7, B = REC) */
    const int cx = 170, cy = 210, q = 52;
    struct { int b, x, y; } P[8] = {{B_LEFT, cx - q, cy}, {B_UP, cx, cy - q}, {B_RIGHT, cx + q, cy}, {B_DOWN, cx, cy + q},
                                    {B_Y, 470 - q, cy}, {B_X, 470, cy - q}, {B_A, 470 + q, cy}, {B_B, 470, cy + q}};
    for (int k = 0; k < 8 && !midi_on; k++) {
        int x = P[k].x - 24, y = P[k].y - 22, on = held(P[k].b);
        rgb_t bg = k == 7 ? (ui.live_rec ? C_RED : C_GRID2) : on ? tc : mix(C_PANEL, tc, 60);
        fill(x, y, 48, 44, bg);
        if (k < 7) { char d[4]; sprintf(d, "%d", k + 1); text_at(x + 3, y + 1, d, on ? C_BG : C_DIM, 0); }
        text_c(P[k].x, y + 15, k == 7 ? "REC" : nm[k], on ? C_BG : C_TXT, 0);
    }
    if (!midi_on) {
        fill(cx - 4, cy - 4, 8, 8, C_GRID2);
        text_c(cx, cy + q + 28, "d-pad", C_DIM, 0);
        text_c(470, cy + q + 28, "Y X A  (B: rec)", C_DIM, 0);
    }
    /* the pattern as it plays */
    int len = (int)trk_len(t), page = (pos >= 0 ? pos : ui.step[ph]) / 16;
    for (int i = 0; i < 16; i++) {
        int st = page * 16 + i, x = 40 + i * 35, y = 330;
        if (st >= len) break;
        int has = drm ? dstep_mask(&t->dstep[st]) != 0 : (t->step[st].time == ST_NOTE && t->step[st].n);
        rgb_t c = st == pos ? C_PLAY : has ? mix(C_PANEL, tc, 160) : C_GRID;
        if (!playing() && st == ui.step[ph]) c = C_CUR;
        fill(x, y, 31, 28, c);
    }
    draw_info(ui.live_rec ? (playing() ? "recording: notes go in as you hold them" : "step entry: each note (or chord) takes a step")
                          : "REC off: just play");

    if (drm) draw_footer2("LEFT UP RIGHT DOWN Y X A: kick snare clap hat open rim tom",
                          "B rec on/off  START play  L1/R1 track  SEL+L2/R2 undo/redo");
    else draw_footer2("LEFT UP RIGHT DOWN Y X A: the 7 notes of the scale (several: a chord)",
                      "B rec on/off  L2/R2 octave  START play  L1/R1 track  SEL+L2/R2 undo");
}
static void draw_help(void)
{
    static const char *const H[][2] = {
        {"SELECT +", ""},
        {"  LEFT / RIGHT", "change screen"},
        {"  UP / DOWN", "tempo -1 / +1"},
        {"  L1 / R1", "previous / next pattern"},
        {"  L2 / R2", "undo / redo"},
        {"  A", "mute the track"},
        {"  B", "solo the track"},
        {"  X (twice)", "clear the track"},
        {"  Y (hold)", "fill"},
        {"  START (twice)", "quit (saved)"},
        {"", ""},
        {"START", "play / stop"},
        {"L1 / R1", "previous / next track"},
        {"X (on SEQ)", "step menu: chance, A:B, copy,"},
        {"", "paste, shift, euclid, p-locks"},
    };
    int n = (int)(sizeof H / sizeof H[0]), x = 70, y = 52, w = 500, h = 22 + n * 20;
    blend_fill(0, 26, SW, SH - 26, C_BG, 200);
    fill(x - 2, y - 2, w + 4, h + 4, C_PLAY);
    fill(x, y, w, h, C_PANEL);
    for (int i = 0; i < n; i++) {
        text_at(x + 16, y + 10 + i * 20, H[i][0], i == 0 || i >= 11 ? C_PLAY : C_TXT, 0);
        text_at(x + 200, y + 10 + i * 20, H[i][1], C_DIM, 0);
    }
}

/* the start: every segment lit for a moment, as a Game & Watch powering on, then the name (any button: on) */
static void text_scaled(int x, int y, const char *s, rgb_t c, int sc)   /* the large font, sc times bigger */
{
#ifdef SB_LCD
    if (!sb_noshadow && THEME_LCD() && abs(lum(c) - lum(C_BG)) > 30) {   /* its shadow on the reflector */
        int o = sb_shoff > sc ? sb_shoff : sc;
        SDL_SetTextureColorMod(font_l, C_SHADOW.r, C_SHADOW.g, C_SHADOW.b);
        for (const char *q = s; *q; q++) {
            int g = (unsigned char)*q;
            if (g < 32 || g > 126) g = '?';
            SDL_Rect src = {(g - 32) * FONT_L_W, 0, FONT_L_W, FONT_L_H}, dst = {x + (int)(q - s) * FONT_L_W * sc + o, y + o, FONT_L_W * sc, FONT_L_H * sc};
            SDL_RenderCopy(ren, font_l, &src, &dst);
        }
    }
#endif
    SDL_SetTextureColorMod(font_l, c.r, c.g, c.b);
    for (; *s; s++, x += FONT_L_W * sc) {
        int g = (unsigned char)*s;
        if (g < 32 || g > 126) g = '?';
        SDL_Rect src = {(g - 32) * FONT_L_W, 0, FONT_L_W, FONT_L_H}, dst = {x, y, FONT_L_W * sc, FONT_L_H * sc};
        SDL_RenderCopy(ren, font_l, &src, &dst);
    }
}
#ifdef SB_LCD
static void lcd_glow(void)
{
    if (THEME_LCD()) {   /* the LCD: lighter in the middle, as lit from behind */
        static SDL_Texture *bgt;
        static int bgt_theme = -1;
        if (bgt && bgt_theme != ui_theme) { SDL_DestroyTexture(bgt); bgt = 0; }
        bgt_theme = ui_theme;
        if (!bgt) {
            static uint32_t px[160 * 120];
            for (int y = 0; y < 120; y++)
                for (int x = 0; x < 160; x++) {
                    float dx = (x - 92) / 110.0f, dy = (y - 70) / 90.0f, d = dx * dx + dy * dy;
                    int a = (int)(10 - 14 * d);
                    rgb_t c = C_BG;
                    int r = iclamp(c.r + a, 0, 255), g = iclamp(c.g + a, 0, 255), b = iclamp(c.b + a, 0, 255);
                    px[y * 160 + x] = 0xFF000000u | (uint32_t)r << 16 | (uint32_t)g << 8 | (uint32_t)b;
                }
            bgt = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, 160, 120);
            if (bgt) SDL_UpdateTexture(bgt, 0, px, 160 * 4);
        }
        if (bgt) SDL_RenderCopy(ren, bgt, 0, 0);
    }
}
#else
static void lcd_glow(void) {}
#endif
static void draw_splash(Uint32 t)               /* t: ms since the start */
{
    lcd_glow();                                  /* two layers: the segments in front, their shadow on the reflector behind */
#ifdef SB_LCD
    sb_shoff = 4;
#endif
    int all = t < 650;                           /* first: everything on (the ACL test of a Game & Watch) */
    rgb_t ink = all ? C_TXT : C_GHOST;
    fill(0, 0, SW, 26, C_HDR);
    fill(0, 26, SW, 2, C_BEZEL);
    for (int i = 0; i < 4; i++) seg7(SW / 2 - 150 + i * 76 + (i > 1 ? 20 : 0), 60, 56, 96, 10, all ? 8 : -1, C_TXT, C_GHOST);
    fill(SW / 2 - 4, 90, 9, 9, ink);
    fill(SW / 2 - 4, 122, 9, 9, ink);
    for (int i = 0; i < 16; i++) fill(40 + i * 35, 190, 30, 14, all ? PAL[i % 8] : C_GHOST);
    for (int l = 0; l < 4; l++) for (int i = 0; i < 24; i++) fill(60 + i * 22 + l * 3, 220 + l * 14, 6, 6, all ? C_TXT : C_GHOST);
    if (!all) {
        int w = (int)strlen("SEGMENT") * FONT_L_W * 3;
        int k = iclamp((int)(t - 650) / 70, 0, 7);  /* the letters come on one by one */
        char nm[8] = "SEGMENT";
        nm[k] = 0;
        fill(SW / 2 - w / 2 - 14, 290, w + 28, 84, C_STRIP);
#ifdef SB_LCD
        sb_noshadow = 1;
#endif
        text_scaled(SW / 2 - w / 2, 296, nm, C_TITLE, 3);
#ifdef SB_LCD
        sb_noshadow = 0;
#endif
        if (t > 1200) {
            char v[64];
            snprintf(v, sizeof v, "groovebox  %s", APP_VERSION);
            text_c(SW / 2, 386, v, C_TXT, 0);
            text_c(SW / 2, 408, "SLOOP . AMB-1 . TONITOR . JIANT . GR!MM . HORTATOR", C_DIM, 0);
        }
    }
    fill(0, SH - 38, SW, 2, C_BEZEL);
    fill(0, SH - 36, SW, 36, C_PANEL);
    text_c(SW / 2, SH - 26, t > 1200 ? "press any button" : "", C_DIM, 0);
#ifdef SB_LCD
    sb_shoff = 2;
#endif
}
static void draw(void)
{
    now_ms = SDL_GetTicks();
    if (splash_until && (Sint32)(splash_until - now_ms) > 0) {
        col(C_BG);
        SDL_RenderClear(ren);
        draw_splash(now_ms - (splash_until - 2600));
        return;
    }
    col(C_BG);
    SDL_RenderClear(ren);
    if (bd_active()) {                          /* BEAT & BARDS: the game's night look */
        bd_header();
        if (ui.scr == SCR_DUNGEON) { bd_page(); goto bd_drawn; }
        draw_tracks();
        goto bd_screens;
    }
#ifdef SB_LCD
    lcd_glow();
#endif
    draw_header();
    draw_tracks();
bd_screens:
    switch (ui.scr) {
    case SCR_SEQ:
        if (CP() == PH_AMB) draw_amb();
        else if (ph_type(CP()) == TT_DRM) draw_drums();
        else draw_piano();
        if (ui.menu) {
            draw_menu();
            draw_footer2("U/D select  L/R change  A do it (edit rows)  Y clear a lock  B/X close",
                         "L2/R2 jump: step values / edit / locks   A+U/D x8");
        }
        break;
    case SCR_LIVE: draw_live(); break;
    case SCR_FX: draw_fx(); break;
    case SCR_SOUND: draw_sound(); break;
    case SCR_MIX: draw_mix(); break;
    case SCR_TRACKS: draw_tracks_screen(); break;
    case SCR_PAT: draw_pattern(); break;
    case SCR_FILE: draw_file(); break;
    }
bd_drawn:
    if (held(B_SEL) && !ui.sel_used && now_ms - ui.sel_t > 450) draw_help();
    if (sys_vol >= 0 && sys_vol_t && now_ms - sys_vol_t < 1300) {   /* the volume buttons: a meter for a moment */
        const int w = 300, h = 54, x = SW / 2 - w / 2, y = 196;
        char s[24];
        fill(x - 2, y - 2, w + 4, h + 4, C_TXT);
        fill(x, y, w, h, C_BG);
        sprintf(s, "VOLUME %d%%", sys_vol);
        text_at(x + 12, y + 6, s, C_TXT, 0);
        meter(x + 12, y + 28, w - 24, 18, sys_vol, 0, 100, C_PLAY);
    }
    if (ui.toast[0] && (Sint32)(ui.toast_t - now_ms) > 0) {
        int w = text_w(ui.toast, 0) + 24;
        fill(SW / 2 - w / 2 - 2, 214, w + 4, 34, C_PLAY);
        fill(SW / 2 - w / 2, 216, w, 30, C_PANEL);
        text_c(SW / 2, 223, ui.toast, C_TXT, 0);
    }
}

/* ------------------------------------------------------------------ demo --- */
static void demo_pattern(void)
{
    g_set(G_BPM, 100);
    track_t *d = PT(NPART), *b = PT(0), *k = PT(1);
    for (int i = 0; i < 16; i++) {
        if (i % 4 == 0) dstep_set(&d->dstep[i], 0, LV_NORM, 0);
        if (i % 8 == 4) dstep_set(&d->dstep[i], 3, LV_NORM, 0);
        if (i % 2 == 1) dstep_set(&d->dstep[i], 4, i % 4 == 3 ? LV_HARD : LV_SOFT, i == 15 ? 1 : 0);
    }
    int bass[16] = {36, 0, 36, 48, 0, 36, 39, 0, 41, 0, 36, 0, 43, 41, 39, 0};
    for (int i = 0; i < 16; i++) if (bass[i]) { note_add(b, i, bass[i]); b->step[i].vel = (uint8_t)(i % 4 ? 90 : 120); }
    b->step[0].flags = SF_ACCENT;
    /* T2 (poly): a held bass note under moving chord tones, each with its own length */
    note_add(k, 0, 48); note_set_len(k, 0, 48, 16);
    note_add(k, 0, 60); note_add(k, 0, 63); note_set_len(k, 0, 60, 6); note_set_len(k, 0, 63, 3);
    note_add(k, 4, 67); note_set_len(k, 4, 67, 4);
    note_add(k, 8, 58); note_set_len(k, 8, 58, 8);
    note_add(k, 10, 65); note_set_len(k, 10, 65, 2);
    note_add(k, 12, 62); note_set_len(k, 12, 62, 4);
    int ia = tr_add(TT_AMB);
    (void)ia;
    ab_piece(0);                                         /* Garden, in C minor with the rest */
    ab_set(ab_param_id(AB_TEMPO), g_get(G_BPM));
    ab_set(ab_param_id(AB_ROOT), 0);
    ab_set(ab_param_id(AB_MODE), 5);
    ab_pool(ab_mode_pool(5));
    amb_level = 80;
}

/* the other firmwares' engines: a part's sound drawn again when its KIND / SEED / PATH changed (one a frame;
 * the drawing renders offline, outside the audio lock; only the hand-over takes it) */
static void ext_poll(void)
{
    static uint8_t scratch[TN_DESIGN_BYTES] __attribute__((aligned(16)));
    for (uint32_t k = 0; k < NPART; k++)
        if (IN[0]->ext_need(k)) {
            int16_t key[4];
            IN[0]->ext_build(k, scratch, key);
            lock();
            IN[0]->ext_commit(k, scratch, key);
            unlock();
            return;
        }
}
static void ext_poll_all(void) { for (int i = 0; i < NPART; i++) ext_poll(); }

/* test hook: "a r sel+right" presses buttons in turn; a+b+c holds a and b while c is pressed */
static void run_keys(const char *script)
{
    char buf[1024], *save = 0;
    snprintf(buf, sizeof buf, "%s", script);
    for (char *tok = strtok_r(buf, " ", &save); tok; tok = strtok_r(0, " ", &save)) {
        int seq[8], n = 0;
        char *s2 = 0;
        if (!strcmp(tok, "wait")) { SDL_Delay(1900); continue; }   /* (test: let an animation end) */
        if (!strncmp(tok, "auto", 4)) { bd_auto(atoi(tok + 4)); continue; }   /* (test: Beat & Bards plays on its own) */
        for (char *b = strtok_r(tok, "+", &s2); b && n < 8; b = strtok_r(0, "+", &s2))
            for (int i = 0; i < B_N; i++) if (!strcmp(b, BTN_NAME[i])) seq[n++] = i;
        for (int i = 0; i < n; i++) btn_set(seq[i], 1, 1);
        for (int i = n - 1; i >= 0; i--) btn_set(seq[i], 1, 0);
    }
}

/* ------------------------------------------------------------------- main --- */
int main(int argc, char **argv)
{
    sbx_mel_init();                              /* (this copy's preset lists: the names the UI shows) */
    const char *shot = 0, *keys = 0;
    int demo = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--demo")) demo = 1;
        else if (!strcmp(argv[i], "--shot") && i + 2 < argc) { ui.scr = atoi(argv[++i]); shot = argv[++i]; }
        else if (!strcmp(argv[i], "--track") && i + 1 < argc) ui.k = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--menu")) ui.menu = 1;
        else if (!strcmp(argv[i], "--keys") && i + 1 < argc) keys = argv[++i];
    }
    char *bp = SDL_GetBasePath();
    if (bp) { snprintf(base_dir, sizeof base_dir, "%s", bp); SDL_free(bp); }
    snprintf(proj_dir, sizeof proj_dir, "%sprojects/", base_dir);
    mkdir(proj_dir, 0755);
    snprintf(smp_dir, sizeof smp_dir, "%ssamples", base_dir);
    mkdir(smp_dir, 0755);
    cfg_load();

    int track_arg = ui.k;
    project_new();
    char ap[700];
    snprintf(ap, sizeof ap, "%sautosave.sbx", proj_dir);
    if (demo) demo_pattern();
    else if (!shot) proj_load(ap);
    ui.k = iclamp(track_arg, 0, ntr - 1);

    if (SDL_Init((shot ? 0 : SDL_INIT_AUDIO | SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER | SDL_INIT_JOYSTICK)) < 0) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    SDL_Window *win = 0;
    SDL_Surface *surf = 0;
    if (shot) {
        surf = SDL_CreateRGBSurfaceWithFormat(0, SW, SH, 32, SDL_PIXELFORMAT_ARGB8888);
        ren = SDL_CreateSoftwareRenderer(surf);
    } else {
        win = SDL_CreateWindow("SEGMENT", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, SW, SH,
                               getenv("SLOOPBOX_WINDOW") ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP);
        if (!win) { fprintf(stderr, "window: %s\n", SDL_GetError()); return 1; }
        ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
        if (!ren) ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
        SDL_RenderSetLogicalSize(ren, SW, SH);
        SDL_ShowCursor(SDL_DISABLE);
    }
    font_s = font_tex(FONT_S_BITS, FONT_S_W, FONT_S_H);
    font_l = font_tex(FONT_L_BITS, FONT_L_W, FONT_L_H);
    if (ui_theme) theme_apply(ui_theme);          /* (segment.cfg's theme) */
    if (shot) {
        if (demo && getenv("SLOOPBOX_SHOT_RUN")) {      /* let the engines run a while (AMB-1 grows) */
            transport(1);
            int16_t b[SB_CTL * 2];
            int secs = atoi(getenv("SLOOPBOX_SHOT_RUN"));
            for (int n = 0; n < secs * SB_FS / SB_CTL; n++) {
                for (int i = 0; i < NINST; i++) IN[i]->render(b);
                if (amb_active) { memset(b, 0, sizeof b); ab_render_add(b, SB_CTL, 100, 0); }
            }
        }
        if (ui.menu) menu_build();
        if (demo) { ui.step[0] = 8; ui.note[1] = 60; ui.top[1] = 70; ui.step[NPART] = 4; ui.lane[NPART] = 3; }
        if (keys) run_keys(keys);
        ext_poll_all();
        if (getenv("SLOOPBOX_FAKEMIDI")) { midi_on = 1; strcpy(midi_name, "AKAI MPK Mini Mk II"); for (const char *q = getenv("SLOOPBOX_FAKEMIDI"); *q; ) { int n = (int)strtol(q, (char **)&q, 10); if (n > 0 && n < 128) { midi_held[n] = 1; midi_ph[n] = CP(); if (n < 52) midi_lane_t[n - 36] = SDL_GetTicks() | 1; } while (*q == ',') q++; } }   /* (test hook) */
        if (getenv("SLOOPBOX_ENGINE")) {            /* test hook: "track:engine:preset" */
            int k = 0, en = 0, pr = 0;
            sscanf(getenv("SLOOPBOX_ENGINE"), "%d:%d:%d", &k, &en, &pr);
            lock(); ph_api(trp[k])->set_engine(ph_k(trp[k]), (uint32_t)en); ph_api(trp[k])->apply_preset(ph_k(trp[k]), (uint32_t)pr); unlock();
            int16_t b[SB_CTL * 2];
            for (int n = 0; n < 20; n++) IN[0]->render(b);   /* (the sound loads in the render) */
        }
        if (getenv("SLOOPBOX_SPLASH")) splash_until = SDL_GetTicks() + 2600 - (Uint32)atoi(getenv("SLOOPBOX_SPLASH"));   /* (test hook) */
        if (getenv("SLOOPBOX_VOL")) { sys_vol = atoi(getenv("SLOOPBOX_VOL")); sys_vol_t = SDL_GetTicks() | 1; }   /* (test hook) */
        if (getenv("SLOOPBOX_HELP")) { bmask[B_SEL] = 1; ui.sel_used = 0; ui.sel_t = 0; SDL_Delay(500); }
        draw();
        SDL_RenderPresent(ren);
        SDL_SaveBMP(surf, shot);
        if (getenv("SLOOPBOX_DUMP")) proj_save(getenv("SLOOPBOX_DUMP"));
        return 0;
    }

    threads_start();
    audio_want.freq = SB_FS;
    audio_want.format = AUDIO_S16SYS;
    audio_want.channels = 2;
    audio_want.samples = 512;
    audio_want.callback = audio_cb;
    audio_open(audio_out_cfg == 1);
    system("echo '--- asound'; cat /proc/asound/cards; cat /etc/asound.conf ~/.asoundrc 2>/dev/null | head -40 >&2");

    { pthread_t mt; pthread_create(&mt, 0, midi_thread, 0); pthread_detach(mt); }   /* USB MIDI in */
    { pthread_t ot; pthread_create(&ot, 0, midi_out_thread, 0); pthread_detach(ot); }   /* USB MIDI out */
    { pthread_t vt; pthread_create(&vt, 0, vol_thread, 0); pthread_detach(vt); }    /* the system volume */
    SDL_GameControllerAddMappingsFromFile("gamecontrollerdb.txt");
    Uint32 autosave_t = SDL_GetTicks() + 60000;
    if (!getenv("SLOOPBOX_TEST")) splash_until = SDL_GetTicks() + 2600;   /* the start screen */
    Uint32 test_end = 0;
    if (getenv("SLOOPBOX_MIDICH")) {            /* test hook: "track:channel:sound" */
        int k = 0, c = 0, l = 1;
        sscanf(getenv("SLOOPBOX_MIDICH"), "%d:%d:%d", &k, &c, &l);
        lock(); ph_api(trp[k])->set_midi(ph_k(trp[k]), c, l); unlock();
    }

    if (getenv("SLOOPBOX_TEST")) {                 /* test hook: play N seconds; "chain" plays A, B (empty), A, B... */
        test_end = SDL_GetTicks() + (Uint32)atoi(getenv("SLOOPBOX_TEST")) * 1000u;
        lock();
        if (strstr(getenv("SLOOPBOX_TEST"), "chain")) { umute[PH_AMB] = 1; chain[0] = 0; chain[1] = 1; chain_on = 1; chain_pos = 0; chain_bars_left = -1; }
        transport(1);
        unlock();
    }
    while (!ui.quit) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            switch (e.type) {
            case SDL_QUIT: ui.quit = 1; break;
            case SDL_AUDIODEVICEREMOVED:
                if (!e.adevice.iscapture && e.adevice.which == adev) { fprintf(stderr, "audio: output removed\n"); audio_open(1); toast("AUDIO: THE CONSOLE'S OUTPUT"); }
                break;
            case SDL_KEYDOWN:
                if (ui.bsetup) { ui.bsetup = 0; toast("BUTTON SETUP CANCELLED"); break; }
                if (e.key.keysym.sym == SDLK_ESCAPE) ui.quit = 1;
                if (!e.key.repeat) btn_set(key_button(e.key.keysym.sym), 1, 1);
                break;
            case SDL_KEYUP: btn_set(key_button(e.key.keysym.sym), 1, 0); break;
            case SDL_JOYDEVICEADDED: {
                int i = e.jdevice.which;
                if (SDL_IsGameController(i)) es_map_controller(SDL_GameControllerOpen(i));
                else { SDL_JoystickOpen(i); es_map_raw(); }
                break;
            }
            case SDL_CONTROLLERBUTTONDOWN: case SDL_CONTROLLERBUTTONUP:
                if (ui.bsetup) { if (e.type == SDL_CONTROLLERBUTTONDOWN) bsetup_take(e.cbutton.button, 0); break; }
                snprintf(last_raw, sizeof last_raw, "pad %s %s", SDL_GameControllerGetStringForButton(e.cbutton.button),
                         e.type == SDL_CONTROLLERBUTTONDOWN ? "dn" : "up");
                btn_set(gc_button(e.cbutton.button), 2, e.type == SDL_CONTROLLERBUTTONDOWN);
                break;
            case SDL_CONTROLLERAXISMOTION: {
                int v = e.caxis.value;
                if (e.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT) btn_set(B_L2, 2, v > 12000);
                else if (e.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERRIGHT) btn_set(B_R2, 2, v > 12000);
                else if (e.caxis.axis == SDL_CONTROLLER_AXIS_LEFTX) { btn_set(B_LEFT, 8, v < -20000); btn_set(B_RIGHT, 8, v > 20000); }
                else if (e.caxis.axis == SDL_CONTROLLER_AXIS_LEFTY) { btn_set(B_UP, 8, v < -20000); btn_set(B_DOWN, 8, v > 20000); }
                break;
            }
            case SDL_JOYBUTTONDOWN: case SDL_JOYBUTTONUP:
                if (SDL_IsGameController(e.jbutton.which)) break;
                if (ui.bsetup) { if (e.type == SDL_JOYBUTTONDOWN) bsetup_take(e.jbutton.button, 1); break; }
                snprintf(last_raw, sizeof last_raw, "joy button %d %s", e.jbutton.button, e.type == SDL_JOYBUTTONDOWN ? "dn" : "up");
                {
                    int mapped = 0;
                    for (int b = 0; b < B_N; b++)
                        if (raw_map[b] == e.jbutton.button) { btn_set(b, 4, e.type == SDL_JOYBUTTONDOWN); mapped = 1; }
                    if (!mapped && e.type == SDL_JOYBUTTONDOWN) {
                        char m[64]; snprintf(m, sizeof m, "joy button %d: not mapped (sloopbox.cfg)", e.jbutton.button); toast(m);
                    }
                }
                break;
            case SDL_JOYHATMOTION:
                if (SDL_IsGameController(e.jhat.which)) break;
                snprintf(last_raw, sizeof last_raw, "joy hat %d", e.jhat.value);
                btn_set(B_UP, 16, e.jhat.value & SDL_HAT_UP); btn_set(B_DOWN, 16, e.jhat.value & SDL_HAT_DOWN);
                btn_set(B_LEFT, 16, e.jhat.value & SDL_HAT_LEFT); btn_set(B_RIGHT, 16, e.jhat.value & SDL_HAT_RIGHT);
                break;
            case SDL_JOYAXISMOTION:
                if (SDL_IsGameController(e.jaxis.which)) break;
                if (abs(e.jaxis.value) > 20000) snprintf(last_raw, sizeof last_raw, "joy axis %d %d", e.jaxis.axis, e.jaxis.value);
                if (e.jaxis.axis == 0) { btn_set(B_LEFT, 32, e.jaxis.value < -20000); btn_set(B_RIGHT, 32, e.jaxis.value > 20000); }
                if (e.jaxis.axis == 1) { btn_set(B_UP, 32, e.jaxis.value < -20000); btn_set(B_DOWN, 32, e.jaxis.value > 20000); }
                break;
            }
        }
        repeat_poll();
        ext_poll();
        if (adev && audio_cb_t && SDL_GetTicks() - audio_cb_t > 1500) {   /* the output went (a USB device plugged): again */
            fprintf(stderr, "audio: the output stopped, reopening the console's own\n");
            audio_open(1);
            toast("AUDIO: THE CONSOLE'S OUTPUT");
        }
        if (midi_toast_req) {
            char m[80];
            snprintf(m, sizeof m, midi_toast_req == 1 ? "MIDI: %s" : "MIDI: %s unplugged", midi_name);
            midi_toast_req = 0;
            toast(m);
        }
        {   /* test hook: SLOOPBOX_KEYS="btn btn+btn ...", one every 300 ms from the first second */
            static const char *kp;
            static Uint32 kt;
            if (!kp && getenv("SLOOPBOX_KEYS")) { kp = getenv("SLOOPBOX_KEYS"); kt = SDL_GetTicks() + 1000; }
            if (kp && *kp && (Sint32)(SDL_GetTicks() - kt) >= 0) {
                char tok[64]; int n = 0;
                while (*kp == ' ') kp++;
                while (*kp && *kp != ' ' && n < 63) tok[n++] = *kp++;
                tok[n] = 0;
                if (n) run_keys(tok);
                kt = SDL_GetTicks() + 300;
            }
        }
        if (test_end && (Sint32)(SDL_GetTicks() - test_end) >= 0) break;
        if (ui.aud_note && (Sint32)(SDL_GetTicks() - ui.aud_off) >= 0) { lock(); audition_end(); unlock(); }
        if (ui.dirty && (Sint32)(SDL_GetTicks() - autosave_t) >= 0) {
            proj_save(ap);
            autosave_t = SDL_GetTicks() + 60000;
        }
        draw();
        SDL_RenderPresent(ren);
        if (!(SDL_GetWindowFlags(win) & SDL_WINDOW_SHOWN)) SDL_Delay(16);
        {   /* at most ~60 frames a second, even where the display does not wait for vsync: the audio keeps its core */
            static Uint32 last;
            Uint32 now = SDL_GetTicks();
            if (now - last < 16) SDL_Delay(16 - (now - last));
            last = SDL_GetTicks();
        }
    }
    if (!test_end) proj_save(ap);
    else if (getenv("SLOOPBOX_DUMP")) proj_save(getenv("SLOOPBOX_DUMP"));   /* (test hook) */
    if (adev) SDL_CloseAudioDevice(adev);
    SDL_Quit();
    return 0;
}
