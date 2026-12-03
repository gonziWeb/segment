/* SPDX-License-Identifier: GPL-3.0-only
 * SEGMENT: BEAT & BARDS (Gonzi Audio: Beat & Dungeon, gonziWeb/beat-and-dungeon-fm1, GPL-3.0), a dungeon game on
 * SEGMENT's tracks. Included by main.c (before handle()). The rules are the FM-1 port's, unchanged
 * (third_party/bards: dungeon.h, dungeon_rules.c, dungeon_data.inc, from the game's data/game.json): a dungeon of
 * 4 or 6 rooms, each room opens one track, a D20 gives the rule you compose it by, low rolls curse an earlier track
 * for real (its steps, its sound), creatures put an effect on the new one, a rare blessing lifts a curse.
 * In the game SEGMENT wears the game's 1-bit night look (ink, paper, red; VT323 and Jacquard 24, the game's art:
 * src/bards_gfx.h, tools/gen_bards.py); its pages are DUNGEON, SEQ, LIVE, FX, SOUND, MIX. Entering saves the project
 * that was open (bards_before.sbx); leaving keeps the beat made or goes back to it. */
#include "../third_party/bards/dungeon.h"
#define mix bd_hash_mix                     /* (SEGMENT has its own mix(): the game's hash renamed) */
#include "../third_party/bards/dungeon_rules.c"
#undef mix
#include "bards_gfx.h"

#define SCR_DUNGEON SCR_N                        /* the game's own page (outside SEGMENT's list) */
static const int BD_SCRS[6] = {SCR_DUNGEON, SCR_SEQ, SCR_LIVE, SCR_FX, SCR_SOUND, SCR_MIX};
static const char *const BD_SCR_NAME[6] = {"DUNGEON", "SEQ", "LIVE", "FX", "SOUND", "MIX"};
#define BD_TUMBLE_MS 1300u
#define BD_ROLL_MS 1700u

static struct bd_game bdg;
static struct {
    uint8_t on, started, row, crit_line, diff, enc, tempo, sounds, len, visited, empty, menu, menu_row;
    uint16_t code;
    Uint32 roll_t, exit_t, msg_t;
    const char *msg;
    char note[2][48];
    int8_t trk[BD_MAX_ROOMS];                    /* each room's track (the track list's index) */
    char hint[48];
} bdu;
static rgb_t bd_save_pal[40];                    /* SEGMENT's colours, while the game wears its own */
static SDL_Texture *bd_tfs, *bd_tfb, *bd_tj40, *bd_tj24, *bd_tpic[BDI_N], *bd_font_s_seg;
static const rgb_t BD_INK = {23, 19, 15}, BD_PAPER = {233, 223, 196}, BD_RED = {196, 44, 38}, BD_GOLD = {214, 170, 80},
                   BD_DIM = {140, 130, 108}, BD_DARK = {52, 46, 38};
static int bd_active(void) { return bdu.on; }

/* ------------------------------------------------------------------ pictures and fonts --- */
static SDL_Texture *bd_prop_tex(const uint8_t *bits, const uint8_t *w, const uint32_t *off, int h)
{
    int tw = 0;
    for (int i = 0; i < 95; i++) tw += w[i];
    uint32_t *px = calloc((size_t)tw * h, 4);
    if (!px) return 0;
    int x0 = 0;
    for (int g = 0; g < 95; g++) {
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w[g]; x++) {
                uint32_t i = off[g] + (uint32_t)(y * w[g] + x);
                if (bits[i >> 3] >> (i & 7) & 1) px[y * tw + x0 + x] = 0xFFFFFFFFu;
            }
        x0 += w[g];
    }
    SDL_Texture *t = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, tw, h);
    if (t) { SDL_UpdateTexture(t, 0, px, tw * 4); SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND); }
    free(px);
    return t;
}
static void bd_gfx_init(void)
{
    if (bd_tfs) return;
    bd_tfs = font_tex(BD_FS_BITS, BD_FS_W, BD_FS_H);
    bd_tfb = font_tex(BD_FB_BITS, BD_FB_W, BD_FB_H);
    bd_tj40 = bd_prop_tex(BD_J40_BITS, BD_J40_W, BD_J40_OFF, BD_J40_H);
    bd_tj24 = bd_prop_tex(BD_J24_BITS, BD_J24_W, BD_J24_OFF, BD_J24_H);
    for (int k = 0; k < BDI_N; k++) {
        const bd_pic_t *p = &BD_PICS[k];
        uint32_t *px = malloc((size_t)p->w * p->h * 4);
        if (!px) continue;
        for (int i = 0; i < p->w * p->h; i++) {
            int v = p->d[i >> 2] >> ((i & 3) * 2) & 3;
            rgb_t c = v == 1 ? BD_PAPER : v == 2 ? (rgb_t){163, 25, 27} : BD_INK;
            px[i] = 0xFF000000u | (uint32_t)c.r << 16 | (uint32_t)c.g << 8 | c.b;
        }
        bd_tpic[k] = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, p->w, p->h);
        if (bd_tpic[k]) SDL_UpdateTexture(bd_tpic[k], 0, px, p->w * 4);
        free(px);
    }
}
static void bd_pic(int k, int x, int y)
{
    if (k < 0 || k >= BDI_N || !bd_tpic[k]) return;
    SDL_Rect d = {x, y, BD_PICS[k].w, BD_PICS[k].h};
    SDL_RenderCopy(ren, bd_tpic[k], 0, &d);
}
static int bd_jw(const char *s, int big)
{
    const uint8_t *w = big ? BD_J40_W : BD_J24_W;
    int n = 0;
    for (; *s; s++) n += w[(unsigned char)*s >= 32 && (unsigned char)*s < 127 ? *s - 32 : 0] - 2;
    return n;
}
static void bd_jt(int x, int y, const char *s, rgb_t c, int big)   /* Jacquard: the titles */
{
    SDL_Texture *t = big ? bd_tj40 : bd_tj24;
    const uint8_t *w = big ? BD_J40_W : BD_J24_W;
    int h = big ? BD_J40_H : BD_J24_H;
    if (!t) return;
    SDL_SetTextureColorMod(t, c.r, c.g, c.b);
    for (; *s; s++) {
        int g = (unsigned char)*s >= 32 && (unsigned char)*s < 127 ? *s - 32 : 0, sx = 0;
        for (int i = 0; i < g; i++) sx += w[i];
        SDL_Rect src = {sx, 0, w[g], h}, dst = {x - 1, y, w[g], h};
        SDL_RenderCopy(ren, t, &src, &dst);
        x += w[g] - 2;
    }
}
static void bd_jc(int cx, int y, const char *s, rgb_t c, int big) { bd_jt(cx - bd_jw(s, big) / 2, y, s, c, big); }
static void bd_bt(int x, int y, const char *s, rgb_t c)            /* VT323 12 x 24: the dungeon's text */
{
    if (!bd_tfb) return;
    SDL_SetTextureColorMod(bd_tfb, c.r, c.g, c.b);
    for (; *s; s++, x += BD_FB_W) {
        int g = (unsigned char)*s;
        if (g < 32 || g > 126) g = '?';
        SDL_Rect src = {(g - 32) * BD_FB_W, 0, BD_FB_W, BD_FB_H}, dst = {x, y, BD_FB_W, BD_FB_H};
        SDL_RenderCopy(ren, bd_tfb, &src, &dst);
    }
}
static void bd_bc(int cx, int y, const char *s, rgb_t c) { bd_bt(cx - (int)strlen(s) * BD_FB_W / 2, y, s, c); }
static int bd_wrap(int x, int y, int w, int maxl, const char *s, rgb_t c, int big)   /* -> the lines drawn */
{
    int cw = big ? BD_FB_W : FONT_S_W, lh = big ? 22 : 16, per = w / cw, n = 0;
    char line[96];
    while (*s && n < maxl) {
        int len = (int)strlen(s), take = len <= per ? len : per;
        if (len > per) { int b = take; while (b > 0 && s[b] != ' ') b--; if (b > 0) take = b; }
        if (take > 95) take = 95;
        memcpy(line, s, (size_t)take);
        line[take] = 0;
        if (big) bd_bt(x, y + n * lh, line, c); else text_at(x, y + n * lh, line, c, 0);
        s += take;
        while (*s == ' ') s++;
        n++;
    }
    return n;
}
static void bd_frame(int x, int y, int w, int h, rgb_t c)          /* the game's frames: a line, square corners */
{
    fill(x, y, w, 1, c); fill(x, y + h - 1, w, 1, c); fill(x, y, 1, h, c); fill(x + w - 1, y, 1, h, c);
    fill(x - 2, y - 2, 5, 5, c); fill(x + w - 3, y - 2, 5, 5, c); fill(x - 2, y + h - 3, 5, 5, c); fill(x + w - 3, y + h - 3, 5, 5, c);
}
static void bd_key(int x, int y, const char *k, const char *what)   /* "A throw" */
{
    int w = (int)strlen(k) * FONT_S_W + 8;
    fill(x, y, w, 18, BD_PAPER);
    text_at(x + 4, y + 1, k, BD_INK, 0);
    text_at(x + w + 6, y + 1, what, BD_PAPER, 0);
}

