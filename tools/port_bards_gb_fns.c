/* SEGMENT's versions of the functions of bards_gb.c that touched Skiff (tools/port_bards_gb.py puts each in its place) */
/*@@bg_any@@*/
static int bg_any(uint32_t k)
{
    const track_t *t = bg_tp(k);
    uint32_t s;
    for (s = 0; s < BG_T; s++)
        if (bg_isdrum(k) ? (t->dstep[s].on[0] | t->dstep[s].on[1]) != 0 : t->step[s].time == ST_NOTE && t->step[s].n) return 1;
    return 0;
}
/*@@bg_read@@*/
/* track k's steps 0..31 -> notes (SLOOP: a TIE step holds on all the notes of the step before) */
static void bg_read(struct bg_g *g, uint32_t k)
{
    uint32_t kk = bg_trk(k);
    const track_t *t = bg_tp(kk);
    uint32_t s, i, j, l;
    bg_init(g, k);
    if (bg_isdrum(kk)) {
        for (s = 0; s < BG_T; s++) {
            const dstep_t *d = &t->dstep[s];
            for (i = 0; i < 8u; i++) {
                uint32_t ln = BG_LANE[i];
                if (!((d->on[ln >> 3] >> (ln & 7)) & 1u)) continue;
                bg_add(g, (int)s, (int)i, bg_lvl_vel(d->lvl[ln >> 2] >> ((ln & 3) * 2) & 3), 1, 1 + (d->rat[ln >> 2] >> ((ln & 3) * 2) & 3));
            }
        }
        return;
    }
    for (s = 0; s < BG_T; s++) {
        const step_t *p = &t->step[s];
        uint32_t vel, r;
        if (p->time != ST_NOTE) continue;
        vel = (p->flags & SF_ACCENT) ? 127u : p->vel ? p->vel : 96u;
        r = 1u + (p->rat & 3u);
        for (l = 1, j = s + 1u; j < BG_T && t->step[j].time == ST_TIE; j++) l++;
        for (i = 0; i < p->n && i < 4u; i++) bg_add(g, (int)s, p->note[i], (int)vel, (int)l, (int)r);
    }
}
/*@@bg_write@@*/
/* notes -> track g->k's steps 0..31 (2 bars of sixteenths): a note longer than a step goes on as TIE steps where only
 * held notes sound (else it plays again); 4 notes a step at most; on the drums the game's lanes, the others kept */
