/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Gonzi Audio */
/* Beat & Bards on the FM-1: the rules (see bards.h). No screen, no sound: the page (ui_bards.c) calls these and draws
 * the state. A C port of the game's engine/bards/bards_engine.h (MIT, Gonzi Audio), brought to the site's rules of
 * 28/11/2026 (538309e). Every die comes from the state's own generator: a saved game goes on the same way. */
#include "bards_data.inc"

static const int8_t bb_dx[4] = {0, 1, 0, -1}, bb_dy[4] = {-1, 0, 1, 0};
/* the chord grids (degrees, one per half bar), the scales, the apprentice's keys (note 0 = C) */
static const uint8_t bb_grid_deg[2][2][4] = {{{1, 6, 3, 7}, {1, 4, 6, 7}}, {{1, 5, 6, 4}, {1, 6, 4, 5}}};
static const uint8_t bb_scale[2][7] = {{0, 2, 3, 5, 7, 8, 10}, {0, 2, 4, 5, 7, 9, 11}};
static const uint8_t bb_easy_key[6][2] = {{9, 0}, {9, 0}, {4, 0}, {4, 0}, {2, 0}, {0, 1}};
#define BB_MAGIC 0x42424634u            /* "BBF4": the FM-1's games, rules of 03/12 (two weapons) */

static int bb_d(struct bb_game *g, int n)   /* 1..n */
{
    uint32_t x = g->rng ? g->rng : 0x2545F491u;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    g->rng = x;
    return 1 + (int)((x >> 3) % (uint32_t)n);
}
static void bb_show(struct bb_game *g, int v, int faces) { g->die = (int8_t)v; g->die_kind = (int8_t)faces; g->roll_seq++; }
static struct bb_section *bb_sec(struct bb_game *g) { return &g->sec[g->nsec > 0 ? g->nsec - 1 : 0]; }
static int bb_seen(const struct bb_map *m, int k) { return (int)(m->seen[k >> 5] >> (k & 31) & 1u); }
static int bb_bits(uint32_t v) { int n = 0; while (v) { n += (int)(v & 1u); v >>= 1; } return n; }

/* ------------------------------------------------------------------------------------------------ preparation */
static void bb_new(struct bb_game *g)
{
    uint32_t r = g->rng;
    int8_t nb = g->nb ? g->nb : 3, level = g->level, adv = g->advanced, play = g->play;
    memset(g, 0, sizeof *g);
    g->magic = BB_MAGIC; g->rng = r;
    g->screen = BB_PREP; g->nb = nb; g->level = level; g->advanced = adv; g->play = play; g->gold = 3;
    g->vsel = -1; g->refrain = g->advised = -1; g->gain_card = -1;
    g->offer[0] = g->offer[1] = g->offer[2] = -1;
    g->die_kind = 20;
}
static void bb_set_length(struct bb_game *g, int nb) { if (g->screen == BB_PREP && nb >= 2 && nb <= BB_MAX_SECTIONS) g->nb = (int8_t)nb; }
static void bb_set_level(struct bb_game *g, int l)
{
    if (g->screen == BB_PREP && l >= 0 && l <= 2) { g->level = (int8_t)l; if (!l) g->advanced = 0; }
}
static void bb_set_advanced(struct bb_game *g, int on) { if (g->screen == BB_PREP) g->advanced = (int8_t)(on && g->level > 0); }

static void bb_gain(struct bb_game *g, int c)   /* a card won: the purse is 2 gold at once, a 3rd second chance 2 gold */
{
    int i, sc = 0;
    g->gain_card = -1; g->gain_gold = 0;
    for (i = 0; i < g->ncards; i++) sc += g->cards[i] == BB_SECOND;
    if (c == BB_PURSE || (c == BB_SECOND && sc >= 2) || g->ncards >= BB_MAX_CARDS) { g->gold += 2; g->gain_gold = 2; return; }
    g->cards[g->ncards++] = (int8_t)c;
    g->gain_card = (int8_t)c;
}
static int bb_pick(struct bb_game *g, int kind)   /* a card of a kind, at random */
{
    int c, n = 0, k;
    for (c = 0; c < BB_CARDS; c++) n += bb_card_kind[c] == kind;
    k = bb_d(g, n) - 1;
    for (c = 0; c < BB_CARDS; c++) if (bb_card_kind[c] == kind && !k--) return c;
    return 0;
}
/* the destiny: tempo, key, chords, the scrolls offered, four different traits, a D6 per bard (shown one by one) */
static void bb_destiny(struct bb_game *g)
{
    int b, i, tr[BB_TRAITS];
    if (g->screen != BB_PREP) return;
    g->tempo = (uint8_t)(55 + bb_d(g, 20) + bb_d(g, 20) + bb_d(g, 20) + bb_d(g, 20));
    for (b = 0; b < 4; b++) {
        int a = bb_d(g, bb_scrolls[b]) - 1, c;
        do c = bb_d(g, bb_scrolls[b]) - 1; while (c == a);
        g->scrolls[b][0] = (int8_t)a; g->scrolls[b][1] = (int8_t)c;
    }
    if (!g->level) { int k = bb_d(g, 6) - 1; g->note = (int8_t)bb_easy_key[k][0]; g->mode = (int8_t)bb_easy_key[k][1]; }
    else { g->note = (int8_t)(bb_d(g, 12) - 1); g->mode = bb_d(g, 6) <= 4 ? 0 : 1; }
    g->grid = bb_d(g, 6) % 2 ? 0 : 1;
    for (i = 0; i < BB_TRAITS; i++) tr[i] = i;
    for (i = BB_TRAITS - 1; i > 0; i--) { int j = bb_d(g, i + 1) - 1, t = tr[i]; tr[i] = tr[j]; tr[j] = t; }
    for (b = 0; b < 4; b++) { g->stats[b] = (int8_t)bb_d(g, 6); g->traits[b] = (int8_t)tr[b]; g->leads[b] = 0; }
    g->revealed = 0; g->screen = BB_DESTINY;
    bb_show(g, g->stats[0], 6);
}
static void bb_reveal(struct bb_game *g)
{
    if (g->screen != BB_DESTINY || g->revealed >= 4) return;
    if (++g->revealed < 4) bb_show(g, g->stats[g->revealed], 6);
}
static void bb_to_village(struct bb_game *g)
{
    if (g->screen != BB_DESTINY || g->revealed < 4) return;
    g->screen = BB_VILLAGE; g->vi = 0; g->vsel = -1;
    if (!g->ncards) {   /* the hand to start with: a spell, a technique and one card at random (never a purse) */
        int c;
        bb_gain(g, bb_pick(g, 0)); bb_gain(g, bb_pick(g, 2));
        do c = bb_d(g, BB_CARDS) - 1; while (c == BB_PURSE);
        bb_gain(g, c);
        g->gain_card = -1; g->gain_gold = 0;
    }
}