/* ------------------------------------------------------------------ the look --- */
static rgb_t *const BD_PAL_VARS[] = {(rgb_t *)&C_BG, (rgb_t *)&C_PANEL, (rgb_t *)&C_GRID, (rgb_t *)&C_GRID2, (rgb_t *)&C_TXT,
                                     (rgb_t *)&C_DIM, (rgb_t *)&C_CUR, (rgb_t *)&C_PLAY, (rgb_t *)&C_RED, (rgb_t *)&C_GREEN,
                                     (rgb_t *)&C_BLACKKEY, (rgb_t *)&C_SHADOW, (rgb_t *)&C_HDR, (rgb_t *)&C_HDRBTN,
                                     (rgb_t *)&C_HDRTXT, (rgb_t *)&C_STRIP, (rgb_t *)&C_TITLE, (rgb_t *)&C_BEZEL,
                                     (rgb_t *)&C_GHOST, (rgb_t *)&C_HGHOST};
#define BD_NVARS ((int)(sizeof BD_PAL_VARS / sizeof BD_PAL_VARS[0]))
static void bd_theme(int on)
{
    static const rgb_t NIGHT[BD_NVARS] = {
        {23, 19, 15}, {34, 29, 24}, {44, 38, 31}, {64, 56, 46}, {233, 223, 196}, {140, 130, 108}, {250, 242, 220},
        {214, 170, 80}, {196, 44, 38}, {150, 180, 110}, {30, 26, 21}, {23, 19, 15}, {23, 19, 15}, {40, 34, 28},
        {233, 223, 196}, {10, 9, 7}, {214, 170, 80}, {233, 223, 196}, {30, 26, 21}, {44, 38, 31}};
    static const rgb_t NPAL[8] = {{233, 223, 196}, {196, 44, 38}, {214, 170, 80}, {170, 160, 136},
                                  {222, 120, 90}, {150, 180, 110}, {200, 190, 160}, {180, 100, 70}};
    static int is;
    if (on == is) return;
    if (on) {
        for (int i = 0; i < BD_NVARS; i++) { bd_save_pal[i] = *BD_PAL_VARS[i]; *BD_PAL_VARS[i] = NIGHT[i]; }
        for (int i = 0; i < 8; i++) { bd_save_pal[BD_NVARS + i] = PAL[i]; ((rgb_t *)PAL)[i] = NPAL[i]; }
        bd_gfx_init();
        bd_font_s_seg = font_s;
        if (bd_tfs) font_s = bd_tfs;
    } else {
        for (int i = 0; i < BD_NVARS; i++) *BD_PAL_VARS[i] = bd_save_pal[i];
        for (int i = 0; i < 8; i++) ((rgb_t *)PAL)[i] = bd_save_pal[BD_NVARS + i];
        if (bd_font_s_seg) font_s = bd_font_s_seg;
    }
    is = on;
}

/* ------------------------------------------------------------------ the tracks --- */
static int bd_find(const char *const *names, int n, const char *want)
{
    for (int i = 0; i < n; i++) if (names[i] && !strcmp(names[i], want)) return i;
    return -1;
}
/* the sounds a role may get (by name: SEGMENT's engines and kits), and the words its preset should have */
static const char *const BD_KITS_DRUMS[] = {"808", "909", "606", "80S", "TRAP", "BOOMBAP", "LO-FI", "HOUSE", "TECHNO",
                                            "JUNGLE", "ELECTRO", "M.909", "CR-78", "DUST", "ACOUSTIC", "PHONK", 0};
static const char *const BD_KITS_PERC[] = {"TRIBAL", "AFRO", "LATIN", "AMAPIANO", "CR-78", "SID KIT", "FM KIT", "JAZZ",
                                           "GLITCH", "DEMBOW", 0};
static const char *const BD_ENG_ROLE[8][8] = {
    {0}, {0},
    {"ANALOG", "FM6", "TB-303", "JUNO-106", "TRIO", "SID", 0},                 /* Bass */
    {"FM6", "JUNO-106", "PROPHET", "WHEEL", "ANALOG", "CZ-1", 0},              /* Chords */
    {"PHASE", "GRAIN", "JUNO-106", "CZ-1", "CHOIR", "PHYS", "HIVE", 0},        /* Ambience */
    {"LOFI", "ANALOG", "FM6", "SID", "PROPHET", "PHYS", 0},                    /* Melody */
    {"VOICE", "CHOIR", 0},                                                     /* Vocals */
    {"SAMPLE", 0},                                                             /* Sample */
};
static const char *const BD_WORDS[8][8] = {
    {0}, {0}, {"BASS", "SUB", "303", "ACID", "808", "REESE", 0}, {"PAD", "CHORD", "KEYS", "PIANO", "EP", "STR", "ORGAN", 0},
    {"PAD", "AMB", "DRONE", "ATMO", "TEXT", "AIR", "WIND", 0}, {"LEAD", "BELL", "PLUCK", "KEY", "LINE", "SOLO", 0}, {0}, {0}};
