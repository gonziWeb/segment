/* SPDX-License-Identifier: GPL-3.0-only
 * SLOOPBOX: the SLOOP engine (12 synth parts + 4 drum tracks), seen from the host (src/sb_inst.c, SB_API_NAME=sb_api_0).
 * Include after engine.c (the types). */
#ifndef SB_API_H
#define SB_API_H
typedef struct {
    track_t *tracks;                                 /* its NTRK tracks: the data (steps, locks, params) */
    void (*init)(void);
    void (*render)(int16_t *out);                   /* one CTL block, stereo int16 */
    void (*play)(int on);
    void (*panic)(void);
    int (*playing)(void);
    int (*position)(uint32_t k);                    /* the step track k plays, -1 none */
    void (*clock)(uint32_t *beat, uint32_t *pos);
    void (*set_g)(uint32_t id, int32_t v);          /* a global (G_*) */
    int32_t (*get_g)(uint32_t id);
    void (*set_master)(uint32_t q12);
    void (*set_engine)(uint32_t k, uint32_t e);
    void (*apply_preset)(uint32_t k, uint32_t p);
    void (*sound_load)(uint32_t k, uint32_t eng, uint32_t preset, const int16_t *p);  /* a saved sound */
    void (*note_on)(uint32_t k, uint32_t note, uint32_t vel);
    void (*note_off)(uint32_t k, uint32_t note);
    void (*drum_hit)(uint32_t k, uint32_t lane, uint32_t vel);
    void (*param_changed)(uint32_t k, uint32_t id);  /* after t->p[id] was written: lock bases, FM6 slot */
    void (*set_fill)(int on);
    const param_desc_t *(*tdesc)(uint32_t k, uint32_t id);
    const param_desc_t *(*ldesc)(uint32_t k, uint32_t id);
    int (*lset)(uint32_t k, uint32_t step, uint32_t id, int32_t v);
    int (*tempty)(uint32_t k);
    void (*sclear)(uint32_t k);
    int (*drum_g)(uint32_t dt, uint32_t which);            /* drum track dt's LEVEL 0, REV 1, DLY 2 */
    void (*drum_g_set)(uint32_t dt, uint32_t which, int v);
    void (*threads_start)(void);
    void (*chunk_begin)(void);                         /* around a run of renders: the worker cores spin */
    void (*chunk_end)(void);
    /* engines from other firmwares: part k's sound drawn again (need, then build outside the lock, commit inside) */
    int (*ext_need)(uint32_t k);
    void (*ext_build)(uint32_t k, void *scratch, int16_t *key);
    void (*ext_commit)(uint32_t k, const void *scratch, const int16_t *key);
    int (*user_slot)(uint32_t k, const uint8_t *img, uint32_t len);   /* a user sample slot USR1..4 (audio locked) */
    void (*punch)(int fx);                         /* PUNCH-IN FX: the mix through effect fx (0..26) while held, -1 none */
    int (*punch_cur)(void);
    const char *(*punch_name)(int fx);
    int (*slice_view)(uint32_t k, uint8_t *peaks, int np, uint16_t *starts, int *ns, uint32_t *playing);   /* SLICE / CHOP kit view: 1 + source */
    int (*chop_get)(uint32_t u, uint32_t *pos, int max, uint32_t *len);   /* user slot u's slices by hand */
    int (*chop_set)(uint32_t u, const uint32_t *pos, int n);
    int (*midi_out_pop)(uint32_t *pkt);              /* a USB MIDI packet SLOOP sent out (0: none left) */
    void (*set_midi)(uint32_t k, int ch, int local); /* track k: MIDI OUT channel 1..16 (0 OFF), its own sound on/off */
    void (*get_midi)(uint32_t k, int *ch, int *local);
} sb_api_t;
extern const sb_api_t sb_api_0, sb_api_1, sb_api_2, sb_api_3;
#endif