/* ------------------------------------------------------------------------------------------------ the village */
static int bb_vbard(const struct bb_game *g) { return bb_village_bard[g->vi < 4 ? g->vi : 3]; }
static int bb_scrolls_offered(const struct bb_game *g) { return g->level == 0 || (g->level == 1 && g->vi < 2); }
/* the village's choice i (0, 1 the two scrolls, 2 the recipe, 3 free) as what the bard plays: a scroll 0..7, recipe, free */
static int bb_village_choice(const struct bb_game *g, int b, int i) { return i < 2 ? g->scrolls[b][i] : i == 2 ? BB_RECIPE : BB_FREE; }
static void bb_village_select(struct bb_game *g, int i)
{
    if (g->screen == BB_VILLAGE && i >= 0 && i < 4 && (i >= 2 || bb_scrolls_offered(g))) g->vsel = (int8_t)i;
}
static void bb_new_passage(struct bb_game *g);
static void bb_village_done(struct bb_game *g)
{
    int b;
    if (g->screen != BB_VILLAGE || g->vsel < 0) return;
    b = bb_vbard(g);
    g->village[b] = (int8_t)bb_village_choice(g, b, g->vsel);
    g->vi++; g->vsel = -1;
    if (g->vi > 3) { g->screen = BB_PASSAGE; bb_new_passage(g); }
}

/* ------------------------------------------------------------------------------------------------ the chords */
/* the four places of a section's chords (indices into the destiny's four chords): 1 = a a a a, 2 = a a b b, 3 = a b c c */
static int bb_common(const uint8_t *dg, int i)
{
    int c = 0, a, b;
    for (a = 0; a < 3; a++) for (b = 0; b < 3; b++) c += (dg[i] - 1 + 2 * a) % 7 == (dg[0] - 1 + 2 * b) % 7;
    return c;
}
static void bb_places(const struct bb_game *g, const struct bb_section *x, int out[4])
{
    static const uint8_t P[4][4] = {{0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 1, 1}, {0, 1, 2, 2}};
    const uint8_t *dg = bb_grid_deg[g->mode][g->grid];
    int n = x ? (x->nacc ? x->nacc : 4) : 4, ord[3] = {1, 2, 3}, keep[4], nk = 0, i, j;
    if (n >= 4) { for (i = 0; i < 4; i++) out[i] = i; return; }
    for (i = 0; i < 3; i++) for (j = i + 1; j < 3; j++) {
        int ci = bb_common(dg, ord[i]), cj = bb_common(dg, ord[j]);
        if (cj > ci || (cj == ci && ord[j] > ord[i])) { int t = ord[i]; ord[i] = ord[j]; ord[j] = t; }
    }
    for (i = 0; i < 4; i++) { int gone = 0; for (j = 0; j < 4 - n; j++) gone |= ord[j] == i; if (!gone) keep[nk++] = i; }
    for (i = 0; i < 4; i++) out[i] = keep[P[n][i]];
}
/* a chord of a section as it sounds (its harmony cards): degree 1..7, root 0..11, minor, suspended (x 0: the destiny's) */
static void bb_chord(const struct bb_game *g, const struct bb_section *x, int place, int *degree, int *root, int *minor, int *sus)
{
    int pl[4], d, k;
    bb_places(g, x, pl);
    d = bb_grid_deg[g->mode][g->grid][pl[place]];
    if (x && x->fix[place]) d = x->fix[place];
    k = d - 1;
    *degree = d;
    *root = (g->note + bb_scale[g->mode][k] + (x ? x->lift : 0)) % 12;
    *minor = (bb_scale[g->mode][(k + 2) % 7] - bb_scale[g->mode][k] + 12) % 12 == 3;
    *sus = 0;
    if (x && place == 3) { if (x->borrowed) *minor = !*minor; *sus = x->sus != 0; }
}
/* what a harmony card changes in the section's chords: Cadence (last chord -> V, or the third -> IV if it already is),
 * Accord emprunte (the last chord's other colour), Suspension (it hangs), Montee (a whole step up) */