static void bg_write(const struct bg_g *g)
{
    uint32_t kk = bg_trk(g->k);
    track_t *t = bg_tp(kk);
    uint32_t s;
    int i;
    if (bg_isdrum(kk)) {
        for (s = 0; s < BG_T; s++) {
            dstep_t *d = &t->dstep[s];
            for (i = 0; i < 8; i++) {                         /* the game's lanes emptied, the others kept */
                uint32_t ln = BG_LANE[i];
                d->on[ln >> 3] &= (uint8_t)~(1u << (ln & 7));
                d->lvl[ln >> 2] &= (uint8_t)~(3u << ((ln & 3) * 2));
                d->rat[ln >> 2] &= (uint8_t)~(3u << ((ln & 3) * 2));
            }
            for (i = 0; i < g->cnt; i++) {
                const struct bg_n *x = &g->x[i];
                uint32_t ln;
                if (x->s != s || x->n >= 8u) continue;
                ln = BG_LANE[x->n];
                d->on[ln >> 3] |= (uint8_t)(1u << (ln & 7));
                d->lvl[ln >> 2] |= (uint8_t)(bg_vel_lvl(x->v) << ((ln & 3) * 2));
                d->rat[ln >> 2] |= (uint8_t)(((x->r > 1 ? x->r - 1 : 0) & 3) << ((ln & 3) * 2));
            }
        }
        for (s = BG_T; s < NSTEP; s++) memset(&t->dstep[s], 0, sizeof t->dstep[s]);
    } else {
        for (s = 0; s < BG_T; s++) {
            step_t st;
            uint32_t n = 0, vmax = 0, vacc = 1, r = 1, hold = 0, ended = 0;
            memset(&st, 0, sizeof st);
            st.time = ST_REST;
            for (i = 0; i < g->cnt; i++) {
                const struct bg_n *x = &g->x[i];
                if (x->s != s || n >= 4u) continue;
                st.note[n++] = x->n;
                if (x->v < 120) vacc = 0;
                if (x->v > vmax) vmax = x->v;
                if (x->r > r) r = x->r;
            }
            for (i = 0; i < g->cnt; i++) {                   /* the notes going on into it */
                const struct bg_n *x = &g->x[i];
                if (x->s < s && bg_fin(x) > (int)s) hold++;
                else if (x->s < s && bg_fin(x) == (int)s) ended++;
            }
            if (!n && hold && !ended && s && t->step[s - 1u].time != ST_REST) {   /* only held notes: a TIE */
                st = t->step[s - 1u];
                st.time = ST_TIE;
                st.flags = 0;
            } else if (!n && hold) {                         /* some ended, some go on: those play again */
                for (i = 0; i < g->cnt && n < 4u; i++) {
                    const struct bg_n *x = &g->x[i];
                    if (x->s < s && bg_fin(x) > (int)s) { st.note[n++] = x->n; if (x->v > vmax) vmax = x->v; }
                }
                vacc = 0;
            }
            if (n) {
                st.n = (uint8_t)n;
                st.time = ST_NOTE;
                st.vel = (uint8_t)(vmax ? vmax : 100u);
                if (vacc) st.flags |= SF_ACCENT;
                st.rat = (uint8_t)(((r > 1 ? r - 1 : 0) & 3) * 0x55u);
            }
            t->step[s] = st;
        }
        for (s = BG_T; s < NSTEP; s++) { memset(&t->step[s], 0, sizeof t->step[s]); t->step[s].time = ST_REST; }
    }
    t->p[P_SLEN] = BG_T;
    t->p[P_SDIV] = 2;                                         /* (1/16) */
    ui.dirty = 1;
}
/*@@bg_set@@*/
static void bg_set(uint32_t k, uint32_t id, int32_t v)
{
    uint32_t i;
    track_t *t = bg_tp(k);
    if (bgx.rec) {                                           /* (the mood's: what it was, once) */
        for (i = 0; i < bgx.m_n && (bgx.m_p[i].k != k || bgx.m_p[i].id != id); i++)
            ;
        if (i == bgx.m_n && i < NELEM(bgx.m_p)) { bgx.m_p[i].k = (uint8_t)k; bgx.m_p[i].id = (uint8_t)id; bgx.m_p[i].v = t->p[id]; bgx.m_n++; }
    }
    t->p[id] = (int16_t)clamp(v, TP[id].min, TP[id].max);
}
/*@@bg_stop@@*/
static int bg_stop(void) { int was = playing(); if (was) transport(0); return was; }
/*@@bg_clear@@*/
/* a track's steps 0..31 emptied */
static void bg_clear(uint32_t k)
{
    track_t *t = bg_tp(k);
    uint32_t s;
    for (s = 0; s < BG_T; s++) {
        memset(&t->step[s], 0, sizeof t->step[s]);
        if (!bg_isdrum(k)) t->step[s].time = ST_REST;
    }
}
/*@@bg_move@@*/
/* the steps and the effects of track a onto track b (erase: a emptied, the notes moved) */
static void bg_move(uint32_t a, uint32_t b, int erase)
{
    uint32_t i;
    track_t *ta = bg_tp(a), *tb = bg_tp(b);
    if (ta == tb) return;
    memcpy(tb->step, ta->step, sizeof tb->step[0] * BG_T);
    memcpy(tb->micro, ta->micro, BG_T);
    for (i = 0; i < NELEM(BG_FXP); i++) tb->p[BG_FXP[i]] = ta->p[BG_FXP[i]];
    if (erase) bg_clear(a);
}
/*@@bg_weapon@@*/
/* a weapon when the two second tracks are taken: another sound of the track's engine */
static int bg_weapon(uint32_t k)
{
    int ph = bg_ph[k & 3u];
    uint32_t n, p;
    track_t *t;
    if (ph < 0) return 0;
    t = PT(ph);
    if (ph_type(ph) == TT_DRM) {                              /* (the drums: another kit) */
        int kit;
        do kit = bb_d(&bbg, (int)DRUM_KITS) - 1; while (kit == t->p[P_E0] && DRUM_KITS > 1);
        t->p[P_E0] = (int16_t)kit;
        ph_api(ph)->param_changed(ph_k(ph), P_E0);
        return 1;
    }
    n = ENGINES[t->eng_req % NENGINES]->npresets;
    if (n < 2) return 0;
    do p = (uint32_t)bb_d(&bbg, (int)n) - 1u; while (p == t->preset);
    ph_api(ph)->apply_preset(ph_k(ph), p);
    return 1;
}
/*@@bg_hand@@*/
/* a weapon on bard b: his second track (game tracks 4, 5: a new SEGMENT track of his kind), his engine with another
 * sound, from this section on (the sections before have it empty: a rest). write (the game does all): Ambidextre moves
 * his notes onto it in this section, two hands copies them. 1 a second track, 2 no track left (another sound), 0 none */
