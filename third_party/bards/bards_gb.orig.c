/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Gonzi Audio */
/* Beat & Bards: "the game does all" (bbg.play 1). The game writes on tracks 1-4 what the page decides, as the site's
 * groovebox does (gonziWeb/beat-and-dungeon, web/app/voyage-gb.js of 28/11/2026, commit 538309e, ported here):
 *   the village   a scroll written on the bard's track (PIANO ROLL of 2 bars, 32 sixteenths)
 *   a biome       a new section: the track's entry copied into the next one (B, C ...; the theme: from A), the last
 *                 mood taken off, a "Montee" brought back down, the bass and the pads moved onto the section's chords,
 *                 the biome's mood put on (effects, or notes)
 *   an encounter  the change won or suffered, with its dose, and the card played before the roll; UNDO takes it back
 *   a card        a spell or a technique on a track, a harmony card on the section, a weapon: a second track (5, 6)
 *   a role        "Apogee": one thing more on the drums
 *   the tavern    the song: every section 4 times (SONG ONCE), the break's muted track a rest, the refrain again at the
 *                 end
 * A track is read into a list of notes (s step, n MIDI note or a drum lane 0..7, v velocity, l length in steps, r
 * repeats), changed as the site changes it, then written back into its steps (per-note ties for the long ones).
 * The effects map onto the FM-1's: sends, DRIVE, the INSERT (FILTR, CRUSH, PHASR, FLANG), the LFO, the SLICER, DUCK,
 * GLIDE, ATTACK, SWING. Included by ui_bards.c (after bards_rules.c), built for size (tools/size_fns.py). */

/* (bank.c, included after: the pattern bank) */
static int bank_put(uint32_t k, uint32_t e, int erase);
static int ent_go(uint32_t k, uint32_t e);
static int trk_keep(uint32_t k);
static void song_rewind(void);
static void esnd_go(uint32_t k, uint32_t e);
static int ent_copy(uint32_t k, uint32_t from, uint32_t to);
static void bank_changed(void);
/* (BB_SILENCE: the first technique: Silence, Contretemps, Question-reponse, Unisson, Rafale, Notes fantomes, Balancement,
 * Nonchalance, Accent, Arpege; BB_SPELLS, BB_PEDAL, BB_THIRD: bards_data.inc's cards) */
#define BG_ABS(x) ((x) < 0 ? -(x) : (x))
enum { BG_BAR = 16, BG_NB = 2, BG_T = 32, BG_H = 8, BG_NH = 4, BG_MAXN = 48, BG_NFX = 28 };
enum { BG_KICK = 0, BG_SNARE = 1, BG_CLAP = 2, BG_HAT = 3, BG_OPEN = 4 };   /* the DRUM lanes (eng_drum.c) */
struct bg_n { uint8_t s, n, v, l, r; };
struct bg_g { uint8_t k, drum, cnt, base; struct bg_n x[BG_MAXN]; };
/* the track parameters the game's effects set: saved for UNDO, and what a mood changed, to take it off */
static const uint8_t BG_FXP[BG_NFX] = {P_DLY, P_REV, P_CHOR, P_DIST, P_GLIDE, P_VOICE, P_DETUNE, P_ATK, P_LRATE,
                                       P_LD_FLT, P_LD_AMP, P_LD_PIT, P_ITYPE, P_IA, P_IB, P_IC, P_IMIX, P_SLCR,
                                       P_SLRATE, P_SLDEPTH, P_DKSRC, P_DKAMT, P_SSWING, P_M4SRC, P_M4DST, P_M4AMT,
                                       P_SLEN, P_SDIV};
static struct {                                /* (.bss: the pool keeps its 8 KiB spare, tools/build.py) */
    struct bg_g a, o, p;                       /* a track read (a), changed (o); a partner track (p) */
    uint8_t undo_on, utk[4];                   /* UNDO: the four bards' tracks as they were before the change (which tracks) */
    step_t ust[4][BG_T];
    int16_t up[4][BG_NFX];
    uint8_t m_on, m_biome, m_mood;             /* the mood put on (to take off at the next biome) */
    uint8_t m_n;                               /* .. the parameters it changed (track, id), what they were */
    struct { uint8_t k, id; int16_t v; } m_p[24];
    uint32_t m_claps, m_opens;                 /* .. "Fete": the claps it put, the hats it opened (step bits) */
    uint8_t m_ng;                              /* .. "Air rare": the first bar of the bass it took away */
    struct bg_n m_g[16];
    uint8_t rec;                               /* bg_set records into the mood's memo */
} bgx;

/* ------------------------------------------------------------------------------------------- the notes */
static const uint8_t *bg_sc(void) { return bb_scale[bbg.mode & 1]; }
/* the track the game writes for bard b: his own (tracks 1-4), or his second one (5, 6) where an Ambidextre plays it */
static uint32_t bg_trk(uint32_t b)
{
    if (b < 4u && bbg.hand[b] == 1 && bbg.htrk[b] && bbg.nsec && ((bb_sec(&bbg)->two >> b) & 1u)) return (uint32_t)bbg.htrk[b];
    return b;
}
static int bg_any(uint32_t k) { uint32_t s; for (s = 0; s < BG_T; s++) if (trk[k].step[s].time != ST_REST || trk[k].step[s].hit) return 1; return 0; }
static int bg_own(uint32_t k) { uint32_t b; for (b = 0; b < 4u; b++) if (bbg.htrk[b] == (int8_t)k && k >= 4u) return (int)b; return -1; }
static void bg_init(struct bg_g *g, uint32_t k)
{
    static const uint8_t BASE[4] = {36, 36, 60, 48};   /* the site's: drums (unused), bass, melody, pads */
    g->k = (uint8_t)k;
    g->drum = k == 0;
    g->cnt = 0;
    g->base = (uint8_t)(BASE[k & 3] + bbg.note - (bbg.note > 6 ? 12 : 0));
}
static int bg_floor7(int d) { return d >= 0 ? d / 7 : -((6 - d) / 7); }
static int bg_note(const struct bg_g *g, int deg, int oct)   /* degree 1 = the key note */
{
    int d = deg - 1, q = bg_floor7(d);
    return g->base + bg_sc()[d - 7 * q] + 12 * q + 12 * oct;
}
static int bg_lad(const struct bg_g *g, int i) { return g->base + 12 * (i / 7 - 2) + bg_sc()[i % 7]; }
static int bg_deg(const struct bg_g *g, int n, int k)   /* k degrees of the scale from note n */
{
    int i;
    for (i = 0; i < 49 && bg_lad(g, i) < n; i++)
        ;
    if (i > 48) i = 48;
    i += k;
    return bg_lad(g, i < 0 ? 0 : i > 48 ? 48 : i);
}
static int bg_up(const struct bg_g *g, int n) { return n + 12 <= g->base + 24 ? n + 12 : n; }
static int bg_pc(int x) { return (x % 12 + 12) % 12; }
static int bg_fin(const struct bg_n *n) { return n->s + (n->l ? n->l : 1); }
static int bg_add(struct bg_g *g, int s, int n, int v, int l, int r)
{
    struct bg_n *x;
    if (g->cnt >= BG_MAXN || s < 0 || s >= BG_T || n < 0 || n > 127) return 0;
    x = &g->x[g->cnt++];
    x->s = (uint8_t)s; x->n = (uint8_t)n; x->v = (uint8_t)(v < 1 ? 1 : v > 127 ? 127 : v);
    x->l = (uint8_t)(l < 1 ? 1 : l > BG_T - s ? BG_T - s : l); x->r = (uint8_t)(r < 1 ? 1 : r);
    return 1;
}
static void bg_addn(struct bg_g *g, const struct bg_n *m) { bg_add(g, m->s, m->n, m->v, m->l, m->r); }
static void bg_del(struct bg_g *g, int i) { if (i >= 0 && i < g->cnt) { g->cnt--; for (; i < g->cnt; i++) g->x[i] = g->x[i + 1]; } }
static int bg_free(const struct bg_g *g, int s, int n) { int i; for (i = 0; i < g->cnt; i++) if (g->x[i].s == s && g->x[i].n == n) return 0; return 1; }
static int bg_at(const struct bg_g *g, int s) { int i; for (i = 0; i < g->cnt; i++) if (g->x[i].s == s) return 1; return 0; }
static void bg_sort(struct bg_g *g)   /* by step, then note */
{
    int i, j;
    for (i = 1; i < g->cnt; i++) {
        struct bg_n t = g->x[i];
        for (j = i; j > 0 && (g->x[j - 1].s > t.s || (g->x[j - 1].s == t.s && g->x[j - 1].n > t.n)); j--) g->x[j] = g->x[j - 1];
        g->x[j] = t;
    }
}
static void bg_copy(struct bg_g *d, const struct bg_g *s) { memcpy(d, s, sizeof *d); }
static int bg_half(const struct bg_n *n, int h) { return n->s >= h * BG_H && n->s < (h + 1) * BG_H; }

/* the part of the section a dose touches, as half bars (a chord each): light = the last where the track plays, medium
 * = one bar of the two (the last where it plays), strong = all of it */
