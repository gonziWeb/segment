/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Gonzi Audio */
/* Beat & Dungeon on the FM-1: the rules (see dungeon.h). No screen, no sound. */
#include "dungeon_data.inc"

enum { DR_DESTIN = 1, DR_CURSE, DR_TEMPO, DR_ENC_CHANCE, DR_ENC_CREATURE, DR_ENC_FORCE, DR_NARR_DOOR, DR_NARR_ROOM, DR_BLESS };
/* (1.10) the blessing, as in Beat & Dungeon: 4.5 % of the calm rooms after the first, once per dungeon at most */
enum { BLESS_PER_MILLE = 45 };
static const int8_t diff_mod[3] = {3, 0, -3};
static const uint8_t purse_max[3] = {5, 4, 3};
/* curse_table ids of game.json, D20 line 1..20 */
enum { K_PORTE, K_MESURE, K_UNESURDEUX, K_DEPOUILLEE, K_NOYEE, K_ETOUFFEE, K_FAUSSE, K_EXILEEG, K_EXILEED,
       K_RETARD, K_TROUEE, K_SURSIS };
static const uint8_t curse_line[20] = {K_PORTE, K_MESURE, K_MESURE, K_UNESURDEUX, K_UNESURDEUX, K_DEPOUILLEE,
    K_DEPOUILLEE, K_NOYEE, K_NOYEE, K_ETOUFFEE, K_ETOUFFEE, K_FAUSSE, K_FAUSSE, K_EXILEEG, K_EXILEED,
    K_RETARD, K_RETARD, K_TROUEE, K_TROUEE, K_SURSIS};
static const uint8_t kind_frame[12] = {BD_C_PORTE, BD_C_MESURE, BD_C_UNESURDEUX, BD_C_DEPOUILLEE, BD_C_RETOURNEE,
    BD_C_APLATIE, BD_C_FAUSSE, BD_C_PLOMBEE, BD_C_ENVOLEE, BD_C_RETARD, BD_C_TROUEE, BD_C_SURSIS};
static const uint8_t kind_graded[12] = {0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 0, 0};
/* Roles 0..7: Batterie, Percus, Basse, Accords, Ambiance, Melodie, Voix, Sample.
 * Pad roles (DRUM / DRUM-X on Skiff) have no pitch: a pitch curse reads the line below. */
static const uint8_t role_pads[8] = {1, 1, 0, 0, 0, 0, 0, 0};   /* Skiff: DRUM / DRUM-X */
enum { ROLE_DRUMS = 0, ROLE_BASS = 2 };