static int bd_has_word(const char *n, int role)
{
    for (int w = 0; BD_WORDS[role][w]; w++) if (strstr(n, BD_WORDS[role][w])) return 1;
    return 0;
}
static void bd_sound(int ph, int role, unsigned salt)   /* (audio locked) the room's track gets a sound for its role */
{
    const sb_api_t *a = ph_api(ph);
    uint32_t k = ph_k(ph);
    track_t *t = PT(ph);
    if (ph_type(ph) == TT_DRM) {
        const char *const *L = role == 1 ? BD_KITS_PERC : BD_KITS_DRUMS;
        int n = 0, ok[24];
        for (int i = 0; L[i] && n < 24; i++) { int kk = bd_find(DRUM_KIT_NAMES, (int)DRUM_KITS, L[i]); if (kk >= 0) ok[n++] = kk; }
        if (n) { t->p[P_E0] = (int16_t)ok[bd_draw(&bdg, 40 + salt, (unsigned)n) - 1]; a->param_changed(k, P_E0); }
        return;
    }
    int n = 0, ok[8];
    for (int i = 0; BD_ENG_ROLE[role % 8][i] && n < 8; i++) {
        int e = bd_find(N_ENGNAME, NENGINES, BD_ENG_ROLE[role % 8][i]);
        if (e >= 0) ok[n++] = e;
    }
    if (!n) return;
    int e = ok[bd_draw(&bdg, 41 + salt, (unsigned)n) - 1];
    a->set_engine(k, (uint32_t)e);
    const engine_t *en = ENGINES[e];
    int np = en->npresets, cand[256], nc = 0;
    for (int i = 1; i < np && nc < 256; i++) if (en->presets && en->presets[i].name && bd_has_word(en->presets[i].name, role % 8)) cand[nc++] = i;
    if (!nc) for (int i = np > 1 ? 1 : 0; i < np && nc < 256; i++) cand[nc++] = i;
    if (nc) a->apply_preset(k, (uint32_t)cand[bd_draw(&bdg, 42 + salt, (unsigned)nc) - 1]);
}
static track_t *bd_room_track(unsigned r, int *ph)
{
    if (r >= BD_MAX_ROOMS || bdu.trk[r] < 0 || bdu.trk[r] >= ntr) return 0;
    *ph = trp[bdu.trk[r]];
    return *ph < NPHYS ? PT(*ph) : 0;
}
static void bd_open_track(void)                  /* the room opens its track (the next in the list) */
{
    const struct bd_room *r = &bdg.room[bdg.current];
    int drum = bd_role_has_pads(r->role), i;
    lock();
    i = tr_add(drum ? TT_DRM : TT_SYN);
    if (i < 0 && drum) i = tr_add(TT_SYN);       /* (the four drum tracks taken: a synth plays it) */
    if (i >= 0) {
        int ph = trp[i];
        track_t *t = PT(ph);
        if (bdu.sounds) bd_sound(ph, r->role, bdg.current * 7u);
        t->p[P_SLEN] = 32;                       /* two bars: a curse can take one */
        ph_api(ph)->param_changed(ph_k(ph), P_SLEN);
        ui.k = i;
    }
    bdu.trk[bdg.current] = (int8_t)i;
    unlock();
    ui.dirty = 1;
}
static int bd_filled(const track_t *t, int drum, int i)
{
    if (drum) return (t->dstep[i].on[0] | t->dstep[i].on[1]) != 0;
    return t->step[i].time == ST_NOTE && t->step[i].n;
}
static void bd_clear(track_t *t, int drum, int i)
{
    if (drum) memset(&t->dstep[i], 0, sizeof t->dstep[i]);
    else { memset(&t->step[i], 0, sizeof t->step[i]); t->step[i].time = ST_REST; }
    t->micro[i] = 0;
}
static void bd_say(int w, const char *fmt, int v)
{
    snprintf(bdu.note[w & 1], sizeof bdu.note[0], fmt, v);
}
/* the curse of room ri's entry, on its target track, for real */
static void bd_fx_curse(unsigned ri)
{
    const struct bd_room *r = &bdg.room[ri];
    unsigned c = r->curse, force = bd_curse_force(c);
    int ph = -1, i;
    bdu.note[0][0] = bdu.note[1][0] = 0;
    if (c <= BD_C_PORTE || r->target >= BD_MAX_ROOMS) return;
    track_t *t = bd_room_track(r->target, &ph);
    if (!t) return;
    int drum = ph_type(ph) == TT_DRM, len = iclamp(t->p[P_SLEN], 1, NSTEP);
    char who[16];
    snprintf(who, sizeof who, "Track %d: ", r->target + 1);
    union { step_t s[NSTEP]; dstep_t d[NSTEP]; } tmp;
    int8_t tm[NSTEP];
    lock();
    if (c == BD_C_MESURE) {
        if (len > 16) { t->p[P_SLEN] = (int16_t)(len - 16); snprintf(bdu.note[0], 48, "%slast bar gone", who); }
        else { for (i = len / 2; i < len; i++) bd_clear(t, drum, i); snprintf(bdu.note[0], 48, "%ssecond half cleared", who); }
    } else if (c == BD_C_UNESURDEUX) {
        int n = 0;
        for (i = 0; i < len; i++)
            if (bd_filled(t, drum, i) && (n++ & 1)) {
                bd_clear(t, drum, i);
                while (!drum && i + 1 < len && t->step[i + 1].time == ST_TIE) bd_clear(t, drum, ++i);
            }
        snprintf(bdu.note[0], 48, "%severy other note gone", who);
    } else if (c == BD_C_DEPOUILLEE) {
        t->p[P_DIST] = t->p[P_CHOR] = t->p[P_DLY] = t->p[P_REV] = 0;
        t->p[P_ITYPE] = 0;
        if (drum) { IN[0]->drum_g_set((uint32_t)(ph - NPART), 1, 0); IN[0]->drum_g_set((uint32_t)(ph - NPART), 2, 0); }
        snprintf(bdu.note[0], 48, "%seffects removed", who);
    } else if (c >= BD_C_RETOURNEE && c < BD_C_APLATIE) {
        int span = force == 1 ? 8 : force == 2 ? 16 : len, a0, j;
        if (span > len) span = len;
        a0 = len - span;
        for (j = 0; j < span; j++) {
            if (drum) tmp.d[j] = t->dstep[a0 + span - 1 - j]; else tmp.s[j] = t->step[a0 + span - 1 - j];
            tm[j] = t->micro[a0 + span - 1 - j];
        }
        if (!drum)                               /* a note's ties then come before it: note first, ties after */
            for (j = 0; j < span; j++)
                if (tmp.s[j].time == ST_TIE) {
                    int e = j;
                    while (e < span && tmp.s[e].time == ST_TIE) e++;
                    if (e < span && tmp.s[e].time == ST_NOTE) { step_t n = tmp.s[e]; tmp.s[e] = tmp.s[j]; tmp.s[j] = n; }
                    j = e;
                }
        for (j = 0; j < span; j++) {
            if (drum) t->dstep[a0 + j] = tmp.d[j]; else t->step[a0 + j] = tmp.s[j];
            t->micro[a0 + j] = tm[j];
        }
        snprintf(bdu.note[0], 48, "%splayed backwards", who);
        bd_say(1, "the last %d steps", span);
    } else if (c >= BD_C_APLATIE && c < BD_C_FAUSSE) {
        for (i = 0; i < len; i++)
            if (bd_filled(t, drum, i)) {
                if (drum) {
                    for (int b = 0; b < 4; b++) t->dstep[i].lvl[b] = force == 1 ? 0 : 0xFF;   /* LV_NORM / LV_HARD */
                } else {
                    t->step[i].vel = force == 1 ? 100 : 127;
                    t->step[i].lvl = 0;
                    if (force == 1) t->step[i].flags &= (uint8_t)~SF_ACCENT;
                }
            }
        snprintf(bdu.note[0], 48, "%svelocities flattened", who);
        bd_say(1, "velocity %d", force == 1 ? 100 : 127);
    } else if (c >= BD_C_FAUSSE && c < BD_C_PLOMBEE) {
        static const uint8_t DT[3] = {56, 76, 110};
        t->p[P_DETUNE] = DT[(force - 1) % 3];
        ph_api(ph)->param_changed(ph_k(ph), P_DETUNE);
        snprintf(bdu.note[0], 48, "%sdetuned", who);
        bd_say(1, "detune %d", t->p[P_DETUNE]);
    } else if (c >= BD_C_PLOMBEE && c < BD_C_RETARD) {
        static const int8_t DN[3] = {-1, -5, -12}, UP[3] = {2, 7, 12};
        int sh = c < BD_C_ENVOLEE ? DN[(force - 1) % 3] : UP[(force - 1) % 3];
        if (!drum)
            for (i = 0; i < NSTEP; i++)
                for (int j = 0; j < t->step[i].n && j < 4; j++) t->step[i].note[j] = (uint8_t)iclamp(t->step[i].note[j] + sh, 0, 127);
        snprintf(bdu.note[0], 48, "%stransposed", who);
        snprintf(bdu.note[1], 48, "%+d semitones", sh);
    } else if (c >= BD_C_RETARD && c < BD_C_TROUEE) {
        if (force == 1) {
            for (i = 0; i < len; i++) if (bd_filled(t, drum, i)) t->micro[i] = (int8_t)iclamp(t->micro[i] + 31, MICRO_MIN, MICRO_MAX);
            bd_say(1, "half a step late", 0);
        } else {
            int sh = force == 2 ? 1 : 2;
            for (i = 0; i < len; i++) { if (drum) tmp.d[i] = t->dstep[i]; else tmp.s[i] = t->step[i]; tm[i] = t->micro[i]; }
            for (i = 0; i < len; i++) {
                if (drum) t->dstep[(i + sh) % len] = tmp.d[i]; else t->step[(i + sh) % len] = tmp.s[i];
                t->micro[(i + sh) % len] = tm[i];
            }
            bd_say(1, sh > 1 ? "late by %d steps" : "late by %d step", sh);
        }
        snprintf(bdu.note[0], 48, "%sdelayed", who);
    } else if (c == BD_C_TROUEE) {
        for (i = 0; i < len; i++) if ((i & 15) >= 12) bd_clear(t, drum, i);
        snprintf(bdu.note[0], 48, "%slast beat of each bar cleared", who);
    }
    ph_api(ph)->param_changed(ph_k(ph), P_SLEN);
    unlock();
    ui.dirty = 1;
}
/* the creature: 1 Nymph DELAY, 2 Spectre REVERB, 3 Will-o'-the-wisp PAN, 4 Fog FILTER, 5 Dragon DRIVE, 6 Sirens CHORUS;
 * tamed (force 4): an adult's dose, yours to change */
