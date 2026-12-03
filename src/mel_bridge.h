/* SPDX-License-Identifier: GPL-3.0-only
 * SEGMENT: Melodee's engines (keremimo/melodee, GPL-3.0, after Felucca) compiled on their own, behind plain
 * functions: PROPHET (Sequential Prophet-5, its 200 factory programs), CZ-1 (Casio's 64 tones), SID (a C64's
 * 6581 / 8580), and Melodee's DRUM kits. A SEGMENT track playing one of them owns one of Melodee's parts
 * (MEL_PARTS), voices, envelopes and all, and SLOOP mixes what it renders into the track. */
#ifndef MEL_BRIDGE_H
#define MEL_BRIDGE_H
#include <stdint.h>

#define MEL_PARTS 8                              /* Melodee parts: tracks playing its engines at once */
#define MEL_NENG 4                               /* PROPHET, CZ-1, SID, DRUM */

typedef struct {                                 /* an EDIT parameter (SLOOP's param_desc_t, the same fields) */
    const char *label;
    uint8_t fmt;
    int16_t min, max, def;
    const char *const *names;
    const char *unit;
} mel_desc_t;

void mel_init(void);
const char *mel_eng_name(int e);
int mel_npresets(int e);
const char *mel_preset_name(int e, int k);
/* part p: engine e, preset k (its sound at once); e8 / env4 get its EDIT values and A D S R (may be 0) */
void mel_load(int p, int e, int k, int16_t *e8, int16_t *env4);
void mel_set(int p, int k, int v);              /* EDIT k (0..7) of part p */
int mel_get(int p, int k);
void mel_env(int p, int a, int d, int s, int r); /* the part's A D S R (SLOOP's units: both are Felucca's) */
const mel_desc_t *mel_desc(int p, int k);       /* EDIT k as the part's engine names it */
const char *mel_page(int e, int pg);            /* EDIT page titles */
void mel_note_on(int p, int note, int vel);
void mel_note_off(int p, int note);
void mel_all_off(int p);
void mel_bend(int p, int bend);                 /* -8192..8191 */
/* n samples of part p added into out (mono, Q15-ish); returns the voices sounding (0: silent) */
int mel_render(int p, int32_t *out, uint32_t n);

/* engine MEL_DRUM: Melodee's drum kits (its presets: 909, SID, SID DIGI, CR-78, FM), hit with GM notes */
#define MEL_DRUM 3
#endif
