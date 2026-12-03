/* SPDX-License-Identifier: MPL-2.0
 * SLOOPBOX: AMB-1's generative ambient engine (third_party/amb1/amb.c, Charles Vestal, MPL-2.0) as a track.
 * A bridge with plain types only, so the host (whose SLOOP names clash with amb.h's) never sees amb.h. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "amb.h"
#include "amb_bridge.h"

void en_midi_out(uint32_t st, uint32_t d1, uint32_t d2) { (void)st; (void)d1; (void)d2; }

static int16_t par[P_NPARAMS];
/* AMB-1 queues its commands (64) for the render to drain: a whole piece is more than that, so drain now and then
 * (a render of no frames). The host calls all of this with the audio locked, or before the audio runs. */
static int pend;
static void sent(void)
{
    static int32_t none[2];
    if (++pend >= 40) { en_render(none, 0, 0); pend = 0; }
}
static uint16_t pool_rel;                 /* the pool relative to the root (bit 0: the root) */
static int piece;

int ab_nparams(void) { return P_NPARAMS; }
const char *ab_param_name(int i) { return en_param_info(i)->name; }
int ab_param_lo(int i) { return en_param_info(i)->lo; }
int ab_param_hi(int i) { return en_param_info(i)->hi; }
int ab_get(int i) { return (i >= 0 && i < P_NPARAMS) ? par[i] : 0; }
void ab_text(int i, int v, char *buf) { en_param_text(i, v, buf); }
void ab_set(int i, int v)
{
    if (i < 0 || i >= P_NPARAMS) return;
    const en_param_t *d = en_param_info(i);
    if (v < d->lo) v = d->lo;
    if (v > d->hi) v = d->hi;
    par[i] = (int16_t)v;
    en_set(i, v);
    sent();
}
int ab_param_id(int which)
{
    switch (which) {
    case AB_TEMPO: return P_TEMPO;
    case AB_ROOT: return P_ROOT;
    case AB_MODE: return P_MODE;
    case AB_MIDI: return P_MIDI;
    case AB_TUNE: return P_TUNE;
    default: return -1;
    }
}
int ab_npieces(void) { return EN_NPIECES; }
const char *ab_piece_name(int i) { return en_piece_name(i); }
int ab_piece_cur(void) { return piece; }
void ab_piece(int i)
{
    int16_t p[P_NPARAMS];
    uint16_t pool;
    int tempo = par[P_TEMPO];
    piece = ((i % EN_NPIECES) + EN_NPIECES) % EN_NPIECES;
    en_piece(piece, p, &pool);
    for (int k = 0; k < P_NPARAMS; k++)
        if (k != P_MIDI && k != P_TUNE) ab_set(k, p[k]);
    ab_set(P_MIDI, 0);
    if (tempo) ab_set(P_TEMPO, tempo);
    ab_pool(pool);
    en_regrow();
    sent();
}
int ab_nmodes(void) { return EN_NMODES; }
const char *ab_mode_name(int m) { return EN_MODE_NAME[((m % EN_NMODES) + EN_NMODES) % EN_NMODES]; }
uint32_t ab_mode_pool(int m) { return EN_MODE_POOL[((m % EN_NMODES) + EN_NMODES) % EN_NMODES]; }
const char *ab_note_name(int pc) { return EN_NOTE_NAME[((pc % 12) + 12) % 12]; }
void ab_pool(uint32_t pool) { pool_rel = (uint16_t)(pool | 1u); en_pool(pool_rel); sent(); }
uint32_t ab_pool_get(void) { return pool_rel; }

void ab_init(void)
{
    en_init();
    for (int i = 0; i < P_NPARAMS; i++) par[i] = en_param_info(i)->def;
    ab_piece(0);
}
void ab_play(int on) { en_play(on); sent(); }
void ab_next(void) { en_next(); sent(); }
void ab_freeze(int on) { en_freeze(on); sent(); }
void ab_regrow(void) { en_regrow(); sent(); }
void ab_panic(void) { en_panic(); sent(); }
void ab_clock(int msg)
{
    static const int M[4] = {EN_CLK_TICK, EN_CLK_START, EN_CLK_CONTINUE, EN_CLK_STOP};
    en_clock(M[msg & 3]);
    sent();
}
void ab_seed(uint32_t s) { en_seed(s); }

/* n frames, int16 stereo, added to out: level 0..127, pan -64..63 */
void ab_render_add(int16_t *out, uint32_t n, int level, int pan)
{
    static int32_t buf[2 * 512];
    while (n) {
        uint32_t m = n > 512 ? 512 : n;
        en_render(buf, m, 4096);
        pend = 0;
        int gl = level * (64 - (pan > 0 ? pan : 0)), gr = level * (64 + (pan < 0 ? pan : 0));   /* /8192 */
        for (uint32_t i = 0; i < m; i++) {
            int32_t l = out[2 * i] + (int32_t)(((int64_t)buf[2 * i] * gl) >> 21);
            int32_t r = out[2 * i + 1] + (int32_t)(((int64_t)buf[2 * i + 1] * gr) >> 21);
            out[2 * i] = (int16_t)(l > 32767 ? 32767 : l < -32768 ? -32768 : l);
            out[2 * i + 1] = (int16_t)(r > 32767 ? 32767 : r < -32768 ? -32768 : r);
        }
        out += 2 * m;
        n -= m;
    }
}

/* for the screen */
int ab_playing(void) { return en_playing; }
int ab_frozen(void) { return en_frozen; }
const char *ab_chord_name(char *buf)
{
    int pcs[4], n = en_chord_n > 4 ? 4 : en_chord_n;
    for (int i = 0; i < n; i++) pcs[i] = en_chord[i] % 12;
    if (!n) { strcpy(buf, "-"); return buf; }
    return en_chord_name(pcs, n, buf);
}
float ab_drift(void) { return en_drift; }
float ab_arc(void) { return en_arc; }
int ab_nloops(void) { return EN_NLOOP; }
int ab_loop_len(int l) { return EN_LOOP_LEN[l]; }
int ab_loop_pos(int l) { return en_loop_pos[l]; }
int ab_loop_note(int l, int s) { return en_loop_note[l][s]; }
float ab_loop_glow(int l) { return en_loop_glow[l]; }
int ab_ndrums(void) { return EN_NDRUM; }
int ab_drum_n(int d) { return EN_DRUM_N[d]; }
int ab_drum_pos(int d) { return en_drum_pos[d]; }
uint32_t ab_drum_pat(int d) { return en_drum_pat[d]; }
float ab_drum_glow(int d) { return en_drum_glow[d]; }
int ab_pad_note(int v) { return en_pad_note[v]; }
float ab_pad_amp(int v) { return en_pad_amp[v]; }
float ab_pad_level(void) { return en_pad_level; }
float ab_bass_level(void) { return en_bass_level; }
