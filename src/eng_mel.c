/* SPDX-License-Identifier: GPL-3.0-only
 * SEGMENT: Melodee's synths as SLOOP engines (included by engines.c after eng_ext.c): PROPHET, CZ-1, SID.
 * A part playing one owns one of Melodee's parts (mel_bridge.h, MEL_PARTS of them, taken as needed): its notes go
 * there (voice.c trk_note_on / off: sbx_mel_*), Melodee's voices, envelopes and filters play them, and the part's
 * block (track_render) adds what they render, before SLOOP's sends, FX, level and pan. The PRESET row loads one of
 * the engine's own sounds (the Prophet's 200 programs, the CZ-1's 64 tones, the SID's 32); EDIT is the engine's. */
#include "mel_bridge.h"
#define SBX_MEL 3                                 /* the synths (MEL_DRUM: drum kits, drums.c) */
#define ENGI_MEL0 (ENGI_SLICE + 1u)              /* after SLICE (the projects keep their engine numbers) */
static int sbx_j106_note_on(struct track *t, uint32_t note, uint32_t vel);   /* (eng_j106.c, after) */
static void sbx_j106_note_off(struct track *t, uint32_t note);
static void sbx_j106_all_off(struct track *t);
static uint32_t sbx_j106_render(struct track *t, int32_t *out, uint32_t n);
static void j106_init_presets(void);
static uint8_t j106_fresh[NPART];
static int mel_of_engine(uint32_t e) { return e >= ENGI_MEL0 && e < ENGI_MEL0 + SBX_MEL ? (int)(e - ENGI_MEL0) : -1; }

static const uint8_t MEL_NP[SBX_MEL] = {201, 65, 32};   /* (mel_npresets: checked by sbx_mel_init) */
static preset_t mel_presets[SBX_MEL][201];
static char mel_pname[SBX_MEL][201][20];      /* (the names kept: Melodee makes some on demand) */
static int8_t mel_slot[NPART] = {[0 ... NPART - 1] = -1};   /* the part's Melodee part, -1 none */
static int8_t mel_owner[MEL_PARTS] = {[0 ... MEL_PARTS - 1] = -1};
static int16_t mel_eng[NPART], mel_pre[NPART];   /* what the part's Melodee part has loaded (-1: nothing) */
static int16_t mel_sent[NPART][12];              /* E0..E7, A D S R as last sent */
static uint8_t mel_fresh[NPART];                 /* a preset was chosen: its values come back into the track */

static void sbx_mel_init(void)
{
    static int done;
    if (done) return;
    done = 1;
    j106_init_presets();
    mel_init();
    for (int e = 0; e < SBX_MEL; e++) {
        int n = mel_npresets(e);
        for (int k = 0; k < MEL_NP[e]; k++) {
            preset_t *p = &mel_presets[e][k];
            memset(p, 0, sizeof *p);
            const char *nm = k < n ? mel_preset_name(e, k) : "-";
            int c = 0;
            while (nm[c] && c < 19) { mel_pname[e][k][c] = nm[c]; c++; }
            mel_pname[e][k][c] = 0;
            p->name = mel_pname[e][k];
            p->env[0] = 0; p->env[1] = 64; p->env[2] = 127; p->env[3] = 40;
        }
    }
    for (int k = 0; k < NPART; k++) mel_eng[k] = mel_pre[k] = -1;
}
static int mel_slot_get(const track_t *t)        /* the part's Melodee part, taken now if it has none (-1: all taken) */
{
    uint32_t k = (uint32_t)(t - trk);
    if (k >= NPART) return -1;
    if (mel_slot[k] >= 0) return mel_slot[k];
    sbx_mel_init();
    for (int s = 0; s < MEL_PARTS; s++)
        if (mel_owner[s] < 0) {
            mel_owner[s] = (int8_t)k;
            mel_slot[k] = (int8_t)s;
            mel_eng[k] = mel_pre[k] = -1;
            return s;
        }
    return -1;
}
static void mel_slot_free(uint32_t k)
{
    if (k >= NPART || mel_slot[k] < 0) return;
    mel_all_off(mel_slot[k]);
    mel_owner[(int)mel_slot[k]] = -1;
    mel_slot[k] = -1;
}
/* the track's sound into its Melodee part: a new engine or preset loads it (its values back into the track when
 * one was chosen, else the track's own: a project), then each block the EDIT values and the envelope that moved */