static void bd_fx_creature(void)
{
    const struct bd_room *r = &bdg.room[bdg.current];
    unsigned c = r->creature, lv = r->force >= 4 ? 2 : r->force;
    static const uint8_t AMT[3] = {26, 51, 89};
    int ph = -1;
    track_t *t = bd_room_track(bdg.current, &ph);
    bdu.note[0][0] = bdu.note[1][0] = 0;
    if (!c || !lv || !t) return;
    int drum = ph_type(ph) == TT_DRM, a = AMT[lv - 1];
    lock();
    switch (c) {
    case 1:
        if (drum) IN[0]->drum_g_set((uint32_t)(ph - NPART), 2, a); else t->p[P_DLY] = (int16_t)a;
        bd_say(0, "Track delay %d%%", a * 100 / 127);
        break;
    case 2:
        if (drum) IN[0]->drum_g_set((uint32_t)(ph - NPART), 1, a); else t->p[P_REV] = (int16_t)a;
        bd_say(0, "Track reverb %d%%", a * 100 / 127);
        break;
    case 3: {
        static const int8_t PAN[3] = {16, 32, 63};
        int side = bd_draw(&bdg, 42, 2) == 1 ? -1 : 1;
        t->p[P_PAN] = (int16_t)(side * PAN[lv - 1]);
        bd_say(0, side < 0 ? "Panned left %d%%" : "Panned right %d%%", PAN[lv - 1] * 100 / 63);
        break;
    }
    case 4: {
        static const int8_t LP[3] = {-18, -32, -50};
        t->p[P_TFLT] = LP[lv - 1];
        bd_say(0, "Low-pass filter %d%%", -LP[lv - 1] * 100 / 64);
        break;
    }
    case 5: t->p[P_DIST] = (int16_t)a; bd_say(0, "Track drive %d%%", a * 100 / 127); break;
    default: t->p[P_CHOR] = (int16_t)a; bd_say(0, "Track chorus %d%%", a * 100 / 127); break;
    }
    unlock();
    if (r->force >= 4) snprintf(bdu.note[1], 48, "Tamed: set the dose yourself (SOUND)");
    ui.dirty = 1;
}

