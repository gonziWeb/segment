/* SPDX-License-Identifier: GPL-3.0-only
 * SEGMENT: BEAT & BARDS (Gonzi Audio), the FM-1 port's game (gonziWeb/beat-and-dungeon-fm1, branch bards, GPL-3.0) on
 * SEGMENT. Included by main.c (before handle()). Four bards are four tracks (drums, bass, melody, texture: SEGMENT's
 * D1, S1, S2, S3; a weapon's second track opens S4 / S5): a destiny (tempo, key, chords, a D6 per bard and a trait),
 * the village (a scroll, the recipe or free, per track: pattern A), then 2 to 5 biomes, each a new section (pattern B,
 * C ...: a mood, a D4 for its chords, a small map to walk with encounters, a merchant, a chest, events), and the tavern
 * (the song: SEGMENT's chain). Two ways to play: "Me" (the page says what to compose; tempo and key are set) or "Game"
 * (the game writes everything itself: src/bards_gb_seg.c).
 * The rules (third_party/bards: bards.h, bards_rules.c, bards_data.inc) and the page's logic (the list of what can be
 * done, its labels, its actions: ui_bards.c's bo_build, bo_label, bo_do) are the FM-1 port's, unchanged; the drawing
 * is SEGMENT's, at 640 x 480, in the game's 1-bit night look (VT323, Jacquard 24, the site's engravings:
 * src/bards_gfx.h, tools/gen_bards.py). Entering saves the project that was open (bards_before.sbx); leaving keeps
 * the journey's song or goes back to it. */
#include "../third_party/bards/bards.h"
#include "../third_party/bards/bards_rules.c"
#include "bards_gfx.h"

#define SCR_DUNGEON SCR_N                        /* the game's own page (outside SEGMENT's list) */
static const int BD_SCRS[6] = {SCR_DUNGEON, SCR_SEQ, SCR_LIVE, SCR_FX, SCR_SOUND, SCR_MIX};
static const char *const BD_SCR_NAME[6] = {"BARDS", "SEQ", "LIVE", "FX", "SOUND", "MIX"};
#define BB_TUMBLE_MS 1100u      /* the D20 falls and tumbles */
#define BB_ROLL_MS 1500u        /* .. and rests on its number */
#define BB_REVEAL_MS 650u       /* the destiny: a bard's D6 every .. */

static struct bb_game bbg;
static char bd_hint[48];                         /* the line the music pages show while you compose */
static struct { uint8_t on, menu, menu_row, bag, bag_cur; } bdu;   /* bag: the cards view (X) */
static rgb_t bd_save_pal[40];                    /* SEGMENT's colours, while the game wears its own */
static SDL_Texture *bd_tfs, *bd_tfb, *bd_tj40, *bd_tj24, *bd_tpic[BDI_N], *bd_font_s_seg;
static const rgb_t BD_INK = {23, 19, 15}, BD_PAPER = {233, 223, 196}, BD_RED = {214, 80, 66}, BD_GOLD = {214, 170, 80},
                   BD_DIM = {154, 143, 118}, BD_DARK = {52, 46, 38}, BD_DEEP = {12, 10, 8};
static int bd_active(void) { return bdu.on; }
static void bd_strcpy(char *d, const char *s, size_t n) { if (n) snprintf(d, n, "%s", s); }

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


/* ------------------------------------------------------------------ the music: SEGMENT's tracks --- */
#include "bards_gb_seg.c"                        /* the game does all: it writes on the bards' tracks */
static void bb_fx_new(void)   /* (audio locked) a journey begins: an empty project, the four bards' tracks */
{
    static const int TYPE[4] = {TT_DRM, TT_SYN, TT_SYN, TT_SYN};
    if (playing()) transport(0);
    project_new();
    ntr = 0;
    for (int k = 0; k < 6; k++) bg_ph[k] = -1;
    for (int k = 0; k < 4; k++) {
        int i = tr_add(TYPE[k]);
        if (i < 0) continue;
        int ph = trp[i];
        bg_ph[k] = (int8_t)ph;
        PT(ph)->p[P_SLEN] = BG_T;
        PT(ph)->p[P_SDIV] = 2;
        ph_api(ph)->param_changed(ph_k(ph), P_SLEN);
    }
    mutes_apply();
    pat_cur = 0;
    pat_queue = -1;
    chain_on = 0;
    ui.k = 0;
    ui.dirty = 1;
}
static void bb_fx_destiny(void)   /* the tempo and the key (each track's SCALE: the keys play in it) */
{
    g_set(G_BPM, iclamp((int)bbg.tempo, GP[G_BPM].min, GP[G_BPM].max));
    for (int k = 0; k < 4; k++)
        if (bg_ph[k] >= 0) { PT(bg_ph[k])->p[P_ROOT] = (int16_t)bbg.note; PT(bg_ph[k])->p[P_SCALE] = (int16_t)(bbg.mode ? 1 : 2); }
}