static int mel_sync(track_t *t)
{
    uint32_t k = (uint32_t)(t - trk), i;
    int e = mel_of_engine(t->engine), s = mel_slot_get(t);
    if (e < 0 || s < 0) return -1;
    if (mel_eng[k] != e || mel_pre[k] != t->preset) {
        int16_t e8[8], env[4];
        mel_load(s, e, t->preset, e8, env);
        mel_eng[k] = (int16_t)e;
        mel_pre[k] = t->preset;
        if (mel_fresh[k]) {
            for (i = 0; i < 8u; i++) t->p[P_E0 + i] = e8[i];
            t->p[P_ATK] = env[0]; t->p[P_DEC] = env[1]; t->p[P_SUS] = env[2]; t->p[P_REL] = env[3];
            mel_fresh[k] = 0;
        }
        for (i = 0; i < 12u; i++) mel_sent[k][i] = (int16_t)0x7FFF;
    }
    for (i = 0; i < 8u; i++)
        if (mel_sent[k][i] != t->p[P_E0 + i]) { mel_set(s, (int)i, t->p[P_E0 + i]); mel_sent[k][i] = t->p[P_E0 + i]; }
    if (mel_sent[k][8] != t->p[P_ATK] || mel_sent[k][9] != t->p[P_DEC] || mel_sent[k][10] != t->p[P_SUS] || mel_sent[k][11] != t->p[P_REL]) {
        mel_env(s, t->p[P_ATK], t->p[P_DEC], t->p[P_SUS], t->p[P_REL]);
        mel_sent[k][8] = t->p[P_ATK]; mel_sent[k][9] = t->p[P_DEC]; mel_sent[k][10] = t->p[P_SUS]; mel_sent[k][11] = t->p[P_REL];
    }
    return s;
}
/* voice.c: a note for a part on a Melodee engine (1: taken) */
static int sbx_mel_note_on(track_t *t, uint32_t note, uint32_t vel)
{
    int s;
    if (sbx_j106_note_on(t, note, vel)) return 1;
    if (mel_of_engine(t->eng_req) < 0 || (uint32_t)(t - trk) >= NPART) return 0;
    if (t->engine != t->eng_req) return 0;          /* (switching: voice.c's fade, then the note) */
    if ((s = mel_sync(t)) >= 0) mel_note_on(s, (int)note, (int)vel);
    return 1;
}
static int sbx_mel_note_off(track_t *t, uint32_t note)
{
    uint32_t k = (uint32_t)(t - trk);
    sbx_j106_note_off(t, note);
    if (k >= NPART || mel_slot[k] < 0) return 0;
    mel_note_off(mel_slot[k], (int)note);
    return mel_of_engine(t->engine) >= 0;
}
static void sbx_mel_all_off(track_t *t)
{
    uint32_t k = (uint32_t)(t - trk);
    sbx_j106_all_off(t);
    if (k < NPART && mel_slot[k] >= 0) mel_all_off(mel_slot[k]);
}
#include "mel_trim.h"                             /* MEL_TRIM[e][preset]: Q8, each sound at SLOOP's presets' level (tests/mel_test.c) */
/* track_render: the part's Melodee sound added into out (or its Melodee part let go when it plays another engine) */
static uint32_t sbx_mel_render(track_t *t, int32_t *out, uint32_t n)
{
    uint32_t k = (uint32_t)(t - trk), i;
    int32_t b[CTL * 2];
    int s, nr;
    if (k >= NPART) return 0;
    if (sbx_j106_render(t, out, n)) return 1;
    if (mel_of_engine(t->engine) < 0) {
        if (mel_slot[k] >= 0) mel_slot_free(k);
        return 0;
    }
    if ((s = mel_sync(t)) < 0) return 0;
    if (n > CTL * 2) n = CTL * 2;
    for (i = 0; i < n; i++) b[i] = 0;
    nr = mel_render(s, b, n);
    if (!nr) return 0;
    int32_t g = MEL_TRIM[mel_eng[k] % SBX_MEL][(uint32_t)mel_pre[k] % 201u];
    if (t->xf_on && t->xf) g = g * (int32_t)(t->xf - 1u) / 8;   /* (an engine switch: fading out; voice.c XF_BLOCKS) */
    for (i = 0; i < n; i++) out[i] += (int32_t)(((int64_t)b[i] * g) >> 8);
    return (uint32_t)nr;
}
/* drums.c: Melodee's kits on drum track d (its part's owner: NPART + d) */
static int8_t mel_dslot[4] = {-1, -1, -1, -1};
static int8_t mel_dkit[4] = {-1, -1, -1, -1};
static const uint16_t MEL_DGAIN[5] = {285, 490, 340, 286, 180};   /* Q8 per kit, to SLOOP's 808 (tests/mel_test.c) */
static void mel_drum_free(uint32_t d)
{
    if (d >= 4u || mel_dslot[d] < 0) return;
    mel_all_off(mel_dslot[d]);
    mel_owner[(int)mel_dslot[d]] = -1;
    mel_dslot[d] = -1;
    mel_dkit[d] = -1;
}
static void mel_drum_hit(uint32_t d, uint32_t kit, uint32_t note, uint32_t vel)
{
    if (d >= 4u) return;
    sbx_mel_init();
    if (mel_dslot[d] < 0)
        for (int s = 0; s < MEL_PARTS && mel_dslot[d] < 0; s++)
            if (mel_owner[s] < 0) { mel_owner[s] = (int8_t)(NPART + d); mel_dslot[d] = (int8_t)s; mel_dkit[d] = -1; }
    if (mel_dslot[d] < 0) return;                 /* (all of Melodee's parts taken) */
    if (mel_dkit[d] != (int8_t)kit) { mel_load(mel_dslot[d], MEL_DRUM, (int)kit, 0, 0); mel_dkit[d] = (int8_t)kit; }
    mel_note_off(mel_dslot[d], (int)note);       /* (the same drum's last hit let go, as Melodee's own tests) */
    mel_note_on(mel_dslot[d], (int)note, (int)vel);   /* (one-shots: they play out) */
}
static int mel_drum_render(uint32_t d, int32_t *out, uint32_t n)
{
    uint32_t i;
    if (d >= 4u || mel_dslot[d] < 0) return 0;
    for (i = 0; i < n; i++) out[i] = 0;
    if (!mel_render(mel_dslot[d], out, n)) return 0;
    int32_t g = MEL_DGAIN[(uint32_t)mel_dkit[d] % 5u];
    for (i = 0; i < n; i++) out[i] = clamp((int32_t)(((int64_t)out[i] * g) >> 8), -32767, 32767);
    return 1;
}
static void sbx_mel_preset_chosen(track_t *t) { if ((uint32_t)(t - trk) < NPART) mel_fresh[t - trk] = j106_fresh[t - trk] = 1; }

