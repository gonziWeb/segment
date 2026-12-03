/* SPDX-License-Identifier: GPL-3.0-only
 * SLOOPBOX: Hortator's drum models (DeadActive/hortator, GPL-3.0, after Felucca; models after the TR machines,
 * Mutable Instruments Plaits and DaisySP) behind plain functions, compiled on their own. SLOOP's drum tracks play
 * them as four kits (hz_kit_*): each of the 16 lanes a model, a voice a hit, rendered CTL samples at a time.
 * Each voice keeps a track of its own (Hortator's models read their parameters from it): the model's defaults,
 * its note offset for the lane (a high tom over a low one). */
#include <stdint.h>
#include <string.h>
#define memset felucca_memset
#define memcpy felucca_memcpy
#define memcmp felucca_memcmp
#define felucca_memset hz_memset
#define felucca_memcpy hz_memcpy
#define felucca_memcmp hz_memcmp
#define bootguard hz_bootguard
#include "felucca_tables.h"
#include "hz_bridge.h"
#define NTRK HZ_SLOTS                            /* Hortator's tracks: one per voice slot (its models keep state by track) */
static void fm1_irq_off(void) {}
static void fm1_irq_on(void) {}
#include "libc.c"
#include "core.h"
#include "dsp.c"
#include "eng_sample.c"
#include "dmodels.c"
static uint32_t smpl_gate_len(const track_t *t) { (void)t; return 5512u; }   /* (the SAMPLE model only: not in a kit) */
#undef memset
#undef memcpy

static uint32_t dvage;
static int hz_model[HZ_SLOTS];

/* the kits: a model per lane (KICK, KICK 2, SNARE, CLAP, HAT, OPEN HAT, PEDAL, RIM, SNARE 2, LOW TOM, HI TOM,
 * CRASH, RIDE, SHAKER, CONGA, COWBELL) and its note offset */
static const struct { const char *name; uint8_t m[16]; int8_t nt[16]; } KITS[HZ_NKITS] = {
    {"H.ANALOG", {DM_K808, DM_K909, DM_S808, DM_C808, DM_HATC, DM_HATO, DM_HATC, DM_RIM, DM_S909, DM_TOM, DM_TOM, DM_CYMB,
                  DM_CYMB, DM_HNOIS, DM_CONGA, DM_COWB},
     {0, 0, 0, 0, 0, 0, -3, 0, 0, -5, 4, 0, 7, 12, 0, 0}},
    {"H.TRX", {DM_KTRX, DM_B2TRX, DM_SDTRX, DM_CPTRX, DM_CHTRX, DM_OHTRX, DM_CHTRX, DM_RSTRX, DM_SDTRX, DM_XTTRX, DM_XTTRX,
               DM_CYTRX, DM_CYTRX, DM_MATRX, DM_XCTRX, DM_CBTRX},
     {0, 0, 0, 0, 0, 0, -3, 0, 3, -5, 4, 0, 7, 0, 0, 0}},
    {"H.EFM", {DM_BDEFM, DM_BDEFM, DM_SDEFM, DM_CPEFM, DM_HHEFM, DM_HHEFM, DM_HHEFM, DM_RSEFM, DM_SDEFM, DM_XTEFM, DM_XTEFM,
               DM_CYEFM, DM_CYEFM, DM_HNOIS, DM_XTEFM, DM_CBEFM},
     {0, -5, 0, 0, 0, 7, -3, 0, 3, -5, 4, 0, 7, 12, 9, 0}},
    {"H.MODERN", {DM_KBOOM, DM_KPUNC, DM_SSNAP, DM_SCRAK, DM_HMETL, DM_HNOIS, DM_HMETL, DM_CLAVE, DM_SSNAP, DM_MEMB, DM_MEMB,
                  DM_CYMB, DM_HMETL, DM_HNOIS, DM_MEMB, DM_FM},
     {0, 0, 0, 0, 0, 0, -3, 0, 4, -7, 5, 0, 9, 12, 12, 0}},
};
/* each lane's gain to the level of SLOOP's 808 kit (Q8), measured by tests/new_engines_test.c */
static const uint16_t HZ_GAIN[HZ_NKITS][16] = {
    {578, 1704, 1619, 1256, 2560, 2560, 2560, 381, 761, 610, 534, 2034, 1552, 158, 602, 585},   /* H.ANALOG */
    {1251, 921, 2048, 675, 1736, 942, 1933, 843, 715, 1107, 961, 1000, 593, 1301, 2377, 1290},   /* H.TRX */
    {880, 1353, 2560, 2320, 2093, 2560, 2226, 1777, 2560, 146, 128, 392, 507, 157, 128, 594},   /* H.EFM */
    {1219, 1991, 972, 400, 214, 238, 222, 290, 304, 292, 252, 252, 233, 154, 215, 215},   /* H.MODERN */
};
static int hz_kit_of[HZ_SLOTS], hz_lane_of[HZ_SLOTS];
const char *hz_kit_name(int k) { return KITS[(unsigned)k % HZ_NKITS].name; }

/* lane's hit (vel 1..127, tune: the lane's TUNE, semitones) into slot s */
void hz_trigger(int s, int kit, int lane, int vel, int tune)
{
    track_t *t = &trk[(unsigned)s % HZ_SLOTS];
    int m = KITS[(unsigned)kit % HZ_NKITS].m[lane & 15];
    const dmodel_t *dm = &DMODELS[m];
    dvoice_t *v = &t->v[0];
    int keep_dtail = t->dtail;
    memset(t, 0, sizeof *t);
    t->dtail = keep_dtail;
    for (int i = 0; i < 8; i++) t->p[P_E0 + i] = dm->edit[i].def;
    t->p[P_MODEL] = (int16_t)m;
    t->model = (uint8_t)m;
    t->nt = (int8_t)clamp(KITS[(unsigned)kit % HZ_NKITS].nt[lane & 15] + tune, NT_MIN, NT_MAX);
    hz_model[(unsigned)s % HZ_SLOTS] = m;
    hz_kit_of[(unsigned)s % HZ_SLOTS] = (unsigned)kit % HZ_NKITS;
    hz_lane_of[(unsigned)s % HZ_SLOTS] = lane & 15;
    memset(v, 0, sizeof *v);
    v->active = 1;
    v->vel = (uint8_t)(vel > 127 ? 127 : vel < 1 ? 1 : vel);
    v->age = ++dvage;
    v->rng = (int32_t)(dvage * 2654435761u) | 1;
    dm->trigger(t, v);
}
/* CTL samples of slot s, written into out (Q15-ish, mono); 0 = it has ended */
int hz_render(int s, int32_t *out, uint32_t n)
{
    track_t *t = &trk[(unsigned)s % HZ_SLOTS];
    for (uint32_t i = 0; i < n; i++) out[i] = 0;
    if (!t->v[0].active) return 0;
    DMODELS[hz_model[(unsigned)s % HZ_SLOTS]].render(t, &t->v[0], out, n);
    int32_t g = HZ_GAIN[hz_kit_of[(unsigned)s % HZ_SLOTS]][hz_lane_of[(unsigned)s % HZ_SLOTS]];
    for (uint32_t i = 0; i < n; i++) out[i] = clamp((int32_t)(((int64_t)out[i] * g) >> 8), -32767, 32767);
    return t->v[0].active;
}
void hz_stop(int s) { trk[(unsigned)s % HZ_SLOTS].v[0].active = 0; }
