/* SPDX-License-Identifier: GPL-3.0-only
 * SEGMENT: Melodee (keremimo/melodee, GPL-3.0; Copyright (C) 2026 Kerem Kilic (Ellic Studio), portions Copyright
 * (C) 2026 Leo Kuroshita, Hügelton Instruments) compiled on its own, as its host simulator (tests/hostsim.c)
 * compiles it: its engines, voices, modulation and envelopes, unchanged. mel_bridge.h is all SEGMENT sees.
 * Built with NPART = MEL_PARTS and no MIDI-only tracks (third_party/melodee/src/core.h: overridable). */
#include <stdio.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "mel_bridge.h"
#define bootguard mel_bootguard              /* (its globals out of the way of SLOOP's) */
#define drum909_active mel_drum909_active
#define drum909_get mel_drum909_get
#define drum909_init mel_drum909_init
#define drum909_nparams mel_drum909_nparams
#define drum909_pan_settle mel_drum909_pan_settle
#define drum909_param mel_drum909_param
#define drum909_render mel_drum909_render
#define drum909_render_st mel_drum909_render_st
#define drum909_set mel_drum909_set
#define drum909_trigger mel_drum909_trigger
#define __attribute__(x)
#define memset melodee_memset
#define memcpy melodee_memcpy
#define memcmp melodee_memcmp
#include "melodee_tables.h"
#include "libc.c"
#undef memset
#undef memcpy
#undef memcmp
#undef __attribute__
__attribute__((constructor)) static void mel_dsp_tables(void) { dsp_tables_init(); }
#define __attribute__(x)
static struct { volatile uint32_t notes, buttons; } fm1_in;
#ifndef MELODEE_RAM_AUDIO
#define MELODEE_RAM_AUDIO 0
#endif
#include "core.h"
#include "engines.c"
#include "params.c"
#include "mod.c"
#include "voice.c"
#include "mix.c"
static void fm1_delay_ms(uint32_t ms) { (void)ms; }
#include "usb.c"
#include "midi_uart.c"
#include "song_chain.c"
#include "seq.c"
#undef __attribute__

/* the engines SEGMENT offers, by Melodee's numbers */
static const uint8_t MEL_ENG[MEL_NENG] = {ENGI_PROPHET, ENGI_CZ, 3u /* SID */, ENGI_DRUM};
static const uint8_t MEL_KIT0 = 1;              /* DRUM: its 808 is SLOOP's already; from the 909 on */
static int mel_ready;

