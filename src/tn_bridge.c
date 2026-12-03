/* SPDX-License-Identifier: GPL-3.0-only
 * SLOOPBOX: Tonitor's eight sound engines (nzimas/tonitor, GPL-3.0: FM, ANIMA, CALIGULA, RUSSOLO, DRUID, BAYAREA,
 * HIVE, OBRADOR) behind plain functions, compiled on their own (their names would clash with SLOOP's).
 * A "design" is a sound drawn from (kind, seed, path, generation) and measured to one loudness, as Tonitor makes
 * them; a voice plays one design. Everything here renders CTL (32) samples at a time, mono, about Q15. */
#include <stdint.h>
#include <string.h>
#include "tonitor_tables.h"
#define NELEM(a) (sizeof(a) / sizeof((a)[0]))
static void fm1_wdt_feed(void) {}
#include "dsp.h"
#include "fm.c"
#include "anima.c"
#include "cal.c"
#include "russolo.c"
#include "druid.c"
#include "bayarea.c"
#include "hive.c"
#include "obrador.c"
#include "tn_bridge.h"

typedef union { fm_voice_t fm; an_voice_t an; cal_t cal; rus_t rus; dr_voice_t dr; ba_voice_t ba; hv_voice_t hv; ob_voice_t ob; } tn_voice_u;
typedef union { fm_patch_t fm; an_design_t an; cal_design_t cal; rus_design_t rus; dr_design_t dr; ba_design_t ba; hv_design_t hv; ob_design_t ob; } tn_design_u;
_Static_assert(sizeof(tn_voice_u) <= TN_VOICE_BYTES, "TN_VOICE_BYTES");
_Static_assert(sizeof(tn_design_u) <= TN_DESIGN_BYTES, "TN_DESIGN_BYTES");

static tn_voice_u probe;                 /* the measures' voice (the main loop's) */

const char *tn_engine_name(int e)
{
    static const char *const N[TN_NENG] = {"T.FM", "ANIMA", "CALIGULA", "RUSSOLO", "DRUID", "BAYAREA", "HIVE", "OBRADOR"};
    return N[e % TN_NENG];
}
int tn_nkinds(int e)
{
    static const int K[TN_NENG] = {FF_N, AK_N, CS_N, RK_N, DK_N, BK_N, HK_N, OBK_N};
    return K[e % TN_NENG];
}
const char *const *tn_kind_names(int e)
{
    switch (e) {
    case TN_FM: return FF_NAME;
    case TN_ANIMA: return AK_NAME;
    case TN_CAL: return CS_NAME;
    case TN_RUS: return RK_NAME;
    case TN_DRUID: return DK_NAME;
    case TN_BAY: return BK_NAME;
    case TN_HIVE: return HK_NAME;
    default: return OBK_NAME;
    }
}
const char *tn_mac_name(int e, const void *d, int j)
{
    switch (e) {
    case TN_FM: return fm_mac_name((const fm_patch_t *)d, (uint32_t)j);
    case TN_ANIMA: return an_mac_name((const an_design_t *)d, (uint32_t)j);
    case TN_CAL: return cal_mac_name((const cal_design_t *)d, (uint32_t)j);
    case TN_RUS: return rus_mac_name((const rus_design_t *)d, (uint32_t)j);
    case TN_DRUID: return dr_mac_name((const dr_design_t *)d, (uint32_t)j);
    case TN_BAY: return ba_mac_name((const ba_design_t *)d, (uint32_t)j);
    case TN_HIVE: return hv_mac_name((const hv_design_t *)d, (uint32_t)j);
    default: return ob_mac_name((const ob_design_t *)d, (uint32_t)j);
    }
}

/* the sound of (kind, seed, path), measured (main loop only: it renders a second or two offline) */
void tn_design(int e, void *dv, int kind, uint32_t seed, int path, int gen)
{
    path = path < 0 ? 0 : path >= PATH_N ? PATH_N - 1 : path;
    switch (e) {
    case TN_FM: { fm_patch_t *d = dv; fm_generate(d, kind, seed, (uint32_t)path, (uint32_t)gen); fm_measure(d); break; }
    case TN_ANIMA: { an_design_t *d = dv; an_design(d, kind, seed, (uint32_t)path, (uint32_t)gen); an_measure(d); break; }
    case TN_CAL: { cal_design_t *d = dv; cal_design(d, kind, seed, (uint32_t)path, (uint32_t)gen); cal_measure(d); break; }
    case TN_RUS: { rus_design_t *d = dv; rus_design(d, kind, seed, (uint32_t)path, (uint32_t)gen); rus_measure(d); break; }
    case TN_DRUID: { dr_design_t *d = dv; dr_design(d, kind, seed, (uint32_t)path, (uint32_t)gen); dr_measure_on(d, &probe.dr); break; }
    case TN_BAY: { ba_design_t *d = dv; ba_design(d, kind, seed, (uint32_t)path, (uint32_t)gen); ba_measure_on(d, &probe.ba); break; }
    case TN_HIVE: { hv_design_t *d = dv; hv_design(d, kind, seed, (uint32_t)path, (uint32_t)gen); hv_measure_on(d, &probe.hv); break; }
    default: { ob_design_t *d = dv; ob_design(d, kind, seed, (uint32_t)path, (uint32_t)gen); ob_measure_on(d, &probe.ob); break; }
    }
}

