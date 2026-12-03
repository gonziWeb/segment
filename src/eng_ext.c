/* SPDX-License-Identifier: GPL-3.0-only
 * SLOOPBOX: engines from other FM-1 firmwares as SLOOP engines (included by engines.c after NOISE).
 * Tonitor (nzimas/tonitor, GPL-3.0): T.FM, ANIMA, CALIGULA, RUSSOLO, DRUID, BAYAREA, HIVE, OBRADOR, through
 * tn_bridge.c. Each part playing one holds a design (Tonitor's drawn and measured sound): KIND, SEED and PATH make
 * it (the host draws it again in its main loop when they change: ext_need / ext_build / ext_commit); the four
 * macros (E3..E6) move it as Tonitor's EDIT macros do. Their own envelopes shape the voices (ownenv). */
#include "tn_bridge.h"
#include "eng_ext_presets.h"
#include "eng_animal_sloop.c"                     /* JIANT FM: ANIMAL (ENGINES[ENGI_EXT0 + EXT_N]) */
#include "eng_choir.c"                            /* GR!MM: CHOIR (ENGINES[ENGI_EXT0 + EXT_N + 1]) */

#define ENGI_EXT0 12u                            /* the first of them in ENGINES[] (SLICE comes last) */
static const engine_t *const ENGINES[NENGINES];  /* (engines.c, below) */
#define EXT_N TN_NENG
#define EXT_GAIN 3                               /* Tonitor's 0.1 RMS designs up near SLOOP's presets */

typedef struct {
    int16_t key[4];                              /* the engine, KIND, SEED, PATH the design was drawn from; key[0] -1: none */
    uint8_t design[TN_DESIGN_BYTES] __attribute__((aligned(16)));
} ext_part_t;
static ext_part_t ext_part[NPART] = {[0 ... NPART - 1] = {{-1, 0, 0, 0}, {0}}};
static uint8_t ext_vox[NPART * NVOICE][TN_VOICE_BYTES] __attribute__((aligned(16)));
static uint8_t ext_vox_eng[NPART * NVOICE];     /* the engine + 1 whose state is in ext_vox[k] */

static int ext_of_engine(uint32_t engine) { return engine >= ENGI_EXT0 && engine < ENGI_EXT0 + EXT_N ? (int)(engine - ENGI_EXT0) : -1; }
static uint32_t ext_vk(const track_t *t, const voice_t *v) { return (uint32_t)(t - trk) * NVOICE + (uint32_t)(v - t->v); }
static int ext_ready(const track_t *t, int e)
{
    uint32_t p = (uint32_t)(t - trk);
    return p < NPART && ext_part[p].key[0] == e;
}

static void ext_note_on(track_t *t, voice_t *v)
{
    int e = ext_of_engine(t->engine);
    uint32_t k = ext_vk(t, v);
    v->s[0] = v->s[1] = 0;
    if (e < 0 || !ext_ready(t, e) || k >= NPART * NVOICE)
        return;
    int fresh = ext_vox_eng[k] != (uint8_t)(e + 1);
    if (fresh) {
        tn_voice_init(e, ext_vox[k], 0x5100u + k * 977u + v->note);
        ext_vox_eng[k] = (uint8_t)(e + 1);
    }
    tn_note_on(e, ext_vox[k], ext_part[t - trk].design, v->note, v->vel ? v->vel : 100, fresh);
    v->s[0] = 1;                                 /* the key is down (the render sees it let go) */
    v->s[1] = 1;                                 /* alive */
    v->s[2] = v->note;
}
static void ext_render(track_t *t, voice_t *v, int32_t *out, uint32_t n, const vmod_t *m)
{
    int e = ext_of_engine(t->engine);
    uint32_t k = ext_vk(t, v), i;
    int32_t buf[CTL];
    int8_t mac[4];
    if (e < 0 || !ext_ready(t, e) || k >= NPART * NVOICE || ext_vox_eng[k] != (uint8_t)(e + 1) || !v->s[1]) {
        v->s[1] = 0;
        return;
    }
    const void *d = ext_part[t - trk].design;
    if (v->s[0] && !v->gate) {                   /* let go */
        tn_note_off(e, ext_vox[k], d, v->s[2]);
        v->s[0] = 0;
    }
    for (i = 0; i < 4; i++) mac[i] = (int8_t)clamp(t->p[P_E3 + i], -64, 64);
    v->s[1] = tn_render(e, ext_vox[k], d, buf, mac);
    if (n > CTL) n = CTL;
    for (i = 0; i < n; i++) out[i] += voice_amp(clamp(buf[i] * EXT_GAIN, -32767, 32767), m, i);
}
static int ext_done(track_t *t, voice_t *v) { (void)t; return !v->s[1]; }