struct bg_z { int a, z; uint8_t hs; };
static struct bg_z bg_zone(int dose, const struct bg_g *g)
{
    struct bg_z Z;
    int h, i, der = -1, h0, h1;
    for (h = 0; h < BG_NH; h++)
        for (i = 0; i < g->cnt; i++)
            if (g->x[i].s < (h + 1) * BG_H && bg_fin(&g->x[i]) > h * BG_H) { der = h; break; }
    if (der < 0) der = BG_NH - 1;
    if (dose >= 2) { h0 = 0; h1 = 3; } else if (dose == 1) { h0 = der >= 2 ? 2 : 0; h1 = h0 + 1; } else h0 = h1 = der;
    Z.a = h0 * BG_H; Z.z = (h1 + 1) * BG_H; Z.hs = 0;
    for (h = h0; h <= h1; h++) Z.hs |= (uint8_t)(1u << h);
    return Z;
}
static int bg_in(const struct bg_n *n, struct bg_z Z) { return n->s >= Z.a && n->s < Z.z; }
/* a note cut at the zone's edges: the piece inside (0: none), the pieces outside added to o */
static int bg_cut(const struct bg_n *n, int za, int zz, struct bg_n *in, struct bg_g *o)
{
    int a = n->s > za ? n->s : za, z = bg_fin(n) < zz ? bg_fin(n) : zz;
    if (z <= a) { if (o) bg_addn(o, n); return 0; }
    if (o && n->s < a) bg_add(o, n->s, n->n, n->v, a - n->s, n->r);
    if (o && bg_fin(n) > z) bg_add(o, z, n->n, n->v, bg_fin(n) - z, n->r);
    *in = *n; in->s = (uint8_t)a; in->l = (uint8_t)(z - a);
    return 1;
}

/* track k's steps 0..31 -> notes */
static void bg_read(struct bg_g *g, uint32_t k)
{
    const track_t *t = &trk[bg_trk(k)];
    uint32_t s, i, j, l;
    bg_init(g, k);
    for (s = 0; s < BG_T; s++) {
        const step_t *p = &t->step[s];
        uint32_t ties, vel, r;
        if (p->time != ST_NOTE) continue;
        ties = step_ties(p);
        vel = (p->flags & SF_ACCENT) ? 127u : p->vel ? p->vel : 96u;
        r = step_ratchet(p);
        for (i = 0; i < p->n && i < 4u; i++) {
            if ((ties >> i) & 1u) continue;                /* (it goes on from the step before) */
            for (l = 1, j = s + 1u; j < BG_T; j++, l++) {
                const step_t *q = &t->step[j];
                uint32_t m, on = 0;
                if (q->time == ST_TIE) continue;
                if (q->time == ST_NOTE)
                    for (m = 0; m < q->n && m < 4u; m++) on |= ((step_ties(q) >> m) & 1u) && q->note[m] == p->note[i];
                if (!on) break;
            }
            bg_add(g, (int)s, p->note[i], (int)vel, (int)l, (int)r);
        }
        for (i = 0; i < NLANE; i++)
            if ((p->hit >> i) & 1u) bg_add(g, (int)s, (int)i, (p->acc >> i) & 1u ? 127 : (int)vel, 1, (int)r);
    }
}
/* notes -> track g->k's steps 0..31 (the length 2 bars of sixteenths): a note longer than a step goes on in the next
 * ones as a tie; a step holds 4 notes at most (the new ones first); drum lanes as hits */
static void bg_write(const struct bg_g *g)
{
    track_t *t = &trk[bg_trk(g->k)];
    uint32_t s;
    int i;
    for (s = 0; s < BG_T; s++) {                              /* (step by step, in place: the step before is new) */
        step_t st, *p = &st;
        const step_t *old = &t->step[s];
        uint32_t n = 0, ties = 0, vmax = 0, vacc = 1, r = 1, hold = 0, ended = 0;
        memset(p, 0, sizeof *p);
        p->time = ST_REST;
        for (i = 0; i < g->cnt; i++) {
            const struct bg_n *x = &g->x[i];
            if (x->s != s) continue;
            if (x->n < NLANE && g->drum) {
                p->hit |= (uint8_t)(1u << x->n);
                if (x->v >= 120) p->acc |= (uint8_t)(1u << x->n);
                else if (x->v > vmax) vmax = x->v;
            } else if (n < 4u) {
                p->note[n++] = x->n;
                if (x->v < 120) vacc = 0;
                if (x->v > vmax) vmax = x->v;
            }
            if (x->r > r) r = x->r;
        }
        for (i = 0; i < g->cnt; i++) {                       /* the notes going on into it */
            const struct bg_n *x = &g->x[i];
            if (x->n < NLANE && g->drum) continue;
            if (x->s < s && bg_fin(x) > (int)s) { hold++; if (n < 4u && !p->hit) { ties |= 1u << n; p->note[n++] = x->n; } }
            else if (x->s < s && bg_fin(x) == (int)s) ended++;
        }
        if (!n && !p->hit) goto put;
        if (n == hold && hold && !ended && !p->hit && s) {  /* only what goes on, and all of it: a TIE */
            const step_t *b = &t->step[s - 1u];
            memcpy(p->note, b->note, 4);
            p->n = b->n; p->vel = b->vel; p->flags = 0; p->acc = 0;
            p->time = ST_TIE;
            goto put;
        }
        p->n = (uint8_t)n;
        p->time = ST_NOTE;
        p->vel = (uint8_t)(vmax ? vmax : 100u);
        if (n && vacc && n > (uint32_t)__builtin_popcount(ties)) p->flags |= SF_ACCENT;
        if (!p->hit) p->acc = (uint8_t)ties;
        step_set_ratchet(p, r);
        if (old->time != ST_REST || old->n || old->hit) { p->probability = old->probability; p->cond = old->cond; p->nudge = old->nudge; }
    put:
        fm1_irq_off();
        t->step[s] = st;
        fm1_irq_on();
    }
    fm1_irq_off();
    for (s = BG_T; s < NSTEP; s++) step_clear(&t->step[s]);
    t->p[P_SLEN] = BG_T;
    t->p[P_SDIV] = 2;                                         /* (1/16) */
    t->seq_active = 1;
    fm1_irq_on();
    if (t == TSEL) sync_reload = 1;
    ui.force = 1;
}

/* ------------------------------------------------------------------------------------------- the effects */
enum { FX_END, FX_DLY, FX_REV, FX_TONE, FX_HP, FX_RES, FX_LFO, FX_DRIVE, FX_CHO, FX_TREM, FX_CRUSH, FX_GLIDE, FX_DOUBLE,
       FX_DUCK, FX_PHASER, FX_FLANGER, FX_PAN, FX_VIB, FX_GATE, FX_SWING, FX_ATT };
static void bg_set(uint32_t k, uint32_t id, int32_t v)
{
    uint32_t i;
    if (bgx.rec) {                                           /* (the mood's: what it was, once) */
        for (i = 0; i < bgx.m_n && (bgx.m_p[i].k != k || bgx.m_p[i].id != id); i++)
            ;
        if (i == bgx.m_n && i < NELEM(bgx.m_p)) { bgx.m_p[i].k = (uint8_t)k; bgx.m_p[i].id = (uint8_t)id; bgx.m_p[i].v = trk[k].p[id]; bgx.m_n++; }
    }
    fm1_irq_off();
    trk[k].p[id] = (int16_t)clamp(v, -64, 127);
    fm1_irq_on();
}
static int bg_fx(uint32_t b, const uint8_t *f)   /* a list of effect, amount (0..100); 0: nothing to do here */
{
    int tone = 0, did = 0;
    const uint32_t k = bg_trk(b);                            /* (the track the bard plays now) */
    for (; *f; f += 2) {
        int a = f[1], c = a * 127 / 100;
        did = 1;
        switch (*f) {
        case FX_DLY: bg_set(k, P_DLY, c); break;
        case FX_REV: bg_set(k, P_REV, c); break;
        case FX_TONE: tone = 1; bg_set(k, P_ITYPE, 9); bg_set(k, P_IA, 20 + a); bg_set(k, P_IC, 0); bg_set(k, P_IMIX, 127); break;
        case FX_HP: bg_set(k, P_ITYPE, 9); if (!tone) bg_set(k, P_IA, 40); bg_set(k, P_IC, tone ? 64 : 127); bg_set(k, P_IMIX, 127); break;
        case FX_RES: bg_set(k, P_ITYPE, 9); bg_set(k, P_IB, c); break;
        case FX_LFO: bg_set(k, P_LD_FLT, a * 63 / 100); bg_set(k, P_LRATE, 30); break;
        case FX_DRIVE: bg_set(k, P_DIST, c); break;
        case FX_CHO: bg_set(k, P_CHOR, c); break;
        case FX_TREM: bg_set(k, P_LD_AMP, c); bg_set(k, P_LRATE, 72); break;
        case FX_CRUSH: bg_set(k, P_ITYPE, 5); bg_set(k, P_IA, 100 - a); bg_set(k, P_IB, 96); bg_set(k, P_IC, 96); bg_set(k, P_IMIX, 127); break;
        case FX_GLIDE: if (b == 0) { did = 0; break; } bg_set(k, P_GLIDE, 20 + a); bg_set(k, P_VOICE, V_LEGATO); break;
        case FX_DOUBLE: if (b == 0) { did = 0; break; } bg_set(k, P_VOICE, V_UNISON); bg_set(k, P_DETUNE, 24); break;
        case FX_DUCK: if (b == 0) { did = 0; break; } bg_set(k, P_DKSRC, 1); bg_set(k, P_DKAMT, 80); break;
        case FX_PHASER: case FX_FLANGER: bg_set(k, P_ITYPE, *f == FX_PHASER ? 6 : 7); bg_set(k, P_IA, 40); bg_set(k, P_IB, c); bg_set(k, P_IC, 60); bg_set(k, P_IMIX, 127); break;
        case FX_PAN: bg_set(k, P_M4SRC, 1); bg_set(k, P_M4DST, 5); bg_set(k, P_M4AMT, a * 63 / 100); bg_set(k, P_LRATE, 40); break;
        case FX_VIB: bg_set(k, P_LD_PIT, a / 8); bg_set(k, P_LRATE, 80); break;
        case FX_GATE: bg_set(k, P_SLCR, 1); bg_set(k, P_SLRATE, 1); bg_set(k, P_SLDEPTH, c); break;
        case FX_SWING: bg_set(k, P_SSWING, a); break;
        case FX_ATT: bg_set(k, P_ATK, 30 + a * 5); break;
        default: did = 0; break;
        }
    }
    return did;
}

