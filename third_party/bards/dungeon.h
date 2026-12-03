/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Gonzi Audio */
/* Beat & Dungeon (Gonzi Audio) on the FM-1: the game's rules, without any
 * screen or sound. A dungeon is the project, each room is one of Skiff's six
 * tracks: 4 or 6 rooms, a sealed door adds one (never more than 6). The rules
 * follow Beat & Dungeon 1.9.8 (data/game.json, src/BeatDungeon.cpp): the
 * Destin, pressure, critical / disaster, curses that really change an earlier
 * track, gold, reroll, shield, encounters, no rule of the same name twice, and (1.10) the rare blessing: after a calm
 * room, once per dungeon at most, an earlier track may be reworked freely (its curse undone by hand).
 * Not on the FM-1: merchant, objects, special rooms, quests, keys, guardian. */
#ifndef FM1_DUNGEON_H
#define FM1_DUNGEON_H

enum { BD_MAX_ROOMS = 6 };
enum bd_phase { BD_WELCOME, BD_DOOR, BD_ROLLING, BD_DECIDE, BD_CRIT_PICK, BD_RESOLVED, BD_COMPOSE, BD_END };
enum bd_kind { BD_KIND_NONE, BD_CALM, BD_CURSED, BD_CRIT, BD_DISASTER };
/* Curse frames, as in Beat & Dungeon's curse list (bd_curse_name[]). */
enum bd_curse {
    BD_C_NONE, BD_C_BLOCKED, BD_C_SURSIS, BD_C_PORTE, BD_C_MESURE, BD_C_UNESURDEUX, BD_C_DEPOUILLEE,
    BD_C_RETOURNEE, BD_C_APLATIE = BD_C_RETOURNEE + 3, BD_C_FAUSSE = BD_C_APLATIE + 3,
    BD_C_PLOMBEE = BD_C_FAUSSE + 3, BD_C_ENVOLEE = BD_C_PLOMBEE + 3, BD_C_RETARD = BD_C_ENVOLEE + 3,
    BD_C_TROUEE = BD_C_RETARD + 3, BD_C_FRAMES
};
enum { BD_TARGET_DUNGEON = 0xfe, BD_TARGET_NONE = 0xff };
struct bd_room {
    uint8_t role;          /* 0..7: index in bd_role_name */
    uint8_t family;        /* 0..3: table */
    uint8_t line;          /* 1..19 */
    uint8_t nat, mod, kind;
    uint8_t curse;         /* enum bd_curse, the curse of this room's entry */
    uint8_t target;        /* room index the curse hit, or BD_TARGET_* */
    uint8_t creature;      /* 0 none, else 1..6 */
    uint8_t force;         /* creature force 1..4 (young, adult, ancient, tamed) */
    uint8_t hits;          /* curses this room's track has received */
    uint8_t narr;          /* room ambiance text */
    uint8_t lifted;        /* (1.10) a blessing lifted this track's curses */
};
struct bd_game {
    uint8_t phase, difficulty, encounters, tempo_mode;
    uint8_t rooms, current;        /* rooms entered; index of the room being played */
    uint8_t role_choice;           /* role selected at the door */
    int8_t pressure;               /* 0..-5 */
    uint8_t gold, shield, rerolls, doors, roll_count, exit_confirm;
    uint8_t tempo_die, door_narr, crit_choice, crits, curses_taken;
    uint8_t length, sealed;        /* 4 or 6 rooms; sealed doors met (each adds a room) */
    uint8_t blessed, bless_pick;   /* (1.10) room index + 1 the blessing fell on (0: none yet); track index + 1 reworked */
    uint16_t code;                 /* dungeon code 0..9999: same code, same dice */
    uint32_t used[4];              /* lines already played, per table (bits 1..19) */
    struct bd_room room[BD_MAX_ROOMS];
};
#endif