/* ------------------------------------------------------------------ the game --- */
static void bd_msg(const char *m) { bdu.msg = m; bdu.msg_t = SDL_GetTicks(); }
static void bd_hint_set(void)
{
    const struct bd_room *r = &bdg.room[bdg.current % BD_MAX_ROOMS];
    char rule[40];
    snprintf(rule, sizeof rule, "%s", bd_t_rule(&bdg, r->family, r->line));
    for (char *p = rule; *p; p++) if (*p >= 'a' && *p <= 'z') *p -= 32;
    snprintf(bdu.hint, sizeof bdu.hint, "ROOM %d: %s", bdg.current + 1, rule);
}
static void bd_enter_room(void)
{
    bd_open_track();
    bd_fx_curse(bdg.current);
    if (bdg.room[bdg.current].creature) {
        char keep[2][48];
        memcpy(keep, bdu.note, sizeof keep);
        bd_fx_creature();
        if (keep[0][0]) { memcpy(bdu.note[1], bdu.note[0], 48); memcpy(bdu.note[0], keep[0], 48); }
    }
    bdg.phase = BD_COMPOSE;
    bdu.visited = bdu.empty = 0;
    bd_hint_set();
}
static void bd_throw(void)
{
    bdu.msg = 0;
    bd_roll(&bdg);
    bdg.phase = BD_ROLLING;
    bdu.roll_t = SDL_GetTicks();
}
static int bd_track_empty(unsigned r)
{
    int ph = -1;
    track_t *t = bd_room_track(r, &ph);
    return !t || ph_api(ph)->tempty(ph_k(ph));
}
static void bd_before_path(char *o) { snprintf(o, 700, "%sbards_before.sbx", proj_dir); }
static void bd_descend(void)                     /* the preparation done: a new dungeon, an empty project */
{
    char p[700];
    if (playing()) transport(0);
    bd_new(&bdg, bdu.code, bdu.diff, bdu.enc, bdu.tempo, bdu.len);
    lock();
    project_new();
    ntr = 0;                                     /* no track at the start: each room opens one */
    mutes_apply();
    if (bdg.tempo_mode) g_set(G_BPM, iclamp((int)bd_tempo_bpm(&bdg), GP[G_BPM].min, GP[G_BPM].max));
    unlock();
    (void)p;
    memset(bdu.trk, -1, sizeof bdu.trk);
    bdu.hint[0] = 0;
    bdu.started = 1;
    bdu.msg = 0;
    ui.k = 0;
    ui.dirty = 1;
}
static void bd_start(void)                       /* FILE > PLAY BEAT & BARDS */
{
    char p[700];
    bd_before_path(p);
    proj_save(p);                                /* the project open now: back to it when you leave */
    if (!bdu.code) { bdu.diff = 1; bdu.tempo = 1; bdu.sounds = 1; bdu.len = 6; bdu.enc = 0; }
    bdu.code = (uint16_t)(getenv("SLOOPBOX_BD_CODE") ? atoi(getenv("SLOOPBOX_BD_CODE")) : SDL_GetTicks() * 7919u % 10000u);
    bdu.on = 1;
    bdu.started = 0;
    bdu.row = 0;
    bdu.menu = 0;
    bd_theme(1);
    ui.scr = SCR_DUNGEON;
    ui.menu = 0;
}
static void bd_quit(int keep)                    /* leave the game: keep the beat made, or back to the project before */
{
    char p[700];
    if (playing()) transport(0);
    bd_theme(0);
    bdu.on = 0;
    bdu.menu = 0;
    if (!keep) {
        bd_before_path(p);
        if (!proj_load(p)) { lock(); project_new(); unlock(); }
        toast("BACK TO YOUR PROJECT");
    } else {
        if (ntr == 0) { lock(); project_new(); unlock(); }
        toast("THE DUNGEON'S BEAT IS YOURS");
    }
    ui.scr = SCR_SEQ;
    ui.k = 0;
    ui.dirty = 1;
}

/* ------------------------------------------------------------------ input --- */
static const char *const BD_DIFF[3] = {"GENTLE", "NORMAL", "HARD"}, *const BD_ENC[3] = {"OFTEN", "RARE", "NONE"};
enum { BP_ROOMS, BP_DIFF, BP_ENC, BP_TEMPO, BP_SOUNDS, BP_CODE, BP_GO, BP_LEAVE, BP_N };
static void bd_menu_input(int b)
{
    static const int N = 4;                      /* RESUME, NEW DUNGEON, KEEP THIS BEAT, BACK TO MY PROJECT */
    if (b == B_UP || b == B_DOWN) bdu.menu_row = (uint8_t)((bdu.menu_row + (b == B_DOWN ? 1 : N - 1)) % N);
    else if (b == B_B) bdu.menu = 0;
    else if (b == B_A) {
        bdu.menu = 0;
        if (bdu.menu_row == 1) { bdu.started = 0; bdu.row = 0; ui.scr = SCR_DUNGEON; }
        else if (bdu.menu_row == 2) bd_quit(1);
        else if (bdu.menu_row == 3) bd_quit(0);
    }
}
static void bd_input(int b, int ev)              /* the DUNGEON page */
{
    if (ev == EV_RELEASE) return;
    if (bdu.menu) { if (ev == EV_PRESS) bd_menu_input(b); return; }
    if (b == B_B && ev == EV_PRESS) { bdu.menu = 1; bdu.menu_row = 0; return; }
    if (!bdu.started) {                          /* the preparation */
        int d = b == B_RIGHT ? 1 : b == B_LEFT ? -1 : 0;
        if (b == B_UP || b == B_DOWN) bdu.row = (uint8_t)((bdu.row + (b == B_DOWN ? 1 : BP_N - 1)) % BP_N);
        if (d) switch (bdu.row) {
            case BP_ROOMS: bdu.len = bdu.len == 4 ? 6 : 4; break;
            case BP_DIFF: bdu.diff = (uint8_t)iclamp(bdu.diff + d, 0, 2); break;
            case BP_ENC: bdu.enc = (uint8_t)iclamp(bdu.enc + d, 0, 2); break;
            case BP_TEMPO: bdu.tempo ^= 1; break;
            case BP_SOUNDS: bdu.sounds ^= 1; break;
            case BP_CODE: bdu.code = (uint16_t)((bdu.code + (held(B_A) ? 100 : held(B_X) ? 10 : 1) * d + 10000) % 10000); break;
            default: break;
            }
        if (b == B_A && ev == EV_PRESS) {
            if (bdu.row == BP_LEAVE) bd_quit(0);
            else if (bdu.row == BP_GO) bd_descend();
            else if (bdu.row != BP_CODE) bdu.row = BP_GO;   /* (A on a setting: to DESCEND) */
        }
        return;
    }
    if (ev != EV_PRESS) return;
    if (bdg.phase == BD_ROLLING) {
        if (SDL_GetTicks() - bdu.roll_t < BD_ROLL_MS) return;
        bdg.phase = BD_DECIDE;                   /* (the die has landed: the key reads it) */
        return;
    }
    if (bdg.phase == BD_END) {
        if (b == B_A) { bdu.started = 0; bdu.row = 0; }
        return;
    }
    switch (bdg.phase) {
    case BD_DOOR:
        if (b == B_LEFT || b == B_RIGHT) bdg.role_choice = (uint8_t)((bdg.role_choice + (b == B_RIGHT ? 1 : BD_ROLES - 1)) % BD_ROLES);
        else if (b == B_X) { int r = bd_buy_shield(&bdg); bd_msg(r == -2 ? "YOU ALREADY HAVE A SHIELD" : r ? "NOT ENOUGH GOLD" : "SHIELD BOUGHT"); }
        else if (b == B_Y) {
            if (!bdg.current) bd_msg("PLAY AT LEAST ONE ROOM");
            else if (!bd_can_exit(&bdg)) bd_msg("SEALED DOOR: ONE MORE ROOM");
            else { bdg.rooms--; bdg.phase = BD_END; }
        } else if (b == B_A) bd_throw();
        break;
    case BD_DECIDE:
        if (b == B_X) {
            unsigned cost = bd_reroll_cost(&bdg);
            if (bdg.gold < cost) bd_msg("NOT ENOUGH GOLD TO REROLL");
            else { bdg.gold = (uint8_t)(bdg.gold - cost); bdg.rerolls++; bd_throw(); }
        } else if (b == B_A) {
            bdu.msg = 0;
            if (bdg.room[bdg.current].kind == BD_CRIT) {
                bdg.phase = BD_CRIT_PICK;
                bdu.crit_line = (uint8_t)find_line(&bdg, bdg.room[bdg.current].family, 15, 0);
            } else { bd_accept(&bdg); bd_enter_room(); }
        }
        break;
    case BD_CRIT_PICK:
        if (b == B_LEFT || b == B_RIGHT || b == B_UP || b == B_DOWN) {
            unsigned l = bdu.crit_line, n;
            int fw = b == B_RIGHT || b == B_DOWN;
            for (n = 0; n < 19; n++) { l = (l - 1 + (fw ? 1 : 18)) % 19 + 1; if (bd_crit_ok(&bdg, l)) break; }
            if (n < 19) bdu.crit_line = (uint8_t)l;
        } else if (b == B_A) { bd_crit_choose(&bdg, bdu.crit_line); bd_accept(&bdg); bd_enter_room(); }
        break;
    case BD_RESOLVED:
    case BD_COMPOSE:
        if (b == B_LEFT || b == B_RIGHT) bd_bless_step(&bdg, b == B_RIGHT ? 1 : -1);
        else if (b == B_A && !bdu.visited) {     /* the first time: to the music, compose the room's track */
            bdu.visited = 1;
            if (bdu.trk[bdg.current] >= 0) ui.k = bdu.trk[bdg.current];
            ui.scr = SCR_SEQ;
        } else if (b == B_A && bd_track_empty(bdg.current) && !bdu.empty) {
            bdu.empty = 1;
            bd_msg("EMPTY TRACK: A AGAIN TO GO ON");
        } else if (b == B_A) {
            bdu.msg = 0; bdu.exit_t = 0; bdu.empty = 0; bdu.hint[0] = 0;
            bd_finish_room(&bdg);
        } else if (b == B_Y) {
            if (!bd_can_exit(&bdg)) bd_msg("SEALED DOOR: ONE MORE ROOM");
            else if (bdu.exit_t && SDL_GetTicks() - bdu.exit_t < 4000) {
                bdu.exit_t = 0; bdu.msg = 0; bdu.hint[0] = 0;
                bd_bless_leave(&bdg);
                bdg.phase = BD_END;
            } else { bdu.exit_t = SDL_GetTicks() | 1u; bd_msg("TRACK DONE? Y AGAIN: LEAVE THE DUNGEON"); }
        }
        break;
    default: break;
    }
}
/* handle(): the game's own keys before SEGMENT's (1: taken) */
static int bd_handle(int b, int ev)
{
    if (!bdu.on) return 0;
    if (held(B_SEL) && ev == EV_PRESS && (b == B_LEFT || b == B_RIGHT)) {
        int i = 0;
        ui.sel_used = 1;
        while (i < 6 && BD_SCRS[i] != ui.scr) i++;
        if (ntr == 0) { ui.scr = SCR_DUNGEON; bd_msg("NO TRACK YET: OPEN A DOOR"); return 1; }
        i = (i % 6 + (b == B_RIGHT ? 1 : 5)) % 6;
        if (ui.scr == SCR_FX) { IN[0]->punch(-1); ui.fx_btn = -1; }
        ui.scr = BD_SCRS[i];
        return 1;
    }
    if (held(B_SEL) && ev == EV_PRESS && b == B_START) {   /* the game's menu, wherever you are */
        ui.sel_used = 1;
        ui.scr = SCR_DUNGEON;
        bdu.menu = 1;
        bdu.menu_row = 0;
        return 1;
    }
    if (ui.scr == SCR_DUNGEON) {
        if (b == B_SEL) return 0;
        if (held(B_SEL)) return 0;
        if (b == B_START && ev == EV_PRESS && ntr > 0) return 0;   /* (play / stop as everywhere) */
        if ((b == B_L1 || b == B_R1) && ntr > 0 && !bdu.menu) return 0;
        bd_input(b, ev);
        return 1;
    }
    if ((b == B_L1 || b == B_R1) && ntr == 0) return 1;
    return 0;
}