void mel_init(void)
{
    uint32_t i, k;
    if (mel_ready) return;
    mel_ready = 1;
    trk_voices_bind();
    midi_insert_init();
    cz_init();
    pattern_init();
    for (i = 0; i < G_COUNT; i++) song.g[i] = GP[i].def;
    for (k = 0; k < NTRK; k++) {
        for (i = 0; i < P_E0; i++) trk[k].p[i] = TP[i].def;
        for (i = 0; i < NSTEP; i++) trk[k].step[i].time = ST_REST;
        trk[k].p[P_RESERVED34] = trk[k].p[P_RESERVED35] = trk[k].p[P_RESERVED36] = 0;   /* no sends: SEGMENT's own */
    }
    song.master_q12 = 4096;
}
const char *mel_eng_name(int e)
{
    static const char *const N[MEL_NENG] = {"PROPHET", "CZ-1", "SID", "M.DRUM"};
    return N[(unsigned)e % MEL_NENG];
}
int mel_npresets(int e)
{
    const engine_t *g = ENGINES[MEL_ENG[(unsigned)e % MEL_NENG]];
    return e == MEL_DRUM ? g->npresets - MEL_KIT0 : g->npresets;
}
const char *mel_preset_name(int e, int k)
{
    static char nm[8][24];
    static uint32_t r;
    const engine_t *g = ENGINES[MEL_ENG[(unsigned)e % MEL_NENG]];
    int n = mel_npresets(e);
    if (n <= 0) return g->name;
    k = ((k % n) + n) % n + (e == MEL_DRUM ? MEL_KIT0 : 0);
    if (g->presets) return g->presets[k].name;
    char *o = nm[r++ % 8u];
    preset_t p;
    o[0] = 0;
    if (g->preset_make) g->preset_make((uint32_t)k, &p, o);
    return o[0] ? o : eng_preset(g, (uint32_t)k)->name;
}
void mel_load(int p, int e, int k, int16_t *e8, int16_t *env4)
{
    track_t *t = &trk[(unsigned)p % NPART];
    uint32_t en = MEL_ENG[(unsigned)e % MEL_NENG], i;
    int n = mel_npresets(e);
    trk_all_off(t);
    if (n > 0) {
        uint32_t pi = (uint32_t)(((k % n) + n) % n + (e == MEL_DRUM ? MEL_KIT0 : 0));
        const preset_t *pr = eng_preset(ENGINES[en], pi);
        t->eng_req = (uint8_t)en;
        t->preset = (uint8_t)pi;
        for (i = 0; i < 8u; i++) t->p[P_E0 + i] = pr->e[i];
        t->p[P_ATK] = pr->env[0];
        t->p[P_DEC] = pr->env[1];
        t->p[P_SUS] = pr->env[2];
        t->p[P_REL] = pr->env[3];
        t->p[P_ED_FLT] = pr->fenv;
        t->p[P_VOICE] = pr->mono ? V_LEGATO : V_POLY;
        cz_factory_loaded(t);
        if (en == ENGI_PROPHET) { p5_ready[(unsigned)p % NPART] = 1; p5_preset_loaded(t, pi); }
        fm6_track_loaded(t);
    } else {
        t->eng_req = (uint8_t)en;
        t->preset = 0;
        for (i = 0; i < 8u; i++) t->p[P_E0 + i] = ENGINES[en]->edit[i].def;
    }
    if (t->engine != t->eng_req) eng_state_clear((uint32_t)p % NPART);
    t->engine = t->eng_req;
    if (e8) for (i = 0; i < 8u; i++) e8[i] = t->p[P_E0 + i];
    if (env4) { env4[0] = t->p[P_ATK]; env4[1] = t->p[P_DEC]; env4[2] = t->p[P_SUS]; env4[3] = t->p[P_REL]; }
}
void mel_set(int p, int k, int v)
{
    track_t *t = &trk[(unsigned)p % NPART];
    const param_desc_t *d = ENGINES[t->engine]->desc ? ENGINES[t->engine]->desc(t, (uint32_t)k & 7u) : 0;
    if (!d) d = &ENGINES[t->engine]->edit[k & 7];
    t->p[P_E0 + (k & 7)] = (int16_t)clamp(v, d->min, d->max);
}
int mel_get(int p, int k) { return trk[(unsigned)p % NPART].p[P_E0 + (k & 7)]; }
void mel_env(int p, int a, int d, int s, int r)
{
    track_t *t = &trk[(unsigned)p % NPART];
    t->p[P_ATK] = (int16_t)clamp(a, TP[P_ATK].min, TP[P_ATK].max);
    t->p[P_DEC] = (int16_t)clamp(d, TP[P_DEC].min, TP[P_DEC].max);
    t->p[P_SUS] = (int16_t)clamp(s, TP[P_SUS].min, TP[P_SUS].max);
    t->p[P_REL] = (int16_t)clamp(r, TP[P_REL].min, TP[P_REL].max);
}
const mel_desc_t *mel_desc(int p, int k)
{
    static mel_desc_t o[NPART][8];
    track_t *t = &trk[(unsigned)p % NPART];
    const param_desc_t *d = ENGINES[t->engine]->desc ? ENGINES[t->engine]->desc(t, (uint32_t)k & 7u) : 0;
    mel_desc_t *r = &o[(unsigned)p % NPART][k & 7];
    if (!d) d = &ENGINES[t->engine]->edit[k & 7];
    r->label = d->label;
    r->fmt = d->fmt <= F_STEPS ? d->fmt : F_INT;   /* (SLOOP has the formats up to F_STEPS) */
    r->min = d->min;
    r->max = d->max;
    r->def = d->def;
    r->names = d->fmt == F_ENUM ? d->names : 0;
    r->unit = d->unit;
    return r;
}
const char *mel_page(int e, int pg) { return ENGINES[MEL_ENG[(unsigned)e % MEL_NENG]]->page_title[pg & 1]; }
void mel_note_on(int p, int note, int vel)
{
    if (note < 0 || note > 127) return;
    trk_note_on(&trk[(unsigned)p % NPART], (uint32_t)note, (uint32_t)(vel < 1 ? 1 : vel > 127 ? 127 : vel));
}
void mel_note_off(int p, int note)
{
    if (note < 0 || note > 127) return;
    trk_note_off(&trk[(unsigned)p % NPART], (uint32_t)note);
}
void mel_all_off(int p) { trk_all_off(&trk[(unsigned)p % NPART]); }
void mel_bend(int p, int bend) { trk[(unsigned)p % NPART].bend_raw = (int16_t)clamp(bend, -8192, 8191); }
int mel_render(int p, int32_t *out, uint32_t n)
{
    track_t *t = &trk[(unsigned)p % NPART];
    int32_t b[CTL];
    int nr = 0;
    while (n) {
        uint32_t m = n > CTL ? CTL : n, i;
        nr |= (int)track_render(t, b, m);
        for (i = 0; i < m; i++) out[i] += b[i];
        out += m;
        n -= m;
    }
    return nr;
}
