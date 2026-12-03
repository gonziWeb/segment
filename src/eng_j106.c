/* SPDX-License-Identifier: GPL-3.0-only
 * SEGMENT: FM-106's Juno-106 (fm106_bridge.h) as a SLOOP engine, included by engines.c after eng_303.c. As
 * eng_mel.c: a part playing it owns one of the bridge's Junos (J106_SLOTS), its notes go there (voice.c, through
 * eng_mel.c's hooks) and the part's block adds what it renders. PRESET: the 128 factory patches. EDIT: CUTOFF,
 * RES, ENV, LFO RATE, LFO > DCO, PWM, SUB, CHORUS (OFF, I, II, I+II); SLOOP's A D S R rows are the Juno's. */
#include "fm106_bridge.h"
#define ENGI_J106 (ENGI_303 + 1u)
static preset_t j106_presets[128];
static int8_t j106_slot[NPART] = {[0 ... NPART - 1] = -1};
static int8_t j106_owner[J106_SLOTS] = {[0 ... J106_SLOTS - 1] = -1};
static int16_t j106_pre[NPART] = {[0 ... NPART - 1] = -1};
static int16_t j106_sent[NPART][12];
static uint8_t j106_inited;
static void j106_init_presets(void)
{
    if (j106_inited) return;
    j106_inited = 1;
    for (int k = 0; k < 128; k++) {
        memset(&j106_presets[k], 0, sizeof j106_presets[k]);
        j106_presets[k].name = k < j106_npresets() ? j106_preset_name(k) : "-";
    }
}
static int j106_slot_get(const track_t *t)
{
    uint32_t k = (uint32_t)(t - trk);
    if (k >= NPART) return -1;
    if (j106_slot[k] >= 0) return j106_slot[k];
    for (int s = 0; s < J106_SLOTS; s++)
        if (j106_owner[s] < 0) { j106_owner[s] = (int8_t)k; j106_slot[k] = (int8_t)s; j106_pre[k] = -1; return s; }
    return -1;
}
static int j106_sync(track_t *t)
{
    uint32_t k = (uint32_t)(t - trk), i;
    int s;
    if (t->engine != ENGI_J106 || (s = j106_slot_get(t)) < 0) return -1;
    if (j106_pre[k] != t->preset) {
        int16_t e8[8], env[4];
        j106_load(s, t->preset, e8, env);
        j106_pre[k] = t->preset;
        if (j106_fresh[k]) {
            for (i = 0; i < 8u; i++) t->p[P_E0 + i] = e8[i];
            t->p[P_ATK] = env[0]; t->p[P_DEC] = env[1]; t->p[P_SUS] = env[2]; t->p[P_REL] = env[3];
            j106_fresh[k] = 0;
        }
        for (i = 0; i < 12u; i++) j106_sent[k][i] = (int16_t)0x7FFF;
    }
    for (i = 0; i < 8u; i++)
        if (j106_sent[k][i] != t->p[P_E0 + i]) { j106_set(s, (int)i, t->p[P_E0 + i]); j106_sent[k][i] = t->p[P_E0 + i]; }
    if (j106_sent[k][8] != t->p[P_ATK] || j106_sent[k][9] != t->p[P_DEC] || j106_sent[k][10] != t->p[P_SUS] || j106_sent[k][11] != t->p[P_REL]) {
        j106_env(s, t->p[P_ATK], t->p[P_DEC], t->p[P_SUS], t->p[P_REL]);
        j106_sent[k][8] = t->p[P_ATK]; j106_sent[k][9] = t->p[P_DEC]; j106_sent[k][10] = t->p[P_SUS]; j106_sent[k][11] = t->p[P_REL];
    }
    return s;
}
static int sbx_j106_note_on(track_t *t, uint32_t note, uint32_t vel)
{
    int s;
    if (t->eng_req != ENGI_J106 || (uint32_t)(t - trk) >= NPART) return 0;
    if (t->engine != t->eng_req) return 0;
    if ((s = j106_sync(t)) >= 0) j106_note_on(s, (int)note, (int)vel);
    return 1;
}
static void sbx_j106_note_off(track_t *t, uint32_t note)
{
    uint32_t k = (uint32_t)(t - trk);
    if (k < NPART && j106_slot[k] >= 0) j106_note_off(j106_slot[k], (int)note);
}
static void sbx_j106_all_off(track_t *t)
{
    uint32_t k = (uint32_t)(t - trk);
    if (k < NPART && j106_slot[k] >= 0) j106_all_off(j106_slot[k]);
}
#include "j106_trim.h"                             /* J106_TRIM[patch]: Q8 (tests/mel_test.c all) */
static uint32_t sbx_j106_render(track_t *t, int32_t *out, uint32_t n)
{
    uint32_t k = (uint32_t)(t - trk), i;
    int32_t b[CTL * 2];
    int s;
    if (k >= NPART) return 0;
    if (t->engine != ENGI_J106) {
        if (j106_slot[k] >= 0) { j106_all_off(j106_slot[k]); j106_owner[(int)j106_slot[k]] = -1; j106_slot[k] = -1; }
        return 0;
    }
    if ((s = j106_sync(t)) < 0) return 0;
    if (n > CTL * 2) n = CTL * 2;
    for (i = 0; i < n; i++) b[i] = 0;
    if (!j106_render(s, b, n)) return 0;
    int32_t g = J106_TRIM[(uint32_t)j106_pre[k] % 128u];
    if (t->xf_on && t->xf) g = g * (int32_t)(t->xf - 1u) / 8;
    for (i = 0; i < n; i++) out[i] += (int32_t)(((int64_t)b[i] * g) >> 8);
    return 1;
}
static const char *const N_J106_CHO[] = {"OFF", "I", "II", "I+II", 0};
static void j106_vnote_on(track_t *t, voice_t *v) { (void)t; v->active = 0; }
static void j106_vrender(track_t *t, voice_t *v, int32_t *out, uint32_t n, const vmod_t *m) { (void)t; (void)out; (void)n; (void)m; v->active = 0; }
static const engine_t ENG_J106 = {
    .name = "JUNO-106",
    .page_title = {"JUNO", "JUNO 2"},
    .edit = {
        {"CUTOFF", F_PCT, 0, 127, 64, 0, 0},
        {"RES", F_PCT, 0, 127, 0, 0, 0},
        {"ENV", F_PCT, 0, 127, 0, 0, 0},
        {"LFO RATE", F_PCT, 0, 127, 40, 0, 0},
        {"LFO>DCO", F_PCT, 0, 127, 0, 0, 0},
        {"PWM", F_PCT, 0, 127, 0, 0, 0},
        {"SUB", F_PCT, 0, 127, 0, 0, 0},
        {"CHORUS", F_ENUM, 0, 3, 1, N_J106_CHO, 0},
    },
    .presets = j106_presets,
    .npresets = 128,
    .fil_page = -1,
    .note_on = j106_vnote_on,
    .render = j106_vrender,
    .color = 0xF800u,
    .macro = {P_E0, P_E1, P_E2, P_E7},
};