/* ------------------------------------------------------------------ drawing --- */
static void bd_header(void)
{
    sb_noshadow = 1;
    fill(0, 0, SW, 28, BD_INK);
    fill(0, 27, SW, 1, BD_PAPER);
    fill(0, 29, SW, 1, BD_DARK);
    bd_jt(6, 1, "Beat", BD_PAPER, 0);
    bd_jt(6 + bd_jw("Beat ", 0), 1, "&", BD_RED, 0);
    bd_jt(6 + bd_jw("Beat & ", 0), 1, "Bards", BD_PAPER, 0);
    int x = 150;
    for (int i = 0; i < 6; i++) {
        int w = (int)strlen(BD_SCR_NAME[i]) * FONT_S_W + 8, on = BD_SCRS[i] == ui.scr;
        if (on) fill(x, 4, w, 20, BD_PAPER);
        text_at(x + 4, 6, BD_SCR_NAME[i], on ? BD_INK : (ntr || !i ? BD_PAPER : BD_DIM), 0);
        x += w + 2;
    }
    char s[64];
    if (ui.scr != SCR_DUNGEON && bdu.hint[0]) {
        snprintf(s, sizeof s, "%.24s", bdu.hint);
        text_at(SW - 8 - (int)strlen(s) * FONT_S_W, 6, s, BD_RED, 0);
    } else if (bdu.started) {
        snprintf(s, sizeof s, "GOLD %d/%d  %d BPM", bdg.gold, bd_purse(&bdg), g_get(G_BPM));
        text_at(SW - 8 - (int)strlen(s) * FONT_S_W, 6, s, BD_GOLD, 0);
    }
    sb_noshadow = 0;
}
static void bd_die(int cx, int cy, int R, int v, int spin, rgb_t c)   /* a D20 seen from above: a hexagon, its faces */
{
    int px[6], py[6];
    float a0 = spin * 0.37f;
    for (int i = 0; i < 6; i++) {
        float a = a0 + i * 1.0471976f;
        px[i] = cx + (int)(R * cosf(a));
        py[i] = cy + (int)(R * sinf(a));
    }
    int tx[3], ty[3];
    for (int i = 0; i < 3; i++) {
        float a = a0 + 0.5235988f + i * 2.0943951f;
        tx[i] = cx + (int)(R * 0.55f * cosf(a));
        ty[i] = cy + (int)(R * 0.55f * sinf(a));
    }
    col(BD_DARK);
    for (int r = R - 1; r > 0; r -= 2) { (void)r; }
    col(c);
    for (int i = 0; i < 6; i++) {
        SDL_RenderDrawLine(ren, px[i], py[i], px[(i + 1) % 6], py[(i + 1) % 6]);
        SDL_RenderDrawLine(ren, px[i] + 1, py[i], px[(i + 1) % 6] + 1, py[(i + 1) % 6]);
    }
    for (int i = 0; i < 3; i++) {
        SDL_RenderDrawLine(ren, tx[i], ty[i], tx[(i + 1) % 3], ty[(i + 1) % 3]);
        SDL_RenderDrawLine(ren, tx[i], ty[i], px[(2 * i + 1) % 6], py[(2 * i + 1) % 6]);
        SDL_RenderDrawLine(ren, tx[i], ty[i], px[(2 * i) % 6], py[(2 * i) % 6]);
    }
    char s[4];
    snprintf(s, sizeof s, "%d", v);
    bd_jc(cx + 1, cy - BD_J24_H / 2 - 1, s, c, 0);
}
static const char *bd_kind_name(unsigned k)
{
    return k == BD_CALM ? "CALM ROOM" : k == BD_CURSED ? "CURSED ROOM" : k == BD_CRIT ? "CRITICAL HIT" : k == BD_DISASTER ? "DISASTER" : "";
}
static void bd_status(int y)                     /* pressure, purse, shield */
{
    char s[64];
    snprintf(s, sizeof s, "PRESSURE %d   GOLD %d/%d%s   ROOM %d/%d", bdg.pressure, bdg.gold, bd_purse(&bdg),
             bdg.shield ? "   SHIELD" : "", bdg.current + 1, bd_limit(&bdg));
    text_at(20, y, s, BD_DIM, 0);
}
static void bd_draw_prep(void)
{
    bd_pic(BDI_COVER, SW - 420 - 12, 40);
    bd_frame(SW - 420 - 14, 38, 424, 319, BD_PAPER);
    bd_jc(110, 40, "Beat", BD_PAPER, 1);
    bd_jc(110, 84, "&", BD_RED, 1);
    bd_jc(110, 124, "Bards", BD_PAPER, 1);
    fill(16, 176, 190, 1, BD_PAPER);
    text_c(110, 182, "A ROLE-PLAYING GAME", BD_PAPER, 0);
    text_c(110, 198, "FOR BEATMAKERS", BD_PAPER, 0);
    fill(16, 218, 190, 1, BD_PAPER);
    static const char *const LAB[BP_N] = {"ROOMS", "DIFFICULTY", "ENCOUNTERS", "TEMPO", "SOUNDS", "CODE", "DESCEND", "LEAVE THE GAME"};
    char v[24];
    for (int i = 0; i < BP_N; i++) {
        int y = 228 + i * 22, on = bdu.row == i;
        switch (i) {
        case BP_ROOMS: snprintf(v, sizeof v, "%d", bdu.len); break;
        case BP_DIFF: snprintf(v, sizeof v, "%s", BD_DIFF[bdu.diff % 3]); break;
        case BP_ENC: snprintf(v, sizeof v, "%s", BD_ENC[bdu.enc % 3]); break;
        case BP_TEMPO: snprintf(v, sizeof v, "%s", bdu.tempo ? "IMPOSED" : "FREE"); break;
        case BP_SOUNDS: snprintf(v, sizeof v, "%s", bdu.sounds ? "AUTO" : "YOURS"); break;
        case BP_CODE: snprintf(v, sizeof v, "%04d", bdu.code); break;
        default: v[0] = 0;
        }
        if (on) fill(12, y - 2, 186, 20, BD_PAPER);
        rgb_t c = on ? BD_INK : i >= BP_GO ? (i == BP_GO ? BD_GOLD : BD_DIM) : BD_PAPER;
        text_at(18, y, LAB[i], c, 0);
        if (v[0]) text_at(194 - (int)strlen(v) * FONT_S_W, y, v, on ? BD_INK : BD_GOLD, 0);
    }
    bd_wrap(SW - 432, 372, 420, 3, "One project, one dungeon. One track, one room. A D20 to decide the rule you compose it by.", BD_PAPER, 1);
    bd_key(16, SH - 26, "A", "choose");
    bd_key(120, SH - 26, "U/D", "row  L/R change (CODE: +X x10, +A x100)");
    bd_key(SW - 90, SH - 26, "B", "menu");
}
static void bd_draw_door(void)
{
    int door = (int)((bdg.code + bdg.current * 3u) % BD_NDOORS);
    bd_pic(BDI_DOOR_COULOIR + door, 24, 44);
    bd_frame(22, 42, 188, 280, BD_PAPER);
    char s[64];
    snprintf(s, sizeof s, "Room %d", bdg.current + 1);
    bd_jt(232, 38, s, BD_PAPER, 1);
    bd_wrap(232, 92, 392, 5, bd_t_door(&bdg), BD_PAPER, 1);
    text_at(232, 214, "WHAT ROLE FOR YOUR TRACK?", BD_GOLD, 0);
    for (int i = 0; i < BD_ROLES; i++) {
        int x = 232 + (i % 3) * 132, y = 234 + (i / 3) * 28, on = i == bdg.role_choice;
        if (on) fill(x - 4, y - 3, 128, 24, BD_PAPER);
        bd_bt(x, y, bd_t_role(&bdg, (unsigned)i), on ? BD_INK : BD_PAPER);
    }
    snprintf(s, sizeof s, "table: %s", bd_t_table(&bdg, bd_role_family_of(bdg.role_choice)));
    text_at(232, 318, s, BD_DIM, 0);
    bd_status(340);
    if (bdg.tempo_mode && !bdg.current) { snprintf(s, sizeof s, "TEMPO IMPOSED: %u BPM", bd_tempo_bpm(&bdg)); text_at(20, 356, s, BD_GOLD, 0); }
    bd_key(16, SH - 26, "A", "throw the D20");
    bd_key(180, SH - 26, "L/R", "role");
    bd_key(290, SH - 26, "X", "shield (1 gold)");
    bd_key(470, SH - 26, "Y", "leave");
}
static void bd_draw_roll(void)
{
    Uint32 t = SDL_GetTicks() - bdu.roll_t;
    const struct bd_room *r = &bdg.room[bdg.current];
    int tumbling = t < BD_TUMBLE_MS;
    int v = tumbling ? (int)(1 + (t / 70 * 7) % 20) : r->nat;
    int y = tumbling ? 160 + (int)(60.0f * fabsf(cosf(t * 0.006f)) * (1.0f - t / (float)BD_TUMBLE_MS)) - 30 : 160;
    bd_jc(SW / 2, 50, "Fate", BD_PAPER, 1);
    bd_die(SW / 2, y + 80, 80, v, tumbling ? (int)(t / 40) : 0, tumbling ? BD_PAPER : (r->nat == 20 ? BD_GOLD : r->nat == 1 ? BD_RED : BD_PAPER));
    if (t >= BD_ROLL_MS) bdg.phase = BD_DECIDE;
}
static void bd_draw_rule(int x, int y, int w, unsigned family, unsigned line, rgb_t c)
{
    char s[64];
    snprintf(s, sizeof s, "%s", bd_t_rule(&bdg, family, line));
    bd_jt(x, y, s, c, 0);
    bd_wrap(x, y + 32, w, 5, bd_t_rule_text(&bdg, family, line), BD_PAPER, 1);
}
static void bd_draw_decide(void)
{
    const struct bd_room *r = &bdg.room[bdg.current];
    char s[96];
    bd_frame(20, 44, 150, 170, BD_PAPER);
    text_c(95, 52, "FATE", BD_DIM, 0);
    bd_die(95, 136, 54, r->nat, 0, r->nat == 20 ? BD_GOLD : r->nat == 1 ? BD_RED : BD_PAPER);
    snprintf(s, sizeof s, "%d %+d = %d", r->nat, r->mod - r->nat, r->mod);
    text_c(95, 194, r->kind == BD_CRIT || r->kind == BD_DISASTER ? "" : s, BD_DIM, 0);
    rgb_t kc = r->kind == BD_CURSED || r->kind == BD_DISASTER ? BD_RED : r->kind == BD_CRIT ? BD_GOLD : BD_PAPER;
    bd_frame(190, 44, 432, 200, BD_PAPER);
    snprintf(s, sizeof s, "%s  -  %s  -  %s", bd_kind_name(r->kind), bd_t_role(&bdg, r->role), bd_t_table(&bdg, r->family));
    text_at(204, 52, s, kc, 0);
    if (r->kind == BD_CRIT) bd_wrap(204, 80, 404, 6, "A natural 20! Take any rule of your table, or a free room with no constraint. +1 gold.", BD_GOLD, 1);
    else bd_draw_rule(204, 74, 404, r->family, r->line, kc);
    bd_frame(190, 256, 432, 96, BD_DIM);
    bd_wrap(204, 266, 404, 4, bd_t_room(&bdg), BD_DIM, 0);
    if (r->kind == BD_CURSED || r->kind == BD_DISASTER) text_at(20, 230, "A CURSE WILL STRIKE", BD_RED, 0);
    bd_status(370);
    snprintf(s, sizeof s, "reroll (%u gold)", bd_reroll_cost(&bdg));
    bd_key(16, SH - 26, "A", r->kind == BD_CRIT ? "pick your rule" : "accept: enter the room");
    bd_key(300, SH - 26, "X", s);
}
static void bd_draw_crit(void)
{
    const struct bd_room *r = &bdg.room[bdg.current];
    char s[48];
    bd_jc(SW / 2, 40, "Critical hit", BD_GOLD, 1);
    snprintf(s, sizeof s, "Rule %d of the %s table", bdu.crit_line, bd_t_table(&bdg, r->family));
    text_c(SW / 2, 96, s, BD_DIM, 0);
    bd_frame(60, 124, 520, 220, BD_GOLD);
    bd_draw_rule(80, 136, 480, r->family, bdu.crit_line, BD_GOLD);
    bd_key(16, SH - 26, "A", "take this rule");
    bd_key(220, SH - 26, "L/R", "another free rule");
}
static void bd_draw_room(void)
{
    const struct bd_room *r = &bdg.room[bdg.current];
    char s[96];
    rgb_t kc = r->kind == BD_CURSED || r->kind == BD_DISASTER ? BD_RED : r->kind == BD_CRIT ? BD_GOLD : BD_PAPER;
    snprintf(s, sizeof s, "Room %d", bdg.current + 1);
    bd_jt(20, 36, s, BD_PAPER, 1);
    snprintf(s, sizeof s, "TRACK %d  -  %s  -  %s", bdu.trk[bdg.current] + 1, bd_t_role(&bdg, r->role), bd_kind_name(r->kind));
    text_at(20, 88, s, kc, 0);
    bd_frame(20, 112, 380, 170, BD_PAPER);
    bd_draw_rule(34, 122, 352, r->family, r->line, kc);
    int y = 296;
    if (r->curse && r->curse != BD_C_SURSIS) {
        snprintf(s, sizeof s, "%s", bd_t_curse(&bdg, r->curse));
        bd_bt(20, y, s, BD_RED);
        y += 24;
        if (r->curse == BD_C_BLOCKED) { text_at(20, y, "Your shield took the curse.", BD_PAPER, 0); y += 18; }
        else if (r->target == BD_TARGET_DUNGEON) { text_at(20, y, "A door seals: one more room before you may leave.", BD_PAPER, 0); y += 18; }
    } else if (r->curse == BD_C_SURSIS) { bd_bt(20, y, "Reprieve: the curse spares you (+1 gold)", BD_GOLD); y += 24; }
    for (int i = 0; i < 2; i++) if (bdu.note[i][0]) { text_at(20, y, bdu.note[i], i ? BD_DIM : BD_PAPER, 0); y += 18; }
    if (r->creature) {
        bd_pic(BDI_CREA0 + (r->creature - 1) % 6, 470, 112);
        bd_frame(468, 110, 114, 114, BD_PAPER);
        bd_wrap(420, 232, 210, 2, bd_t_creature(&bdg, r->creature), BD_PAPER, 1);
        bd_wrap(420, 280, 210, 2, bd_t_creature_level(&bdg, r->creature, r->force), BD_DIM, 0);
    } else if (bd_blessed_here(&bdg)) {
        bd_pic(BDI_FOUNTAIN, 440, 96);
        bd_jc(524, 270, "Blessing", BD_GOLD, 0);
        if (bdg.bless_pick) snprintf(s, sizeof s, "rework track %d freely", bdg.bless_pick);
        else snprintf(s, sizeof s, "L/R: which track to rework");
        text_c(524, 300, s, BD_GOLD, 0);
    }
    bd_status(SH - 52);
    bd_key(16, SH - 26, "A", !bdu.visited ? "compose the track" : "next door");
    bd_key(260, SH - 26, "Y", "leave the dungeon");
    bd_key(SW - 90, SH - 26, "B", "menu");
}
static void bd_draw_end(void)
{
    char s[64];
    bd_pic(BDI_SORTIE, 20, 60);
    bd_frame(18, 58, 196, 292, BD_PAPER);
    bd_jc(SW / 2 + 100, 40, "You survived.", BD_PAPER, 1);
    static const char *const L[4] = {"ROOMS", "CURSES", "CRITICAL HITS", "GOLD LEFT"};
    int v[4] = {bdg.rooms, bdg.curses_taken, bdg.crits, bdg.gold};
    for (int i = 0; i < 4; i++) {
        int x = 250 + (i % 2) * 190, y = 110 + (i / 2) * 70;
        text_at(x, y, L[i], BD_DIM, 0);
        snprintf(s, sizeof s, "%d", v[i]);
        bd_jt(x, y + 16, s, BD_GOLD, 1);
    }
    if (bdg.blessed) text_at(250, 250, "BLESSED", BD_GOLD, 0);
    bd_wrap(250, 276, 370, 4, bd_t_end(&bdg), BD_PAPER, 1);
    snprintf(s, sizeof s, "DUNGEON CODE %04d", bdg.code);
    text_at(250, 370, s, BD_DIM, 0);
    bd_key(16, SH - 26, "A", "a new dungeon");
    bd_key(220, SH - 26, "B", "menu: keep this beat / back to your project");
}
static void bd_draw_menu(void)
{
    static const char *const M[4] = {"RESUME", "A NEW DUNGEON", "LEAVE: KEEP THIS BEAT", "LEAVE: BACK TO MY PROJECT"};
    fill(150, 130, 340, 200, BD_INK);
    bd_frame(150, 130, 340, 200, BD_PAPER);
    bd_jc(SW / 2, 136, "Pause", BD_PAPER, 0);
    for (int i = 0; i < 4; i++) {
        int y = 186 + i * 30, on = i == bdu.menu_row;
        if (on) fill(170, y - 4, 300, 26, BD_PAPER);
        bd_bc(SW / 2, y, M[i], on ? BD_INK : i >= 2 ? BD_GOLD : BD_PAPER);
    }
}
static void bd_page(void)                        /* the DUNGEON page */
{
    if (!bdu.started) bd_draw_prep();
    else switch (bdg.phase) {
        case BD_DOOR: bd_draw_door(); break;
        case BD_ROLLING: bd_draw_roll(); break;
        case BD_DECIDE: bd_draw_decide(); break;
        case BD_CRIT_PICK: bd_draw_crit(); break;
        case BD_RESOLVED: case BD_COMPOSE: bd_draw_room(); break;
        case BD_END: bd_draw_end(); break;
        default: break;
        }
    if (bdu.msg && SDL_GetTicks() - bdu.msg_t < 2500) {
        int w = (int)strlen(bdu.msg) * FONT_S_W + 24;
        fill(SW / 2 - w / 2, SH - 62, w, 24, BD_RED);
        text_c(SW / 2, SH - 58, bdu.msg, BD_PAPER, 0);
    }
    if (bdu.menu) bd_draw_menu();
}