static uint32_t mix(uint32_t x)
{
    x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16;
    return x;
}
static unsigned bd_draw(const struct bd_game *g, unsigned usage, unsigned faces)
{
    uint32_t h = mix(0x9e3779b9U ^ g->code);
    h = mix(h ^ (g->current * 0x85ebca6bU) ^ (g->roll_count << 24));
    h = mix(h ^ usage * 0xc2b2ae35U);
    return faces ? 1U + h % faces : 0;
}
static unsigned bd_purse(const struct bd_game *g) { return purse_max[g->difficulty % 3]; }
static unsigned bd_reroll_cost(const struct bd_game *g) { return 1U + g->rerolls; }
static void add_gold(struct bd_game *g, unsigned n)
{
    unsigned v = g->gold + n, max = bd_purse(g);
    g->gold = (uint8_t)(v > max ? max : v);
}
static unsigned bd_curse_force(unsigned curse)
{
    if (curse >= BD_C_RETOURNEE && curse < BD_C_TROUEE) return 1U + (curse - BD_C_RETOURNEE) % 3U;
    return 0;
}
static void bd_new(struct bd_game *g, unsigned code, unsigned difficulty, unsigned encounters,
            unsigned tempo_mode, unsigned length)
{
    memset(g, 0, sizeof *g);
    g->length = (uint8_t)(length <= 4U ? 4U : BD_MAX_ROOMS);
    g->code = (uint16_t)(code % 10000U);
    g->difficulty = (uint8_t)(difficulty % 3U);
    g->encounters = (uint8_t)(encounters % 3U);
    g->tempo_mode = (uint8_t)(tempo_mode & 1U);
    g->current = 0xff;
    g->tempo_die = g->tempo_mode ? (uint8_t)bd_draw(g, DR_TEMPO, 20) : 0;
    g->phase = BD_DOOR;
    g->current = 0;
    g->rooms = 1;
    g->door_narr = (uint8_t)(bd_draw(g, DR_NARR_DOOR, BD_N_ENTRANCE) - 1);
    g->role_choice = 0;
}
/* the rooms of this dungeon: its length, one more for each sealed door (1.9.3), six tracks at most */
static unsigned bd_limit(const struct bd_game *g)
{
    unsigned n = (unsigned)g->length + g->sealed;
    return n > BD_MAX_ROOMS ? BD_MAX_ROOMS : n;
}
static int bd_door(struct bd_game *g)
{
    if (g->rooms >= bd_limit(g)) return -1;
    g->current = g->rooms++;
    g->roll_count = 0;
    g->exit_confirm = 0;
    if (g->doors) --g->doors;
    /* corridor texts: a draw, then the next one so two rooms never share it */
    g->door_narr = (uint8_t)((bd_draw(g, DR_NARR_DOOR, BD_N_CORRIDOR) - 1 + g->current * 5U) % BD_N_CORRIDOR);
    g->phase = BD_DOOR;
    return 0;
}
/* A line already played in this table: the nearest unplayed line of the same
 * band (1-6 hard, 7-14 medium, 15-19 creative), the harder one on a tie.
 * In room 1, a rule that needs the previous room is skipped the same way. */