static void bb_harmony(struct bb_game *g, int c)
{
    struct bb_section *x;
    if (c < 0 || bb_card_kind[c] != 4 || !g->nsec) return;
    x = bb_sec(g);
    if (c == BB_CADENCE) {
        int d, r, m, s;
        bb_chord(g, x, 3, &d, &r, &m, &s);
        if (d != 5) { x->fix[3] = 5; x->borrowed = 0; x->sus = 0; } else x->fix[2] = 4;
    } else if (c == BB_BORROWED) x->borrowed = (int8_t)!x->borrowed;
    else if (c == BB_SUS) x->sus = 1;
    else if (c == BB_LIFT) x->lift = (int8_t)(x->lift + 2);
}

/* ------------------------------------------------------------------------------------------------ the passage */
static int8_t bb_role(struct bb_game *g) { static const uint8_t R[6] = {0, 0, 1, 1, 2, 3}; return (int8_t)R[bb_d(g, 6) - 1]; }
static void bb_new_passage(struct bb_game *g)
{
    int prev = g->nsec ? bb_sec(g)->biome : -1, av[BB_BIOMES], n = 0, b, a, c;
    for (b = 0; b < BB_BIOMES; b++) if (b != prev) av[n++] = b;
    a = bb_d(g, n) - 1;
    do c = bb_d(g, n) - 1; while (c == a);
    g->pass_biome[0] = (int8_t)av[a]; g->pass_biome[1] = (int8_t)av[c];
    if (g->advanced) { g->pass_role[0] = bb_role(g); g->pass_role[1] = bb_role(g); }
    else g->pass_role[0] = g->pass_role[1] = -1;
    g->pass_rerolled = 0;
}
static int bb_last_passage(const struct bb_game *g) { return g->nsec == g->nb - 1; }
/* 0 a plain choice, 1 the last biome (go on / back to the theme), 2 roles */
static int bb_passage_kind(const struct bb_game *g) { return g->advanced ? 2 : (bb_last_passage(g) && g->nsec > 0 ? 1 : 0); }
static void bb_make_map(struct bb_game *g);
static void bb_enter(struct bb_game *g, int biome, int role, int theme)
{
    struct bb_section *x;
    int prev_mood, last, m, nacc = 4;
    if (g->nsec >= BB_MAX_SECTIONS) return;
    prev_mood = g->nsec ? bb_sec(g)->biome * BB_MOODS + bb_sec(g)->mood : -1;
    last = (g->nsec && !theme) ? (bb_sec(g)->nacc ? bb_sec(g)->nacc : 4) : 4;
    x = &g->sec[g->nsec++];
    memset(x, 0, sizeof *x);
    x->biome = (int8_t)biome; x->role = (int8_t)role; x->theme = (int8_t)!!theme; x->cut = -1;
    if (!theme && g->nsec > 1) x->two = g->sec[g->nsec - 2].two;   /* (the theme: the village loop, the first tracks) */
    do m = bb_d(g, BB_MOODS) - 1; while (biome * BB_MOODS + m == prev_mood);
    x->mood = (int8_t)m;
    if (!theme) do nacc = bb_d(g, 4); while (nacc == last);   /* never the same number of chords twice in a row */
    x->nacc = (int8_t)nacc;
    bb_make_map(g);
    g->screen = BB_BIOME; g->act = BB_INFO;
    if (!theme) bb_show(g, nacc, 4);
}
static void bb_passage_choose(struct bb_game *g, int i, int theme)
{
    int k = bb_passage_kind(g);
    if (g->screen != BB_PASSAGE || i < 0 || i > 1) return;
    if (k == 2) theme = g->pass_role[i] == BB_ROLE_THEME;
    else if (k == 0) theme = 0;
    bb_enter(g, g->pass_biome[i], k == 2 ? g->pass_role[i] : -1, theme);
}
static void bb_reroll_roles(struct bb_game *g)
{
    if (g->screen == BB_PASSAGE && g->advanced && !g->pass_rerolled) { g->pass_role[0] = bb_role(g); g->pass_role[1] = bb_role(g); g->pass_rerolled = 1; }
}
static void bb_end_biome(struct bb_game *g)
{
    g->act = BB_NONE;
    if (g->nsec >= g->nb) {
        int r = 0, i;
        g->screen = BB_TAVERN;
        for (i = 0; i < g->nsec; i++) if (g->sec[i].ok >= g->sec[r].ok) r = i;
        g->refrain = g->advised = (int8_t)r;
    } else { g->screen = BB_PASSAGE; bb_new_passage(g); }
}