/* ------------------------------------------------------------------------------------------- the scrolls */
/* the melody's: step, degree, length */
static const uint8_t BG_MEL[6][12][3] = {
    {{0, 5, 3}, {4, 3, 3}, {8, 1, 3}, {16, 1, 3}, {20, 3, 3}, {24, 5, 3}},
    {{0}},                                                                       /* (L'appel: below) */
    {{0, 1, 2}, {3, 2, 2}, {6, 3, 2}, {8, 5, 2}, {11, 3, 2}, {14, 2, 2}, {16, 1, 2}, {19, 2, 2}, {22, 3, 2}, {24, 2, 2}, {27, 1, 2}},
    {{0, 1, 3}, {4, 2, 3}, {8, 3, 3}, {12, 5, 3}, {16, 5, 3}, {20, 4, 3}, {24, 3, 3}, {28, 1, 3}},
    {{0, 3, 6}, {6, 2, 2}, {8, 1, 8}, {16, 5, 6}, {22, 4, 2}, {24, 3, 8}},
    {{0, 5, 2}, {3, 5, 2}, {6, 6, 2}, {10, 5, 2}, {14, 3, 2}, {16, 3, 2}, {19, 3, 2}, {22, 2, 2}, {26, 1, 2}},
};
/* the drums' per bar a: kick, snare steps (+ velocity), hats every 2 (accented on the beat) */
static void bg_drums(struct bg_g *o, int c)
{
    int b, k;
    if (c == 7) {                                                                 /* Trap */
        static const uint8_t KS[5][2] = {{0, 100}, {7, 88}, {16, 100}, {19, 85}, {26, 88}};
        for (k = 0; k < 5; k++) bg_add(o, KS[k][0], BG_KICK, KS[k][1], 1, 1);
        bg_add(o, 8, BG_SNARE, 100, 1, 1); bg_add(o, 24, BG_SNARE, 100, 1, 1);
        for (k = 0; k < BG_T; k += 2) bg_add(o, k, BG_HAT, k % 4 ? 62 : 88, 1, k == 14 || k == 30 ? 3 : 1);
        return;
    }
    for (b = 0; b < BG_NB; b++) {
        int a = b * BG_BAR;
        switch (c) {
        case 0: bg_add(o, a, BG_KICK, 100, 1, 1); bg_add(o, a + 8, BG_KICK, 100, 1, 1); bg_add(o, a + 4, BG_SNARE, 100, 1, 1); bg_add(o, a + 12, BG_SNARE, 100, 1, 1);
            for (k = 0; k < 16; k += 2) bg_add(o, a + k, BG_HAT, k % 4 ? 70 : 95, 1, 1);
            break;
        case 1: bg_add(o, a, BG_KICK, 100, 1, 1); bg_add(o, a + 6, BG_KICK, 100, 1, 1); bg_add(o, a + 8, BG_KICK, 100, 1, 1); bg_add(o, a + 4, BG_SNARE, 100, 1, 1); bg_add(o, a + 12, BG_SNARE, 100, 1, 1);
            for (k = 0; k < 16; k += 4) bg_add(o, a + k, BG_HAT, 90, 1, 1);
            break;
        case 2: bg_add(o, a, BG_KICK, 100, 1, 1); bg_add(o, a + 10, BG_KICK, 92, 1, 1); bg_add(o, a + 4, BG_SNARE, 100, 1, 1); bg_add(o, a + 12, BG_SNARE, 100, 1, 1);
            if (b) bg_add(o, a + 7, BG_KICK, 80, 1, 1);
            for (k = 0; k < 16; k += 2) bg_add(o, a + k, BG_HAT, k % 4 ? 62 : 92, 1, 1);
            break;
        case 3: bg_add(o, a, BG_KICK, 100, 1, 1); bg_add(o, a + 8, BG_SNARE, 100, 1, 1); if (b) bg_add(o, a + 14, BG_KICK, 85, 1, 1);
            for (k = 0; k < 16; k += 2) bg_add(o, a + k, BG_HAT, k % 4 ? 60 : 85, 1, 1);
            break;
        case 4: for (k = 0; k < 16; k += 4) bg_add(o, a + k, BG_KICK, 100, 1, 1);
            bg_add(o, a + 4, BG_CLAP, 100, 1, 1); bg_add(o, a + 12, BG_CLAP, 100, 1, 1);
            for (k = 2; k < 16; k += 4) bg_add(o, a + k, BG_OPEN, 80, 1, 1);
            break;
        case 5: bg_add(o, a, BG_KICK, 100, 1, 1); bg_add(o, a + 3, BG_KICK, 80, 1, 1); bg_add(o, a + 8, BG_KICK, 100, 1, 1); bg_add(o, a + 11, BG_KICK, 80, 1, 1);
            bg_add(o, a + 4, BG_SNARE, 100, 1, 1); bg_add(o, a + 12, BG_SNARE, 100, 1, 1);
            for (k = 0; k < 16; k++) if (k % 4 != 1) bg_add(o, a + k, BG_HAT, k % 4 == 0 ? 90 : 58, 1, 1);
            break;
        default: bg_add(o, a, BG_KICK, 100, 1, 1); bg_add(o, a + 6, BG_KICK, 88, 1, 1); bg_add(o, a + 11, BG_KICK, 85, 1, 1);
            bg_add(o, a + 4, BG_SNARE, 100, 1, 1); bg_add(o, a + 12, BG_SNARE, 100, 1, 1); bg_add(o, a + 15, BG_SNARE, 40, 1, 1);
            for (k = 0; k < 16; k += 2) bg_add(o, a + k, BG_HAT, k % 4 ? 60 : 88, 1, 1);
            break;
        }
    }
}
/* the degrees of a section's four chords as they sound (x 0: the destiny's, the village's) */
static void bg_acc(const struct bb_section *x, int acc[4])
{
    int i, r, m, s;
    for (i = 0; i < 4; i++) bb_chord(&bbg, x, i, &acc[i], &r, &m, &s);
}
/* scroll c of bard b written on its track (the village's chords) */
static int bg_scroll(int b, int c)
{
    struct bg_g *o = &bgx.o;
    int acc[4], h, k, i, kick[BG_T], nk = 0;
    bg_acc(0, acc);
    bg_init(o, (uint32_t)b);
    if (b == 0) bg_drums(o, c);
    else if (b == 1) {
        int n;
        if (c == 0) {                                                             /* on the kicks of the drums */
            bg_read(&bgx.p, 0);
            for (k = 0; k < BG_T; k++) for (i = 0; i < bgx.p.cnt; i++) if (bgx.p.x[i].n == BG_KICK && bgx.p.x[i].s == k) { kick[nk++] = k; break; }
            if (!nk) for (k = 0; k < 4; k++) kick[nk++] = k * 8;
            for (i = 0; i < nk; i++) bg_add(o, kick[i], bg_note(o, acc[kick[i] / BG_H], 0), 100, 2, 1);
        } else
            for (h = 0; h < BG_NH; h++) {
                int a = h * BG_H;
                n = bg_note(o, acc[h], 0);
                if (c == 1) { bg_add(o, a, n, 100, 4, 1); bg_add(o, a + 6, n + 12, 100, 2, 1); }
                else if (c == 2) for (k = 0; k < 8; k += 2) bg_add(o, a + k, n, k ? 82 : 100, 1, 1);
                else if (c == 3) { bg_add(o, a, n, 100, 3, 1); bg_add(o, a + 4, bg_note(o, acc[h] + 4, 0), 88, 2, 1); bg_add(o, a + 6, n + 12, 80, 1, 1); }
                else if (c == 4) { bg_add(o, a, n, 100, 2, 1); bg_add(o, a + 3, n, 85, 2, 1); bg_add(o, a + 6, n, 78, 1, 1); }
                else { bg_add(o, a, n, 100, 4, 1); bg_add(o, a + 4, bg_note(o, acc[h] + 2, 0), 88, 4, 1); }
            }
    } else if (b == 2) {
        if (c == 1) { for (h = 0; h < 2; h++) for (k = 0; k < 4; k++) bg_add(o, h * BG_BAR + k * 4, bg_note(o, h % 2 && k == 3 ? 3 : 5, 0), 100, 2, 1); }
        else for (i = 0; i < 12 && BG_MEL[c % 6][i][1]; i++) bg_add(o, BG_MEL[c % 6][i][0], bg_note(o, BG_MEL[c % 6][i][1], 0), 100, BG_MEL[c % 6][i][2], 1);
    } else {
        if (c == 0) bg_add(o, 0, bg_note(o, 1, 1), 100, BG_T, 1);
        else for (h = 0; h < BG_NH; h++) {
            int a = h * BG_H;
            static const uint8_t ARP[4] = {0, 2, 4, 7};
            if (c == 1) for (k = 0; k < 6; k += 2) bg_add(o, a, bg_note(o, acc[h] + k, 0), 100, BG_H, 1);
            else if (c == 2) { int x; for (x = 0; x < 8; x += 4) for (k = 0; k < 6; k += 2) bg_add(o, a + x, bg_note(o, acc[h] + k, 0), x ? 70 : 82, 2, 1); }
            else if (c == 3) for (k = 0; k < 4; k++) bg_add(o, a + k * 2, bg_note(o, acc[h] + ARP[k], 0), 75, 2, 1);
            else for (k = 0; k < 6; k += 4) bg_add(o, a, bg_note(o, acc[h] + k, 1), 72, BG_H, 1);
        }
    }
    bg_write(o);
    return 1;
}

