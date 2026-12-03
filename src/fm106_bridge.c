/* SPDX-License-Identifier: GPL-3.0-only
 * SEGMENT: FM-106's engine (fm106_engine.h, unchanged) behind fm106_bridge.h. Its one global engine (g_synth)
 * becomes a pointer (the macro below), set to the slot's engine before each call: four Junos side by side. */
#include <stdint.h>
#include <string.h>
#include "fm106_bridge.h"
#define DINGHY_DUAL_CORE 0
#define FELUCCA_UAC 0
#define FELUCCA_BLE 0
static void fm1_irq_off(void) {}
static void fm1_irq_on(void) {}
static uint32_t fm1_ticks(void) { return 0; }
static uint32_t fm1_ms;
typedef struct fm106_engine fm106_engine_s;
#define fm106_fx_init j106_fx_init_      /* (its globals out of SLOOP's way) */
#define fm106_fx_run j106_fx_run_
#define g_synth (*j106_cur)                     /* "static fm106_engine_t g_synth;" declares the pointer */
#include "fm106_engine.h"
#undef g_synth

static fm106_engine_t j106_eng[J106_SLOTS];
static uint8_t j106_ready[J106_SLOTS];
static uint16_t j106_quiet[J106_SLOTS];          /* blocks rendered since the last voice ended (the chorus's tail) */
static fm106_engine_t *j106_sel(int s)
{
    s = (int)((unsigned)s % J106_SLOTS);
    j106_cur = &j106_eng[s];
    if (!j106_ready[s]) { fm106_engine_init(j106_cur); j106_ready[s] = 1; }
    return j106_cur;
}
static void j106_fx_off(fm106_engine_t *e)      /* (the insert FX share one memory: off in SEGMENT) */
{
    for (uint32_t i = 0; i < FM106_FX_SLOTS; i++) e->fx[i].type = 0;
    e->arp_on = 0;
}
int j106_npresets(void) { return (int)FM106_NUM_PRESETS; }
const char *j106_preset_name(int k)
{
    const char *n = FM106_PRESETS[(unsigned)k % FM106_NUM_PRESETS].name;
    return n[0] && n[1] && n[2] && n[3] == ' ' ? n + 4 : n;   /* ("A11 Brass": the bank number off) */
}
static const uint8_t J106_E[7] = {10, 11, 12, 3, 5, 6, 7};   /* EDIT 0..6: fm106_param_set indices */
static int j106_chorus_get(const fm106_engine_t *e) { return fm106_param_get(e, 27) | fm106_param_get(e, 28) << 1; }
void j106_load(int s, int k, int16_t *e8, int16_t *env4)
{
    fm106_engine_t *e = j106_sel(s);
    for (uint32_t i = 0; i < FM106_NUM_VOICES; i++) { e->voice[i].gate = 0; }
    fm106_load_preset(e, (uint32_t)k % FM106_NUM_PRESETS);
    j106_fx_off(e);
    e->seq.playing = 0;
    if (e8) { for (int i = 0; i < 7; i++) e8[i] = fm106_param_get(e, J106_E[i]); e8[7] = (int16_t)j106_chorus_get(e); }
    if (env4) for (int i = 0; i < 4; i++) env4[i] = fm106_param_get(e, (uint8_t)(16 + i));
}
void j106_set(int s, int k, int v)
{
    fm106_engine_t *e = j106_sel(s);
    if (k < 0 || k > 7) return;
    if (k == 7) { fm106_param_set(e, 27, (uint8_t)(v & 1)); fm106_param_set(e, 28, (uint8_t)(v >> 1 & 1)); return; }
    fm106_param_set(e, J106_E[k], (uint8_t)(v < 0 ? 0 : v > 127 ? 127 : v));
}
void j106_env(int s, int a, int d, int su, int r)
{
    fm106_engine_t *e = j106_sel(s);
    int v[4] = {a, d, su, r};
    for (int i = 0; i < 4; i++) fm106_param_set(e, (uint8_t)(16 + i), (uint8_t)(v[i] < 0 ? 0 : v[i] > 127 ? 127 : v[i]));
}
void j106_note_on(int s, int note, int vel) { fm106_note_on(j106_sel(s), (uint32_t)note & 127u, (uint32_t)(vel < 1 ? 1 : vel)); }
void j106_note_off(int s, int note) { fm106_note_off(j106_sel(s), (uint32_t)note & 127u); }
void j106_all_off(int s)
{
    fm106_engine_t *e = j106_sel(s);
    for (uint32_t n = 0; n < 128u; n++) fm106_note_off(e, n);
}
int j106_render(int s, int32_t *out, uint32_t n)
{
    static int32_t st[512];
    fm106_engine_t *e = j106_sel(s);
    int any = 0;
    for (uint32_t i = 0; i < FM106_NUM_VOICES; i++)
        if (e->voice[i].gate || e->voice[i].adsr.stage != FM106_ENV_IDLE || e->voice[i].vca_slew > 10) any = 1;
    if (any) j106_quiet[(unsigned)s % J106_SLOTS] = 0;
    else if (j106_quiet[(unsigned)s % J106_SLOTS] > 200u) return 0;   /* (~0.3 s after: the chorus's tail is out) */
    else j106_quiet[(unsigned)s % J106_SLOTS]++;
    while (n) {
        uint32_t m = n > 256u ? 256u : n, i;
        fm106_audio_render(st, m);
        for (i = 0; i < m; i++) out[i] += (st[2 * i] + st[2 * i + 1]) >> 1;
        out += m;
        n -= m;
    }
    return 1;
}
