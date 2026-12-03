/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Gonzi Audio */
/* Beat & Bards (Gonzi Audio) on the FM-1: the game's state, without any screen or sound. Four bards = four tracks
 * (drums, bass, ambience, melody: tracks 1-4), a destiny (tempo, key, chords, a D6 per bard, a trait each), the village
 * (a scroll, the recipe or free, per track), then biomes (a new section each: a mood, a D4 for its chords, a small map
 * with encounters, a merchant, a chest, events), and the tavern (the song). The rules follow the game's site
 * (gonziWeb/beat-and-dungeon, web/app/voyage.js of 28/11/2026, commit 538309e) and its MPC engine
 * (engine/bards/bards_engine.h): a card before the roll (+2 and its effect), cards sacrificed to save a failed roll,
 * encounters won at 12. The tables and texts: bards_data.inc (tools/make_bards_data.py, from data/voyage*.json). */
#ifndef FM1_BARDS_H
#define FM1_BARDS_H

enum { BB_MW = 7, BB_MH = 6, BB_CELLS = BB_MW * BB_MH, BB_MAX_SECTIONS = 5, BB_MAX_CHANGES = 12, BB_MAX_CARDS = 16,
       BB_HAND = 7, BB_RECIPE = 8, BB_FREE = 9, BB_THRESHOLD = 12 };
enum bb_screen { BB_PREP, BB_DESTINY, BB_VILLAGE, BB_PASSAGE, BB_BIOME, BB_TAVERN };
enum bb_act { BB_NONE, BB_INFO, BB_ENC, BB_MERCHANT, BB_EVENT, BB_CHEST, BB_BREAK, BB_ROLE, BB_EVRESULT };
enum bb_place { BB_PL_NONE, BB_PL_ENC, BB_PL_MERCHANT, BB_PL_CHEST, BB_PL_EVENT };
enum bb_evout {
    BB_EO_NONE, BB_EO_BRIDGE_OK, BB_EO_BRIDGE_FAIL, BB_EO_BRIDGE_AROUND, BB_EO_FIRE_REST, BB_EO_FIRE_PLAY, BB_EO_SPRING_CARD,
    BB_EO_SPRING_FAIL, BB_EO_SPRING_PASS, BB_EO_STATUE_CARD, BB_EO_STATUE_NOTHING, BB_EO_STATUE_SALUTE, BB_EO_GUIDE_MAP,
    BB_EO_GUIDE_GOLD
};
/* a success's reward: -1 none to choose, 0 to choose, 1 two gold, 2 a card, 3 saved by cards (no reward) */
enum { BB_PRIME_NONE = -1, BB_PRIME_ASK = 0, BB_PRIME_GOLD = 1, BB_PRIME_CARD = 2, BB_PRIME_SAVED = 3 };

struct bb_change { int8_t bard, tr, dose, card, help; };   /* tr: 0..5 a change, -1 free, 100 + c a card put on */
struct bb_section {
    int8_t biome, mood, role, theme, nacc, ok, cut;         /* role -1 none; cut: the bard a break mutes (-1) */
    int8_t fix[4], borrowed, sus, lift;                     /* the harmony cards played here */
    uint8_t types_seen, leaders, helpers, events;           /* bit masks */
    int8_t nchanges;
    struct bb_change ch[BB_MAX_CHANGES];
    uint8_t two;                                            /* bit b: an Ambidextre bard plays his second track here */
};
struct bb_map {
    uint8_t ways[BB_CELLS];    /* bit d: a way towards d (0 north, 1 east, 2 south, 3 west) */
    uint8_t used[BB_CELLS], place[BB_CELLS], found[BB_CELLS];
    uint32_t seen[2];          /* squares visited (bit k) */
    int8_t pos, ent, out, dir;
    uint8_t all;               /* the whole map shown */
};
struct bb_enc {
    int8_t step;               /* 0 the bard, 1 the result, 2 the dose, 3 done */
    int8_t idx, type, bard, help, card_slot, card;
    int8_t deja, fresh, crit, ok, saved;
    int8_t nat, total, m_stat, m_appr, m_first, m_help, m_card, m_event, m_sac;
    int8_t noffers, offers[6], tr, dose, prime;
    int8_t hfix[4], hborrowed, hsus, hlift;  /* the section's harmony before a harmony card here (undo puts it back) */
};
struct bb_game {
    uint32_t magic, rng;
    uint8_t screen, act;
    int8_t nb, level, advanced, play;        /* 2..5 biomes; apprentice / journeyman / master; roles; 0 I compose, 1 the game does all */
    uint8_t tempo; int8_t note, mode, grid;  /* tempo 59..135; mode 0 minor, 1 major */
    int8_t stats[4], traits[4], leads[4], revealed;
    int8_t vi, vsel, village[4];             /* a scroll 0..7, BB_RECIPE, BB_FREE */
    int8_t scrolls[4][2];
    int8_t gold, bonus, ncards, cards[BB_MAX_CARDS];
    int8_t nsec;
    struct bb_section sec[BB_MAX_SECTIONS];
    int8_t pass_biome[2], pass_role[2], pass_rerolled;
    struct bb_map map;
    struct bb_enc enc;
    int8_t offer[3];                         /* the merchant's cards (-1 sold) */
    int8_t event, evout, evroll, chest_roll, gain_card, gain_gold;
    int8_t die, die_kind;                    /* the last die thrown: value, faces */
    uint16_t roll_seq;
    int8_t refrain, advised;
    int8_t hand[4], htrk[4];                 /* a weapon: 1 Ambidextre, 2 two hands; the second track (4, 5: tracks 5, 6; 0 none) */
    int8_t arm_last; uint8_t arm_seq;        /* the last bard armed, + 1 at each weapon (the page opens his track) */
};
#endif