static const char *const N_EXT_PATH[] = {"OPEN", "AMBIENT", "EXPER", 0};
/* EDIT, as the design names it: KIND by name, the macros by what they move */
static const param_desc_t *ext_desc(const track_t *t, uint32_t k)
{
    static param_desc_t d[NPART][8];
    uint32_t p = (uint32_t)(t - trk) % NPART;
    int e = ext_of_engine(t->eng_req);
    const engine_t *eng = ENGINES[t->eng_req % NENGINES];
    if (e < 0 || k >= 8u) return &eng->edit[k & 7u];
    d[p][k] = eng->edit[k];
    if (k == 0) {
        d[p][0].fmt = F_ENUM;
        d[p][0].max = (int16_t)(tn_nkinds(e) - 1);
        d[p][0].names = tn_kind_names(e);
    } else if (k >= 3 && k <= 6) {
        const char *nm = ext_part[p].key[0] == e ? tn_mac_name(e, ext_part[p].design, (int)k - 3) : 0;
        if (nm && nm[0]) d[p][k].label = nm;
    }
    return &d[p][k];
}

#define EXT_EDIT                                                                    \
    {                                                                               \
        {"KIND", F_INT, 0, EXT_NKIND_MAX - 1, 0, 0, 0},                             \
        {"SEED", F_INT, 0, 127, 1, 0, 0},                                           \
        {"PATH", F_ENUM, 0, 2, 0, N_EXT_PATH, 0},                                   \
        {"MAC1", F_BIPCT, -64, 63, 0, 0, 0},                                        \
        {"MAC2", F_BIPCT, -64, 63, 0, 0, 0},                                        \
        {"MAC3", F_BIPCT, -64, 63, 0, 0, 0},                                        \
        {"MAC4", F_BIPCT, -64, 63, 0, 0, 0},                                        \
        {"-", F_INT, 0, 0, 0, 0, 0},                                                \
    }
#define EXT_ENGINE(nm, pre, cap)                                                    \
    {                                                                               \
        .name = nm, .page_title = {"SOUND", "MACRO"}, .edit = EXT_EDIT,             \
        .presets = pre, .npresets = NELEM(pre), .fil_page = -1,                     \
        .note_on = ext_note_on, .render = ext_render, .color = 0x7BEF,              \
        .macro = {P_E0, P_E1, P_E3, P_E4}, .poly = cap, .desc = ext_desc,           \
        .ownenv = 1, .done = ext_done,                                              \
    }
static const engine_t ENG_EXT[EXT_N] = {
    EXT_ENGINE("T.FM", EXT_PRESETS_FM, 0),
    EXT_ENGINE("ANIMA", EXT_PRESETS_ANIMA, 4),
    EXT_ENGINE("CALIGULA", EXT_PRESETS_CAL, 4),
    EXT_ENGINE("RUSSOLO", EXT_PRESETS_RUS, 4),
    EXT_ENGINE("DRUID", EXT_PRESETS_DRUID, 4),
    EXT_ENGINE("BAYAREA", EXT_PRESETS_BAY, 0),
    EXT_ENGINE("HIVE", EXT_PRESETS_HIVE, 0),
    EXT_ENGINE("OBRADOR", EXT_PRESETS_OB, 0),
};

/* the host's main loop: a part whose design is not what its KIND, SEED and PATH say draws it again (ext_build,
 * outside the audio lock: it renders a second or two offline), then hands it over (ext_commit, under the lock) */
static void ext_want(const track_t *t, int16_t *key)
{
    int e = ext_of_engine(t->eng_req);
    key[0] = (int16_t)e;
    key[1] = (int16_t)clamp(t->p[P_E0], 0, e >= 0 ? tn_nkinds(e) - 1 : 0);
    key[2] = (int16_t)clamp(t->p[P_E1], 0, 127);
    key[3] = (int16_t)clamp(t->p[P_E2], 0, 2);
}
static int ext_need(uint32_t p)
{
    int16_t key[4];
    if (p >= NPART) return 0;
    ext_want(&trk[p], key);
    return key[0] >= 0 && memcmp(key, ext_part[p].key, sizeof key);
}
static void ext_build(uint32_t p, void *scratch, int16_t *key)
{
    ext_want(&trk[p], key);
    if (key[0] >= 0) tn_design(key[0], scratch, key[1], 0x7A11u + (uint32_t)key[2] * 7919u, key[3], TN_GEN);
}
static void ext_commit(uint32_t p, const void *scratch, const int16_t *key)
{
    if (p >= NPART) return;
    memcpy(ext_part[p].design, scratch, TN_DESIGN_BYTES);
    memcpy(ext_part[p].key, key, sizeof ext_part[p].key);
    for (uint32_t v = 0; v < NVOICE; v++)        /* a voice is laid out for its design (DRUID's lines, a model's state): */
        ext_vox_eng[p * NVOICE + v] = 0;         /* the old ones stop, the next note starts fresh */
}
