/* SPDX-License-Identifier: MPL-2.0
 * SLOOPBOX: the AMB-1 track (amb_bridge.c), plain types only. */
#ifndef AMB_BRIDGE_H
#define AMB_BRIDGE_H
#include <stdint.h>
enum { AB_TEMPO, AB_ROOT, AB_MODE, AB_MIDI, AB_TUNE };
enum { AB_CLK_TICK, AB_CLK_START, AB_CLK_CONTINUE, AB_CLK_STOP };
void ab_init(void);
int ab_nparams(void);
const char *ab_param_name(int i);
int ab_param_lo(int i);
int ab_param_hi(int i);
int ab_get(int i);
void ab_set(int i, int v);
void ab_text(int i, int v, char *buf);
int ab_param_id(int which);
int ab_npieces(void);
const char *ab_piece_name(int i);
int ab_piece_cur(void);
void ab_piece(int i);
int ab_nmodes(void);
const char *ab_mode_name(int m);
uint32_t ab_mode_pool(int m);
const char *ab_note_name(int pc);
void ab_pool(uint32_t pool);
uint32_t ab_pool_get(void);
void ab_play(int on);
void ab_next(void);
void ab_freeze(int on);
void ab_regrow(void);
void ab_panic(void);
void ab_clock(int msg);
void ab_seed(uint32_t s);
void ab_render_add(int16_t *out, uint32_t n, int level, int pan);
int ab_playing(void);
int ab_frozen(void);
const char *ab_chord_name(char *buf);
float ab_drift(void);
float ab_arc(void);
int ab_nloops(void);
int ab_loop_len(int l);
int ab_loop_pos(int l);
int ab_loop_note(int l, int s);
float ab_loop_glow(int l);
int ab_ndrums(void);
int ab_drum_n(int d);
int ab_drum_pos(int d);
uint32_t ab_drum_pat(int d);
float ab_drum_glow(int d);
int ab_pad_note(int v);
float ab_pad_amp(int v);
float ab_pad_level(void);
float ab_bass_level(void);
#endif