/* (1.9.7) a rule of this name was already played in another table */
static int name_played(const struct bd_game *g, unsigned family, unsigned line)
{
    for (unsigned f = 0; f < 4; ++f) {
        if (f == family) continue;
        for (unsigned l = 1; l <= 19; ++l)
            if ((g->used[f] & (1U << l)) && bd_rule_title[f][l - 1] == bd_rule_title[family][line - 1]) return 1;
    }
    return 0;
}
/* a line the room may take: not played yet, and in room 1 not one that needs the room before */
static int line_free(const struct bd_game *g, unsigned family, unsigned line)
{
    if (line < 1 || line > 19 || (g->used[family] & (1U << line))) return 0;
    return !(g->current == 0 && bd_rule_prev[family][line - 1]);
}
static unsigned find_line(const struct bd_game *g, unsigned family, unsigned line, const uint8_t *prev)
{
    unsigned lo = line <= 6 ? 1 : line <= 14 ? 7 : 15, hi = line <= 6 ? 6 : line <= 14 ? 14 : 19;
    (void)prev;
    for (int fresh = 1; fresh >= 0; --fresh)        /* first a name never played, then any free line */
        for (unsigned d = 0; d <= hi - lo; ++d)
            for (int s = -1; s <= 1; s += 2) {
                int l = (int)line + s * (int)d;
                if (l < (int)lo || l > (int)hi) continue;
                if (!line_free(g, family, (unsigned)l)) continue;
                if (fresh && name_played(g, family, (unsigned)l)) continue;
                return (unsigned)l;
            }
    return line;   /* every line of the band played: it comes back */
}
/* (1.9.6) after a critical hit the player takes any rule of the table that is still free */
static int bd_crit_ok(const struct bd_game *g, unsigned line)
{
    return line_free(g, g->room[g->current].family, line);
}
static void bd_roll(struct bd_game *g)
{
    struct bd_room *r = &g->room[g->current];
    r->role = g->role_choice % BD_ROLES;
    r->family = bd_role_family[r->role];
    ++g->roll_count;
    unsigned nat = bd_draw(g, DR_DESTIN, 20);
    int mod = (int)nat + diff_mod[g->difficulty] + g->pressure;
    if (mod < 1) mod = 1;
    if (mod > 19) mod = 19;
    r->nat = (uint8_t)nat;
    r->mod = (uint8_t)mod;
    r->curse = BD_C_NONE; r->target = BD_TARGET_NONE; r->creature = r->force = 0;
    const uint8_t *prev = bd_rule_prev[r->family];
    if (nat == 20) { r->kind = BD_CRIT; r->line = 0; g->crit_choice = 1; }
    else if (nat == 1) { r->kind = BD_DISASTER; r->line = 1; }
    else {
        r->kind = mod <= 6 && g->current >= 1 ? BD_CURSED : BD_CALM;
        r->line = (uint8_t)find_line(g, r->family, (unsigned)mod, prev);
    }
    r->narr = (uint8_t)(bd_draw(g, DR_NARR_ROOM, 30) - 1);
    g->phase = BD_DECIDE;
}
static int bd_reroll(struct bd_game *g)
{
    unsigned cost = bd_reroll_cost(g);
    if (g->gold < cost) return -1;
    g->gold = (uint8_t)(g->gold - cost);
    ++g->rerolls;
    bd_roll(g);
    return 0;
}
static int bd_buy_shield(struct bd_game *g)
{
    if (g->shield) return -2;
    if (g->gold < 1) return -1;
    --g->gold; g->shield = 1;
    return 0;
}
static unsigned banned(unsigned kind, unsigned role)
{
    if (kind == K_EXILEEG && role == ROLE_BASS) return 1;
    if (role_pads[role] && (kind == K_FAUSSE || kind == K_EXILEEG || kind == K_EXILEED)) return 1;
    return 0;
}
static void resolve_curse(struct bd_game *g, struct bd_room *r)
{
    unsigned force = r->kind == BD_DISASTER ? 3 : r->mod >= 5 ? 1 : 2;
    unsigned d = bd_draw(g, DR_CURSE, 20);
    unsigned target = BD_TARGET_NONE;
    for (unsigned guard = 0; guard < 40; ++guard) {
        unsigned kind = curse_line[d - 1];
        if (kind == K_SURSIS) break;
        if (kind == K_PORTE) {
            if (g->doors >= 2) { d = d % 20U + 1U; continue; }
            target = BD_TARGET_DUNGEON;
            break;
        }
        /* the earlier room hit the least, the oldest one on a tie */
        target = BD_TARGET_NONE;
        for (unsigned i = 0; i < g->current; ++i)
            if (target == BD_TARGET_NONE || g->room[i].hits < g->room[target].hits) target = i;
        if (target == BD_TARGET_NONE) { d = 20; break; }
        if (banned(kind, g->room[target].role)) { d = d % 20U + 1U; continue; }
        break;
    }
    unsigned kind = curse_line[d - 1];
    if (kind == K_SURSIS || target == BD_TARGET_NONE) {
        r->curse = BD_C_SURSIS; r->target = BD_TARGET_NONE;
        add_gold(g, 1);
        return;
    }
    if (g->shield) {
        g->shield = 0;
        r->curse = BD_C_BLOCKED; r->target = (uint8_t)target;
        return;
    }
    r->curse = (uint8_t)(kind_frame[kind] + (kind_graded[kind] ? force - 1 : 0));
    r->target = (uint8_t)target;
    add_gold(g, 1);
    ++g->curses_taken;
    if (target == BD_TARGET_DUNGEON) { ++g->doors; ++g->sealed; }
    else ++g->room[target].hits;
}
static void resolve_encounter(struct bd_game *g, struct bd_room *r)
{
    if (g->encounters == 2) return;
    unsigned d = bd_draw(g, DR_ENC_CHANCE, 6);
    if (d < (g->encounters == 0 ? 5U : 6U)) return;
    unsigned c = bd_draw(g, DR_ENC_CREATURE, 6);
    for (unsigned k = 1; c == 3 && (r->role == ROLE_DRUMS || r->role == ROLE_BASS) && k < 16; ++k)
        c = bd_draw(g, DR_ENC_CREATURE + 16U * k, 6);   /* no Feu follet (pan) on drums / bass */
    if (c == 3 && (r->role == ROLE_DRUMS || r->role == ROLE_BASS)) c = 2;
    unsigned f = bd_draw(g, DR_ENC_FORCE, 6);
    r->creature = (uint8_t)c;
    r->force = (uint8_t)(f <= 2 ? 1 : f <= 4 ? 2 : f == 5 ? 3 : 4);
}
static void bd_crit_choose(struct bd_game *g, unsigned line)
{
    struct bd_room *r = &g->room[g->current];
    if (!bd_crit_ok(g, line)) line = find_line(g, r->family, 15, 0);
    r->line = (uint8_t)line;
}
static void bd_accept(struct bd_game *g)
{
    struct bd_room *r = &g->room[g->current];
    if (r->kind == BD_CRIT && !r->line) r->line = (uint8_t)find_line(g, r->family, 15, 0);
    g->used[r->family] |= 1U << r->line;
    if (r->kind == BD_CALM) {
        g->pressure = (int8_t)(g->pressure > -5 ? g->pressure - 1 : -5);
        if (g->current >= 1 && !g->blessed && bd_draw(g, DR_BLESS, 1000) <= BLESS_PER_MILLE)
            g->blessed = (uint8_t)(g->current + 1);   /* (no creature in a blessed room) */
        else
            resolve_encounter(g, r);
    } else {
        g->pressure = 0;
        if (r->kind == BD_CRIT) { add_gold(g, 1); ++g->crits; }
        if ((r->kind == BD_CURSED || r->kind == BD_DISASTER) && g->current >= 1) resolve_curse(g, r);
    }
    g->phase = BD_RESOLVED;
}
static int bd_can_exit(const struct bd_game *g) { return g->doors == 0 || g->rooms >= bd_limit(g); }
/* (1.10) the blessing of the room being composed: which earlier track the player reworks (0: none yet) */
static int bd_blessed_here(const struct bd_game *g) { return g->blessed && g->blessed == g->current + 1; }
static void bd_bless_step(struct bd_game *g, int dir)
{
    unsigned n = g->current, p = g->bless_pick;   /* tracks 1 .. current, and 0 */
    if (!bd_blessed_here(g) || !n || !dir) return;
    p = (p + (n + 1U) + (dir > 0 ? 1U : n)) % (n + 1U);
    g->bless_pick = (uint8_t)p;
}
/* leaving the blessed room: the track picked counts as no longer cursed */
static void bd_bless_leave(struct bd_game *g)
{
    if (bd_blessed_here(g) && g->bless_pick >= 1 && g->bless_pick <= g->current)
        g->room[g->bless_pick - 1].lifted = 1;
}
static void bd_finish_room(struct bd_game *g)
{
    bd_bless_leave(g);
    if (bd_door(g)) g->phase = BD_END;
}

