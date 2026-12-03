/* SPDX-License-Identifier: GPL-3.0-only
 * SEGMENT: X0X's TB-303 (charlesvestal/fm1-x0x, GPL-3.0: a port of Open303 by Robin Schmidt, MIT, with
 * schwung-303's Devilfish ranges and drives) as a SLOOP engine (included by engines.c after eng_mel.c).
 * One 303 per part, monophonic: a note with velocity over 100 is accented; a note that comes while the last is
 * still held slides to it (MONO / LEGATO and the sequencer's slides), and SLOOP's glide moves its pitch as well.
 * Its own envelopes shape it (ownenv). EDIT: CUTOFF, RESO, ENV MOD, DECAY, ACCENT, WAVE, DRIVE, DRIVE TYPE. */
#include "bass303.h"
#include "fastmath.h"
#define ENGI_303 (ENGI_MEL0 + SBX_MEL)

static bass303_t b303[NPART];
static uint8_t b303_on[NPART];                    /* initialised */
static uint8_t b303_sent[NPART][8];
static const uint8_t B303_MAP[8] = {BASS303_CUTOFF, BASS303_RESO, BASS303_ENVMOD, BASS303_DECAY,
                                    BASS303_ACCENT, BASS303_WAVE, BASS303_DRIVE, BASS303_DRVTYPE};
static const uint16_t B303_GAIN[10] = {13800, 33500, 52400, 26400, 62300, 65000, 47300, 23100, 13800, 25400};   /* (tests/mel_test.c) */
static bass303_t *b303_of(track_t *t)
{
    uint32_t k = (uint32_t)(t - trk) % NPART, i;
    if (!b303_on[k]) {
        bass303_init(&b303[k]);
        bass303_set(&b303[k], BASS303_VOLUME, 127);   /* (0 dB: SLOOP's level sets the rest) */
        b303_on[k] = 1;
        for (i = 0; i < 8u; i++) b303_sent[k][i] = 0xFF;
    }
    for (i = 0; i < 8u; i++)                      /* the EDIT values that moved */
        if (b303_sent[k][i] != (uint8_t)t->p[P_E0 + i]) {
            bass303_set(&b303[k], B303_MAP[i], t->p[P_E0 + i]);
            b303_sent[k][i] = (uint8_t)t->p[P_E0 + i];
        }
    return &b303[k];
}
static void b303_note_on(track_t *t, voice_t *v)
{
    bass303_t *b = b303_of(t);
    bass303_note_on(b, v->note, v->vel > 100, b->gate);   /* (held: a slide, no new attack) */
    v->s[0] = 1;                                  /* its key down */
}
static void b303_render(track_t *t, voice_t *v, int32_t *out, uint32_t n, const vmod_t *m)
{
    bass303_t *b = b303_of(t);
    float f[CTL * 2];
    uint32_t i;
    if (v->s[0] && !v->gate) { bass303_note_off(b); v->s[0] = 0; }
    if (b->gate)                                  /* SLOOP's pitch (glide, bend, LFO): the 303 slews to it */
        b->osc_freq = b->tuning * fm_exp2f(((float)m->pitch16 * (1.0f / 16.0f) - 69.0f) * (1.0f / 12.0f));
    if (n > CTL * 2) n = CTL * 2;
    bass303_render(b, f, (int)n);
    float g = (float)B303_GAIN[t->preset % NELEM(B303_GAIN)];   /* each preset at SLOOP's presets' level */
    for (i = 0; i < n; i++) {
        float x = f[i] * g;
        int32_t s = x > 32767.0f ? 32767 : x < -32767.0f ? -32767 : (int32_t)x;
        out[i] += voice_amp(s, m, i);
    }
}
static int b303_done(track_t *t, voice_t *v)
{
    bass303_t *b = &b303[(uint32_t)(t - trk) % NPART];
    (void)v;
    return !b->gate && (b->idle || b->amp_y < 1e-4f);
}
static const char *const N_303_WAVE[] = {"SAW", "SQUARE", 0};
static const char *const N_303_DRV[] = {"OFF", "SOFT", "RAT", 0};
/* {CUTOFF, RESO, ENV MOD, DECAY, ACCENT, WAVE, DRIVE, TYPE}: X0X's acid patch first */
static const preset_t B303_PRESETS[] = {
    {"ACID LINE", {48, 100, 85, 64, 100, 0, 110, 2}, {0, 64, 127, 20}, 0, 1},
    {"CLEAN ACID", {48, 100, 85, 64, 100, 0, 0, 1}, {0, 64, 127, 20}, 0, 1},
    {"SQUARE ACID", {40, 110, 90, 50, 110, 1, 0, 1}, {0, 64, 127, 20}, 0, 1},
    {"SQUELCH", {70, 120, 110, 90, 127, 0, 60, 1}, {0, 64, 127, 20}, 0, 1},
    {"RUBBER BASS", {30, 60, 40, 40, 60, 1, 0, 1}, {0, 64, 127, 20}, 0, 1},
    {"DEEP SUB", {18, 30, 20, 30, 40, 1, 0, 1}, {0, 64, 127, 20}, 0, 1},
    {"PLUCK 303", {55, 80, 100, 18, 90, 0, 0, 1}, {0, 64, 127, 20}, 0, 1},
    {"DIRTY SAW", {60, 90, 70, 70, 80, 0, 90, 1}, {0, 64, 127, 20}, 0, 1},
    {"RAT SQUARE", {44, 105, 95, 55, 100, 1, 100, 2}, {0, 64, 127, 20}, 0, 1},
    {"WOBBLE DECAY", {36, 115, 120, 127, 100, 0, 40, 1}, {0, 64, 127, 20}, 0, 1},
};
static const engine_t ENG_303 = {
    .name = "TB-303",
    .page_title = {"303", "DRIVE"},
    .edit = {
        {"CUTOFF", F_PCT, 0, 127, 48, 0, 0},
        {"RESO", F_PCT, 0, 127, 100, 0, 0},
        {"ENV MOD", F_PCT, 0, 127, 85, 0, 0},
        {"DECAY", F_PCT, 0, 127, 64, 0, 0},
        {"ACCENT", F_PCT, 0, 127, 100, 0, 0},
        {"WAVE", F_ENUM, 0, 1, 0, N_303_WAVE, 0},
        {"DRIVE", F_PCT, 0, 127, 0, 0, 0},
        {"DRV TYPE", F_ENUM, 0, 2, 1, N_303_DRV, 0},
    },
    .presets = B303_PRESETS,
    .npresets = NELEM(B303_PRESETS),
    .fil_page = -1,
    .note_on = b303_note_on,
    .render = b303_render,
    .color = 0xFD20u,
    .macro = {P_E0, P_E1, P_E2, P_E3},
    .poly = 1,
    .ownenv = 1,
    .done = b303_done,
};