/* ------------------------------------------------------------------------------------------------ the walk */
static int bb_known(const struct bb_game *g, int k)
{
    const struct bb_map *m = &g->map;
    int d;
    if (!m->used[k]) return 0;
    if (m->all || bb_seen(m, k)) return 1;
    for (d = 0; d < 4; d++) if (m->ways[k] >> d & 1) if (bb_seen(m, k + bb_dx[d] + bb_dy[d] * BB_MW)) return 1;
    return 0;
}
static int bb_ahead(const struct bb_game *g, int sens)   /* the square in front (1) or behind (-1), -1: no way */
{
    const struct bb_map *m = &g->map;
    int d = sens > 0 ? m->dir : (m->dir + 2) % 4;
    if (!(m->ways[m->pos] >> d & 1)) return -1;
    return m->pos + bb_dx[d] + bb_dy[d] * BB_MW;
}
static int bb_hand_full(const struct bb_game *g) { return g->ncards > BB_HAND; }
static int bb_can_walk(const struct bb_game *g) { return g->screen == BB_BIOME && g->act == BB_NONE && !bb_hand_full(g); }
static void bb_encounter(struct bb_game *g);
static void bb_chest(struct bb_game *g);
static void bb_event(struct bb_game *g);
static void bb_go(struct bb_game *g, int k)
{
    struct bb_map *m = &g->map;
    int fresh = !bb_seen(m, k), p = m->place[k], i;
    m->pos = (int8_t)k;
    m->seen[k >> 5] |= 1u << (k & 31);
    if (!fresh || !p) return;
    m->place[k] = 0; m->found[k] = (uint8_t)p;
    if (p == BB_PL_ENC) bb_encounter(g);
    else if (p == BB_PL_CHEST) bb_chest(g);
    else if (p == BB_PL_MERCHANT) { for (i = 0; i < 3; i++) g->offer[i] = (int8_t)(bb_d(g, BB_CARDS) - 1); g->act = BB_MERCHANT; }
    else bb_event(g);
}
static void bb_step(struct bb_game *g, int sens) { int n; if (!bb_can_walk(g)) return; n = bb_ahead(g, sens); if (n >= 0) bb_go(g, n); }
static void bb_turn(struct bb_game *g, int sens) { if (bb_can_walk(g)) g->map.dir = (int8_t)((g->map.dir + (sens > 0 ? 1 : 3)) % 4); }
static void bb_exit_biome(struct bb_game *g)
{
    const struct bb_section *x = bb_sec(g);
    if (!bb_can_walk(g) || g->map.pos != g->map.out) return;
    if (x->role == BB_ROLE_BREAK) g->act = BB_BREAK;
    else if (x->role == BB_ROLE_BUILD || x->role == BB_ROLE_PEAK) g->act = BB_ROLE;
    else bb_end_biome(g);
}
static void bb_break_cut(struct bb_game *g, int bard) { if (g->act == BB_BREAK && bard >= 0 && bard < 4) { bb_sec(g)->cut = (int8_t)bard; bb_end_biome(g); } }
static void bb_role_done(struct bb_game *g) { if (g->act == BB_ROLE) bb_end_biome(g); }
static void bb_info_done(struct bb_game *g) { if (g->screen == BB_BIOME && g->act == BB_INFO) g->act = BB_NONE; }

/* ------------------------------------------------------------------------------------------------ places */
static int bb_price(int c) { return c == BB_SECOND ? 5 : (bb_card_kind[c] == 1 || bb_card_kind[c] == 4) ? 4 : 3; }
static void bb_chest(struct bb_game *g)
{
    int r = bb_d(g, 20);
    bb_show(g, r, 20); g->chest_roll = (int8_t)r; g->gain_card = -1; g->gain_gold = 0;
    if (r <= 10) { g->gold += 2; g->gain_gold = 2; } else bb_gain(g, bb_d(g, BB_CARDS) - 1);
    g->act = BB_CHEST;
}
static void bb_chest_ok(struct bb_game *g) { if (g->act == BB_CHEST) g->act = BB_NONE; }
static void bb_buy(struct bb_game *g, int i)
{
    if (g->act != BB_MERCHANT || i < 0 || i > 2 || g->offer[i] < 0 || g->gold < bb_price(g->offer[i]) || bb_hand_full(g)) return;
    g->gold = (int8_t)(g->gold - bb_price(g->offer[i])); bb_gain(g, g->offer[i]); g->offer[i] = -1;
}
static void bb_leave_merchant(struct bb_game *g) { if (g->act == BB_MERCHANT) g->act = BB_NONE; }
static void bb_event(struct bb_game *g)
{
    struct bb_section *x = bb_sec(g);
    int i;
    do i = bb_d(g, BB_EVENTS) - 1; while ((x->events >> i & 1) && x->events != (1u << BB_EVENTS) - 1u);   /* never twice in a biome */
    x->events |= (uint8_t)(1u << i); g->event = (int8_t)i; g->evout = BB_EO_NONE; g->evroll = 0; g->act = BB_EVENT;
}
static void bb_event_choose(struct bb_game *g, int opt)   /* option 0 (the risky one, often with a D20) or 1 */
{
    int i = g->event, r, die, out = BB_EO_NONE;
    if (g->act != BB_EVENT) return;
    r = bb_d(g, 20);
    die = !opt && (i == 0 || i == 2 || (i == 3 && g->gold >= 1));
    g->evroll = die ? (int8_t)r : 0;
    if (die) bb_show(g, r, 20);
    g->gain_card = -1; g->gain_gold = 0;
    switch (i) {
    case 0: if (opt) out = BB_EO_BRIDGE_AROUND; else if (r >= 11) { g->bonus += 2; out = BB_EO_BRIDGE_OK; } else { g->gold = (int8_t)(g->gold > 0 ? g->gold - 1 : 0); out = BB_EO_BRIDGE_FAIL; } break;
    case 1: if (opt) { g->gold++; out = BB_EO_FIRE_PLAY; } else { g->bonus += 2; out = BB_EO_FIRE_REST; } break;
    case 2: if (opt) out = BB_EO_SPRING_PASS; else if (r >= 11) { bb_gain(g, bb_d(g, BB_CARDS) - 1); out = BB_EO_SPRING_CARD; } else { g->bonus -= 2; out = BB_EO_SPRING_FAIL; } break;
    case 3: if (opt || g->gold < 1) out = BB_EO_STATUE_SALUTE; else { g->gold--; if (r >= 11) { bb_gain(g, BB_SECOND); out = BB_EO_STATUE_CARD; } else out = BB_EO_STATUE_NOTHING; } break;
    default: if (opt) { g->gold++; out = BB_EO_GUIDE_GOLD; } else { g->map.all = 1; out = BB_EO_GUIDE_MAP; } break;
    }
    g->evout = (int8_t)out; g->act = BB_EVRESULT;
}
static void bb_event_ok(struct bb_game *g) { if (g->act == BB_EVRESULT) g->act = BB_NONE; }

