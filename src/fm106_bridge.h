/* SPDX-License-Identifier: GPL-3.0-only
 * SEGMENT: FM-106 (PatttF/fm-106, GPL-3.0: the KR-106 Juno-106 emulation on the FM-1) compiled on its own:
 * one Juno per track that plays it (J106_SLOTS of them), its six voices, envelopes, HPF, VCA and BBD chorus;
 * its 128 factory patches (decoded from the Juno-106 library). The insert FX (shared memory) are left off. */
#ifndef FM106_BRIDGE_H
#define FM106_BRIDGE_H
#include <stdint.h>
#define J106_SLOTS 4
int j106_npresets(void);
const char *j106_preset_name(int k);
/* slot s: patch k; e8 gets the 8 EDIT values (CUTOFF RES ENV LFO RATE LFO>DCO PWM SUB CHORUS), env4 its A D S R */
void j106_load(int s, int k, int16_t *e8, int16_t *env4);
void j106_set(int s, int k, int v);              /* EDIT k (0..7), 0..127 (CHORUS 0..3) */
void j106_env(int s, int a, int d, int r_s, int r);
void j106_note_on(int s, int note, int vel);
void j106_note_off(int s, int note);
void j106_all_off(int s);
int j106_render(int s, int32_t *out, uint32_t n);   /* n mono samples added into out; 0: silent */
#endif