/* ------------------------------------------------------------------------------------------- the changes */
/* half-time over [a, a + len): its first half spread over all of it */
static void bg_demi(struct bg_g *o, const struct bg_g *g, int a, int len)
{
    int i;
    o->k = g->k; o->drum = g->drum; o->base = g->base;
    o->cnt = 0;
    for (i = 0; i < g->cnt; i++) {
        struct bg_n n = g->x[i];
        if (n.s < a || n.s >= a + len) bg_addn(o, &n);
        else if (n.s < a + len / 2) { n.s = (uint8_t)(a + (n.s - a) * 2); bg_addn(o, &n); }
    }
}
/* change i of bard b with its dose, read from a, written into o: 0 nothing it could do (by hand), 1 notes, 2 effects */
static int bg_change_n(int b, int i, int d)
{
    const struct bg_g *g = &bgx.a;
    struct bg_g *o = &bgx.o;
    struct bg_z Z = bg_zone(d, g);
    int j, k, h, x, n0 = g->cnt;
    bg_copy(o, g);
    if (b == 0) {
        switch (i) {
        case 0: {                                                                 /* the hi-hat opens */
            int cand[BG_MAXN], nc = 0, pass;
            for (pass = 0; pass < 3 && !nc; pass++)
                for (j = 0; j < g->cnt; j++)
                    if (g->x[j].n == BG_HAT && bg_in(&g->x[j], Z) && (pass == 0 ? g->x[j].s % 4 == 2 : pass == 1 ? g->x[j].s % 8 == 4 : 1)) cand[nc++] = j;
            if (!nc) return 0;
            if (d == 0) { k = cand[0]; for (j = 1; j < nc; j++) if (g->x[cand[j]].s > g->x[k].s) k = cand[j]; o->x[k].n = BG_OPEN; }
            else for (j = 0; j < nc; j++) o->x[cand[j]].n = BG_OPEN;
            return 1;
        }
        case 1: for (k = 0; k < BG_NB; k++) for (j = 7; j <= 10; j += 3) { x = k * BG_BAR + j; if (x >= Z.a && x < Z.z && bg_free(o, x, BG_SNARE)) bg_add(o, x, BG_SNARE, 45, 1, 1); } break;
        case 2: {                                                                 /* a kick more */
            static const uint8_t K[4] = {10, 14, 7, 3};
            for (h = d == 2 ? 0 : BG_NB - 1; h < BG_NB; h++)
                for (j = 0, k = 0; j < 4 && k < (d == 0 ? 1 : 2); j++)
                    if (bg_free(o, h * BG_BAR + K[j], BG_KICK)) { bg_add(o, h * BG_BAR + K[j], BG_KICK, 95, 1, 1); k++; }
            break;
        }
        case 3: for (k = 0; k < BG_NB; k++) for (j = d == 0 ? 14 : 12; j < 16; j++) { x = k * BG_BAR + j; if (x >= Z.a && x < Z.z && bg_free(o, x, BG_SNARE)) bg_add(o, x, BG_SNARE, 70 + (j - 12) * 12 + (j == 15 ? 2 : 0), 1, 1); } break;
        case 4: bg_demi(o, g, Z.a, Z.z - Z.a); return 1;
        default:
            for (j = o->cnt - 1; j >= 0; j--) if ((o->x[j].n == BG_HAT || o->x[j].n == BG_OPEN) && bg_in(&o->x[j], Z)) bg_del(o, j);
            return o->cnt < n0;
        }
        return o->cnt > n0;
    }
    if (b == 1) {
        switch (i) {
        case 0: {                                                                 /* the last note of each half an octave up */
            int did = 0;
            for (h = 0; h < BG_NH; h++) {
                int last = -1;
                if (!((Z.hs >> h) & 1)) continue;
                for (j = 0; j < g->cnt; j++) if (bg_half(&g->x[j], h) && (last < 0 || g->x[j].s > g->x[last].s || (g->x[j].s == g->x[last].s && g->x[j].n > g->x[last].n))) last = j;
                if (last >= 0) { o->x[last].n = (uint8_t)(o->x[last].n + 12); did = 1; }
            }
            return did;
        }
        case 1:                                                                   /* a passing note before the next chord */
            for (h = 0; h < BG_NH; h++) {
                int nx = -1;
                if (!((Z.hs >> h) & 1)) continue;
                for (j = 0; j < g->cnt; j++) if (bg_half(&g->x[j], (h + 1) % BG_NH) && (nx < 0 || g->x[j].s < g->x[nx].s || (g->x[j].s == g->x[nx].s && g->x[j].n < g->x[nx].n))) nx = j;
                if (nx < 0) continue;
                x = h * BG_H + 6;
                for (j = o->cnt - 1; j >= 0; j--) {
                    if (bg_half(&o->x[j], h) && o->x[j].s >= x) bg_del(o, j);
                    else if (o->x[j].s < x && bg_fin(&o->x[j]) > x) o->x[j].l = (uint8_t)(x - o->x[j].s);
                }
                bg_add(o, x, bg_deg(g, g->x[nx].n, -1), 90, 2, 1);
            }
            return 1;
        case 2:                                                                   /* held notes */
            bg_sort(o);
            for (j = 0; j < o->cnt; j++) {
                int bout, nxs;
                if (!bg_in(&o->x[j], Z)) continue;
                bout = (o->x[j].s / BG_BAR + 1) * BG_BAR; nxs = bout;
                for (k = j + 1; k < o->cnt; k++) if (o->x[k].s > o->x[j].s) { nxs = o->x[k].s < bout ? o->x[k].s : bout; break; }
                o->x[j].l = (uint8_t)(nxs - o->x[j].s > 1 ? nxs - o->x[j].s : 1);
            }
            return 1;
        case 3:                                                                   /* a note less */
            bg_sort(o);
            if (o->cnt < 2) return 0;
            if (d == 0) o->cnt--;
            else if (d == 1) { for (k = BG_NB - 1; k >= 0; k--) { int last = -1, c = 0; for (j = 0; j < o->cnt; j++) if (o->x[j].s / BG_BAR == k) { last = j; c++; } if (c > 1) bg_del(o, last); } }
            else for (j = o->cnt - 1; j >= 0; j--) if (j % 2) bg_del(o, j);
            return o->cnt < n0;
        case 4:                                                                   /* a bounce: the note again a sixteenth later */
            o->cnt = 0;
            for (j = 0; j < g->cnt; j++) {
                struct bg_n n = g->x[j];
                int other = 0;
                if (!bg_in(&n, Z) || (n.s % BG_BAR) + 2 >= BG_BAR) { bg_addn(o, &n); continue; }
                n.l = 2; bg_addn(o, &n);
                for (k = 0; k < g->cnt; k++) other |= k != j && g->x[k].s > n.s && g->x[k].s < n.s + 4;
                if (!other) bg_add(o, n.s + 2, n.n, 85, 2, n.r);
            }
            return o->cnt > n0;
        default: { static const uint8_t F[3][3] = {{FX_GLIDE, 25, 0}, {FX_GLIDE, 45, 0}, {FX_GLIDE, 70, 0}}; return bg_fx(1, F[d % 3]) ? 2 : 0; }
        }
    }
    if (b == 2) {
        switch (i) {
        case 0: for (j = 0; j < o->cnt; j++) if (bg_in(&g->x[j], Z)) o->x[j].s = (uint8_t)(g->x[j].s / BG_BAR * BG_BAR + (g->x[j].s % BG_BAR + 2) % BG_BAR); return 1;
        case 1: for (j = 0; j < o->cnt; j++) if (bg_in(&g->x[j], Z)) o->x[j].n = (uint8_t)bg_up(g, g->x[j].n); return 1;
        case 2: {                                                                 /* the end again, as an answer */
            struct bg_g *t = &bgx.p;
            int want = d == 0 ? 1 : d == 1 ? 2 : 4, m;
            bg_init(t, 2);
            for (j = 0; j < g->cnt; j++) if (bg_in(&g->x[j], Z)) bg_addn(t, &g->x[j]);
            bg_sort(t);
            for (m = t->cnt > want ? t->cnt - want : 0; m < t->cnt; m++) {
                static const uint8_t Q[3] = {4, 2, 6};
                for (k = 0; k < 3 && bg_at(o, (t->x[m].s + Q[k]) % BG_T); k++)
                    ;
                if (k < 3) bg_add(o, (t->x[m].s + Q[k]) % BG_T, t->x[m].n, 70, t->x[m].l < 2 ? t->x[m].l : 2, 1);
            }
            return o->cnt > n0;
        }
        case 3: {                                                                 /* one note in two */
            struct bg_z Y = bg_zone(d == 0 ? 1 : d, g);
            int idx[BG_MAXN], c = 0;
            bg_sort(o);
            for (j = 0; j < o->cnt; j++) if (bg_in(&o->x[j], Y)) idx[c++] = j;
            if (d == 0) { if (c > 1) bg_del(o, idx[c - 1]); }
            else for (j = c - 1; j >= 0; j--) if (j % 2) bg_del(o, idx[j]);
            return o->cnt < n0;
        }
        case 4: { static const uint8_t F[3][3] = {{FX_DLY, 20, 0}, {FX_DLY, 35, 0}, {FX_DLY, 50, 0}}; return bg_fx(2, F[d % 3]) ? 2 : 0; }
        default:                                                                  /* the neighbour note before the longest */
            for (h = 0; h < BG_NH; h++) {
                int best = -1;
                if (!((Z.hs >> h) & 1)) continue;
                for (j = 0; j < g->cnt; j++) if (bg_half(&g->x[j], h) && g->x[j].s > 0 && (best < 0 || g->x[j].l > g->x[best].l)) best = j;
                if (best >= 0 && !bg_at(o, g->x[best].s - 1)) bg_add(o, g->x[best].s - 1, bg_deg(g, g->x[best].n, 1), 80, 1, 1);
            }
            return o->cnt > n0;
        }
    }
    switch (i) {                                                                  /* the pads */
    case 0: {                                                                     /* the fifth */
        struct bg_n m;
        for (j = 0; j < g->cnt; j++)
            if (bg_cut(&g->x[j], Z.a, Z.z, &m, 0)) { int q = bg_deg(g, g->x[j].n, 4); if (bg_free(o, m.s, q)) bg_add(o, m.s, q, 85, m.l, 1); }
        return o->cnt > n0;
    }
    case 1: { static const uint8_t F[3][7] = {{FX_TONE, 70, FX_LFO, 20, 0}, {FX_TONE, 55, FX_LFO, 35, 0}, {FX_TONE, 42, FX_LFO, 50, 0}}; return bg_fx(3, F[d % 3]) ? 2 : 0; }
    case 2: { static const uint8_t F[3][3] = {{FX_REV, 30, 0}, {FX_REV, 50, 0}, {FX_REV, 75, 0}}; return bg_fx(3, F[d % 3]) ? 2 : 0; }
    case 3: case 4: {                                                             /* a gate; an octave up */
        struct bg_n m;
        int did = 0;
        o->cnt = 0;
        for (j = 0; j < g->cnt; j++) {
            if (!bg_cut(&g->x[j], Z.a, Z.z, &m, o)) continue;
            if (i == 3) { did = 1; for (x = m.s; x < bg_fin(&m); x += 2) bg_add(o, x, m.n, m.v, 1, 1); }
            else { did |= bg_up(g, m.n) != m.n; m.n = (uint8_t)bg_up(g, m.n); bg_addn(o, &m); }
        }
        return did;
    }
    default: { static const uint8_t F[3][3] = {{FX_ATT, 4, 0}, {FX_ATT, 9, 0}, {FX_ATT, 16, 0}}; return bg_fx(3, F[d % 3]) ? 2 : 0; }
    }
}