static int bg_hand(int b, int write)
{
    struct bb_game *g = &bbg;
    uint32_t k = (uint32_t)b & 3u, j = (uint32_t)g->htrk[k], i, n, p;
    int was;
    if (b < 0 || b > 3 || !g->hand[k] || !g->nsec || bg_ph[k] < 0) return 0;
    if (!j) {
        int used4 = 0, used5 = 0, ti, ph, src = bg_ph[k];
        for (i = 0; i < 4u; i++) { used4 |= g->htrk[i] == 4; used5 |= g->htrk[i] == 5; }
        j = !used4 ? 4u : !used5 ? 5u : 0u;
        if (!j) return bg_weapon(k) ? 2 : 0;
        ti = tr_add(ph_type(src) == TT_DRM ? TT_DRM : TT_SYN);
        if (ti < 0) return bg_weapon(k) ? 2 : 0;
        was = bg_stop();
        ph = trp[ti];
        bg_ph[j] = (int8_t)ph;
        g->htrk[k] = (int8_t)j;
        if (ph_type(ph) != TT_DRM) {
            if (PT(ph)->eng_req != PT(src)->eng_req) ph_api(ph)->set_engine(ph_k(ph), PT(src)->eng_req);
        } else { PT(ph)->p[P_E0] = PT(src)->p[P_E0]; ph_api(ph)->param_changed(ph_k(ph), P_E0); }
        PT(ph)->p[P_SLEN] = BG_T; PT(ph)->p[P_SDIV] = 2;
        PT(ph)->p[P_ROOT] = PT(src)->p[P_ROOT]; PT(ph)->p[P_SCALE] = PT(src)->p[P_SCALE];
        bg_clear(j);
    } else was = bg_stop();
    {
        int ph = bg_ph[j];
        track_t *t = PT(ph);
        if (ph_type(ph) == TT_DRM) {
            int kit;
            do kit = bb_d(g, (int)DRUM_KITS) - 1; while (kit == PT(bg_ph[k])->p[P_E0] && DRUM_KITS > 1);
            t->p[P_E0] = (int16_t)kit;
            ph_api(ph)->param_changed(ph_k(ph), P_E0);
        } else {
            n = ENGINES[t->eng_req % NENGINES]->npresets;
            if (n > 1) { do p = (uint32_t)bb_d(g, (int)n) - 1u; while (p == PT(bg_ph[k])->preset || p == t->preset); ph_api(ph)->apply_preset(ph_k(ph), p); }
        }
    }
    if (write) {
        if (g->hand[k] == 2) bg_move(k, j, 0);                     /* (two hands: the same notes) */
        else if (((bb_sec(g)->two >> k) & 1u) && bg_any(k)) bg_move(k, j, 1);
    }
    ui.dirty = 1;
    if (was) transport_req = 1;
    return 1;
}
/*@@bg_mark@@*/
static void bg_mark(void)
{
    uint32_t k, i;
    for (k = 0; k < 4u; k++) {
        uint32_t t = bg_trk(k);                                  /* (an Ambidextre's second track where it plays) */
        bgx.utk[k] = (uint8_t)t;
        memcpy(bgx.ust[k], bg_tp(t)->step, sizeof bgx.ust[k]);
        memcpy(bgx.umi[k], bg_tp(t)->micro, sizeof bgx.umi[k]);
        for (i = 0; i < NELEM(BG_FXP); i++) bgx.up[k][i] = bg_tp(t)->p[BG_FXP[i]];
    }
    bgx.undo_on = 1;
}
/*@@bg_undo@@*/
static int bg_undo(void)
{
    uint32_t k, i;
    if (!bgx.undo_on) return 0;
    for (k = 0; k < 4u; k++) {
        uint32_t t = bgx.utk[k] % 6u;
        memcpy(bg_tp(t)->step, bgx.ust[k], sizeof bgx.ust[k]);
        memcpy(bg_tp(t)->micro, bgx.umi[k], sizeof bgx.umi[k]);
        for (i = 0; i < NELEM(BG_FXP); i++) bg_tp(t)->p[BG_FXP[i]] = bgx.up[k][i];
    }
    bgx.undo_on = 0;
    for (k = 0; k < 4u; k++)                                     /* (a weapon of this encounter stays: its track follows) */
        if (bbg.hand[k] == 1 && bgx.utk[k] != bg_trk(k)) (void)bg_two((int)k, bg_trk(k) != k);
    bg_sync();
    ui.dirty = 1;
    return 1;
}
/*@@bg_new@@*/
/* a new journey: the game's memory emptied (bards.c opened the tracks: bg_ph) */
static void bg_new(void)
{
    (void)bg_stop();
    memset(&bgx, 0, sizeof bgx);
}
/*@@bg_sounds@@*/
/* the bards' sounds: the drums a kit, then a bass, a lead (or pluck), a pad (or keys): synth engines (no samples),
 * presets by their names */