void tn_voice_init(int e, void *vv, uint32_t seed)
{
    tn_voice_u *v = vv;
    memset(v, 0, sizeof *v);
    switch (e) {
    case TN_ANIMA: an_init(&v->an, seed); break;
    case TN_CAL: cal_init(&v->cal, seed); break;
    case TN_RUS: rus_init(&v->rus, seed); break;
    case TN_DRUID: dr_init(&v->dr, seed); break;
    case TN_BAY: ba_init(&v->ba, seed); break;
    case TN_HIVE: hv_init(&v->hv, seed); break;
    case TN_OB: ob_init(&v->ob, seed); break;
    default: break;
    }
}
void tn_note_on(int e, void *vv, const void *dv, int note, int vel, int fresh)
{
    tn_voice_u *v = vv;
    if (vel < 1) vel = 1;
    switch (e) {
    case TN_FM: fm_note_on(&v->fm, dv, note, fresh); break;
    case TN_ANIMA: an_note_on(&v->an, dv, pitch_inc(note * 16), fresh); v->an.env_hold = 0; break;
    case TN_CAL: cal_note_on(&v->cal, dv, (uint32_t)note, 0); break;
    case TN_RUS: rus_note_on(&v->rus, dv, (uint32_t)note); break;
    case TN_DRUID: dr_note_on(&v->dr, dv, note, fresh); break;
    case TN_BAY: ba_note_on(&v->ba, dv, note, vel, fresh); v->ba.hold = 0; break;
    case TN_HIVE: hv_note_on(&v->hv, dv, note, vel, fresh); v->hv.hold = 0; break;
    default: ob_note_on(&v->ob, dv, note, vel, fresh); v->ob.hold = 0; break;
    }
}
void tn_note_off(int e, void *vv, const void *dv, int note)
{
    tn_voice_u *v = vv;
    switch (e) {
    case TN_FM: fm_note_off(&v->fm, dv); break;
    case TN_ANIMA: an_note_off(&v->an); break;
    case TN_CAL: cal_note_off(&v->cal, (uint32_t)note, 0); break;
    case TN_RUS: rus_note_off(&v->rus, (uint32_t)note); break;
    case TN_DRUID: dr_note_off(&v->dr); break;
    case TN_BAY: ba_note_off(&v->ba, dv); break;
    case TN_HIVE: hv_note_off(&v->hv); break;
    default: ob_note_off(&v->ob); break;
    }
}
/* CTL samples into out (written, not added); mac: the 4 macros, -64..64. 0 = the voice has died away */
int tn_render(int e, void *vv, const void *dv, int32_t *out, const int8_t *mac)
{
    tn_voice_u *v = vv;
    memset(out, 0, CTL * sizeof out[0]);
    switch (e) {
    case TN_FM: return fm_render(&v->fm, dv, out, mac);
    case TN_ANIMA: memcpy(v->an.mac, mac, NMAC); return an_render(&v->an, dv, out, CTL);
    case TN_CAL: memcpy(v->cal.mac, mac, NMAC); return cal_render(&v->cal, dv, out);
    case TN_RUS: memcpy(v->rus.mac, mac, NMAC); return rus_render(&v->rus, dv, out);
    case TN_DRUID: memcpy(v->dr.mac, mac, NMAC); return dr_render(&v->dr, dv, out, CTL);
    case TN_BAY: memcpy(v->ba.mac, mac, NMAC); return ba_render(&v->ba, dv, out, CTL);
    case TN_HIVE: memcpy(v->hv.mac, mac, NMAC); return hv_render(&v->hv, dv, out, CTL);
    default: memcpy(v->ob.mac, mac, NMAC); return ob_render(&v->ob, dv, out, CTL);
    }
}
uint32_t tn_voice_bytes(void) { return (uint32_t)sizeof(tn_voice_u); }
uint32_t tn_design_bytes(void) { return (uint32_t)sizeof(tn_design_u); }