static int bg_change(int b, int i, int d)   /* .. on the track */
{
    int r;
    if (b < 0 || b > 3 || i < 0 || i > 5) return 0;
    bg_read(&bgx.a, (uint32_t)b);
    r = bg_change_n(b, i, d < 0 ? 0 : d > 2 ? 2 : d);
    if (r == 1) bg_write(&bgx.o);
    return r != 0;
}

/* ------------------------------------------------------------------------------------------- the cards */
static const uint8_t BG_CARD_FX[BB_SPELLS][7] = {
    {FX_DLY, 35, 0}, {FX_REV, 50, 0}, {FX_TONE, 50, 0}, {FX_DRIVE, 50, 0}, {FX_CHO, 55, 0}, {FX_TREM, 70, 0},
    {FX_CRUSH, 35, 0}, {FX_HP, 1, 0}, {FX_LFO, 45, 0}, {FX_GLIDE, 35, 0}, {FX_DOUBLE, 1, 0}, {FX_DUCK, 1, 0},
    {FX_PHASER, 80, 0}, {FX_FLANGER, 70, 0}, {FX_PAN, 80, 0}, {FX_VIB, 60, FX_TONE, 80, 0}, {FX_GATE, 85, 0},
    {FX_TONE, 50, FX_RES, 65, 0}, {FX_REV, 60, FX_TONE, 55, FX_HP, 1},
};
static const uint8_t BG_PARTNER[4] = {1, 0, 1, 2};   /* the track a two-track card pairs with */
/* card c (a spell or a technique) on bard b's track: 0 nothing it could do, 1 done */
static int bg_card(int b, int c)
{
    const struct bg_g *g = &bgx.a;
    struct bg_g *o = &bgx.o, *p = &bgx.p;
    int j, k, n0, x;
    if (c < 0 || b < 0 || b > 3) return 0;
    if (c < BB_SPELLS) return bg_fx((uint32_t)b, BG_CARD_FX[c]);
    bg_read(&bgx.a, (uint32_t)b);
    bg_copy(o, g);
    n0 = g->cnt;
    switch (c) {
    case BB_SILENCE: o->cnt = 0; { struct bg_n m; for (j = 0; j < g->cnt; j++) bg_cut(&g->x[j], 16, 24, &m, o); } break;   /* two beats of silence */
    case BB_SILENCE + 1: for (j = 0; j < o->cnt; j++) o->x[j].s = (uint8_t)(o->x[j].s / BG_BAR * BG_BAR + (o->x[j].s % BG_BAR + 2) % BG_BAR); break;   /* off the beat */
    case BB_SILENCE + 2: {                                                         /* question and answer */
        struct bg_n m;
        int h, r;
        if (!g->cnt) return 0;
        o->cnt = 0;
        for (h = 0; h < BG_NB; h++) {
            int a = h * BG_BAR;
            for (r = 0, j = 0; j < g->cnt; j++) if (bg_cut(&g->x[j], a + BG_H, a + BG_BAR, &m, 0)) { bg_addn(o, &m); r = 1; }
            if (!r) for (j = 0; j < g->cnt; j++) if (bg_cut(&g->x[j], a, a + BG_H, &m, 0)) { m.s = (uint8_t)(m.s + BG_H); bg_addn(o, &m); }
        }
        if (!o->cnt) return 0;
        bg_read(p, BG_PARTNER[b]);
        if (p->cnt) {
            struct bg_g *q = &bgx.a, w;                       /* (a is free now) */
            bg_init(q, BG_PARTNER[b]);
            for (j = 0; j < p->cnt; j++) {                    /* (what it plays outside the answers) */
                int u;
                bg_init(&w, BG_PARTNER[b]);
                bg_cut(&p->x[j], BG_H, BG_BAR, &m, &w);
                for (u = 0; u < w.cnt; u++) bg_cut(&w.x[u], BG_BAR + BG_H, BG_T, &m, q);
            }
            bg_write(q);
        }
        bg_write(o);
        return 1;
    }
    case BB_SILENCE + 3: {                                                         /* unison: the partner's rhythm */
        int coups[BG_T], nc = 0, s;
        bg_read(p, BG_PARTNER[b]);
        if (!g->cnt) return 0;
        for (s = 0; s < BG_T; s++) for (j = 0; j < p->cnt; j++) if (p->x[j].s == s && (!p->drum || p->x[j].n == BG_KICK)) { coups[nc++] = s; break; }
        if (!nc) return 0;
        if (g->drum) {
            for (j = o->cnt - 1; j >= 0; j--) if (o->x[j].n == BG_KICK) bg_del(o, j);
            for (j = 0; j < nc; j++) bg_add(o, coups[j], BG_KICK, 100, 1, 1);
            break;
        }
        o->cnt = 0;
        for (j = 0; j < nc; j++) {
            int f2 = j + 1 < nc ? coups[j + 1] : BG_T, src = 0, l = f2 - coups[j] < 4 ? f2 - coups[j] : 4, near = 0;
            for (k = 0; k < g->cnt; k++) if (g->x[k].s <= coups[j] && bg_fin(&g->x[k]) > coups[j] && bg_free(o, coups[j], g->x[k].n)) { bg_add(o, coups[j], g->x[k].n, g->x[k].v, l, 1); src = 1; }
            if (src) continue;
            for (k = 1; k < g->cnt; k++) if (BG_ABS(g->x[k].s - coups[j]) < BG_ABS(g->x[near].s - coups[j])) near = k;
            bg_add(o, coups[j], g->x[near].n, g->x[near].v, l, 1);
        }
        break;
    }
    case BB_SILENCE + 4: {                                                         /* the last hit three times */
        int z = -1;
        for (j = 0; j < g->cnt; j++) if (g->x[j].s > z) z = g->x[j].s;
        if (z < 0) return 0;
        for (j = 0; j < o->cnt; j++) if (o->x[j].s == z) o->x[j].r = 3;
        bg_write(o);
        return 1;
    }
    case BB_SILENCE + 5:                                                           /* ghost notes */
        if (g->drum) { for (k = 0; k < BG_NB; k++) { static const uint8_t G[3] = {7, 9, 15}; for (j = 0; j < 3; j++) if (bg_free(o, k * BG_BAR + G[j], BG_SNARE)) bg_add(o, k * BG_BAR + G[j], BG_SNARE, 32, 1, 1); } }
        else for (j = 0; j < g->cnt; j++) if (g->x[j].l >= 2 && g->x[j].s + 2 < BG_T && !bg_at(o, g->x[j].s + 2)) bg_add(o, g->x[j].s + 2, g->x[j].n, 35, 1, 1);
        if (o->cnt <= n0) return 0;
        break;
    case BB_SILENCE + 6: { static const uint8_t F[] = {FX_SWING, 40, 0}; return bg_fx((uint32_t)b, F); }
    case BB_SILENCE + 7:                                                           /* laid back: late on the grid */
        fm1_irq_off();
        for (x = 0; x < BG_T; x++) if (trk[b].step[x].time == ST_NOTE) trk[b].step[x].nudge = 6;
        fm1_irq_on();
        return 1;
    case BB_SILENCE + 8:                                                           /* the accent on the downbeat */
        if (!g->cnt) return 0;
        for (j = 0; j < o->cnt; j++) o->x[j].v = (uint8_t)(o->x[j].s % BG_BAR == 0 ? 127 : o->x[j].v * 82 / 100);
        break;
    case BB_SILENCE + 9: {                                                         /* the arpeggio */
        int s, did = 0;
        if (g->drum || !g->cnt) return 0;
        o->cnt = 0;
        for (s = 0; s < BG_T; s++) {
            int hs[4], nh = 0, l = 1, first = -1;
            for (j = 0; j < g->cnt; j++) if (g->x[j].s == s) { if (first < 0) first = j; if (nh < 4) hs[nh++] = g->x[j].n; if (g->x[j].l > l) l = g->x[j].l; }
            if (first < 0) continue;
            if (nh < 2 && l < 3) { for (j = 0; j < g->cnt; j++) if (g->x[j].s == s) bg_addn(o, &g->x[j]); continue; }
            for (j = 1; j < nh; j++) for (k = j; k > 0 && hs[k - 1] > hs[k]; k--) { int t = hs[k]; hs[k] = hs[k - 1]; hs[k - 1] = t; }
            if (nh < 2) { hs[1] = bg_deg(g, hs[0], 2); hs[2] = bg_deg(g, hs[0], 4); nh = 3; }
            did = 1;
            for (x = 0, k = 0; x < l && s + x < BG_T; x += 2, k++) bg_add(o, s + x, hs[k % nh], g->x[first].v, 2, 1);
        }
        if (!did) return 0;
        break;
    }
    default: return 0;
    }
    bg_write(o);
    return 1;
}