/* EDIT as the engine names it (once the part has its Melodee part) */
static const param_desc_t *mel_edesc(const track_t *t, uint32_t k)
{
    uint32_t p = (uint32_t)(t - trk);
    if (p < NPART && mel_slot[p] >= 0 && mel_eng[p] == mel_of_engine(t->eng_req))
        return (const param_desc_t *)mel_desc(mel_slot[p], (int)(k & 7u));
    return 0;
}
static void mel_vnote_on(track_t *t, voice_t *v) { (void)t; v->active = 0; }   /* (never: the notes go to Melodee) */
static void mel_vrender(track_t *t, voice_t *v, int32_t *out, uint32_t n, const vmod_t *m) { (void)t; (void)out; (void)n; (void)m; v->active = 0; }
#define MEL_EDIT {{"P1", F_INT, -127, 127, 0, 0, 0}, {"P2", F_INT, -127, 127, 0, 0, 0}, {"P3", F_INT, -127, 127, 0, 0, 0}, \
                  {"P4", F_INT, -127, 127, 0, 0, 0}, {"P5", F_INT, -127, 127, 0, 0, 0}, {"P6", F_INT, -127, 127, 0, 0, 0}, \
                  {"P7", F_INT, -127, 127, 0, 0, 0}, {"P8", F_INT, -127, 127, 0, 0, 0}}
static const engine_t ENG_MEL[SBX_MEL] = {
    {.name = "PROPHET", .page_title = {"PROPHET", "PROPHET 2"}, .edit = MEL_EDIT, .presets = mel_presets[0], .npresets = 201,
     .fil_page = -1, .note_on = mel_vnote_on, .render = mel_vrender, .color = 0xC2A0u, .macro = {P_E0, P_E1, P_E2, P_E3}, .desc = mel_edesc},
    {.name = "CZ-1", .page_title = {"CZ-1", "CZ-1 2"}, .edit = MEL_EDIT, .presets = mel_presets[1], .npresets = 65,
     .fil_page = -1, .note_on = mel_vnote_on, .render = mel_vrender, .color = 0x4C1Fu, .macro = {P_E0, P_E1, P_E2, P_E3}, .desc = mel_edesc},
    {.name = "SID", .page_title = {"SID", "SID 2"}, .edit = MEL_EDIT, .presets = mel_presets[2], .npresets = 32,
     .fil_page = -1, .note_on = mel_vnote_on, .render = mel_vrender, .color = 0x6D9Bu, .macro = {P_E0, P_E1, P_E2, P_E3}, .desc = mel_edesc},
};
