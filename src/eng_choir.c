/* SPDX-License-Identifier: GPL-3.0-only
 * SLOOPBOX: CHOIR, GR!MM's choirs (third_party/grimm/formant.c choir_block, GR!MM, GPL-3.0) as a SLOOP engine.
 * Real singers: single cycles of VocalSet's singers (Wilkins, Seetharaman, Wahl, Pardo, Northwestern University 2018,
 * CC BY 4.0; third_party/grimm/grimm_choir.h, made by GR!MM's tools/gen_choir.py), six a note, each its own singer's
 * wavetable, a little detuned, drifting, with a vibrato and a slow sway of its own; VOWEL morphs A E I O U.
 *   TYPE    GREGORIAN (six men), NUNS (six women), CATHEDRAL (three men, three women an octave over them)
 *   VOWEL   A -> E -> I -> O -> U, gliding
 *   SPREAD  the singers apart (12: as GR!MM sets them; 0: unison; 24: twice as wide)
 *   TONE    dark .. open (GR!MM's BUZZ on a choir)
 *   BREATH  breath noise; at the top the singing fades into a whisper
 * The voice's level: SLOOP's envelope (ATTACK .. RELEASE), as any engine. State: ch_v[], a voice's. */
#include "grimm_choir.h"

enum { CT_GREG, CT_NUNS, CT_CATH, NCT };
static const char *const N_CHOIR_TYPE[] = {"GREGORIAN", "NUNS", "CATHEDRAL", 0};
#define CH_SING 6u
static const struct {
    uint8_t women, oct;
    int8_t det[CH_SING];
    uint8_t vib, drift;
} CHT[NCT] = {
    {0x00, 0x00, {-9, -5, -2, 2, 5, 9}, 4, 6},     /* GREGORIAN: six men (the three recorded, twice), little vibrato */
    {0x3F, 0x00, {-8, -5, -2, 2, 5, 8}, 12, 4},    /* NUNS: six women, a gentle vibrato */
    {0x2A, 0x2A, {-7, -6, -3, 3, 6, 7}, 9, 5},     /* CATHEDRAL: the three men, the three women an octave over them */
};
static const uint32_t CH_VIB_INC[CH_SING] = {16517421u, 17764019u, 15582473u, 18387318u, 14958174u, 17140708u};
static const uint16_t CH_OFF[4] = {0, 256, 384, 448};   /* a cycle's sizes in CHOIR_T: 256, 128, 64, 32 */
typedef struct {
    uint32_t ph[CH_SING], vp[CH_SING], cp[CH_SING];     /* each singer's phase, its vibrato's, its sway's */
    int32_t dr[CH_SING], dt[CH_SING], nst, lp, nl;      /* drift now, its aim (cents x 256); random; tone, breath */
    uint8_t lv[CH_SING];                                /* its cycle's size (255: none yet) */
    int32_t vpos;                                       /* VOWEL where it is (x 256 a vowel; -1: none yet) */
} ch_voice_t;
static ch_voice_t ch_v[NPART * NVOICE];
static uint32_t ch_noise(int32_t *st)
{
    uint32_t s = (uint32_t)*st;
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    *st = (int32_t)s;
    return s;
}
static ch_voice_t *ch_of(const track_t *t, const voice_t *v)
{
    uint32_t k = (uint32_t)(t - trk) * NVOICE + (uint32_t)(v - t->v);
    return &ch_v[k % (NPART * NVOICE)];
}
static void choir_note_on(track_t *t, voice_t *v)
{
    ch_voice_t *c = ch_of(t, v);
    uint32_t i, n = (uint32_t)(c - ch_v);
    if (v->env > 0 && c->vpos >= 0) return;             /* (a voice still sounding: its singers go on, no click) */
    c->nst = (int32_t)(0x9E3779B9u ^ (n * 0x85EBCA6Bu) ^ (uint32_t)v->note) | 1;
    for (i = 0; i < CH_SING; i++) {
        c->ph[i] = ch_noise(&c->nst), c->vp[i] = ch_noise(&c->nst), c->cp[i] = ch_noise(&c->nst);
        c->dr[i] = c->dt[i] = 0;
        c->lv[i] = 255u;
    }
    c->lp = c->nl = 0;
    c->vpos = -1;
}
static void choir_render(track_t *t, voice_t *v, int32_t *out, uint32_t n, const vmod_t *m)
{
    struct { const int8_t *t0, *t1; uint32_t ph, inc, sh, sf, mk; } sg[CH_SING];
    ch_voice_t *c = ch_of(t, v);
    const int16_t *p = t->p;
    uint32_t ty = (uint32_t)clamp(p[P_E0], 0, NCT - 1), i, k;
    int32_t pitch = v->pitch_cur, br = clamp(p[P_E4], 0, 127), sp = clamp(p[P_E2], 0, 24);
    int32_t pos = (clamp(p[P_E1], 0, 127) * 4 * 256) / 127, vi, mf, l = c->lp, nl = c->nl;
    int32_t tc = clamp(1500 + clamp(p[P_E3], 0, 127) * clamp(p[P_E3], 0, 127) * 2, 0, 32767), gv = 32767 - br * br * 2, gn = br * br >> 1;
    int32_t nst = c->nst;
    if ((pos & 255) < 8) pos &= ~255;
    else if ((pos & 255) > 248) pos = (pos | 255) + 1;
    c->vpos = c->vpos < 0 ? pos : c->vpos + clamp(pos - c->vpos, -3, 3);
    vi = c->vpos >> 8, mf = c->vpos & 255;
    if (vi >= 4) vi = 3, mf = 256;
    for (k = 0; k < CH_SING; k++) {
        uint32_t w = CHT[ty].women >> k & 1u, rv = ch_noise(&c->nst), lv, b;
        int32_t pk = pitch + (CHT[ty].oct >> k & 1u ? 192 : 0), z = pk >= (w ? 66 * 16 : 54 * 16), d;
        const int8_t *tab = CHOIR_T[w][k % CHOIR_NS][z][0];
        if (!(rv & 511u)) c->dt[k] = ((int32_t)(rv >> 16 & 255u) - 128) * CHT[ty].drift * 2;
        c->dr[k] += (c->dt[k] - c->dr[k]) >> 8;
        c->vp[k] += CH_VIB_INC[k];
        c->cp[k] += CH_VIB_INC[k] >> 4;
        d = ((CHT[ty].det[k] * 256 + c->dr[k] + ((sine_i(c->cp[k]) * 4) >> 7)) * sp) / 12 + ((sine_i(c->vp[k]) * CHT[ty].vib) >> 7);
        b = pitch_inc((uint32_t)clamp(pk, 0, 2047));
        sg[k].inc = b + (uint32_t)(int32_t)(((int64_t)b * (d * 38)) >> 24);
        for (lv = 0; lv < 3u && (b >> 20) * (64u >> lv) > 1858u; lv++)
            ;
        if (lv < c->lv[k] && c->lv[k] < 4u && ((b + (b >> 5)) >> 20) * (64u >> lv) > 1858u)
            lv = c->lv[k];
        c->lv[k] = (uint8_t)lv;
        sg[k].t0 = tab + vi * CHOIR_LEN + CH_OFF[lv];
        sg[k].t1 = mf ? tab + (vi + 1) * CHOIR_LEN + CH_OFF[lv] : sg[k].t0;
        sg[k].sh = 24u + lv, sg[k].sf = 16u + lv, sg[k].mk = (256u >> lv) - 1u, sg[k].ph = c->ph[k];
    }
    if (n > CTL) n = CTL;
    for (i = 0; i < n; i++) {
        int32_t acc = 0, x, nz;
        for (k = 0; k < CH_SING; k++) {
            uint32_t ph = sg[k].ph, j = ph >> sg[k].sh, j1 = (j + 1u) & sg[k].mk;
            int32_t fr = (int32_t)(ph >> sg[k].sf & 255u), a0 = sg[k].t0[j], a = (a0 << 8) + (sg[k].t0[j1] - a0) * fr;
            if (mf) {
                int32_t e0 = sg[k].t1[j], e = (e0 << 8) + (sg[k].t1[j1] - e0) * fr;
                a += ((e - a) * mf) >> 8;
            }
            acc += a;
            sg[k].ph = ph + sg[k].inc;
        }
        x = (int32_t)(((int64_t)acc * 13377) >> 14);    /* (1 / sqrt(6), as GR!MM) */
        x = (int32_t)(((int64_t)x * gv) >> 15);
        if (gn) {
            nz = (int32_t)(ch_noise(&nst) >> 16) - 32768;
            nl += (nz - nl) >> 3;
            x += ((nz - nl) * gn) >> 13;
        }
        l += (int32_t)(((int64_t)(x - l) * tc) >> 15);
        out[i] += voice_amp(clamp(l >> 1, -32767, 32767), m, i);
    }
    for (k = 0; k < CH_SING; k++) c->ph[k] = sg[k].ph;
    c->lp = l, c->nl = nl;
    c->nst = nst;
}