/* ------------------------------------------------------------------ words (ui_bards.c's) --- */
static const char *const BB_SHARP[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
static const char *const BB_FLAT[12] = {"C", "Db", "D", "Eb", "E", "F", "Gb", "G", "Ab", "A", "Bb", "B"};
static int bb_flat(void) { int r = bbg.note; return bbg.mode ? (r == 5 || r == 10 || r == 3 || r == 8 || r == 1) : (r == 2 || r == 7 || r == 0 || r == 5 || r == 10); }
static const char *bb_note(int n) { return (bb_flat() ? BB_FLAT : BB_SHARP)[n % 12]; }
static void bb_cat(char *b, const char *s) { size_t n = strlen(b); if (n < 95u) bd_strcpy(b + n, s, 96u - n); }   /* (b: 96 bytes) */
static void bb_catn(char *b, int32_t v) { char n[12]; snprintf(n, sizeof n, "%d", (int)v); bb_cat(b, n); }
static void bb_chords(char *b, const struct bb_section *x)   /* "Am F C G" */
{
    int i, d, r, m, s;
    for (i = 0; i < 4; i++) {
        bb_chord(&bbg, x, i, &d, &r, &m, &s);
        if (i) bb_cat(b, " ");
        bb_cat(b, bb_note(r));
        bb_cat(b, s ? "sus" : m ? "m" : "");
    }
}
static const char *bb_track(int b) { return bb_str(bb_t_track[b & 3]); }
static void bb_hint(const char *a, const char *b)
{
    bd_hint[0] = 0;
    bd_strcpy(bd_hint, a, sizeof bd_hint);
    if (b) { bd_strcpy(bd_hint + strlen(bd_hint), ": ", sizeof bd_hint - strlen(bd_hint)); bd_strcpy(bd_hint + strlen(bd_hint), b, sizeof bd_hint - strlen(bd_hint)); }
    for (char *p = bd_hint; *p; p++) if (*p >= 'a' && *p <= 'z') *p = (char)(*p - 32);
}

/* ------------------------------------------------------------------ the page's list (ui_bards.c's) --- */
enum { BO_MAX = 16 };
enum bo_kind {
    BO_FATE, BO_VILLAGE, BO_VILLAGE_OPT, BO_COMPOSED, BO_ROAD, BO_ROAD_THEME, BO_REROLL, BO_OK, BO_APPR, BO_HELP, BO_CARD,
    BO_ROLL, BO_PRIME, BO_OFFER, BO_FREE, BO_SAC, BO_SECOND, BO_LOADED, BO_DOSE, BO_UNDO, BO_BUY, BO_EV, BO_CUT,
    BO_REFRAIN, BO_NEW, BO_EXIT, BO_BAG, BO_ON, BO_CANCEL, BO_DISCARD, BO_HAND,
    BO_SET, BO_LEAVE                             /* (SEGMENT: the preparation's settings; leave the game) */
};
struct bo { uint8_t kind; int8_t arg; };
static struct {
    uint8_t on, started, confirm, cur, top, nopt, pose;
    uint8_t gbok;
    uint16_t seq;
    uint8_t arm;
    char hm[28];
    uint32_t roll_t, reveal_t, sig;
    const char *msg;
    struct bo opt[BO_MAX + 6];
} bbu;
static void bo_add(uint32_t kind, int arg) { if (bbu.nopt < BO_MAX) { bbu.opt[bbu.nopt].kind = (uint8_t)kind; bbu.opt[bbu.nopt].arg = (int8_t)arg; bbu.nopt++; } }
static void bo_build(void)
{
    const struct bb_game *g = &bbg;
    const struct bb_enc *e = &g->enc;
    int i;
    bbu.nopt = 0;
    switch (g->screen) {
    case BB_PREP: bo_add(BO_FATE, 0); break;
    case BB_DESTINY: if (g->revealed >= 4) bo_add(BO_VILLAGE, 0); break;
    case BB_VILLAGE:
        for (i = bb_scrolls_offered(g) ? 0 : 2; i < 4; i++) bo_add(BO_VILLAGE_OPT, i);
        bo_add(BO_COMPOSED, 0);
        break;
    case BB_PASSAGE:
        for (i = 0; i < 2; i++) { bo_add(BO_ROAD, i); if (bb_passage_kind(g) == 1) bo_add(BO_ROAD_THEME, i); }
        if (g->advanced && !g->pass_rerolled) bo_add(BO_REROLL, 0);
        break;
    case BB_TAVERN:
        for (i = 0; i < g->nsec; i++) bo_add(BO_REFRAIN, i);
        bo_add(BO_NEW, 0);
        break;
    case BB_BIOME:
        switch (g->act) {
        case BB_INFO: case BB_CHEST: case BB_EVRESULT: case BB_ROLE: bo_add(BO_OK, 0); break;
        case BB_BREAK: for (i = 0; i < 4; i++) bo_add(BO_CUT, i); break;
        case BB_MERCHANT: for (i = 0; i < 3; i++) if (g->offer[i] >= 0) bo_add(BO_BUY, i); bo_add(BO_OK, 0); break;
        case BB_EVENT: bo_add(BO_EV, 0); bo_add(BO_EV, 1); break;
        case BB_ENC:
            if (e->step == 0) {
                for (i = 0; i < 3; i++) bo_add(BO_APPR, i);
                bo_add(BO_HELP, 0); bo_add(BO_CARD, 0); bo_add(BO_ROLL, 0);
            } else if (e->step == 1) {
                if (e->prime == BB_PRIME_ASK) { bo_add(BO_PRIME, 0); bo_add(BO_PRIME, 1); break; }
                for (i = 0; i < e->noffers; i++) bo_add(BO_OFFER, i);
                if (e->crit) bo_add(BO_FREE, 0);
                if (!e->ok) {
                    for (i = 0; i < g->ncards; i++) bo_add(BO_SAC, i);
                    if (bb_has(g, BB_SECOND) >= 0) bo_add(BO_SECOND, 0);
                    if (bb_has(g, BB_LOADED) >= 0) bo_add(BO_LOADED, 0);
                }
            } else if (e->step == 2) for (i = 0; i < BB_DOSES; i++) bo_add(BO_DOSE, i);
            else { bo_add(BO_OK, 0); bo_add(BO_UNDO, 0); }
            break;
        default:   /* walking */
            if (bb_hand_full(g)) { for (i = 0; i < g->ncards; i++) bo_add(BO_DISCARD, i); break; }
            if (bbu.pose) { for (i = 0; i < 4; i++) bo_add(BO_ON, i); bo_add(BO_CANCEL, 0); break; }
            if (g->map.pos == g->map.out) bo_add(BO_EXIT, 0);
            for (i = 0; i < 4; i++) if (g->hand[i] == 1 && g->htrk[i]) bo_add(BO_HAND, i);   /* an Ambidextre: which track plays here */
            for (i = 0; i < g->ncards; i++) bo_add(BO_BAG, i);
            break;
        }
        break;
    }
    if (bbu.cur >= bbu.nopt) bbu.cur = bbu.nopt ? bbu.nopt - 1u : 0u;
    if (bbu.cur < bbu.top) bbu.top = bbu.cur;
}
static void bo_label(char *b, const struct bo *o)
{
    const struct bb_game *g = &bbg;
    const struct bb_enc *e = &g->enc;
    int a = o->arg, c;
    b[0] = 0;
    switch (o->kind) {
    case BO_FATE: bb_cat(b, bbu.confirm ? "OCT+ again: tracks 1-4 cleared" : "Let fate decide"); break;
    case BO_VILLAGE: bb_cat(b, "To the village"); break;
    case BO_VILLAGE_OPT:
        c = bb_village_choice(g, bb_vbard(g), a);
        if (c < BB_RECIPE) { bb_cat(b, "Scroll: "); bb_cat(b, bb_str(bb_t_scroll[bb_vbard(g)][c][0])); }
        else bb_cat(b, c == BB_RECIPE ? "The recipe" : "Free");
        break;
    case BO_COMPOSED: bb_cat(b, g->vsel < 0 ? "(pick, then compose)" : "It's composed"); break;
    case BO_ROAD: case BO_ROAD_THEME:
        bb_cat(b, bb_str(bb_t_biome[g->pass_biome[a]]));
        if (g->pass_role[a] >= 0) { bb_cat(b, " - "); bb_cat(b, bb_str(bb_t_role[g->pass_role[a]][0])); }
        else if (bb_passage_kind(g) == 1) bb_cat(b, o->kind == BO_ROAD_THEME ? " - back to the theme" : " - go on");
        break;
    case BO_REROLL: bb_cat(b, "Reroll the roles (once)"); break;
    case BO_OK: bb_cat(b, g->act == BB_MERCHANT ? "Leave" : g->act == BB_ENC ? "Continue" : "Done"); break;
    case BO_APPR:
        c = bb_appr_bard(g, a);
        bb_cat(b, bb_str(bb_t_appr[bb_sec((struct bb_game *)g)->biome][e->idx][a]));
        bb_cat(b, bb_approach_open(g, a) ? (c == e->bard ? " <" : "") : " (led)");
        break;
    case BO_HELP: bb_cat(b, "Help +2: "); bb_cat(b, e->help < 0 ? "none" : bb_str(bb_t_bard[e->help])); break;
    case BO_CARD: bb_cat(b, "Card +2: "); bb_cat(b, e->card_slot < 0 ? "none" : bb_str(bb_t_card[g->cards[e->card_slot]][0])); break;
    case BO_ROLL: bb_cat(b, e->bard < 0 ? "(pick a bard)" : "ROLL THE D20"); break;
    case BO_PRIME: bb_cat(b, a ? "Draw a card" : "Take 2 gold"); break;
    case BO_OFFER: bb_cat(b, bb_str(bb_t_transfo[e->bard][e->offers[a]])); break;
    case BO_FREE: bb_cat(b, "My own idea"); break;
    case BO_SAC: c = g->cards[a]; bb_cat(b, "Sacrifice "); bb_cat(b, bb_str(bb_t_card[c][0])); bb_cat(b, bb_sacrifice_bonus(g, c) == 4 ? " +4" : " +2"); break;
    case BO_SECOND: bb_cat(b, "Second chance: another"); break;
    case BO_LOADED: bb_cat(b, "Loaded die: roll again"); break;
    case BO_DOSE: bb_cat(b, bb_str(bb_t_dose[a][0])); bb_cat(b, ": "); bb_cat(b, bb_str(bb_t_dose[a][1])); break;
    case BO_UNDO: bb_cat(b, "Undo the change"); break;
    case BO_BUY: c = g->offer[a]; bb_cat(b, bb_str(bb_t_card[c][0])); bb_cat(b, " - "); bb_catn(b, bb_price(c)); bb_cat(b, " gold"); break;
    case BO_EV: bb_cat(b, bb_str(bb_t_event[g->event][1 + a])); for (c = 0; b[c]; c++) if (b[c] == ':') b[c] = 0; break;
    case BO_CUT: bb_cat(b, "Mute the "); bb_cat(b, bb_track(a)); break;
    case BO_REFRAIN:
        bb_cat(b, a == g->refrain ? "> " : "  ");
        bb_cat(b, bb_str(bb_t_biome[g->sec[a].biome]));
        bb_cat(b, " - "); bb_catn(b, g->sec[a].ok); bb_cat(b, g->sec[a].ok == 1 ? " win" : " wins");
        if (a == g->advised) bb_cat(b, " *");
        break;
    case BO_NEW: bb_cat(b, "New journey"); break;
    case BO_EXIT: bb_cat(b, "EXIT the biome"); break;
    case BO_BAG: case BO_DISCARD:
        c = g->cards[a];
        bb_cat(b, o->kind == BO_DISCARD ? "Throw away " : "");
        bb_cat(b, bb_str(bb_t_card[c][0])); bb_cat(b, " ("); bb_cat(b, bb_str(bb_t_kind[bb_card_kind[c]])); bb_cat(b, ")");
        break;
    case BO_ON: bb_cat(b, "On the "); bb_cat(b, bb_track(a)); break;
    case BO_CANCEL: bb_cat(b, "Cancel"); break;
    case BO_HAND:
        bb_cat(b, bb_track(a)); bb_cat(b, " plays: track ");
        bb_catn(b, ((bb_sec((struct bb_game *)g)->two >> a) & 1 ? g->htrk[a & 3] : a) + 1);
        break;
    default: break;
    }
}
/* the game does all: the change won (or suffered) written on the bard's track, the card played before the roll too */
static void bg_enc(const int acc[4])
{
    const struct bb_enc *e = &bbg.enc;
    int c = e->card, k;
    bbu.gbok = 0;
    if (bbg.act != BB_ENC || e->step != 3) return;
    if (e->tr >= 0 && bg_change(e->bard, e->tr, e->dose)) bbu.gbok |= 1;
    if (c >= 0) {
        k = bb_card_kind[c];
        if ((k == 0 || k == 2) ? bg_card(e->bard, c) : k == 4 ? bg_harm(c, acc) : k == 1 ? bbg.htrk[e->bard & 3] != 0 : 0) bbu.gbok |= 2;
    }
}
static void bo_do(const struct bo *o)
{
    struct bb_game *g = &bbg;
    struct bb_enc *e = &g->enc;
    int a = o->arg, c, acc[4], was = g->screen;
    bbu.msg = 0;
    bg_acc(g->nsec ? bb_sec(g) : 0, acc);              /* (the chords before a harmony card) */
    switch (o->kind) {
    case BO_FATE:
        if (!bbu.confirm) { bbu.confirm = 1; break; }
        if (playing()) { bbu.msg = "STOP TO BEGIN"; break; }
        bbu.confirm = 0;
        bb_fx_new();
        bg_new();
        bb_destiny(g);
        bg_sounds();                                  /* (SEGMENT: new tracks, a sound for each role either way) */
        bb_fx_destiny();
        bbu.reveal_t = SDL_GetTicks();
        break;
    case BO_VILLAGE: bb_to_village(g); break;
    case BO_VILLAGE_OPT:
        bb_village_select(g, a);
        if (g->play && g->vsel == a && (c = bb_village_choice(g, bb_vbard(g), a)) < BB_RECIPE) {
            bg_scroll(bb_vbard(g), c);
            bbu.msg = "WRITTEN: PLAY TO LISTEN";
        }
        break;
    case BO_COMPOSED:
        if (g->vsel < 0) { bbu.msg = "PICK A SCROLL, THE RECIPE OR FREE"; break; }
        bb_village_done(g);
        bbu.cur = 0;
        break;
    case BO_ROAD: case BO_ROAD_THEME:
        bb_passage_choose(g, a, o->kind == BO_ROAD_THEME);
        if (g->play && g->screen == BB_BIOME) bg_biome();
        bbu.cur = 0;
        break;
    case BO_REROLL: bb_reroll_roles(g); break;
    case BO_OK:
        if (g->act == BB_INFO) bb_info_done(g);
        else if (g->act == BB_CHEST) bb_chest_ok(g);
        else if (g->act == BB_EVRESULT) bb_event_ok(g);
        else if (g->act == BB_ROLE) bb_role_done(g);
        else if (g->act == BB_MERCHANT) bb_leave_merchant(g);
        else if (g->act == BB_ENC) bb_enc_done(g);
        bbu.cur = 0;
        break;
    case BO_APPR: bb_enc_choose(g, a); if (!bb_approach_open(g, a)) bbu.msg = "THIS BARD ALREADY LED HERE"; break;
    case BO_HELP: if (e->bard < 0) bbu.msg = "PICK A BARD FIRST"; else bb_enc_cycle_help(g); break;
    case BO_CARD: bb_enc_cycle_card(g); break;
    case BO_ROLL: if (e->bard < 0) bbu.msg = "PICK A BARD FIRST"; else { bb_enc_roll(g); bbu.cur = 0; } break;
    case BO_PRIME: bb_enc_prime(g, a); bbu.cur = 0; break;
    case BO_OFFER: bb_enc_pick(g, a); bbu.cur = 1; break;
    case BO_FREE: if (g->play) bg_mark(); bb_enc_free(g); if (g->play) bg_enc(acc); bbu.cur = 0; break;
    case BO_SAC: bb_sacrifice(g, a); break;
    case BO_SECOND: bb_enc_second(g); bbu.cur = 0; break;
    case BO_LOADED: bb_enc_loaded(g); bbu.cur = 0; break;
    case BO_DOSE: if (g->play) bg_mark(); bb_enc_dose(g, a); if (g->play) bg_enc(acc); bbu.cur = 0; break;
    case BO_UNDO: if (g->play) bg_undo(); bb_enc_undo(g); bbu.cur = 0; break;
    case BO_BUY: if (bb_hand_full(g)) bbu.msg = "THE HAND IS FULL"; else if (g->gold < bb_price(g->offer[a])) bbu.msg = "NOT ENOUGH GOLD"; else bb_buy(g, a); break;
    case BO_EV: bb_event_choose(g, a); bbu.cur = 0; break;
    case BO_CUT: bb_break_cut(g, a); bbu.cur = 0; break;
    case BO_REFRAIN: bb_set_refrain(g, a); if (g->play) bg_encore(); break;
    case BO_NEW: bb_new(g); bbu.seq = g->roll_seq; bbu.arm = g->arm_seq; bbu.cur = 0; bd_hint[0] = 0; break;
    case BO_EXIT:
        bb_exit_biome(g);
        if (g->play && g->act == BB_ROLE && bb_sec(g)->role == BB_ROLE_PEAK) bbu.gbok = (uint8_t)bg_apogee();
        bbu.cur = 0;
        break;
    case BO_BAG:
        c = g->cards[a];
        if (bb_card_kind[c] <= 2) { bbu.pose = (uint8_t)(a + 1); bbu.cur = 0; }   /* a spell, a weapon, a technique: on which track? */
        else if (!bb_card_use(g, a)) bbu.msg = bb_card_kind[c] == 3 ? "AN OBJECT: IT WORKS ON ITS OWN" : "NOT HERE";
        else if (g->play && bb_card_kind[c] == 4) bbu.msg = bg_harm(c, acc) ? "WRITTEN ON THE SECTION" : "DO IT BY HAND";
        break;
    case BO_ON:
        c = g->cards[(bbu.pose - 1) % BB_MAX_CARDS];
        if (bb_card_on(g, bbu.pose - 1, a) && g->play && bb_card_kind[c] != 1) bbu.msg = bg_card(a, c) ? "WRITTEN: PLAY TO LISTEN" : "DO IT BY HAND";
        bbu.pose = 0;
        bbu.cur = 0;
        break;
    case BO_CANCEL: bbu.pose = 0; break;
    case BO_DISCARD: bb_discard(g, a); bbu.cur = 0; break;
    case BO_HAND:                                     /* an Ambidextre: the other track plays in this section */
        c = !((bb_sec(g)->two >> a) & 1);
        bb_hand_choose(g, a, c);
        if (g->play) (void)bg_two(a, c);
        bbu.msg = c ? "THE SECOND TRACK PLAYS HERE" : "THE FIRST TRACK PLAYS HERE";
        break;
    default: break;
    }
    if (g->arm_seq != bbu.arm) {                      /* a weapon (laid, or played before a roll): the bard's second track */
        int r;
        bbu.arm = g->arm_seq;
        r = bg_hand(g->arm_last, g->play);
        bbu.hm[0] = 0;
        if (r == 1) {
            bb_cat(bbu.hm, "TRACK "); bb_catn(bbu.hm, g->htrk[g->arm_last & 3] + 1);
            bb_cat(bbu.hm, !g->play ? ": YOURS, NEW SOUND" : g->hand[g->arm_last & 3] == 2 ? ": SAME NOTES" : ": IT PLAYS HERE");
        } else bb_cat(bbu.hm, r ? "NO TRACK LEFT: NEW SOUND" : "DO IT BY HAND");
        bbu.msg = bbu.hm;
    }
    if (g->play) bg_sync();
    if (g->play && was != BB_TAVERN && g->screen == BB_TAVERN) bg_song();
}


/* ------------------------------------------------------------------ SEGMENT: the list with the settings, the actions */
static void bd_build(void)
{
    uint8_t keep = bbu.cur;
    bo_build();
    if (bbg.screen == BB_PREP) {                 /* (bo_build's list there is one line long: the cursor kept) */
        bbu.cur = keep;                 /* the preparation: its four settings first, then fate, then leave */
        struct bo f = bbu.opt[0];
        bbu.nopt = 0;
        for (int i = 0; i < 4; i++) bo_add(BO_SET, i);
        bbu.opt[bbu.nopt++] = f;
        bbu.opt[bbu.nopt].kind = BO_LEAVE; bbu.opt[bbu.nopt].arg = 0; bbu.nopt++;
    }
    if (bbu.cur >= bbu.nopt) bbu.cur = bbu.nopt ? bbu.nopt - 1u : 0u;
}
static void bd_label(char *b, const struct bo *o)
{
    static const char *const LV[3] = {"Apprentice", "Journeyman", "Master"};
    if (o->kind == BO_LEAVE) { b[0] = 0; bb_cat(b, "Leave the game"); return; }
    if (o->kind != BO_SET) { bo_label(b, o); return; }
    b[0] = 0;
    switch (o->arg) {
    case 0: bb_cat(b, "Length: "); bb_catn(b, bbg.nb); bb_cat(b, " biomes"); break;
    case 1: bb_cat(b, "Guidance: "); bb_cat(b, LV[bbg.level % 3]); break;
    case 2: bb_cat(b, "Roles: "); bb_cat(b, bbg.level ? (bbg.advanced ? "on" : "off") : "- (not for apprentices)"); break;
    default: bb_cat(b, "Play: "); bb_cat(b, bbg.play ? "the game does all" : "I compose"); break;
    }
}
static void bd_quit(int keep);
static void bd_do(const struct bo *o)
{
    if (o->kind == BO_LEAVE) { bd_quit(0); return; }
    if (o->kind == BO_SET) return;
    bg_transport_req = 0;
    lock();
    bo_do(o);
    unlock();
    if (bbg.roll_seq != bbu.seq) {
        bbu.roll_t = SDL_GetTicks();
        if (bbg.die_kind != 20) bbu.seq = bbg.roll_seq;
    }
    if (bg_transport_req && !playing()) { if (chain_on) chain_bars_left = -1; transport(1); }
    ui.dirty = 1;
}
static void bd_set(int arg, int d)
{
    struct bb_game *g = &bbg;
    if (arg == 0) bb_set_length(g, g->nb + d);
    else if (arg == 1) bb_set_level(g, iclamp(g->level + d, 0, 2));
    else if (arg == 2) bb_set_advanced(g, d > 0);
    else g->play = (int8_t)(d > 0);
    bbu.confirm = 0;
}
static void bd_hint_update(void)
{
    struct bb_game *g = &bbg;
    if (g->screen == BB_VILLAGE) bb_hint(bb_track(bb_vbard(g)), g->vsel < 0 ? "pick at the village" : 0);
    else if (g->screen == BB_BIOME && g->act == BB_INFO) bb_hint("New section", bb_str(bb_t_mood[bb_sec(g)->biome][bb_sec(g)->mood]));
    else if (g->screen == BB_BIOME && g->act == BB_ENC && g->enc.step == 3)
        bb_hint(bb_track(g->enc.bard), g->enc.tr < 0 ? "free change" : bb_str(bb_t_transfo[g->enc.bard][g->enc.tr]));
}

/* ------------------------------------------------------------------ entering, leaving --- */
static void bd_before_path(char *o) { snprintf(o, 700, "%sbards_before.sbx", proj_dir); }
static void bd_start(void)                       /* FILE > PLAY BEAT & BARDS */
{
    char p[700];
    bd_before_path(p);
    proj_save(p);                                /* the project open now: back to it when you leave */
    if (!bbg.magic) {
        bbg.rng = 0x9E3779B9u ^ (getenv("SLOOPBOX_BD_CODE") ? (uint32_t)atoi(getenv("SLOOPBOX_BD_CODE")) : SDL_GetTicks()) * 2654435761u;
        bbg.nb = 3;
        bb_new(&bbg);
    } else if (bbg.screen != BB_PREP) { uint32_t r = bbg.rng; bb_new(&bbg); bbg.rng = r; }
    bbu.seq = bbg.roll_seq;
    bbu.arm = bbg.arm_seq;
    bbu.cur = bbu.top = 0;
    bbu.confirm = bbu.pose = 0;
    bbu.msg = 0;
    bd_hint[0] = 0;
    bdu.on = 1;
    bdu.menu = 0; bdu.bag = 0;
    bd_theme(1);
    ui.scr = SCR_DUNGEON;
    ui.menu = 0;
    bd_build();
}
static void bd_quit(int keep)                    /* leave the game: keep the song made, or back to the project before */
{
    char p[700];
    if (playing()) transport(0);
    bd_theme(0);
    bdu.on = 0;
    bdu.menu = 0; bdu.bag = 0;
    if (!keep) {
        bd_before_path(p);
        if (!proj_load(p)) { lock(); project_new(); unlock(); }
        toast("BACK TO YOUR PROJECT");
    } else {
        if (ntr == 0) { lock(); project_new(); unlock(); }
        toast("THE BARDS' SONG IS YOURS");
    }
    ui.scr = SCR_SEQ;
    ui.k = 0;
    ui.dirty = 1;
}

/* ------------------------------------------------------------------ input --- */
static void bd_menu_input(int b)
{
    static const int N = 4;                      /* RESUME, NEW JOURNEY, KEEP THIS SONG, BACK TO MY PROJECT */
    if (b == B_UP || b == B_DOWN) bdu.menu_row = (uint8_t)((bdu.menu_row + (b == B_DOWN ? 1 : N - 1)) % N);
    else if (b == B_B) bdu.menu = 0;
    else if (b == B_A) {
        bdu.menu = 0;
        if (bdu.menu_row == 1) { uint32_t r = bbg.rng; bb_new(&bbg); bbg.rng = r; bbu.seq = bbg.roll_seq; bbu.arm = bbg.arm_seq; bbu.cur = 0; bd_hint[0] = 0; ui.scr = SCR_DUNGEON; bd_build(); }
        else if (bdu.menu_row == 2) bd_quit(1);
        else if (bdu.menu_row == 3) bd_quit(0);
    }
}
static void bd_tick(void);
static int bd_walking(void) { return bbg.screen == BB_BIOME && bbg.act == BB_NONE && !bbu.pose && !bb_hand_full(&bbg); }
static void bd_input(int b, int ev)              /* the BARDS page */
{
    struct bb_game *g = &bbg;
    if (ev == EV_RELEASE) return;
    if (bdu.menu) { if (ev == EV_PRESS) bd_menu_input(b); return; }
    if (bdu.bag) {                               /* the cards view: U/D through the bag, X or B closes */
        if (b == B_X || b == B_B) { if (ev == EV_PRESS) bdu.bag = 0; return; }
        int st = (b == B_DOWN || b == B_R2) ? 1 : (b == B_UP || b == B_L2) ? -1 : 0;
        if (st && g->ncards) bdu.bag_cur = (uint8_t)iclamp((int)bdu.bag_cur + st, 0, g->ncards - 1);
        if (b == B_A && ev == EV_PRESS && g->ncards) {   /* use it, where the list offers it (walking a biome) */
            bd_build();
            for (int i = 0; i < bbu.nopt; i++)
                if (bbu.opt[i].kind == BO_BAG && bbu.opt[i].arg == bdu.bag_cur) { bdu.bag = 0; bbu.cur = (uint8_t)i; bd_do(&bbu.opt[i]); bd_build(); bd_hint_update(); return; }
            bbu.msg = "CARDS ARE PLAYED WHILE WALKING A BIOME";
            bdu.bag = 0;
        }
        return;
    }
    if (b == B_X && ev == EV_PRESS && g->screen != BB_DESTINY && g->screen != BB_PREP) { bdu.bag = 1; bdu.bag_cur = 0; return; }
    bd_tick();
    if (b == B_B && ev == EV_PRESS) {
        if (bbu.pose) { bbu.pose = 0; bd_build(); return; }
        bdu.menu = 1; bdu.menu_row = 0;
        return;
    }
    if (bbu.seq != g->roll_seq) {                /* a D20 tumbling: nothing until it rests */
        if (g->die_kind != 20 || SDL_GetTicks() - bbu.roll_t >= BB_ROLL_MS) bbu.seq = g->roll_seq;
        else return;
    }
    bd_build();
    if (bd_walking() && (b == B_UP || b == B_DOWN || b == B_LEFT || b == B_RIGHT)) {   /* the d-pad walks, as you face */
        lock();
        if (b == B_UP || b == B_DOWN) bb_step(g, b == B_UP ? 1 : -1);
        else bb_turn(g, b == B_RIGHT ? 1 : -1);
        unlock();
        if (g->roll_seq != bbu.seq) { bbu.roll_t = SDL_GetTicks(); if (g->die_kind != 20) bbu.seq = g->roll_seq; }
        bbu.cur = 0;
        bbu.msg = 0;
        bd_build();
        bd_hint_update();
        return;
    }
    int step = (b == B_DOWN || b == B_R2) ? 1 : (b == B_UP || b == B_L2) ? -1 : 0;
    if (step && bbu.nopt) { bbu.cur = (uint8_t)iclamp((int)bbu.cur + step, 0, bbu.nopt - 1); bbu.msg = 0; }
    if ((b == B_LEFT || b == B_RIGHT) && bbu.nopt && bbu.opt[bbu.cur].kind == BO_SET) bd_set(bbu.opt[bbu.cur].arg, b == B_RIGHT ? 1 : -1);
    if (b == B_A && ev == EV_PRESS && bbu.nopt) bd_do(&bbu.opt[bbu.cur]);
    bd_build();
    bd_hint_update();
}
/* handle(): the game's own keys before SEGMENT's (1: taken) */
static int bd_handle(int b, int ev)
{
    if (!bdu.on) return 0;
    if (held(B_SEL) && ev == EV_PRESS && (b == B_LEFT || b == B_RIGHT)) {
        int i = 0;
        ui.sel_used = 1;
        while (i < 6 && BD_SCRS[i] != ui.scr) i++;
        if (ntr == 0) { ui.scr = SCR_DUNGEON; bbu.msg = "FATE FIRST: THE BARDS HAVE NO TRACK YET"; return 1; }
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
        if (b == B_SEL || held(B_SEL)) return 0;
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
    char s[64];
    sb_noshadow = 1;
    fill(0, 0, SW, 28, BD_INK);
    fill(0, 27, SW, 1, BD_PAPER);
    fill(0, 29, SW, 1, BD_DARK);
    bd_jt(6, 1, "Beat", BD_PAPER, 0);
    bd_jt(6 + bd_jw("Beat ", 0), 1, "&", BD_RED, 0);
    bd_jt(6 + bd_jw("Beat & ", 0), 1, "Bards", BD_PAPER, 0);
    int x = 146;
    for (int i = 0; i < 6; i++) {
        int w = (int)strlen(BD_SCR_NAME[i]) * FONT_S_W + 8, on = BD_SCRS[i] == ui.scr;
        if (on) fill(x, 4, w, 20, BD_PAPER);
        text_at(x + 4, 6, BD_SCR_NAME[i], on ? BD_INK : (ntr || !i ? BD_PAPER : BD_DIM), 0);
        x += w + 2;
    }
    if (ui.scr != SCR_DUNGEON && bd_hint[0]) {
        snprintf(s, sizeof s, "%.25s", bd_hint);
        text_at(SW - 8 - (int)strlen(s) * FONT_S_W, 6, s, BD_RED, 0);
    } else if (bbg.screen != BB_PREP) {
        snprintf(s, sizeof s, "%d BPM %s %s  GOLD %d", bbg.tempo, bb_note(bbg.note), bbg.mode ? "MAJ" : "MIN", bbg.gold);
        text_at(SW - 8 - (int)strlen(s) * FONT_S_W, 6, s, BD_GOLD, 0);
    }
    sb_noshadow = 0;
}
/* The D20 (ui_bards.c's): an icosahedron turned and drawn each frame, faces dithered by their light; t 0..1024 the
 * throw (falls, bounces, tumbles), then it rests on the face that carries the number. Integer maths. */
static int32_t bd_sin(int32_t a)
{
    int32_t x = a & 511, p = x * (512 - x), y = 16384 * p / (327680 - p);
    return a & 512 ? -y : y;
}
static void bd_die(int32_t cx, int32_t cy, int32_t R, uint32_t t, uint32_t v, rgb_t c)
{
    static const int8_t V[12][3] = {{0, 53, 85}, {53, 85, 0}, {85, 0, 53}, {0, 53, -85}, {53, -85, 0}, {85, 0, -53},
                                    {0, -53, 85}, {-53, 85, 0}, {-85, 0, 53}, {0, -53, -85}, {-53, -85, 0}, {-85, 0, -53}};
    static const uint8_t F[20][3] = {{0, 2, 1}, {0, 1, 7}, {0, 6, 2}, {0, 8, 6}, {0, 7, 8}, {1, 2, 5}, {1, 5, 3},
                                     {1, 3, 7}, {2, 4, 5}, {2, 6, 4}, {3, 5, 9}, {3, 11, 7}, {3, 9, 11}, {4, 9, 5},
                                     {4, 6, 10}, {4, 10, 9}, {6, 8, 10}, {7, 11, 8}, {8, 11, 10}, {9, 10, 11}};
    static const int16_t RF[9] = {1246, -3311, 2064, 3103, -472, -2631, 2365, 2365, 2365};
    static const uint8_t BAYER[4] = {0, 2, 3, 1};
    static SDL_Point pon[24000], pof[24000];
    int non = 0, nof = 0;
    int32_t e = t >= 1024u ? 0 : 1024 - (int32_t)t, e2 = e * e >> 10, a = 3072 * e2 >> 10, b = 2560 * e2 >> 10;
    int32_t sa = bd_sin(a), ca = bd_sin(a + 256), sb = bd_sin(b), cb = bd_sin(b + 256), T[9], M[9], P[12][3], i, k;
    int32_t hop = bd_sin((int32_t)t * 3 / 2);
    hop = ((hop < 0 ? -hop : hop) * e2 >> 10) * R >> 12;
    cy -= hop;
    T[0] = cb; T[1] = 0; T[2] = sb;
    T[3] = sa * sb >> 12; T[4] = ca; T[5] = -(sa * cb >> 12);
    T[6] = -(ca * sb >> 12); T[7] = sa; T[8] = ca * cb >> 12;
    for (i = 0; i < 9; i++)
        M[i] = (RF[i / 3 * 3] * T[i % 3] + RF[i / 3 * 3 + 1] * T[3 + i % 3] + RF[i / 3 * 3 + 2] * T[6 + i % 3]) >> 12;
    for (i = 0; i < 12; i++) {
        int32_t x = M[0] * V[i][0] + M[1] * V[i][1] + M[2] * V[i][2], y = M[3] * V[i][0] + M[4] * V[i][1] + M[5] * V[i][2];
        int32_t z = (M[6] * V[i][0] + M[7] * V[i][1] + M[8] * V[i][2]) >> 12;
        P[i][0] = cx + (int32_t)((int64_t)(x >> 6) * R * (640 + z) / 4096000);
        P[i][1] = cy + (int32_t)((int64_t)(y >> 6) * R * (640 + z) / 4096000);
        P[i][2] = z;
    }
    for (k = 0; k < 20; k++) {
        const int32_t *A = P[F[k][0]], *B = P[F[k][1]], *C = P[F[k][2]];
        int32_t area = (B[0] - A[0]) * (C[1] - A[1]) - (B[1] - A[1]) * (C[0] - A[0]), x, y, x0, x1, y0, y1, lv;
        if (area <= 0) continue;
        lv = (-35 * (A[0] + B[0] + C[0] - 3 * cx) * 100 / R - 60 * (A[1] + B[1] + C[1] - 3 * cy) * 100 / R +
              72 * (A[2] + B[2] + C[2]) + 9000) / 6000;
        lv = lv < 1 ? 1 : lv > 4 ? 4 : lv;
        x0 = x1 = A[0]; y0 = y1 = A[1];
        for (i = 0; i < 3; i++) {
            const int32_t *Q = P[F[k][i]];
            if (Q[0] < x0) x0 = Q[0];
            if (Q[0] > x1) x1 = Q[0];
            if (Q[1] < y0) y0 = Q[1];
            if (Q[1] > y1) y1 = Q[1];
        }
        for (y = y0; y <= y1; y++)
            for (x = x0; x <= x1; x++)
                if ((B[0] - A[0]) * (y - A[1]) - (B[1] - A[1]) * (x - A[0]) >= 0 && (C[0] - B[0]) * (y - B[1]) - (C[1] - B[1]) * (x - B[0]) >= 0 &&
                    (A[0] - C[0]) * (y - C[1]) - (A[1] - C[1]) * (x - C[0]) >= 0) {
                    if (lv > BAYER[(x & 1) | (y & 1) << 1]) { if (non < 24000) pon[non++] = (SDL_Point){x, y}; }
                    else if (nof < 24000) pof[nof++] = (SDL_Point){x, y};
                }
    }
    col(c); SDL_RenderDrawPoints(ren, pon, non);
    col(BD_DEEP); SDL_RenderDrawPoints(ren, pof, nof);
    for (k = 0; k < 20; k++) {
        const int32_t *A = P[F[k][0]], *B = P[F[k][1]], *C = P[F[k][2]];
        if ((B[0] - A[0]) * (C[1] - A[1]) - (B[1] - A[1]) * (C[0] - A[0]) <= 0) continue;
        SDL_RenderDrawLine(ren, A[0], A[1], B[0], B[1]);
        SDL_RenderDrawLine(ren, B[0], B[1], C[0], C[1]);
        SDL_RenderDrawLine(ren, C[0], C[1], A[0], A[1]);
    }
    if (t >= 1024u && v) {
        char n[4];
        snprintf(n, sizeof n, "%u", (unsigned)v);
        int w = bd_jw(n, R > 40), h = R > 40 ? BD_J40_H : BD_J24_H;
        fill(cx - w / 2 - 4, cy - h / 2 + 2, w + 8, h - 6, c);
        bd_jt(cx - w / 2, cy - h / 2 - 2, n, BD_DEEP, R > 40);
    }
}
static void bd_art(int x, int y, int k) { bd_frame(x - 3, y - 3, BD_PICS[k].w + 6, BD_PICS[k].h + 6, BD_DIM); bd_pic(k, x, y); }
/* text at the right of an engraving (x 250 .. 624); -> y below it */
static int bd_side(int y, int lines, const char *s, rgb_t c) { return y + 22 * bd_wrap(250, y, 374, lines, s, c, 1); }
static int bd_side_s(int y, int lines, const char *s, rgb_t c) { return y + 16 * bd_wrap(250, y, 374, lines, s, c, 0); }
static void bd_up(char *b) { for (; *b; b++) if (*b >= 'a' && *b <= 'z') *b = (char)(*b - 32); }
/* the small map: 7 x 6 squares of 30 px; a square known (visited, or next to one) drawn with its ways */
static void bd_map(int x0, int y0)
{
    static const char PL[5] = {0, '!', '$', '+', '?'};
    const struct bb_map *m = &bbg.map;
    for (int k = 0; k < BB_CELLS; k++) {
        int x = x0 + (k % BB_MW) * 30, y = y0 + (k / BB_MW) * 30;
        char s[2] = {0, 0};
        if (!bb_known(&bbg, k)) continue;
        if (bb_seen(m, k)) fill(x + 5, y + 5, 20, 20, (rgb_t){92, 80, 62});
        else bd_frame(x + 7, y + 7, 16, 16, BD_DARK), fill(x + 5, y + 5, 20, 1, BD_DIM), fill(x + 5, y + 24, 20, 1, BD_DIM), fill(x + 5, y + 5, 1, 20, BD_DIM), fill(x + 24, y + 5, 1, 20, BD_DIM);
        for (int d = 0; d < 4; d++)
            if (m->ways[k] >> d & 1)
                fill(x + (d == 1 ? 25 : d == 3 ? 0 : 12), y + (d == 0 ? 0 : d == 2 ? 25 : 12), d & 1 ? 5 : 6, d & 1 ? 6 : 5, BD_DIM);
        int p = m->found[k] ? m->found[k] : (m->all || bb_seen(m, k)) ? 0 : m->place[k];
        if (k == m->out) s[0] = '^';
        else if (m->found[k] || m->place[k]) s[0] = PL[m->found[k] ? m->found[k] : m->place[k]];
        if (s[0] && k != m->pos) bd_bc(x + 15, y + 3, s, m->found[k] && !p ? BD_DIM : BD_RED);
        if (k == m->pos) {                       /* you: a mark pointing the way you face */
            int cx = x + 15, cy = y + 15;
            for (int i = 0; i < 8; i++) {
                int w = i;
                if (m->dir == 0) fill(cx - w, cy - 5 + i, 2 * w + 1, 1, BD_PAPER);
                else if (m->dir == 2) fill(cx - w, cy + 5 - i, 2 * w + 1, 1, BD_PAPER);
                else if (m->dir == 1) fill(cx + 5 - i, cy - w, 1, 2 * w + 1, BD_PAPER);
                else fill(cx - 5 + i, cy - w, 1, 2 * w + 1, BD_PAPER);
            }
        }
    }
}
/* ------------------------------------------------------------------ the walk, in first person --- */
/* A small raycaster over the biome's squares (their ways are the openings, every other side a wall), drawn at
 * 192 x 96 in the pictures' inks (paper, ink, a red), dithered as they are, and shown twice as big: a hedge on the
 * plain, reeds in the marsh, rock in the mountain; the ways drawn on the ground as paths; a sign on each place known
 * (! encounter, $ merchant, + chest, ? event, ^ the exit). A step or a turn glides over 200 ms. */
#define FV_W 192
#define FV_H 96
#define FV_PAPER 0xFFE9DFC4u
#define FV_RED   0xFFA3191Bu
#define FV_INK   0xFF17130Fu
static SDL_Texture *fv_tex;
static uint32_t fv_px[FV_W * FV_H];
static float fv_z[FV_W];
static struct { float x, y, a, fx, fy, fa, tx, ty, ta; Uint32 t0; int on; } fv;
static const uint8_t FV_BAYER[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
static uint32_t fv_h(uint32_t a) { a ^= a >> 16; a *= 0x7feb352du; a ^= a >> 15; a *= 0x846ca68bu; a ^= a >> 16; return a; }
static float fv_n(int x, int y, uint32_t s) { return (float)(fv_h((uint32_t)x * 73856093u ^ (uint32_t)y * 19349663u ^ s * 83492791u) & 1023u) / 1023.f; }
static float fv_sn(float x, uint32_t s)          /* smooth 1D noise, 0..1 */
{
    int i = (int)floorf(x); float f = x - (float)i; f = f * f * (3.f - 2.f * f);
    return fv_n(i, 0, s) * (1.f - f) + fv_n(i + 1, 0, s) * f;
}
static float fv_fr(float x) { return x - floorf(x); }
static uint32_t fv_dith(float l, int x, int y) { return l * 16.f > (float)FV_BAYER[(y & 3) * 4 + (x & 3)] + .5f ? FV_PAPER : FV_INK; }
static float fv_mist(float l, float d) { float f = (d - 1.6f) / 6.f; f = f < 0 ? 0 : f > .8f ? .8f : f; return l + (.86f - l) * f; }

static float fv_sn2(float x, float y, uint32_t s)   /* smooth 2D noise, 0..1 */
{
    int i = (int)floorf(x), j = (int)floorf(y); float f = x - (float)i, g = y - (float)j;
    f = f * f * (3.f - 2.f * f); g = g * g * (3.f - 2.f * g);
    float a = fv_n(i, j, s) + (fv_n(i + 1, j, s) - fv_n(i, j, s)) * f, b = fv_n(i, j + 1, s) + (fv_n(i + 1, j + 1, s) - fv_n(i, j + 1, s)) * f;
    return a + (b - a) * g;
}
/* a wall: u along it, v from its top (0) to its foot (1); < 0 the sky shows through, > 1.5 red */
static float fv_wall(int bi, float u, float v, uint32_t s)
{
    float l;
    if (bi == 1) {                               /* the marsh: a bank of reeds, a few bulrushes */
        float r = u * 9.f; int c = (int)floorf(r); float w = r - (float)c;
        float top = .08f + .3f * fv_n(c, 1, s);
        if (v < top) return w > .25f && w < .45f && v > top - .08f && fv_n(c, 2, s) > .7f ? 2.f : -1.f;   /* a bulrush */
        if (v < top + .02f) return .05f;
        l = w < .6f ? .6f - w * .7f : .12f;     /* a stalk lit from the left, the dark between */
        if (v > .7f) l *= 1.f - (v - .7f) * 2.2f;   /* the mud */
        return l;
    }
    if (bi == 2) {                               /* the mountain: big blocks of rock, their top broken */
        float top = .18f * fv_sn(u * 4.f, s);
        if (v < top) return -1.f;
        if (v < top + .025f) return .05f;
        int row = (int)floorf(v * 3.f); float off = row & 1 ? .5f : 0.f, cu = u * 1.6f + off + .3f * fv_n(row, 7, s);
        float fu = fv_fr(cu), fvv = fv_fr(v * 3.f);
        if (fvv < .07f || fu < .05f) return .06f;
        l = .62f - .4f * fvv - .18f * fu + .12f * (fv_sn2(u * 10.f, v * 10.f, s) - .5f);   /* lit from the top left */
        return l;
    }
    {                                            /* the plain: a hedge, rounded on top, a rare flower */
        float top = .1f + .12f * fv_sn(u * 5.f, s);
        if (v < top) return -1.f;
        if (v < top + .025f) return .05f;
        float n = fv_sn2(u * 7.f, v * 6.f, s), d = fv_sn2(u * 18.f, v * 15.f, s ^ 99u);
        l = .14f + .34f * n + (d > .68f ? .16f : 0.f);
        if (v < top + .1f) l += .22f;
        if (v > .7f) l *= 1.f - (v - .7f) * 2.3f;   /* its shadow at the foot */
        return l;
    }
}
/* the ground at (wx, wy): the ways of its square drawn as a path */
static float fv_ground(int bi, float wx, float wy)
{
    const struct bb_map *m = &bbg.map;
    int cx = (int)floorf(wx), cy = (int)floorf(wy), path = 0, edge = 0;
    float fx = wx - (float)cx, fy = wy - (float)cy;
    if (cx >= 0 && cy >= 0 && cx < BB_MW && cy < BB_MH) {
        int w = m->ways[cy * BB_MW + cx];
        float ax = fabsf(fx - .5f), ay = fabsf(fy - .5f), hw = .18f;
        int vert = (fy < .5f && (w & 1)) || (fy > .5f && (w & 4)), hori = (fx > .5f && (w & 2)) || (fx < .5f && (w & 8));
        if (w && ax < hw && ay < hw) path = 1;
        if (ax < hw && vert) path = 1;
        if (ay < hw && hori) path = 1;
        if (!path && w && ((ax < hw + .04f && (vert || ay < hw + .04f)) || (ay < hw + .04f && (hori || ax < hw + .04f)))) edge = 1;
    }
    if (bi == 1) {                               /* the marsh: dark water and its ripples; a boardwalk */
        if (path) return fv_fr((fabsf(fx - .5f) < .18f ? fy : fx) * 8.f) < .12f ? .25f : .7f;
        if (edge) return .08f;
        return .22f + (fv_fr(wy * 5.f + .4f * sinf(wx * 6.f)) < .1f ? .3f : 0.f);
    }
    if (bi == 2) {                               /* the mountain: scree, a track of light stone */
        float g = fv_sn2(wx * 6.f, wy * 6.f, 5u);
        if (edge) return .15f;
        return path ? .72f + .15f * g : .35f + .25f * g;
    }
    {                                            /* the plain: grass, a few tufts, a dirt road */
        float g = fv_sn2(wx * 5.f, wy * 5.f, 9u);
        if (path) return .8f;
        if (edge) return .25f;
        return fv_n((int)floorf(wx * 10.f), (int)floorf(wy * 10.f), 9u) > .94f ? .2f : .5f + .15f * g;
    }
}
static const uint8_t FV_GLYPH[5][7] = {          /* 5 x 7: ! $ + ? ^ */
    {4, 4, 4, 4, 4, 0, 4}, {4, 15, 20, 14, 5, 30, 4}, {0, 4, 4, 31, 4, 4, 0}, {14, 17, 1, 6, 4, 0, 4}, {4, 14, 21, 4, 4, 4, 4}};
static void fv_render(int bi, float bob)
{
    const struct bb_map *m = &bbg.map;
    float dx = sinf(fv.a), dy = -cosf(fv.a), px = cosf(fv.a) * .7f, py = sinf(fv.a) * .7f;
    float hz = FV_H * .42f + bob;              /* (the horizon a little high: more ground) */
    /* the sky and the ground */
    float cu[FV_W];
    for (int x = 0; x < FV_W; x++) cu[x] = (fv.a + atanf(((2.f * x / FV_W) - 1.f) * .7f)) * 40.74f;   /* (256 columns a turn) */
    for (int y = 0; y < FV_H; y++) {
        uint32_t *row = fv_px + y * FV_W;
        if (y < hz) {
            for (int x = 0; x < FV_W; x++) {
                float u = cu[x];
                float l = .95f - (hz - y) / hz * .3f;
                float cl = fv_sn(u * .12f, 21u) * fv_sn(u * .05f + y * .02f, 22u);
                if (cl > .45f && y > 6 && y < hz - 14) l -= .3f * (cl - .45f) * 4.f;
                if (bi == 2) { float r = 8.f + 16.f * fv_sn(u * .08f, 31u) + 4.f * fv_sn(u * .4f, 32u); if (y > hz - r) l = .5f + .2f * ((hz - y) / r); }
                if (bi == 1 && y > hz - 6) l = .7f;   /* the mist over the water */
                row[x] = fv_dith(l, x, y);
            }
        } else {
            float rd = (FV_H * .5f) / ((float)y - hz + .5f);
            float rx0 = dx - px, ry0 = dy - py, rx1 = dx + px, ry1 = dy + py;
            for (int x = 0; x < FV_W; x++) {
                float t = (float)x / FV_W;
                float wx = fv.x + rd * (rx0 + (rx1 - rx0) * t), wy = fv.y + rd * (ry0 + (ry1 - ry0) * t);
                row[x] = fv_dith(fv_mist(fv_ground(bi, wx, wy), rd), x, y);
            }
        }
    }
    /* the walls: a ray a column, square by square, stopped by a side with no way */
    for (int x = 0; x < FV_W; x++) {
        float cam = 2.f * x / FV_W - 1.f, rx = dx + px * cam, ry = dy + py * cam;
        int mx = (int)floorf(fv.x), my = (int)floorf(fv.y), sx = rx < 0 ? -1 : 1, sy = ry < 0 ? -1 : 1, side = 0, hit = 0, ed = 0;
        float ddx = rx == 0 ? 1e30f : fabsf(1.f / rx), ddy = ry == 0 ? 1e30f : fabsf(1.f / ry);
        float sdx = (rx < 0 ? fv.x - mx : mx + 1.f - fv.x) * ddx, sdy = (ry < 0 ? fv.y - my : my + 1.f - fv.y) * ddy, d = 30.f;
        for (int i = 0; i < 24 && !hit; i++) {
            int k = my * BB_MW + mx, in = mx >= 0 && my >= 0 && mx < BB_MW && my < BB_MH;
            if (sdx < sdy) { ed = sx > 0 ? 1 : 3; if (!in || !(m->ways[k] >> ed & 1)) { hit = 1; side = 0; d = sdx; } else { sdx += ddx; mx += sx; } }
            else           { ed = sy > 0 ? 2 : 0; if (!in || !(m->ways[k] >> ed & 1)) { hit = 1; side = 1; d = sdy; } else { sdy += ddy; my += sy; } }
        }
        if (d < .05f) d = .05f;
        fv_z[x] = d;
        if (!hit) continue;
        float u = side == 0 ? fv.y + d * ry : fv.x + d * rx;
        u -= floorf(u);
        if ((side == 0 && rx < 0) || (side == 1 && ry > 0)) u = 1.f - u;
        uint32_t s = fv_h((uint32_t)(my * BB_MW + mx) * 4u + (uint32_t)ed + 1u);
        float lh = FV_H * .85f / d, top = hz + FV_H * .5f / d - lh, shade = side ? 1.f : .72f;   /* a wall .85 high, the eye at .5 */
        int y0 = (int)ceilf(top), y1 = (int)(hz + FV_H * .5f / d);
        int corner = u < .025f || u > .975f;     /* its ends: a line, the shapes read */
        if (y0 < 0) y0 = 0;
        if (y1 > FV_H - 1) y1 = FV_H - 1;
        for (int y = y0; y <= y1; y++) {
            float l = fv_wall(bi, u, ((float)y - top) / lh, s);
            if (l < 0) continue;
            if (corner && d < 4.f) l = .04f;
            fv_px[y * FV_W + x] = l > 1.5f ? FV_RED : fv_dith(fv_mist(l * shade, d), x, y);
        }
    }
    /* the signs, the farthest first */
    int sk[BB_CELLS], ns = 0;
    float sd[BB_CELLS];
    for (int k = 0; k < BB_CELLS; k++) {
        int what = k == m->out ? 5 : m->place[k];
        if (!what || k == m->pos || !bb_known(&bbg, k)) continue;
        float ox = (float)(k % BB_MW) + .5f - fv.x, oy = (float)(k / BB_MW) + .5f - fv.y;
        sd[ns] = ox * ox + oy * oy; sk[ns++] = k;
    }
    for (int i = 1; i < ns; i++) for (int j = i; j > 0 && sd[j] > sd[j - 1]; j--) {
        float t = sd[j]; sd[j] = sd[j - 1]; sd[j - 1] = t; int q = sk[j]; sk[j] = sk[j - 1]; sk[j - 1] = q;
    }
    float inv = 1.f / (px * dy - dx * py);
    for (int i = 0; i < ns; i++) {
        int k = sk[i], what = k == m->out ? 5 : m->place[k];
        float ox = (float)(k % BB_MW) + .5f - fv.x, oy = (float)(k / BB_MW) + .5f - fv.y;
        float tx = inv * (dy * ox - dx * oy), ty = inv * (-py * ox + px * oy);
        if (ty < .25f) continue;
        float h = FV_H / ty * .6f, w = h * .55f, cx = FV_W * .5f * (1.f + tx / ty), foot = hz + FV_H / ty * .5f;
        int x0 = (int)(cx - w * .5f), x1 = (int)(cx + w * .5f), y0 = (int)(foot - h), y1 = (int)foot;
        const uint8_t *gl = FV_GLYPH[what - 1];
        for (int x = x0 < 0 ? 0 : x0; x <= x1 && x < FV_W; x++) {
            if (fv_z[x] < ty) continue;
            float su = (x - (cx - w * .5f)) / w;
            for (int y = y0 < 0 ? 0 : y0; y <= y1 && y < FV_H; y++) {
                float sv = (y - (foot - h)) / h;
                uint32_t c;
                if (sv > .5f) { if (fabsf(su - .5f) > .07f) continue; c = FV_INK; }      /* the post */
                else if (su < .06f || su > .94f || sv < .03f || sv > .47f) c = FV_INK;       /* the board's edge */
                else {
                    int gx = (int)((su - .25f) / .5f * 5.f), gy = (int)((sv - .08f) / .36f * 7.f);
                    int on = gx >= 0 && gx < 5 && gy >= 0 && gy < 7 && (gl[gy] >> (4 - gx) & 1);
                    c = what == 5 ? (on ? FV_RED : FV_PAPER) : (on ? FV_PAPER : FV_RED);   /* the exit: paper, a red arrow */
                }
                fv_px[y * FV_W + x] = c;
            }
        }
    }
}
static void bd_fps(int x0, int y0, int bi)       /* the view, 384 x 192 at (x0, y0) */
{
    const struct bb_map *m = &bbg.map;
    Uint32 now = SDL_GetTicks();
    static Uint32 last;
    if (now - last > 300u) fv.on = 0;            /* (back on the walk after a screen: no glide) */
    last = now;
    float tx = (float)(m->pos % BB_MW) + .5f, ty = (float)(m->pos / BB_MW) + .5f, ta = (float)m->dir * 1.5707963f;
    float k = fv.on ? (float)(now - fv.t0) / 200.f : 1.f;
    if (k > 1.f) k = 1.f;
    float e = k * k * (3.f - 2.f * k);
    float cx = fv.fx + (fv.tx - fv.fx) * e, cy = fv.fy + (fv.ty - fv.fy) * e, ca = fv.fa + (fv.ta - fv.fa) * e;
    while (ta - ca > 3.1415927f) ta -= 6.2831853f;
    while (ca - ta > 3.1415927f) ta += 6.2831853f;
    if (!fv.on || fabsf(tx - cx) + fabsf(ty - cy) > 1.5f) { fv.fx = fv.tx = tx; fv.fy = fv.ty = ty; fv.fa = fv.ta = ta; fv.on = 1; cx = tx; cy = ty; ca = ta; e = 1.f; fv.t0 = now - 1000u; }
    else if (fabsf(tx - fv.tx) + fabsf(ty - fv.ty) > .01f || fabsf(ta - fv.ta) > .01f) {
        fv.fx = cx; fv.fy = cy; fv.fa = ca; fv.tx = tx; fv.ty = ty; fv.ta = ta; fv.t0 = now; e = 0.f;
    }
    fv.x = cx - sinf(ca) * .32f; fv.y = cy + cosf(ca) * .32f; fv.a = ca;   /* (a step back in the square: its walls in view) */
    int walking = fabsf(fv.tx - fv.fx) + fabsf(fv.ty - fv.fy) > .5f && e < 1.f;
    fv_render(bi, walking ? -2.f * sinf(e * 3.1415927f) : 0.f);
    if (!fv_tex) fv_tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, FV_W, FV_H);
    if (!fv_tex) return;
    SDL_UpdateTexture(fv_tex, 0, fv_px, FV_W * 4);
    SDL_Rect dst = {x0, y0, FV_W * 2, FV_H * 2};
    SDL_RenderCopy(ren, fv_tex, 0, &dst);
}
static uint32_t bb_roll_now;
/* the body of each screen (ui_bards.c's bb_body, at 640 x 480); -> the y where the list starts */
static int bd_body(char *b)
{
    const struct bb_game *g = &bbg;
    const struct bb_enc *e = &g->enc;
    const struct bb_section *x = g->nsec ? &g->sec[g->nsec - 1] : 0;
    int y, i;
    if (bbu.seq != g->roll_seq && g->die_kind == 20) {   /* a D20 thrown: it tumbles, then rests a moment */
        bd_die(SW / 2, 230, 110, bb_roll_now * 1024u / BB_TUMBLE_MS, (uint32_t)g->die, BD_PAPER);
        return 480;
    }
    switch (g->screen) {
    case BB_PREP:
        bd_art(16, 44, BDI_VILLAGE);
        bd_jt(250, 36, "Beat", BD_PAPER, 1);
        bd_jt(250 + bd_jw("Beat ", 1), 36, "&", BD_RED, 1);
        bd_jt(250 + bd_jw("Beat & ", 1), 36, "Bards", BD_PAPER, 1);
        bd_side(96, 3, g->play ? "Four bards, four tracks. Dice decide, the game writes." : "Four bards, four tracks. Dice decide, you compose.", BD_DIM);
        bd_side_s(170, 4, "A journey: fate gives the tempo, the key and the chords; the village, a loop; each biome a new section; the tavern, the song.", BD_DIM);
        return 280;
    case BB_DESTINY:
        bd_jc(SW / 2, 34, "Fate has spoken", BD_PAPER, 1);
        b[0] = 0; bb_catn(b, g->tempo); bb_cat(b, " BPM - "); bb_cat(b, bb_note(g->note)); bb_cat(b, g->mode ? " major" : " minor");
        bd_bc(SW / 2, 84, b, BD_PAPER);
        b[0] = 0; bb_chords(b, 0);
        bd_bc(SW / 2, 108, b, BD_RED);
        for (i = 0; i < 4; i++) {
            int xx = 16 + i * 156;
            bd_frame(xx + 15, 138, 126, 126, BD_DIM);
            bd_pic(BDI_PORT0 + i, xx + 18, 141);
            bd_bc(xx + 78, 270, bb_str(bb_t_bard[i]), BD_PAPER);
            text_c(xx + 78, 294, bb_track(i), BD_DIM, 0);
            b[0] = 0;
            if (i < g->revealed || g->revealed >= 4) { bb_cat(b, bb_str(bb_t_stat[i])); bb_cat(b, " "); bb_catn(b, g->stats[i]); }
            else bb_cat(b, "...");
            bd_bc(xx + 78, 312, b, BD_RED);
            if (i < g->revealed || g->revealed >= 4) bd_wrap(xx + 4, 338, 148, 3, bb_str(bb_t_trait[g->traits[i]][0]), BD_DIM, 0);
        }
        return 396;
    case BB_VILLAGE: {
        int bd = bb_vbard(g), c = g->vsel >= 0 ? bb_village_choice(g, bd, g->vsel) : -1;
        b[0] = 0; bb_cat(b, "THE VILLAGE - "); bb_catn(b, g->vi + 1); bb_cat(b, " OF 4 - 2 BARS");
        text_at(16, 36, b, BD_DIM, 0);
        bd_frame(13, 57, 126, 126, BD_DIM);
        bd_pic(BDI_PORT0 + bd, 16, 60);
        bd_jt(156, 54, bb_str(bb_t_bard[bd]), BD_PAPER, 1);
        b[0] = 0; bb_cat(b, bb_track(bd)); bb_cat(b, " - "); bb_cat(b, bb_str(bb_t_trait[g->traits[bd]][0]));
        bd_wrap(156, 104, 468, 3, b, BD_DIM, 0);
        bd_wrap(16, 196, 608, 3, c < 0 ? (g->play ? "Pick a scroll: the game writes it (START to listen). The recipe or free: yours." : "Pick one, read it, compose it on the SEQ page (SELECT + right), then come back.") :
                c == BB_RECIPE ? bb_str(bb_t_recipe[bd]) : c == BB_FREE ? "Compose what you want, in the key." : bb_str(bb_t_scroll[bd][c][1]), BD_PAPER, 1);
        return 270;
    }
    case BB_PASSAGE:
        b[0] = 0; bb_cat(b, "BIOME "); bb_catn(b, g->nsec + 1); bb_cat(b, " OF "); bb_catn(b, g->nb);
        text_at(16, 36, b, BD_DIM, 0);
        text_r(624, 36, "TWO ROADS", BD_DIM, 0);
        for (i = 0; i < 2; i++) {
            bd_art(80 + i * 264, 60, BDI_BIOME0 + g->pass_biome[i]);
            bd_bc(188 + i * 264, 284, bb_str(bb_t_biome[g->pass_biome[i]]), BD_RED);
        }
        return 316;
    case BB_TAVERN: {
        int so = bb_soloist(g);
        bd_art(16, 44, BDI_TAVERN);
        bd_jt(250, 36, "Tavern", BD_PAPER, 1);
        y = bd_side(92, 4, g->play ? "The song is on the chain: START plays it from the village." : "Each section 4 times, in order, then the refrain.", BD_PAPER);
        b[0] = 0; bb_cat(b, "Solo: "); bb_cat(b, bb_str(bb_t_bard[so])); bb_cat(b, ", free, a bit louder.");
        bd_side(y + 6, 3, b, BD_DIM);
        return 280;
    }
    default: break;
    }
    /* a biome */
    b[0] = 0; bb_cat(b, bb_str(bb_t_biome[x->biome])); bb_cat(b, " - "); bb_cat(b, bb_str(bb_t_mood[x->biome][x->mood]));
    if (x->role >= 0) { bb_cat(b, " - "); bb_cat(b, bb_str(bb_t_role[x->role][0])); }
    bd_up(b);
    text_at(16, 34, b, BD_DIM, 0);
    switch (g->act) {
    case BB_INFO:
        bd_art(16, 56, BDI_BIOME0 + x->biome);
        b[0] = 0; bb_cat(b, "Section "); bb_catn(b, g->nsec + 1);
        bd_jt(250, 50, b, BD_PAPER, 1);
        y = bd_side(104, 3, g->play ? (x->theme ? "The village loop copied, the mood on:" : "The last section copied, the mood on:") :
                               x->theme ? "Copy the village loop, add the mood:" : "Copy the last section, add the mood:", BD_PAPER);
        bd_side(y + 4, 4, bb_str(bb_t_mood_fx[x->biome][x->mood]), BD_RED);
        b[0] = 0; bb_cat(b, x->theme ? "Back to the theme: " : "D4 = "); if (!x->theme) { bb_catn(b, x->nacc); bb_cat(b, ": "); }
        bb_chords(b, x);
        if (x->role >= 0) bb_cat(b, " - role on the way out");
        bd_bt(16, 286, b, BD_PAPER);
        return 318;
    case BB_ENC:
        if (e->step == 0) {
            b[0] = 0; bb_cat(b, "ENCOUNTER - "); bb_cat(b, bb_str(bb_t_type[e->type]));
            bd_up(b);
            bd_art(16, 56, BDI_ENC0_0 + x->biome * BB_ENCS + e->idx);
            text_at(250, 54, b + 12, BD_RED, 0);
            y = bd_side(76, 5, bb_str(bb_t_enc[x->biome][e->idx]), BD_PAPER);
            if (e->bard >= 0) {
                int nat = e->bard == bb_natural[e->type];
                b[0] = 0; bb_cat(b, bb_str(bb_t_bard[e->bard])); bb_cat(b, ": "); bb_cat(b, bb_str(bb_t_stat[e->bard])); bb_cat(b, " ");
                bb_catn(b, g->stats[e->bard]); bb_cat(b, nat ? ", +2 terrain" : !g->leads[e->bard] ? ", +2 first fight" : "");
                bd_side_s(y + 6, 3, b, BD_DIM);
            } else bd_side_s(y + 6, 3, "Who leads? Each bard is a track.", BD_DIM);
            return 288;
        }
        if (e->step == 1) {
            rgb_t col_ = e->crit ? BD_GOLD : e->ok ? BD_PAPER : BD_RED;
            bd_die(80, 110, 54, 1024u, (uint32_t)e->nat, col_);
            bd_jt(160, 50, e->crit ? "Critical hit" : e->saved ? "Saved" : e->ok ? "Success" : "Failed", col_, 1);
            b[0] = 0; bb_catn(b, e->total); bb_cat(b, " (needs 12)");
            if (e->m_sac) { bb_cat(b, ", +"); bb_catn(b, e->m_sac); bb_cat(b, " cards"); }
            bd_bt(160, 104, b, BD_PAPER);
            b[0] = 0; bb_cat(b, "die "); bb_catn(b, e->nat); bb_cat(b, ", strength "); bb_catn(b, e->m_stat);
            if (e->m_appr) bb_cat(b, ", terrain +2");
            if (e->m_first) bb_cat(b, ", first fight +2");
            if (e->m_help) bb_cat(b, ", help +2");
            if (e->m_card) bb_cat(b, ", card +2");
            if (e->m_event) { bb_cat(b, ", event "); bb_catn(b, e->m_event); }
            text_at(160, 132, b, BD_DIM, 0);
            bd_wrap(160, 158, 464, 3, e->prime == BB_PRIME_ASK ? "Your reward first: two gold or a card." :
                    e->crit ? "+3 gold and a card. Do what you want on the track." : e->saved ? "No reward. Pick a change." :
                    e->ok ? "Pick a change for the track." : g->ncards ? "Fate picks the change, or sacrifice cards." : "Fate picks the change.", BD_DIM, 1);
            return 236;
        }
        if (e->step == 2) {
            bd_jt(16, 48, "Which dose?", BD_PAPER, 1);
            bd_wrap(16, 104, 608, 2, bb_str(bb_t_transfo[e->bard][e->tr]), BD_RED, 1);
            bd_wrap(16, 152, 608, 2, bb_str(bb_t_image[e->bard][e->tr]), BD_DIM, 0);
            return 200;
        }
        bd_jt(16, 48, g->play ? (bbu.gbok & 1 ? "Written" : e->tr < 0 ? "Your idea" : "By hand") : "Your turn", BD_PAPER, 1);
        if (g->play && bbu.gbok) text_r(624, 60, "START: LISTEN, KEEP OR UNDO", BD_DIM, 0);
        b[0] = 0; bb_cat(b, bb_track(e->bard)); bb_cat(b, ": ");
        bb_cat(b, e->tr < 0 ? "a free change, as much as you want." : bb_str(bb_t_transfo[e->bard][e->tr]));
        y = 104 + 22 * bd_wrap(16, 104, 608, 2, b, BD_PAPER, 1);
        if (e->dose >= 0) { b[0] = 0; bb_cat(b, bb_str(bb_t_dose[e->dose][0])); bb_cat(b, ": "); bb_cat(b, bb_str(bb_t_dose[e->dose][1])); y += 16 * bd_wrap(16, y + 4, 608, 2, b, BD_DIM, 0) + 4; }
        if (e->card >= 0) { b[0] = 0; bb_cat(b, g->play && (bbu.gbok & 2) ? "+ written, the card: " : "+ the card: "); bb_cat(b, bb_str(bb_t_card[e->card][1])); y += 16 * bd_wrap(16, y + 4, 608, 3, b, BD_RED, 0) + 4; }
        if (e->help >= 0) { b[0] = 0; bb_cat(b, bb_str(bb_t_bard[e->help])); bb_cat(b, " answers a little on the "); bb_cat(b, bb_track(e->help)); bd_wrap(16, y + 4, 608, 2, b, BD_DIM, 0); }
        return 300;
    case BB_MERCHANT:
        bd_art(16, 56, BDI_MERCHANT);
        bd_jt(250, 50, "The merchant", BD_PAPER, 1);
        if (bbu.cur < bbu.nopt && bbu.opt[bbu.cur].kind == BO_BUY) bd_side(104, 7, bb_str(bb_t_card[g->offer[bbu.opt[bbu.cur].arg]][1]), BD_DIM);
        else bd_side(104, 7, "Weapons and harmony 4 gold, second chance 5, the others 3.", BD_DIM);
        return 288;
    case BB_EVENT: case BB_EVRESULT: {
        static const char *const OUT[14] = {"", "The bridge holds. +2 on the next roll.", "A plank gives way. -1 gold.", "You go around. Nothing happens.",
            "You rest. +2 on the next roll.", "You play for the travellers. +1 gold.", "The water is good: a card!", "The water goes to your head. -2 on the next roll.",
            "You go on your way.", "The statue smiles: a Second chance card.", "Nothing happens. -1 gold.", "You greet the statue and go on.",
            "He shows you the whole biome.", "You show him the road. +1 gold."};
        bd_art(16, 56, BDI_EVENT0 + g->event);
        y = bd_side(54, 4, bb_str(bb_t_event[g->event][0]), BD_PAPER);
        if (g->act == BB_EVENT) { bd_side(y + 6, 5, bb_str(bb_t_event[g->event][1 + (bbu.cur & 1)]), BD_DIM); return 288; }
        b[0] = 0;
        if (g->evroll) { bb_cat(b, "D20 = "); bb_catn(b, g->evroll); bb_cat(b, ". "); }
        bb_cat(b, OUT[g->evout % 14]);
        y = bd_side(y + 6, 4, b, BD_RED);
        if (g->gain_card >= 0) bd_side(y, 2, bb_str(bb_t_card[g->gain_card][0]), BD_PAPER);
        return 288;
    }
    case BB_CHEST:
        bd_art(16, 56, BDI_CHEST);
        bd_jt(250, 50, "A chest!", BD_PAPER, 1);
        b[0] = 0; bb_cat(b, "D20 = "); bb_catn(b, g->chest_roll); bb_cat(b, g->gain_gold ? ": 2 gold." : ": a card, ");
        if (!g->gain_gold) bb_cat(b, bb_str(bb_t_card[g->gain_card][0]));
        bd_side(104, 6, b, BD_RED);
        return 288;
    case BB_BREAK:
        bd_jt(16, 48, "The break", BD_PAPER, 1);
        bd_wrap(16, 104, 608, 3, g->play ? "Listen to the section. Which track do you mute? In the song it rests here." : "Listen to the section. Which track do you mute? It comes back next biome.", BD_DIM, 1);
        return 200;
    case BB_ROLE:
        bd_jt(16, 48, bb_str(bb_t_role[x->role][0]), BD_PAPER, 1);
        y = 104 + 22 * bd_wrap(16, 104, 608, 4, bb_str(bb_t_role[x->role][1]), BD_DIM, 1);
        if (g->play) bd_wrap(16, y + 6, 608, 2, bbu.gbok && x->role == BB_ROLE_PEAK ? "Written on the drums. START to listen." : "Do it by hand, listen, then go on.", BD_PAPER, 1);
        return 280;
    default: break;
    }
    /* walking: the map, what is here, the bag */
    bd_frame(13, 55, 216, 186, BD_DARK);
    bd_map(16, 58);
    static int fbi = -2;
    if (fbi == -2) fbi = getenv("SLOOPBOX_BD_BIOME") ? atoi(getenv("SLOOPBOX_BD_BIOME")) : -1;   /* (test hook) */
    bd_fps(240, 50, fbi >= 0 ? fbi : x ? x->biome : 0);   /* the walk, in first person */
    bd_frame(238, 48, 388, 196, BD_DARK);
    b[0] = 0; bb_cat(b, "BAG "); bb_catn(b, g->ncards); bb_cat(b, "/7");
    text_at(16, 250, b, bb_hand_full(g) ? BD_RED : BD_DIM, 0);
    if (bbu.cur < bbu.nopt && (bbu.opt[bbu.cur].kind == BO_BAG || bbu.opt[bbu.cur].kind == BO_DISCARD))
        bd_wrap(100, 250, 524, 1, bb_str(bb_t_card[g->cards[bbu.opt[bbu.cur].arg]][1]), BD_PAPER, 0);
    else bd_wrap(100, 250, 524, 1, bb_hand_full(g) ? "8 cards: throw one away." : bbu.pose ? "On which track?" :
            g->map.pos == g->map.out ? "The exit." : "Up: walk. Left/right: turn. ! encounter $ merchant + chest ? event ^ exit",
            bb_hand_full(g) ? BD_RED : BD_DIM, 0);
    return 278;
}
static void bd_draw_menu(void)
{
    static const char *const M[4] = {"RESUME", "A NEW JOURNEY", "LEAVE: KEEP THIS SONG", "LEAVE: BACK TO MY PROJECT"};
    fill(150, 130, 340, 200, BD_INK);
    bd_frame(150, 130, 340, 200, BD_PAPER);
    bd_jc(SW / 2, 136, "Pause", BD_PAPER, 0);
    for (int i = 0; i < 4; i++) {
        int y = 186 + i * 30, on = i == bdu.menu_row;
        if (on) fill(170, y - 4, 300, 26, BD_PAPER);
        bd_bc(SW / 2, y, M[i], on ? BD_INK : i >= 2 ? BD_GOLD : BD_PAPER);
    }
}
static void bd_draw_bag(void)                    /* the cards view: every card of the bag, what it does */
{
    const struct bb_game *g = &bbg;
    char b[96];
    fill(20, 40, 600, 400, BD_INK);
    bd_frame(20, 40, 600, 400, BD_PAPER);
    b[0] = 0; bb_cat(b, "The bag  "); bb_catn(b, g->ncards); bb_cat(b, "/7   gold "); bb_catn(b, g->gold);
    bd_jt(36, 46, b, BD_PAPER, 0);
    fill(32, 78, 576, 1, BD_DARK);
    if (!g->ncards) { bd_bc(SW / 2, 200, "No card yet.", BD_DIM); bd_wrap(60, 240, 520, 3, "Cards come from chests, merchants, events and great rolls.", BD_DIM, 1); }
    int cur = iclamp(bdu.bag_cur, 0, g->ncards ? g->ncards - 1 : 0);
    for (int i = 0; i < g->ncards && i < 8; i++) {
        int y = 86 + i * 26, c = g->cards[i], on = i == cur;
        if (on) fill(32, y - 2, 576, 25, BD_PAPER);
        b[0] = 0; bb_cat(b, bb_str(bb_t_card[c][0]));
        bd_bt(42, y, b, on ? BD_INK : BD_PAPER);
        text_r(600, y + 4, bb_str(bb_t_kind[bb_card_kind[c]]), on ? BD_INK : BD_GOLD, 0);
    }
    if (g->ncards) {
        fill(32, 302, 576, 1, BD_DARK);
        bd_wrap(40, 310, 560, 5, bb_str(bb_t_card[g->cards[cur]][1]), BD_PAPER, 1);
    }
    text_at(36, 416, "U/D  see a card     A  use it (walking a biome)     X or B  close", BD_DIM, 0);
}
static void bd_tick(void)                        /* the destiny: the next bard's D6, every BB_REVEAL_MS */
{
    while (bbg.screen == BB_DESTINY && bbg.revealed < 4 && SDL_GetTicks() - bbu.reveal_t >= BB_REVEAL_MS) {
        bb_reveal(&bbg);
        bbu.reveal_t += BB_REVEAL_MS;
        bbu.seq = bbg.roll_seq;
        bd_build();
    }
}
static void bd_page(void)                        /* the BARDS page */
{
    char b[96];
    bd_tick();
    if (bbu.seq != bbg.roll_seq) {
        bb_roll_now = SDL_GetTicks() - bbu.roll_t;
        if (bbg.die_kind != 20 || bb_roll_now >= BB_ROLL_MS) { bbu.seq = bbg.roll_seq; bd_build(); }
    }
    int y0 = bd_body(b);
    if (y0 < 470) {
        int rows = (436 - y0) / 26;
        if (rows < 1) rows = 1;
        if (bbu.cur < bbu.top) bbu.top = bbu.cur;
        if (bbu.cur >= bbu.top + rows) bbu.top = (uint8_t)(bbu.cur - rows + 1);
        fill(12, y0 - 6, 616, 1, BD_DARK);
        for (int i = 0; i < rows && bbu.top + i < bbu.nopt; i++) {
            int y = y0 + i * 26, sel = bbu.top + i == bbu.cur;
            bd_label(b, &bbu.opt[bbu.top + i]);
            if ((int)strlen(b) > 50) { b[47] = '.'; b[48] = '.'; b[49] = '.'; b[50] = 0; }
            if (sel) fill(12, y - 2, 616, 25, BD_PAPER);
            bd_bt(22, y, b, sel ? BD_INK : BD_PAPER);
            if (sel && bbu.opt[bbu.top + i].kind == BO_SET) text_r(620, y + 4, "< >", BD_INK, 0);
        }
        if (bbu.top + rows < bbu.nopt) text_r(624, y0 + (rows - 1) * 26 + 4, "v", BD_RED, 0);
    }
    fill(12, SH - 30, 616, 1, BD_DIM);
    if (bbu.msg) text_at(16, SH - 24, bbu.msg, BD_RED, 0);
    else text_at(16, SH - 24, bd_walking() ? "UP/DOWN walk  L/R turn  L2/R2 choose  A ok  X bag  B menu" :
                 "U/D choose   A ok   X bag   B menu   SELECT+R music   START play", BD_DIM, 0);
    if (bdu.bag) bd_draw_bag();
    if (bdu.menu) bd_draw_menu();
}

/* ------------------------------------------------------------------ test: a player that plays on its own --- */
static int bd_auto_rng(int n) { static uint32_t r = 12345; r = r * 1103515245u + 12345u; return (int)((r >> 16) % (uint32_t)n); }
static void bd_auto_walk(void)                   /* towards the nearest place not found yet, else the exit */
{
    const struct bb_map *m = &bbg.map;
    int prev[BB_CELLS], q[BB_CELLS], h = 0, t = 0, goal = -1;
    for (int k = 0; k < BB_CELLS; k++) prev[k] = -2;
    prev[m->pos] = -1; q[t++] = m->pos;
    while (h < t) {
        int k = q[h++];
        if (k != m->pos && (m->place[k] || (!bb_seen(m, k) && 0))) { goal = k; break; }
        for (int d = 0; d < 4; d++) if (m->ways[k] >> d & 1) { int n = k + bb_dx[d] + bb_dy[d] * BB_MW; if (prev[n] == -2) { prev[n] = k; q[t++] = n; } }
    }
    if (goal < 0) goal = m->out;
    if (goal == m->pos) return;
    int k = goal;
    while (prev[k] != m->pos && prev[k] >= 0) k = prev[k];
    for (int d = 0; d < 4; d++) if (m->ways[m->pos] >> d & 1 && m->pos + bb_dx[d] + bb_dy[d] * BB_MW == k) { bbg.map.dir = (int8_t)d; break; }
    lock(); bb_step(&bbg, 1); unlock();
}
static void bd_auto(int n)
{
    for (int i = 0; i < n && bdu.on; i++) {
        bbu.seq = bbg.roll_seq;
        bbu.reveal_t = SDL_GetTicks() - 100000u;
        bd_tick();
        if (bbg.screen == BB_TAVERN) break;
        bd_build();
        if (bd_walking() && bbg.map.pos != bbg.map.out) { bd_auto_walk(); continue; }
        if (!bbu.nopt) continue;
        int pick = -1;
        for (int j = 0; j < bbu.nopt && pick < 0; j++) {   /* forward first: exit, roll, ok, done, composed */
            int kd = bbu.opt[j].kind;
            if (kd == BO_EXIT || kd == BO_FATE || kd == BO_VILLAGE || (kd == BO_ROLL && bbg.enc.bard >= 0)) pick = j;
            if (kd == BO_APPR && bbg.enc.bard < 0 && bb_approach_open(&bbg, bbu.opt[j].arg)) pick = j;
            if (kd == BO_COMPOSED && bbg.vsel >= 0) pick = j;
        }
        if (pick < 0) {
            int c[BO_MAX + 6], nc = 0;
            for (int j = 0; j < bbu.nopt; j++) {
                int kd = bbu.opt[j].kind;
                if (kd == BO_SET || kd == BO_LEAVE || kd == BO_NEW || kd == BO_UNDO || kd == BO_CANCEL || kd == BO_COMPOSED || kd == BO_HELP || kd == BO_CARD || kd == BO_ROLL || kd == BO_APPR) continue;
                if (kd == BO_BAG && bd_auto_rng(4)) continue;
                c[nc++] = j;
            }
            if (!nc) for (int j = 0; j < bbu.nopt; j++) if (bbu.opt[j].kind == BO_COMPOSED || bbu.opt[j].kind == BO_OK) c[nc++] = j;
            if (!nc) continue;
            pick = c[bd_auto_rng(nc)];
        }
        if (bbu.opt[pick].kind == BO_FATE && !bbu.confirm) bd_do(&bbu.opt[pick]);
        bd_do(&bbu.opt[pick]);
        bbu.seq = bbg.roll_seq;
    }
    bd_build();
}