/* the harmony cards on the section (acc: its chords before the card): the bass, the melody and the pads */
static int bg_harm(int c, const int acc[4])
{
    static const uint8_t MELO[3] = {1, 2, 3};
    int t, j, did = 0, d = acc[3], za = 0, zz = BG_T, kk = 0, h = 0;
    if (c == BB_CADENCE) {
        int vers = acc[3] != 5 ? 5 : 4, x;
        h = acc[3] != 5 ? 3 : 2;
        x = ((vers - acc[h]) % 7 + 7) % 7;
        kk = x > 3 ? x - 7 : x;
        if (!kk) return 0;
        za = h * BG_H; zz = za + BG_H;
    } else if (c == BB_BORROWED) za = 3 * BG_H;
    else if (c == BB_SUS) { za = 3 * BG_H; zz = za + BG_H / 2; }
    for (t = 0; t < 3; t++) {
        const struct bg_g *g = &bgx.a;
        struct bg_g *o = &bgx.o;
        struct bg_n m;
        int k = MELO[t], fait = 0, t3, fd, sens;
        if ((c == BB_PEDAL && k != 1) || (c == BB_THIRD && k != 2)) continue;   /* Pedale: the bass; Tierce: the melody */
        bg_read(&bgx.a, (uint32_t)k);
        if (!g->cnt) continue;
        t3 = bg_pc(g->base + bg_sc()[(d + 1) % 7]); fd = bg_pc(g->base + bg_sc()[(d - 1 + 7) % 7]);
        sens = bg_pc(t3 - fd) == 4 ? -1 : 1;
        if (c == BB_THIRD) {                                                      /* Tierce: a second voice, a third up */
            bg_copy(o, g);
            for (j = 0; j < g->cnt; j++) { int q = bg_deg(g, g->x[j].n, 2); if (bg_free(o, g->x[j].s, q)) { bg_add(o, g->x[j].s, q, g->x[j].v * 7 / 10, g->x[j].l, 1); fait = 1; } }
        } else {
            bg_init(o, (uint32_t)k);
            for (j = 0; j < g->cnt; j++) {
                int n;
                if (!bg_cut(&g->x[j], za, zz, &m, o)) continue;
                n = m.n;
                if (c == BB_BORROWED) n = bg_pc(n) == t3 ? n + sens : bg_pc(n) == bg_pc(t3 + sens) ? n - sens : n;
                else if (c == BB_LIFT) n += 2;
                else if (c == BB_PEDAL) { int x = bg_pc(n - g->base); n = x <= 6 ? n - x : n + 12 - x; }
                else if (c == BB_SUS) n = bg_pc(n) == t3 ? bg_deg(g, n, 1) : n;
                else n = bg_deg(g, n, kk);
                fait |= n != m.n;
                m.n = (uint8_t)n;
                bg_addn(o, &m);
            }
        }
        if (fait) { bg_write(o); did = 1; }
    }
    if (!did && (c == BB_BORROWED || c == BB_SUS)) {                              /* nothing to change: the pads say it */
        struct bg_g *o = &bgx.o;
        bg_read(o, 3);
        if (c == BB_BORROWED) {
            int t3 = bg_pc(o->base + bg_sc()[(d + 1) % 7]), fd = bg_pc(o->base + bg_sc()[(d - 1 + 7) % 7]);
            bg_add(o, 3 * BG_H, bg_note(o, d + 2, 0) + (bg_pc(t3 - fd) == 4 ? -1 : 1), 80, BG_H, 1);
        } else { bg_add(o, 3 * BG_H, bg_note(o, d + 3, 0), 80, BG_H / 2, 1); bg_add(o, 3 * BG_H + BG_H / 2, bg_note(o, d + 2, 0), 80, BG_H / 2, 1); }
        bg_write(o);
        did = 1;
    }
    return did;
}
static int bg_stop(void) { int was = transport_busy(); if (was) transport_stop_now(); return was; }
/* a track's steps 0..31 emptied (a track the game reads and writes as itself, not as a bard's) */
static void bg_clear(uint32_t k)
{
    uint32_t s;
    fm1_irq_off();
    for (s = 0; s < BG_T; s++) { memset(&trk[k].step[s], 0, sizeof trk[k].step[s]); trk[k].step[s].time = ST_REST; }
    fm1_irq_on();
}
/* the steps and the effects of track a onto track b (erase: a emptied, the notes moved) */
static void bg_move(uint32_t a, uint32_t b, int erase)
{
    uint32_t i;
    fm1_irq_off();
    memcpy(trk[b].step, trk[a].step, sizeof trk[b].step[0] * BG_T);
    for (i = 0; i < BG_NFX; i++) trk[b].p[BG_FXP[i]] = trk[a].p[BG_FXP[i]];
    fm1_irq_on();
    if (erase) bg_clear(a);
}
/* the weapons of before 03/12, now when tracks 5 and 6 are both taken: another sound of the track's engine, from this
 * section on */
static int bg_weapon(uint32_t k)
{
    uint32_t e, n, p;
    uint8_t b[2];
    const engine_t *en = ENGINES[eng_idx(trk[k].eng_req)];
    n = en->npresets;
    if (n < 2) return 0;
    do p = (uint32_t)bb_d(&bbg, (int)n) - 1u; while (p == trk[k].preset);
    b[0] = (uint8_t)(trk[k].eng_req + 1u);
    b[1] = (uint8_t)p;
    for (e = lists.cur[k] % NENT; e < NENT; e++) if (ent_on(k, e)) { lists.snd[k][e][0] = b[0]; lists.snd[k][e][1] = b[1]; }
    bank_changed();
    if (!transport_busy()) esnd_go(k, lists.cur[k] % NENT);
    else apply_preset_to(&trk[k], p);
    return 1;
}
/* a weapon (03/12) on bard b: his second track on track 5 or 6 (bbg.htrk), his engine with another sound, from this
 * section on (a rest in the sections before, bg_song). write (the game does all): Ambidextre moves his notes onto it in
 * this section (bg_trk follows), two hands copies them (bg_sync keeps the copy); else the track is opened empty for the
 * player. Another weapon on him: another sound. 1 a second track, 2 no track left (another sound on his own), 0 nothing */