/* ------------------------------------------------------------------------------------------------ the bag */
static void bb_remove_at(struct bb_game *g, int i) { for (; i + 1 < g->ncards; i++) g->cards[i] = g->cards[i + 1]; g->ncards--; }
static int bb_has(const struct bb_game *g, int c) { int i; for (i = 0; i < g->ncards; i++) if (g->cards[i] == c) return i; return -1; }
static void bb_add_change(struct bb_game *g, int bard, int tr, int dose, int card, int help)
{
    struct bb_section *x = bb_sec(g);
    struct bb_change *c;
    if (x->nchanges >= BB_MAX_CHANGES) return;
    c = &x->ch[x->nchanges++];
    c->bard = (int8_t)bard; c->tr = (int8_t)tr; c->dose = (int8_t)dose; c->card = (int8_t)card; c->help = (int8_t)help;
}
/* a weapon (03/12): the bard gets a second track with another sound; Ambidextre: it plays in this section, and in each
 * section the player chooses which of the two plays (bb_hand_choose); Arme a deux mains: both play the same notes */
static void bb_arm(struct bb_game *g, int bard, int c)
{
    if (c < 0 || bb_card_kind[c] != 1 || bard < 0 || bard > 3) return;
    g->hand[bard] = (int8_t)(c == BB_TWOHANDS ? 2 : 1);
    if (g->nsec) { if (c == BB_TWOHANDS) bb_sec(g)->two &= (uint8_t)~(1u << bard); else bb_sec(g)->two |= (uint8_t)(1u << bard); }
    g->arm_last = (int8_t)bard; g->arm_seq++;
}
static void bb_hand_choose(struct bb_game *g, int bard, int two)
{
    if (bard < 0 || bard > 3 || g->hand[bard] != 1 || !g->nsec) return;
    if (two) bb_sec(g)->two |= (uint8_t)(1u << bard); else bb_sec(g)->two &= (uint8_t)~(1u << bard);
}
/* in a biome: a spell, a technique or a weapon on a bard's track, a harmony card on the section, the map of the land */
static int bb_card_on(struct bb_game *g, int slot, int bard)
{
    int c;
    if (g->screen != BB_BIOME || slot < 0 || slot >= g->ncards || bard < 0 || bard >= 4) return 0;
    c = g->cards[slot];
    if (bb_card_kind[c] != 0 && bb_card_kind[c] != 1 && bb_card_kind[c] != 2) return 0;
    bb_remove_at(g, slot); bb_add_change(g, bard, 100 + c, -1, -1, -1); bb_arm(g, bard, c);
    return 1;
}
static int bb_card_use(struct bb_game *g, int slot)
{
    int c;
    if (slot < 0 || slot >= g->ncards) return 0;
    c = g->cards[slot];
    if (c == BB_MAPCARD && g->screen == BB_BIOME) { bb_remove_at(g, slot); g->map.all = 1; return 1; }
    if (bb_card_kind[c] == 4 && g->screen == BB_BIOME && g->nsec) { bb_remove_at(g, slot); bb_add_change(g, -1, 100 + c, -1, -1, -1); bb_harmony(g, c); return 1; }
    return 0;
}
static void bb_discard(struct bb_game *g, int slot) { if (bb_hand_full(g) && slot >= 0 && slot < g->ncards) bb_remove_at(g, slot); }