/* Texts (dungeon_data.inc, generated from game.json): English, packed by byte pairs; a text is unpacked into one of
 * a few rotating buffers (a screen shows up to BD_TBUFS texts at once). */
#define BD_TBUFS 6u
#define BD_TLEN 240u
static char bd_tbuf[BD_TBUFS][BD_TLEN];
static uint32_t bd_tnext;
static const char *bd_str(uint32_t id)
{
    char *o = bd_tbuf[bd_tnext++ % BD_TBUFS];
    const uint8_t *p = id < BD_TEXTS ? bd_text_pack + bd_text_at[id] : (const uint8_t *)"";
    uint8_t st[24];
    uint32_t n = 0, sp = 0;
    while (*p || sp) {
        uint32_t c = sp ? st[--sp] : *p++;
        while (c >= 0x80u && c - 0x80u < BD_PAIRS && sp + 1u < sizeof st) {
            st[sp++] = bd_pair[c - 0x80u][1];
            c = bd_pair[c - 0x80u][0];
        }
        if (n + 1u < BD_TLEN)
            o[n++] = (char)c;
    }
    o[n] = 0;
    return o;
}
static const char *bd_t_role(const struct bd_game *g, unsigned role) { (void)g; return bd_str(bd_role_name[role % BD_ROLES]); }
static const char *bd_t_table(const struct bd_game *g, unsigned family) { (void)g; return bd_str(bd_table_name[family & 3U]); }
static const char *bd_t_rule(const struct bd_game *g, unsigned family, unsigned line)
{ (void)g; return line >= 1 && line <= 19 ? bd_str(bd_rule_title[family & 3U][line - 1]) : ""; }
static const char *bd_t_rule_text(const struct bd_game *g, unsigned family, unsigned line)
{ (void)g; return line >= 1 && line <= 19 ? bd_str(bd_rule_text[family & 3U][line - 1]) : ""; }
static const char *bd_t_curse(const struct bd_game *g, unsigned curse) { (void)g; return curse < BD_C_FRAMES ? bd_str(bd_curse_name[curse]) : ""; }
static const char *bd_t_curse_text(const struct bd_game *g, unsigned curse) { (void)g; return curse < BD_C_FRAMES ? bd_str(bd_curse_text[curse]) : ""; }
static const char *bd_t_creature(const struct bd_game *g, unsigned c) { (void)g; return c >= 1 && c <= BD_CREATURES ? bd_str(bd_creature_name[c - 1]) : ""; }
static const char *bd_t_creature_level(const struct bd_game *g, unsigned c, unsigned f)
{ (void)g; return c >= 1 && c <= BD_CREATURES && f >= 1 && f <= 4 ? bd_str(bd_creature_level[c - 1][f - 1]) : ""; }
static const char *bd_t_creature_dose(const struct bd_game *g, unsigned c, unsigned f)
{ (void)g; return c >= 1 && c <= BD_CREATURES && f >= 1 && f <= 4 ? bd_str(bd_creature_dose[c - 1][f - 1]) : ""; }
static const char *bd_t_door(const struct bd_game *g)
{
    if (g->current == 0) return bd_str(bd_narr_entrance[g->door_narr % BD_N_ENTRANCE]);
    if (!bd_can_exit(g) || g->rooms < BD_MAX_ROOMS) return bd_str(bd_narr_corridor[g->door_narr % BD_N_CORRIDOR]);
    return bd_str(bd_narr_exit[g->door_narr % BD_N_EXIT]);
}
static const char *bd_t_room(const struct bd_game *g)
{
    const struct bd_room *r = &g->room[g->current];
    if (r->kind == BD_CRIT) return bd_str(bd_narr_crit[r->narr % BD_N_CRIT]);
    if (r->kind == BD_DISASTER) return bd_str(bd_narr_disaster[r->narr % BD_N_DISASTER]);
    if (r->kind == BD_CURSED) return bd_str(bd_narr_curse[r->narr % BD_N_CURSE]);
    return bd_str(bd_narr_room[r->family & 3U][r->narr % BD_ROOM_TEXTS]);
}
static const char *bd_t_end(const struct bd_game *g) { return bd_str(bd_narr_end[g->code % BD_N_END]); }
static unsigned bd_tempo_bpm(const struct bd_game *g) { return g->tempo_die <= 20 ? bd_tempo_bpm_table[g->tempo_die] : 0; }
static unsigned bd_role_family_of(unsigned role) { return bd_role_family[role % BD_ROLES]; }
static unsigned bd_role_has_pads(unsigned role) { return role_pads[role % BD_ROLES]; }