static int bg_hand(int b, int write)
{
    struct bb_game *g = &bbg;
    uint32_t k = (uint32_t)b & 3u, j = (uint32_t)g->htrk[k], e = (uint32_t)g->nsec % NENT, i, n, p;
    int was;
    const engine_t *en;
    if (b < 0 || b > 3 || !g->hand[k] || !g->nsec) return 0;
    if (!j) {
        int used4 = 0, used5 = 0;
        for (i = 0; i < 4u; i++) { used4 |= g->htrk[i] == 4; used5 |= g->htrk[i] == 5; }
        j = !used4 ? 4u : !used5 ? 5u : 0u;
        if (!j) return bg_weapon(k) ? 2 : 0;
        was = bg_stop();
        g->htrk[k] = (int8_t)j;
        if (trk[j].eng_req != trk[k].eng_req) (void)set_engine_of(&trk[j], trk[k].eng_req);
        fm1_irq_off();
        trk[j].p[P_MUTE] = 0; trk[j].p[P_SLEN] = BG_T; trk[j].p[P_SDIV] = 2;
        trk[j].p[P_ROOT] = trk[k].p[P_ROOT]; trk[j].p[P_SCALE] = trk[k].p[P_SCALE];
        fm1_irq_on();
        bg_clear(j);
        trk_pid[j] = 0;
        (void)bank_put(j, e, 0);                                  /* (an entry in this section, the ones before: rests) */
    } else was = bg_stop();
    en = ENGINES[eng_idx(trk[j].eng_req)];
    n = en->npresets;
    if (n > 1) { do p = (uint32_t)bb_d(g, (int)n) - 1u; while (p == trk[k].preset || p == trk[j].preset); apply_preset_to(&trk[j], p); }
    if (write) {
        if (g->hand[k] == 2) bg_move(k, j, 0);                     /* (two hands: the same notes) */
        else if (((bb_sec(g)->two >> k) & 1u) && bg_any(k)) bg_move(k, j, 1);
    }
    bank_changed();
    ui.force = 1;
    if (was) transport_req = 1;
    return 1;
}
/* an Ambidextre: his notes onto the track that plays in this section (two: the second one) */
static int bg_two(int b, int two)
{
    uint32_t k = (uint32_t)b & 3u, j = (uint32_t)bbg.htrk[k];
    if (b < 0 || b > 3 || !j || bbg.hand[k] != 1) return 0;
    if (two) { if (bg_any(k)) bg_move(k, j, 1); } else if (bg_any(j)) bg_move(j, k, 1);
    bank_changed();
    return 1;
}
/* two hands: the second track keeps the same notes and effects as the bard's (after anything the game wrote) */
static void bg_sync(void)
{
    uint32_t b;
    for (b = 0; b < 4u; b++) if (bbg.hand[b] == 2 && bbg.htrk[b]) bg_move(b, (uint32_t)bbg.htrk[b], 0);
}

/* ------------------------------------------------------------------------------------------- UNDO */
static void bg_mark(void)
{
    uint32_t k, i;
    for (k = 0; k < 4u; k++) {
        uint32_t t = bg_trk(k);                                  /* (an Ambidextre's second track where it plays) */
        bgx.utk[k] = (uint8_t)t;
        memcpy(bgx.ust[k], trk[t].step, sizeof bgx.ust[k]);
        for (i = 0; i < BG_NFX; i++) bgx.up[k][i] = trk[t].p[BG_FXP[i]];
    }
    bgx.undo_on = 1;
}
static int bg_undo(void)
{
    uint32_t k, i;
    if (!bgx.undo_on) return 0;
    fm1_irq_off();
    for (k = 0; k < 4u; k++) {
        uint32_t t = bgx.utk[k] % NTRK;
        memcpy(trk[t].step, bgx.ust[k], sizeof bgx.ust[k]);
        for (i = 0; i < BG_NFX; i++) trk[t].p[BG_FXP[i]] = bgx.up[k][i];
    }
    fm1_irq_on();
    bgx.undo_on = 0;
    for (k = 0; k < 4u; k++)                                     /* (a weapon of this encounter stays: its track follows) */
        if (bbg.hand[k] == 1 && bgx.utk[k] != bg_trk(k)) (void)bg_two((int)k, bg_trk(k) != k);
    bg_sync();
    sync_reload = 1;
    ui.force = 1;
    return 1;
}

/* ------------------------------------------------------------------------------------------- moods */
/* the moods' effects: [biome][mood] -> per track (drums, bass, melody, pads) */
static const uint8_t BG_MOOD_FX[3][3][4][5] = {
    {{{0}, {FX_LFO, 35, FX_TONE, 72, 0}, {FX_LFO, 35, FX_TONE, 72, 0}, {FX_LFO, 35, FX_TONE, 72, 0}},          /* Vent */
     {{FX_TONE, 60, FX_REV, 25, 0}, {FX_TONE, 60, FX_REV, 25, 0}, {FX_TONE, 60, FX_REV, 25, 0}, {FX_TONE, 60, FX_REV, 25, 0}},   /* Nuit */
     {{0}}},                                                                                                    /* Fete (notes) */
    {{{FX_TONE, 48, FX_REV, 50, 0}, {FX_TONE, 48, FX_REV, 50, 0}, {FX_TONE, 48, FX_REV, 50, 0}, {FX_TONE, 48, FX_REV, 50, 0}},   /* Brume */
     {{0}, {0}, {0}, {FX_CRUSH, 25, 0}},                                                                        /* Pluie (+ notes) */
     {{0}, {0}, {FX_DLY, 35, 0}, {FX_DLY, 35, 0}}},                                                             /* Feux follets */
    {{{FX_DLY, 12, 0}, {0}, {FX_DLY, 35, 0}, {0}},                                                              /* Echo des cimes */
     {{FX_DRIVE, 50, 0}, {FX_DRIVE, 50, 0}, {0}, {0}},                                                          /* Orage */
     {{0}}},                                                                                                    /* Air rare (notes) */
};
static int bg_mood_notes(int biome, int mood) { return (biome == 0 && mood == 2) || (biome == 1 && mood == 1) || (biome == 2 && mood == 2); }
/* the last mood taken off: the parameters it changed back as they were, the notes it changed back */
static void bg_mood_off(void)
{
    uint32_t k, i;
    int j;
    if (!bgx.m_on) return;
    (void)k;
    for (i = 0; i < bgx.m_n; i++) { fm1_irq_off(); trk[bgx.m_p[i].k].p[bgx.m_p[i].id] = bgx.m_p[i].v; fm1_irq_on(); }
    if (bg_mood_notes(bgx.m_biome, bgx.m_mood)) {
        struct bg_g *g = &bgx.a, *o = &bgx.o;
        if (bgx.m_biome == 2) {                                                   /* Air rare: the first bar back */
            bg_read(o, 1);
            for (j = 0; j < bgx.m_ng; j++) if (!bg_at(o, bgx.m_g[j].s)) bg_addn(o, &bgx.m_g[j]);
        } else if (bgx.m_biome == 0) {                                            /* Fete: its claps out, its hats closed */
            bg_read(g, 0);
            bg_init(o, 0);
            for (j = 0; j < g->cnt; j++) {
                struct bg_n n = g->x[j];
                if (n.n == BG_CLAP && ((bgx.m_claps >> n.s) & 1u)) continue;
                if (n.n == BG_OPEN && ((bgx.m_opens >> n.s) & 1u)) n.n = BG_HAT;
                bg_addn(o, &n);
            }
        } else {                                                                  /* Pluie: back to double time */
            bg_read(g, 0);
            bg_init(o, 0);
            for (j = 0; j < g->cnt; j++) if (g->x[j].s % 2 == 0 && g->x[j].s / 2 < BG_BAR) { struct bg_n n = g->x[j]; n.s = (uint8_t)(n.s / 2); bg_addn(o, &n); n.s = (uint8_t)(n.s + BG_BAR); bg_addn(o, &n); }
        }
        bg_write(o);
    }
    bgx.m_on = 0;
}
static int bg_mood_on(int biome, int mood)
{
    uint32_t k;
    int j;
    bgx.m_n = 0;
    bgx.m_claps = bgx.m_opens = 0;
    bgx.m_ng = 0;
    bgx.rec = 1;
    for (k = 0; k < 4u; k++) bg_fx(k, BG_MOOD_FX[biome % 3][mood % 3][k]);
    bgx.rec = 0;
    if (bg_mood_notes(biome, mood)) {
        struct bg_g *g = &bgx.a, *o = &bgx.o;
        if (biome == 2) {                                                         /* Air rare: the bass's first bar out */
            bg_read(g, 1);
            bg_init(o, 1);
            for (j = 0; j < g->cnt; j++) { if (g->x[j].s >= BG_BAR) bg_addn(o, &g->x[j]); else if (bgx.m_ng < 16) bgx.m_g[bgx.m_ng++] = g->x[j]; }
        } else if (biome == 0) {                                                  /* Fete: open hats off the beat, claps */
            int b, s;
            bg_read(g, 0);
            bg_copy(o, g);
            for (j = 0; j < o->cnt; j++) if (o->x[j].n == BG_HAT && o->x[j].s % 4 == 2) { o->x[j].n = BG_OPEN; bgx.m_opens |= 1u << o->x[j].s; }
            for (b = 0; b < BG_NB; b++) for (s = 4; s < 16; s += 8) if (bg_free(o, b * BG_BAR + s, BG_CLAP)) { bg_add(o, b * BG_BAR + s, BG_CLAP, 85, 1, 1); bgx.m_claps |= 1u << (b * BG_BAR + s); }
        } else {                                                                  /* Pluie: the drums in half-time */
            bg_read(g, 0);
            bg_demi(o, g, 0, BG_T);
        }
        bg_write(o);
    }
    bgx.m_on = 1;
    bgx.m_biome = (uint8_t)biome;
    bgx.m_mood = (uint8_t)mood;
    return 1;
}