static void bg_sounds(void)
{
    static const char *const KITS[] = {"808", "909", "606", "80S", "TRAP", "BOOMBAP", "LO-FI", "HOUSE", "TECHNO", "JUNGLE",
                                       "ELECTRO", "M.909", "CR-78", "DUST", "ACOUSTIC", 0};
    static const char *const ENG[4][8] = {{0}, {"ANALOG", "FM6", "TB-303", "JUNO-106", "TRIO", "SID", 0},
                                          {"ANALOG", "FM6", "LOFI", "SID", "PROPHET", "PHYS", 0},
                                          {"FM6", "JUNO-106", "PROPHET", "PHASE", "WHEEL", "CZ-1", 0}};
    static const char *const WORDS[4][8] = {{0}, {"BASS", "SUB", "303", "ACID", "REESE", 0},
                                            {"LEAD", "PLUCK", "BELL", "KEY", "SOLO", "LINE", 0},
                                            {"PAD", "STR", "AIR", "KEYS", "EP", "CHORD", "ORGAN", 0}};
    uint32_t k;
    for (k = 0; k < 4u; k++) {
        int ph = bg_ph[k], n = 0, ok[24], i, e;
        if (ph < 0) continue;
        if (ph_type(ph) == TT_DRM) {
            for (i = 0; KITS[i]; i++) for (e = 0; e < (int)DRUM_KITS; e++) if (!strcmp(DRUM_KIT_NAMES[e], KITS[i]) && n < 24) ok[n++] = e;
            if (n) { PT(ph)->p[P_E0] = (int16_t)ok[bb_d(&bbg, n) - 1]; ph_api(ph)->param_changed(ph_k(ph), P_E0); }
            continue;
        }
        for (i = 0; ENG[k][i]; i++) for (e = 0; e < NENGINES; e++) if (!strcmp(N_ENGNAME[e], ENG[k][i]) && n < 24) ok[n++] = e;
        if (!n) continue;
        e = ok[bb_d(&bbg, n) - 1];
        ph_api(ph)->set_engine(ph_k(ph), (uint32_t)e);
        {
            const engine_t *en = ENGINES[e];
            int cand[256], nc = 0, w;
            for (i = 1; i < en->npresets && nc < 256; i++)
                if (en->presets && en->presets[i].name)
                    for (w = 0; WORDS[k][w]; w++) if (strstr(en->presets[i].name, WORDS[k][w])) { cand[nc++] = i; break; }
            if (!nc) for (i = en->npresets > 1 ? 1 : 0; i < en->npresets && nc < 256; i++) cand[nc++] = i;
            if (nc) ph_api(ph)->apply_preset(ph_k(ph), (uint32_t)cand[bb_d(&bbg, nc) - 1]);
        }
    }
    ui.dirty = 1;
}
/*@@bg_encore@@*/
/* the refrain again at the end: pattern nsec + 1 a copy of its section's (refrain 0..nsec - 1: patterns 1 ..) */
static void bg_encore(void)
{
    struct bb_game *g = &bbg;
    uint32_t e = (uint32_t)g->nsec + 1u, r = (uint32_t)g->refrain + 1u;
    if (e >= NPAT || r >= NPAT) return;
    (void)bg_stop();
    pat_store(pat_cur);
    pats[e] = pats[r];
    if (pat_cur == (int)e) pat_load(e);
    bg_chain();
}
/*@@bg_song@@*/
/* the song at the tavern: the village and every section 4 times (each pattern doubled to 4 bars, twice in the chain),
 * the break's track a rest in its section, the refrain again at the end; the chain on, from the village */
