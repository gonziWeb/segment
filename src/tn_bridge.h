/* SPDX-License-Identifier: GPL-3.0-only
 * SLOOPBOX: Tonitor's engines (tn_bridge.c), plain types only. */
#ifndef TN_BRIDGE_H
#define TN_BRIDGE_H
#include <stdint.h>
enum { TN_FM, TN_ANIMA, TN_CAL, TN_RUS, TN_DRUID, TN_BAY, TN_HIVE, TN_OB, TN_NENG };
#define TN_VOICE_BYTES 5120
#define TN_DESIGN_BYTES 512
#define TN_NPATH 3                       /* OPEN, AMBIENT, EXPERIMENTAL */
#define TN_GEN 6                         /* every family drawn */
const char *tn_engine_name(int e);
int tn_nkinds(int e);
const char *const *tn_kind_names(int e);
const char *tn_mac_name(int e, const void *d, int j);
void tn_design(int e, void *d, int kind, uint32_t seed, int path, int gen);
void tn_voice_init(int e, void *v, uint32_t seed);
void tn_note_on(int e, void *v, const void *d, int note, int vel, int fresh);
void tn_note_off(int e, void *v, const void *d, int note);
int tn_render(int e, void *v, const void *d, int32_t *out, const int8_t *mac);
uint32_t tn_voice_bytes(void);
uint32_t tn_design_bytes(void);
#endif