/* ------------------------------------------------------------------------------------------------ an encounter */
static void bb_encounter(struct bb_game *g)
{
    struct bb_section *x = bb_sec(g);
    struct bb_enc *e = &g->enc;
    int ty, i;
    do { int r = bb_d(g, 20); ty = 0; while (r > bb_type_max[x->biome][ty]) ty++; }
    while ((x->types_seen >> ty & 1) && x->types_seen != 15);
    x->types_seen |= (uint8_t)(1u << ty);
    memset(e, 0, sizeof *e);
    e->prime = BB_PRIME_NONE;
    for (i = 0; i < BB_ENCS; i++) if (bb_enc_type[x->biome][i] == ty) e->idx = (int8_t)i;
    e->type = (int8_t)ty; e->bard = e->help = e->card_slot = e->card = e->tr = e->dose = -1;
    g->act = BB_ENC;
}
static int bb_appr_bard(const struct bb_game *g, int slot) { return bb_enc_appr[g->sec[g->nsec - 1].biome][g->enc.idx][slot]; }
/* a bard who already led in this biome waits, unless all three did */
static int bb_approach_open(const struct bb_game *g, int slot)
{
    const struct bb_section *x = &g->sec[g->nsec - 1];
    int all = 1, k;
    for (k = 0; k < 3; k++) if (!(x->leaders >> bb_appr_bard(g, k) & 1)) all = 0;
    return all || !(x->leaders >> bb_appr_bard(g, slot) & 1);
}
static void bb_enc_choose(struct bb_game *g, int slot)
{
    struct bb_enc *e = &g->enc;
    if (g->act != BB_ENC || e->step != 0 || slot < 0 || slot > 2 || !bb_approach_open(g, slot)) return;
    e->bard = (int8_t)bb_appr_bard(g, slot);
    if (e->help == e->bard) e->help = -1;
}
static void bb_enc_cycle_help(struct bb_game *g)   /* none, the first who may help, the next... none */
{
    struct bb_enc *e = &g->enc;
    int b, start;
    if (g->act != BB_ENC || e->step != 0 || e->bard < 0) return;
    start = e->help + 1;
    for (b = start; b < 4; b++) if (b != e->bard && !(bb_sec(g)->helpers >> b & 1)) { e->help = (int8_t)b; return; }
    e->help = -1;
}
/* a card before the roll: a spell, a weapon, a technique, a harmony card, the bottle in a social encounter, the rope in endurance */
static int bb_playable(const struct bb_game *g, int c)
{
    int t = g->enc.type, k = bb_card_kind[c];
    return k == 0 || k == 1 || k == 2 || k == 4 || (c == BB_BOTTLE && t == 2) || (c == BB_ROPE && t == 1);
}
static void bb_enc_cycle_card(struct bb_game *g)
{
    struct bb_enc *e = &g->enc;
    int i;
    if (g->act != BB_ENC || e->step != 0) return;
    for (i = e->card_slot + 1; i < g->ncards; i++) if (bb_playable(g, g->cards[i])) { e->card_slot = (int8_t)i; return; }
    e->card_slot = -1;
}
static void bb_offers3(struct bb_game *g)
{
    struct bb_enc *e = &g->enc;
    int o[6] = {0, 1, 2, 3, 4, 5}, i;
    for (i = 5; i > 0; i--) { int j = bb_d(g, i + 1) - 1, t = o[i]; o[i] = o[j]; o[j] = t; }
    e->noffers = 3;
    for (i = 0; i < 3; i++) e->offers[i] = (int8_t)o[i];
}
/* the throw: the die, the strength - 3, +2 for the bard's own terrain or (not both) a first fight, +2 for a helping
 * hand, +2 for a card played before, the bonus of an event; BB_THRESHOLD or more wins, 20 is a critical hit */
static void bb_roll(struct bb_game *g, int r)
{
    struct bb_enc *e = &g->enc;
    struct bb_section *x = bb_sec(g);
    int b = e->bard, nat = b == bb_natural[e->type], tot, i;
    if (!e->deja) {
        if (e->card_slot >= 0 && e->card_slot < g->ncards) e->card = g->cards[e->card_slot];
        for (i = 0; i < 4; i++) e->hfix[i] = x->fix[i];
        e->hborrowed = x->borrowed; e->hsus = x->sus; e->hlift = x->lift;
    }
    e->m_stat = (int8_t)(g->stats[b] - 3); e->m_appr = (int8_t)(nat ? 2 : 0); e->m_first = e->m_help = e->m_card = e->m_event = e->m_sac = 0;
    e->saved = 0;
    if (!nat && (e->fresh || (!e->deja && !g->leads[b]))) { e->fresh = 1; e->m_first = 2; }
    if (e->help >= 0) { e->m_help = 2; if (!e->deja) x->helpers |= (uint8_t)(1u << e->help); }
    if (e->card >= 0) { e->m_card = 2; if (!e->deja) { bb_remove_at(g, e->card_slot); e->card_slot = -1; bb_arm(g, e->bard, e->card); } }
    if (g->bonus) { e->m_event = g->bonus; g->bonus = 0; }
    tot = r + e->m_stat + e->m_appr + e->m_first + e->m_help + e->m_card + e->m_event;
    e->nat = (int8_t)r; e->total = (int8_t)tot; e->crit = r == 20; e->ok = e->crit || tot >= BB_THRESHOLD;
    x->leaders |= (uint8_t)(1u << b);
    if (!e->deja) g->leads[b]++;
    e->deja = 1;
    bb_show(g, r, 20);
    g->gain_card = -1; g->gain_gold = 0; e->prime = BB_PRIME_NONE;
    if (e->crit) { g->gold += 3; x->ok++; bb_gain(g, bb_d(g, BB_CARDS) - 1); e->noffers = 6; for (i = 0; i < 6; i++) e->offers[i] = (int8_t)i; }
    else if (e->ok) { x->ok++; e->prime = BB_PRIME_ASK; bb_offers3(g); }
    else { e->noffers = 1; e->offers[0] = (int8_t)(bb_d(g, 6) - 1); }
    e->step = 1;
}
static void bb_enc_roll(struct bb_game *g) { struct bb_enc *e = &g->enc; if (g->act == BB_ENC && e->step == 0 && e->bard >= 0) bb_roll(g, bb_d(g, 20)); }
/* a failed roll saved by cards: each one sacrificed gives +2 (+4: the bottle on a social roll, the rope on an endurance
 * roll), its effect lost; at the threshold the roll is saved: the change chosen among three, no reward */
