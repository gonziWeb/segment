/* SPDX-License-Identifier: GPL-3.0-only
 * One SLOOP engine instance, exported as SB_API_NAME (see sb_api.h). */
#include "engine.c"
#include "sb_api.h"
#ifndef SB_API_NAME
#error "SB_API_NAME"
#endif

static void a_init(void) { sb_init(); }
static void a_render(int16_t *out) { sb_render(out); }
static void a_play(int on) { sb_play(on); }
static void a_panic(void) { sb_panic(); }
static int a_playing(void) { return song.playing; }
static int a_position(uint32_t k) { return sb_position(k); }
static void a_clock(uint32_t *beat, uint32_t *pos) { *beat = clk_beat; *pos = clk_pos; }
static void a_set_g(uint32_t id, int32_t v) { if (id < G_COUNT) song.g[id] = (int16_t)v; }
static int32_t a_get_g(uint32_t id) { return id < G_COUNT ? song.g[id] : 0; }
static void a_set_master(uint32_t q12) { song.master_q12 = q12; }
static void a_set_engine(uint32_t k, uint32_t e) { if (k < NPART) sb_set_engine(&trk[k], e); }
static void a_apply_preset(uint32_t k, uint32_t p) { if (k < NPART) sb_apply_preset(&trk[k], p); }
static void a_sound_load(uint32_t k, uint32_t eng, uint32_t preset, const int16_t *p)
{
    track_t *t = &trk[k % NTRK];
    locks_restore(t);
    if (k < NPART) {
        sound_change(t);
        t->eng_req = (uint8_t)(eng % NENGINES);
        t->preset = (uint8_t)preset;
    }
    memcpy(t->p, p, sizeof t->p);
    if (k < NPART) fm6_track_loaded(t);
}
static void a_note_on(uint32_t k, uint32_t note, uint32_t vel) { if (k < NPART) { input_on(&trk[k], note, vel); if (sbx_mch[k]) midi_out_note(sbx_mch[k] - 1u, note, vel ? vel : 1u); } }   /* (played: out too) */
static void a_note_off(uint32_t k, uint32_t note) { if (k < NPART) { input_off(&trk[k], note); if (sbx_mch[k]) midi_out_note(sbx_mch[k] - 1u, note, 0); } }
static void a_drum_hit(uint32_t k, uint32_t lane, uint32_t vel)
{
    if (k < NPART || k >= NTRK) return;
    dk_cur = k - NPART;
    if (!(sbx_local_off >> k & 1u)) drum_on(LANE_NOTE[lane % DRUM_LANES], vel);
    if (sbx_mch[k]) { midi_out_note(sbx_mch[k] - 1u, LANE_NOTE[lane % DRUM_LANES], vel ? vel : 1u); midi_out_note(sbx_mch[k] - 1u, LANE_NOTE[lane % DRUM_LANES], 0); }
}
static void a_param_changed(uint32_t k, uint32_t id)
{
    track_t *t = &trk[k % NTRK];
    for (uint32_t i = 0; i < t->lk_n; i++)          /* an edit while a lock holds changes its base */
        if (t->lk_param[i] == id) t->lk_base[i] = t->p[id];
    if (k < NPART && id == P_E7 && t->eng_req == ENGI_FM6) fm6_track_loaded(t);
}
static void a_set_fill(int on) { fill_held = (uint8_t)(on != 0); }
static const param_desc_t *a_track_desc(uint32_t k, uint32_t id) { dk_set(&trk[k % NTRK]); return track_desc(&trk[k % NTRK], id); }
static const param_desc_t *a_lock_desc(uint32_t k, uint32_t id) { return lock_desc(&trk[k % NTRK], id); }
static int a_lock_set(uint32_t k, uint32_t step, uint32_t id, int32_t v) { return lock_set(&trk[k % NTRK], step, id, v); }
static int a_track_empty(uint32_t k) { return track_empty(&trk[k % NTRK]); }
static void a_steps_clear(uint32_t k) { steps_clear(&trk[k % NTRK]); }

const sb_api_t SB_API_NAME = {
    trk, a_init, a_render, a_play, a_panic, a_playing, a_position, a_clock, a_set_g, a_get_g, a_set_master,
    a_set_engine, a_apply_preset, a_sound_load, a_note_on, a_note_off, a_drum_hit, a_param_changed, a_set_fill,
    a_track_desc, a_lock_desc, a_lock_set, a_track_empty, a_steps_clear, sb_drum_g, sb_drum_g_set, sb_threads_start, sb_chunk_begin, sb_chunk_end,
    ext_need, ext_build, ext_commit, sb_user_slot, sb_punch, sb_punch_cur, sb_punch_name, sb_slice_view, sb_chop_get, sb_chop_set, sb_midi_out_pop, sb_set_midi, sb_get_midi,
};