/* ------------------------------------------------------------------------------------------- sections, the song */
/* a new journey: tracks 1-4's lists emptied (their patterns freed), the song off, 2 bars of sixteenths each */
static void bg_new(void)
{
    uint32_t k, e;
    (void)bg_stop();
    for (k = 0; k < NTRK; k++) {                                   /* (5 and 6: the weapons' second tracks) */
        for (e = 0; e < NENT; e++) if (lists.ent[k][e][0]) (void)bank_put(k, e, 1);
        lists.cur[k] = 0;
        trk_pid[k] = 0;
        fm1_irq_off();
        trk[k].p[P_SLEN] = BG_T;
        trk[k].p[P_SDIV] = 2;
        fm1_irq_on();
    }
    lists.song = SONG_OFF;
    bank_changed();
    memset(&bgx, 0, sizeof bgx);
}
/* the game does all: tracks 2-4 get a sound of their kind (a bass, a lead, a pad) unless theirs is one already; no
 * engine that needs samples */
static void bg_sounds(void)
{
    static const uint8_t TAG[3][2] = {{PT_BASS, PT_BASS}, {PT_LEAD, PT_PLUCK}, {PT_PAD, PT_KEYS}};
    static const uint16_t SYNTHS = 1u << 0 | 1u << 2 | 1u << 3 | 1u << 6 | 1u << 7 | 1u << 9 | 1u << 12;
    uint32_t k, e, i, n, pick, w;
    for (k = 1; k < 4u; k++) {
        const engine_t *en = ENGINES[eng_idx(trk[k].eng_req)];
        if (!trk[k].user && ((SYNTHS >> eng_idx(trk[k].eng_req)) & 1u) && trk[k].preset < en->npresets &&
            (en->presets[trk[k].preset].tag == TAG[k - 1u][0] || en->presets[trk[k].preset].tag == TAG[k - 1u][1]))
            continue;
        for (w = 0; w < 2u; w++) {
            for (n = 0, e = 0; e < NENGINES; e++)
                if ((SYNTHS >> e) & 1u) for (i = 0; i < ENGINES[e]->npresets; i++) n += ENGINES[e]->presets[i].tag == TAG[k - 1u][w];
            if (n) break;
        }
        if (!n) continue;
        pick = (uint32_t)bb_d(&bbg, (int)n) - 1u;
        for (e = 0; e < NENGINES; e++)
            if ((SYNTHS >> e) & 1u)
                for (i = 0; i < ENGINES[e]->npresets; i++)
                    if (ENGINES[e]->presets[i].tag == TAG[k - 1u][w] && !pick--) {
                        if (trk[k].eng_req != e && set_engine_of(&trk[k], e)) break;
                        apply_preset_to(&trk[k], i);
                        e = NENGINES;
                        break;
                    }
    }
    ui.force = 1;
}
/* a biome entered: the new section in entry nsec of tracks 1-4 (from the last one, or from A: the theme), the last mood
 * off, a Montee down, the bass and the pads onto the new chords, the mood on */
static int bg_biome(void)
{
    struct bb_game *g = &bbg;
    struct bb_section *x = bb_sec(g), *pv = g->nsec > 1 ? &g->sec[g->nsec - 2] : 0;
    uint32_t k, e = (uint32_t)g->nsec % NENT, src;
    int was = bg_stop(), avant[4], acc[4], j, h, lift = pv && !x->theme ? pv->lift : 0;
    src = x->theme ? 0u : (uint32_t)(g->nsec - 1);
    for (k = 0; k < 4u; k++) {
        if (!lists.ent[k][src][0]) (void)bank_put(k, src, 0);    /* (the village: its pattern named A first) */
        if (lists.cur[k] != src) (void)ent_go(k, src);
        (void)bank_put(k, e, 0);                                  /* (the track's steps into the new entry, on it) */
    }
    for (k = 4; k < NTRK; k++) {                                  /* a weapon's second track: its entry copied, or empty */
        if (bg_own(k) < 0) continue;
        if (lists.ent[k][src][0]) { if (lists.cur[k] != src) (void)ent_go(k, src); }
        else bg_clear(k);
        (void)bank_put(k, e, 0);
    }
    bg_mood_off();
    bg_acc(x->theme || !pv ? 0 : pv, avant);                     /* (the chords before: the last section's, or the theme's) */
    bg_acc(x, acc);
    for (k = 1; k < 4u; k++) {
        struct bg_g *a = &bgx.a, *o = &bgx.o;
        int moved = 0;
        bg_read(a, k);
        if (!a->cnt) continue;
        bg_init(o, k);
        for (j = 0; j < a->cnt; j++) {
            struct bg_n n = a->x[j];
            if (lift) { n.n = (uint8_t)(n.n - lift); moved = 1; }
            if (k == 2 || n.l >= BG_T) { bg_addn(o, &n); continue; }           /* (the melody stays; a drone stays) */
            for (h = n.s / BG_H; h < BG_NH && h * BG_H < bg_fin(&n); h++) {
                int a0 = n.s > h * BG_H ? n.s : h * BG_H, z = bg_fin(&n) < (h + 1) * BG_H ? bg_fin(&n) : (h + 1) * BG_H;
                int d = ((acc[h] - avant[h]) % 7 + 7) % 7, kk = d > 3 ? d - 7 : d;
                struct bg_n m = n;
                if (z <= a0) continue;
                m.s = (uint8_t)a0; m.l = (uint8_t)(z - a0);
                if (kk) { m.n = (uint8_t)bg_deg(a, n.n, kk); moved = 1; }
                bg_addn(o, &m);
            }
        }
        if (moved) bg_write(o);
    }
    bg_mood_on(x->biome, x->mood);
    bg_sync();
    if (was) transport_req = 1;
    return 1;
}
/* the role Apogee: a clap on 2 and 4, or else the hi-hat doubled */
static int bg_apogee(void)
{
    struct bg_g *g = &bgx.a, *o = &bgx.o;
    int b, s;
    bg_read(g, 0);
    bg_copy(o, g);
    for (b = 0; b < BG_NB; b++) for (s = 4; s < 16; s += 8) if (bg_free(o, b * BG_BAR + s, BG_CLAP)) bg_add(o, b * BG_BAR + s, BG_CLAP, 90, 1, 1);
    if (o->cnt == g->cnt) for (s = 0; s < BG_T; s++) if (bg_free(o, s, BG_HAT)) bg_add(o, s, BG_HAT, s % 2 ? 60 : 85, 1, 1);
    if (o->cnt == g->cnt) return 0;
    bg_write(o);
    return 1;
}
/* the refrain again at the end: entry nsec + 1 a copy of its entry (refrain 0..nsec - 1: the sections B ...) */
static void bg_encore(void)
{
    struct bb_game *g = &bbg;
    uint32_t k, e = (uint32_t)g->nsec + 1u, r = (uint32_t)g->refrain + 1u;
    if (e >= NENT) return;
    (void)bg_stop();
    for (k = 0; k < NTRK; k++) {
        if (k >= 4u && bg_own(k) < 0) continue;
        if (lists.ent[k][e][0]) (void)bank_put(k, e, 1);
        (void)ent_copy(k, r, e);
    }
    song_rewind();
}
/* the song at the tavern: the village and every section 4 times, the break's track a rest there, the refrain again */
static int bg_song(void)
{
    struct bb_game *g = &bbg;
    uint32_t k, e;
    (void)bg_stop();
    for (k = 0; k < NTRK; k++) {
        int w = k < 4u ? (int)k : bg_own(k);                     /* (a second track: a rest before its weapon, its bard's break) */
        if (w < 0) continue;
        (void)trk_keep(k);
        for (e = 0; e <= (uint32_t)g->nsec && e < NENT; e++) {
            if (!lists.ent[k][e][0]) { if (k < 4u) continue; lists.ent[k][e][0] = (uint8_t)PAT_REST; }
            lists.ent[k][e][1] = 3;
            if (e && g->sec[e - 1u].cut == (int8_t)w) {              /* (its pattern freed: a rest there) */
                (void)bank_put(k, e, 1);
                lists.ent[k][e][0] = (uint8_t)PAT_REST;
                lists.ent[k][e][1] = 3;
            }
        }
    }
    lists.song = SONG_ONCE;
    bg_encore();
    return 1;
}