static int bb_sacrifice_bonus(const struct bb_game *g, int c) { return (c == BB_BOTTLE && g->enc.type == 2) || (c == BB_ROPE && g->enc.type == 1) ? 4 : 2; }
static void bb_sacrifice(struct bb_game *g, int slot)
{
    struct bb_enc *e = &g->enc;
    int b;
    if (g->act != BB_ENC || e->step != 1 || e->ok || slot < 0 || slot >= g->ncards) return;
    b = bb_sacrifice_bonus(g, g->cards[slot]);
    bb_remove_at(g, slot);
    e->m_sac = (int8_t)(e->m_sac + b); e->total = (int8_t)(e->total + b);
    if (e->total >= BB_THRESHOLD) { e->ok = 1; e->saved = 1; e->prime = BB_PRIME_SAVED; bb_sec(g)->ok++; bb_offers3(g); }
}
static void bb_enc_prime(struct bb_game *g, int k)   /* a success's reward: two gold (0) or a card drawn (1) */
{
    struct bb_enc *e = &g->enc;
    if (g->act != BB_ENC || e->step != 1 || e->prime != BB_PRIME_ASK) return;
    if (!k) { g->gold += 2; e->prime = BB_PRIME_GOLD; g->gain_card = -1; g->gain_gold = 2; }
    else { bb_gain(g, bb_d(g, BB_CARDS) - 1); e->prime = BB_PRIME_CARD; }
}
static void bb_enc_pick(struct bb_game *g, int k)
{
    struct bb_enc *e = &g->enc;
    if (g->act != BB_ENC || e->step != 1 || k < 0 || k >= e->noffers || e->prime == BB_PRIME_ASK) return;
    e->tr = e->offers[k]; e->step = 2;
}
static void bb_enc_free(struct bb_game *g)   /* a critical hit: your own idea */
{
    struct bb_enc *e = &g->enc;
    if (g->act != BB_ENC || e->step != 1 || !e->crit) return;
    e->tr = -1; e->dose = -1; e->step = 3; bb_add_change(g, e->bard, -1, -1, e->card, e->help); bb_harmony(g, e->card);
}
static void bb_enc_second(struct bb_game *g)
{
    struct bb_enc *e = &g->enc;
    int i = bb_has(g, BB_SECOND), o;
    if (g->act != BB_ENC || e->step != 1 || e->ok || i < 0) return;
    bb_remove_at(g, i);
    do o = bb_d(g, BB_TRANSFOS) - 1; while (o == e->offers[0]);
    e->offers[0] = (int8_t)o; e->noffers = 1;
}
static void bb_enc_loaded(struct bb_game *g)
{
    struct bb_enc *e = &g->enc;
    int i = bb_has(g, BB_LOADED);
    if (g->act != BB_ENC || e->step != 1 || e->ok || i < 0) return;
    bb_remove_at(g, i); e->step = 0; bb_roll(g, bb_d(g, 20));
}
static void bb_enc_dose(struct bb_game *g, int k)
{
    struct bb_enc *e = &g->enc;
    if (g->act != BB_ENC || e->step != 2 || k < 0 || k >= BB_DOSES) return;
    e->dose = (int8_t)k; e->step = 3; bb_add_change(g, e->bard, e->tr, e->dose, e->card, e->help); bb_harmony(g, e->card);
}
static void bb_enc_undo(struct bb_game *g)
{
    struct bb_section *x = bb_sec(g);
    const struct bb_enc *e = &g->enc;
    int i;
    if (g->act != BB_ENC || e->step != 3) return;
    if (x->nchanges > 0) x->nchanges--;
    if (e->card >= 0 && bb_card_kind[e->card] == 4) { for (i = 0; i < 4; i++) x->fix[i] = e->hfix[i]; x->borrowed = e->hborrowed; x->sus = e->hsus; x->lift = e->hlift; }
    g->act = BB_NONE;
}
static void bb_enc_done(struct bb_game *g) { if (g->act == BB_ENC && g->enc.step == 3) g->act = BB_NONE; }

/* ------------------------------------------------------------------------------------------------ the tavern */
static void bb_set_refrain(struct bb_game *g, int i) { if (g->screen == BB_TAVERN && i >= 0 && i < g->nsec) g->refrain = (int8_t)i; }
/* the soloist: the bard who led the fewest encounters, never the one a break mutes in the section played again */
static int bb_soloist(const struct bb_game *g)
{
    int cut = (g->refrain >= 0 && g->refrain < g->nsec) ? g->sec[g->refrain].cut : -1, a = -1, b;
    for (b = 0; b < 4; b++) if (b != cut && (a < 0 || g->leads[b] < g->leads[a])) a = b;
    return a;
}

/* ------------------------------------------------------------------------------------------------ the map */
/* a winding trunk from the entrance (bottom row) to the exit (top row), then branches ending in dead ends, about 25
 * squares; an encounter always on the trunk; 0 to 2 more, a merchant, a chest, an event and a chest or an event at the
 * end of branches first (the site's draw) */