static int bg_song(void)
{
    struct bb_game *g = &bbg;
    uint32_t e, k;
    (void)bg_stop();
    pat_store(pat_cur);
    for (e = 1; e <= (uint32_t)g->nsec && e < NPAT; e++) {
        int w = g->sec[e - 1u].cut;
        if (w < 0 || w > 3) continue;
        for (k = 0; k < 6u; k++) {                               /* (the bard and his second track rest there) */
            int ph = bg_ph[k];
            if (ph < 0 || (k < 4u ? (int)k != w : bg_own(k) != w)) continue;
            trkpat_t *t = &pats[e].t[ph];
            memset(&t->s, 0, sizeof t->s);
            if (ph_type(ph) != TT_DRM) for (int s = 0; s < NSTEP; s++) t->s.step[s].time = ST_REST;
        }
    }
    bgx.song = 1;
    bg_encore();
    return 1;
}
/*@@EXTRA@@*/
/* SEGMENT: a section is a pattern. Pattern src copied into pattern e, e playing (the audio locked) */
static void bg_section(uint32_t src, uint32_t e)
{
    if (src >= NPAT || e >= NPAT) return;
    pat_store(pat_cur);                                       /* (what was written into the pattern playing: kept) */
    if ((int)src != pat_cur) pat_load((int)src);
    pat_store((int)e);
    pat_cur = (int)e;
    bgx.dbl &= (uint8_t)~(1u << e);
}
/* the song's chain: the village, the sections, the refrain, each pattern doubled (4 bars: 2 bars twice) and twice in
 * the chain: 4 times each */
static void bg_chain(void)
{
    struct bb_game *g = &bbg;
    uint32_t e, k, n = (uint32_t)g->nsec + 2u, s;
    if (!bgx.song) return;
    if (n > NPAT) n = NPAT;
    pat_store(pat_cur);
    for (e = 0; e < n; e++) {
        if ((bgx.dbl >> e) & 1u) continue;
        for (k = 0; k < 6u; k++) {
            int ph = bg_ph[k];
            if (ph < 0) continue;
            trkpat_t *t = &pats[e].t[ph];
            for (s = 0; s < BG_T; s++) {
                t->s.step[s + BG_T] = t->s.step[s];
                t->micro[s + BG_T] = t->micro[s];
                t->prob[s + BG_T] = t->prob[s];
                t->tcond[s + BG_T] = t->tcond[s];
            }
            t->pp[0] = 2 * BG_T;                              /* (P_SLEN) */
        }
        bgx.dbl |= (uint8_t)(1u << e);
    }
    for (e = 0; e < NCHAIN; e++) chain[e] = -1;
    for (e = 0; e < n && 2u * e + 1u < NCHAIN; e++) chain[2u * e] = chain[2u * e + 1u] = (int8_t)e;
    pat_load(0);
    pat_cur = 0;
    chain_on = 1;
    chain_pos = 0;
    chain_bars_left = -1;
    ui.dirty = 1;
}