static const preset_t CHOIR_PRESETS[] = {
    {"GREGORIAN", {CT_GREG, 0, 12, 60, 10, 0, 0, 0}, {60, 64, 127, 70}, 0, 0, FX(0, 20, 20, 70)},
    {"MONKS OOH", {CT_GREG, 127, 10, 40, 6, 0, 0, 0}, {80, 64, 127, 80}, 0, 0, FX(0, 20, 25, 80)},
    {"MONKS AH-O", {CT_GREG, 80, 14, 70, 8, 0, 0, 0}, {50, 64, 127, 70}, 0, 0, FX(0, 10, 20, 70)},
    {"NUNS", {CT_NUNS, 32, 12, 70, 12, 0, 0, 0}, {60, 64, 127, 70}, 0, 0, FX(0, 20, 20, 70)},
    {"NUNS EE", {CT_NUNS, 64, 10, 90, 8, 0, 0, 0}, {50, 64, 127, 70}, 0, 0, FX(0, 15, 25, 75)},
    {"CATHEDRAL", {CT_CATH, 16, 12, 64, 10, 0, 0, 0}, {70, 64, 127, 80}, 0, 0, FX(0, 20, 25, 85)},
    {"CRYPT", {CT_CATH, 120, 20, 30, 30, 0, 0, 0}, {100, 64, 127, 90}, 0, 0, FX(0, 30, 30, 95)},
    {"WHISPERS", {CT_NUNS, 90, 18, 50, 115, 0, 0, 0}, {90, 64, 127, 90}, 0, 0, FX(0, 30, 30, 90)},
};
static const engine_t ENG_CHOIR = {
    .name = "CHOIR",
    .page_title = {"CHOIR", "TONE"},
    .edit = {
        {"TYPE", F_ENUM, 0, NCT - 1, 0, N_CHOIR_TYPE, 0},
        {"VOWEL", F_INT, 0, 127, 0, 0, 0},
        {"SPREAD", F_INT, 0, 24, 12, 0, 0},
        {"TONE", F_PCT, 0, 127, 64, 0, 0},
        {"BREATH", F_PCT, 0, 127, 10, 0, 0},
        {"-", F_INT, 0, 0, 0, 0, 0},
        {"-", F_INT, 0, 0, 0, 0, 0},
        {"-", F_INT, 0, 0, 0, 0, 0},
    },
    .presets = CHOIR_PRESETS,
    .npresets = NELEM(CHOIR_PRESETS),
    .fil_page = -1,
    .note_on = choir_note_on,
    .render = choir_render,
    .color = 0x8A22u,
    .macro = {P_E1, P_E2, P_E3, P_E4},
    .poly = 6,
};