static int bb_in(int x, int y) { return x >= 0 && x < BB_MW && y >= 0 && y < BB_MH; }
static int bb_occ(const struct bb_map *m, int x, int y) { return bb_in(x, y) && m->used[y * BB_MW + x]; }
static int bb_nb(const struct bb_map *m, int x, int y) { int c = 0, d; for (d = 0; d < 4; d++) c += bb_occ(m, x + bb_dx[d], y + bb_dy[d]); return c; }
static void bb_link(struct bb_map *m, int a, int b, int d) { m->ways[a] |= (uint8_t)(1u << d); m->ways[b] |= (uint8_t)(1u << ((d + 2) % 4)); m->used[b] = 1; }
static void bb_make_map(struct bb_game *g)
{
    struct bb_map *m = &g->map;
    int tries, k, y;
    for (tries = 0; tries < 400; tries++) {
        static const uint8_t TRY[4] = {0, 0, 1, 3};   /* up twice as likely, then east or west */
        int x = bb_d(g, BB_MW - 2), ent, trunk[16], nt = 0, bad = 0, out, ox, oy, n, t = 0, r, extra, list[BB_CELLS], nl = 0, pass, what[6], nw = 0, i;
        uint8_t ontr[BB_CELLS];
        memset(m, 0, sizeof *m);
        y = BB_MH - 1;
        ent = y * BB_MW + x; m->used[ent] = 1; trunk[nt++] = ent;
        while (y > 0 && nt < 12) {
            int opt[4], no = 0, ti, d, p;
            for (ti = 0; ti < 4; ti++) { int dd = TRY[ti], nx = x + bb_dx[dd], ny = y + bb_dy[dd]; if (bb_in(nx, ny) && !bb_occ(m, nx, ny) && bb_nb(m, nx, ny) == 1) opt[no++] = dd; }
            if (!no) { bad = 1; break; }
            d = opt[bb_d(g, no) - 1]; p = y * BB_MW + x; x += bb_dx[d]; y += bb_dy[d];
            bb_link(m, p, y * BB_MW + x, d); trunk[nt++] = y * BB_MW + x;
        }
        if (bad || y > 0 || nt < 8 || nt > 11) continue;
        out = trunk[nt - 1]; ox = x; oy = y; n = nt;
        while (n < 25 && t++ < 800) {
            int cells[BB_CELLS], nc = 0, c, cx, cy, len, lim = t > 400 ? 2 : 1;
            for (k = 0; k < BB_CELLS; k++) if (m->used[k] && k != out) cells[nc++] = k;
            c = cells[bb_d(g, nc) - 1]; cx = c % BB_MW; cy = c / BB_MW; len = bb_d(g, 4);
            while (len-- > 0 && n < 25) {
                int opt[4], no = 0, d, nk;
                for (d = 0; d < 4; d++) {
                    int nx = cx + bb_dx[d], ny = cy + bb_dy[d], dx = nx - ox, dy = ny - oy;
                    if (bb_in(nx, ny) && !bb_occ(m, nx, ny) && bb_nb(m, nx, ny) <= lim && (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy) != 1) opt[no++] = d;
                }
                if (!no) break;
                d = opt[bb_d(g, no) - 1]; nk = (cy + bb_dy[d]) * BB_MW + cx + bb_dx[d];
                bb_link(m, c, nk, d); c = nk; cx += bb_dx[d]; cy += bb_dy[d]; n++;
            }
        }
        if (n < 22) continue;
        memset(ontr, 0, sizeof ontr);
        for (i = 0; i < nt; i++) ontr[trunk[i]] = 1;
        m->place[trunk[2 + bb_d(g, nt - 3) - 1]] = BB_PL_ENC;   /* between the third square and the one before the exit */
        r = bb_d(g, 6); extra = r <= 2 ? 0 : r <= 5 ? 1 : 2;
        for (pass = 0; pass < 3; pass++) {   /* dead ends first, then the branches, then the trunk */
            int tmp[BB_CELLS], ntmp = 0;
            for (k = 0; k < BB_CELLS; k++) {
                int w = bb_bits(m->ways[k]), want = pass == 0 ? !ontr[k] && w == 1 : pass == 1 ? !ontr[k] && w > 1 : ontr[k];
                if (m->used[k] && want && !m->place[k] && k != ent && k != out) tmp[ntmp++] = k;
            }
            for (i = ntmp - 1; i > 0; i--) { int j = bb_d(g, i + 1) - 1, q = tmp[i]; tmp[i] = tmp[j]; tmp[j] = q; }
            for (i = 0; i < ntmp; i++) list[nl++] = tmp[i];
        }
        for (i = 0; i < extra; i++) what[nw++] = BB_PL_ENC;
        what[nw++] = BB_PL_MERCHANT; what[nw++] = BB_PL_CHEST; what[nw++] = BB_PL_EVENT; what[nw++] = bb_d(g, 2) == 1 ? BB_PL_CHEST : BB_PL_EVENT;
        for (i = 0; i < nw && i < nl; i++) m->place[list[i]] = (uint8_t)what[i];
        m->ent = (int8_t)ent; m->out = (int8_t)out; m->pos = (int8_t)ent;
        m->seen[ent >> 5] |= 1u << (ent & 31);
        for (k = 0; k < 4; k++) if (trunk[1] == ent + bb_dx[k] + bb_dy[k] * BB_MW) m->dir = (int8_t)k;
        return;
    }
    memset(m, 0, sizeof *m);   /* never seen in tests: a straight road, so that the game cannot stop here */
    for (y = 0; y < BB_MH; y++) { k = y * BB_MW + 3; m->used[k] = 1; if (y > 0) m->ways[k] |= 1; if (y < BB_MH - 1) m->ways[k] |= 4; }
    m->ent = m->pos = (int8_t)(5 * BB_MW + 3); m->out = 3; m->dir = 0; m->place[3 * BB_MW + 3] = BB_PL_ENC;
    m->seen[m->ent >> 5] |= 1u << (m->ent & 31);
}

/* ------------------------------------------------------------------------------------------------ texts */
static const char *bb_str(uint32_t id)   /* a packed text, unpacked into a ring of buffers (4 alive at once) */
{
    static char buf[4][224];
    static uint8_t ring;
    char *o = buf[ring++ & 3u];
    uint8_t st[32];
    uint32_t n = 0, sp = 0;
    const uint8_t *p = id < BB_TEXTS ? bb_text_pack + bb_text_at[id] : (const uint8_t *)"";
    for (;;) {
        uint8_t c;
        if (sp) c = st[--sp];
        else if (!(c = *p++)) break;
        while (c >= 0x80u && sp < 31u) { st[sp++] = bb_pair[c - 0x80u][1]; c = bb_pair[c - 0x80u][0]; }
        if (n < sizeof buf[0] - 1u) o[n++] = (char)c;
    }
    o[n] = 0;
    return o;
}
