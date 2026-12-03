/* SPDX-License-Identifier: GPL-3.0-only
 * SLOOPBOX - the SLOOP engine (isod89/sloop-fm1, after Felucca by Leo Kuroshita / Hügelton Instruments)
 * hosted on Linux. Same approach as firmware/host/preview.c: the firmware's DSP, voices, FX and
 * sequencer sources are included as they are; the FM-1 hardware is replaced by RAM. */
#include <stdint.h>
#include <string.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdlib.h>
#include <unistd.h>
/* the few non-static names of the firmware, renamed per instance (each compiled into its own object) */
#ifndef SB_TAG
#define SB_TAG host
#endif
#define SB_CAT2(a, b) a##_##b
#define SB_CAT(a, b) SB_CAT2(a, b)
#define felucca_memset SB_CAT(felucca_memset, SB_TAG)
#define felucca_memcpy SB_CAT(felucca_memcpy, SB_TAG)
#define felucca_memcmp SB_CAT(felucca_memcmp, SB_TAG)
#define bootguard SB_CAT(bootguard, SB_TAG)
#define memset felucca_memset
#define memcpy felucca_memcpy
#define memcmp felucca_memcmp
#include "libc.c"
#undef memset
#undef memcpy
#undef memcmp
#include "felucca_tables.h"
#define SMP_USER_SIZE (4u << 20)          /* SLOOPBOX: a user slot is 4 MB of RAM (~3 min of 44.1 kHz IMA ADPCM) */
static uint8_t user_flash[4][SMP_USER_SIZE];
#define SMP_USER_XIP(k) (user_flash[(k) & 3u])
static struct { volatile uint32_t notes, buttons; } fm1_in;
static void fm1_irq_off(void) {}
static void fm1_irq_on(void) {}
#include "core.h"
/* SLOOPBOX: MIDI OUT. Each track its channel (sbx_mch, 0 OFF) and its own sound on or off (sbx_local_off: a MIDI track);
 * what SLOOP sends out (usb.c midi_out_event: USB MIDI packets) goes into a ring the host empties to its MIDI ports */
static uint8_t sbx_mch[NTRK];
static uint32_t sbx_local_off;
static uint32_t sbx_mo_q[512];
static volatile uint32_t sbx_mo_w, sbx_mo_r;
static void sbx_mo_push(uint32_t pkt)
{
    if (sbx_mo_w - sbx_mo_r < 512u) { sbx_mo_q[sbx_mo_w % 512u] = pkt; __atomic_store_n(&sbx_mo_w, sbx_mo_w + 1u, __ATOMIC_RELEASE); }
}
#include "engines.c"
#include "drums.c"
#include "params.c"
#include "voice.c"
#include "slicer.c"
#include "cpu1.h"
static int cpu1_run(cpu1_job_t fn, uint32_t arg) { (void)fn; (void)arg; return 0; }
static int cpu1_wait(void) { return 0; }
/* SLOOPBOX: the render's units over the R36S's four cores (fx.c, sbx_job) */
#define SBX_NCORE 4
static int sbx_threads;
static uint32_t sbx_nuse = 1;                       /* cores in use: the CPU's (at most 4) or SLOOPBOX_CORES */
#define SBX_NUSE sbx_nuse
static uint32_t sbx_minv = 12;                     /* voices sounding before the other cores join in */
#define SBX_MINV sbx_minv
static int cpu1_on(void) { return sbx_threads; }
static int sbx_job(uint32_t w, uint32_t mask, uint32_t n);
static void sbx_wait(uint32_t w);
static uint32_t cpu1_ticks(void) { return 0; }
#include "fx.c"
static void fm1_delay_ms(uint32_t ms) { (void)ms; }
#include "usb.c"
#include "midi_uart.c"
#include "seq.c"

/* ---------------------------------------------------------------- API --- */
#define SB_FS FS
#define SB_CTL CTL

/* ui.c param_kept: what loading a sound leaves alone (the mix, the pattern parameters, the key) */
static int sb_param_kept(uint32_t i)
{
    return i == P_LEVEL || i == P_PAN || i == P_MUTE || (i >= P_SLEN && i <= P_SGATE) ||
           (i >= P_ROOT && i <= P_QUANT) || i == P_CHORD || i == P_TFLT || i == P_STRUM || i == P_VLEAD;
}

/* ui.c apply_preset_to, without the UI's bookkeeping */
static void sb_apply_preset(track_t *t, uint32_t pi)
{
    const engine_t *e = ENGINES[t->eng_req % NENGINES];
    uint32_t i;
    static const uint8_t FX_DEF[4] = {0, 24, 28, 36};
    if (is_drum(t) || !e->npresets) return;
    sound_change(t);
    panic_req |= 1u << trk_index(t);
    t->user = 0;
    pi %= e->npresets;
    t->preset = (uint8_t)pi;
    for (i = 0; i < P_E0; i++)
        if (!sb_param_kept(i)) t->p[i] = TP[i].def;
    const preset_t *pr = &e->presets[pi];
    for (i = 0; i < 8u; i++) t->p[P_E0 + i] = (int16_t)pr->e[i];
    t->p[P_ATK] = pr->env[0];
    t->p[P_DEC] = pr->env[1];
    t->p[P_SUS] = pr->env[2];
    t->p[P_REL] = pr->env[3];
    t->p[P_ED_FLT] = pr->fenv;
    t->p[P_ED_FX] = preset_trim(t->eng_req % NENGINES, pi);
    t->p[P_VOICE] = pr->mono ? V_LEGATO : V_POLY;
    for (i = 0; i < 4u; i++) {
        t->p[P_DIST + i] = (int16_t)(pr->fx[i] ? pr->fx[i] - 1 : FX_DEF[i]);
        t->p[P_AMODE + i] = (int16_t)(pr->arp[i] ? pr->arp[i] - 1 : TP[P_AMODE + i].def);
    }
    preset_extras(t->p, pr);
    fm6_track_loaded(t);
    sbx_mel_preset_chosen(t);                    /* (a Melodee engine: the preset's own values come back) */
}

/* ui.c set_engine_of: the engine's defaults and its first preset */
static void sb_set_engine(track_t *t, uint32_t ei)
{
    const engine_t *e = ENGINES[ei % NENGINES];
    if (is_drum(t)) return;
    locks_restore(t);
    sound_change(t);
    t->eng_req = (uint8_t)(ei % NENGINES);
    for (uint32_t i = 0; i < 8u; i++) t->p[P_E0 + i] = e->edit[i].def;
    sb_apply_preset(t, 0);
}

/* the parts' first sounds (ENGINE, PRESET): as ui.c TRK_DEF for the first three, then round again */
static const uint8_t SB_TRK_DEF[3][2] = {{0, 0}, {1, 0}, {4, 5}};

/* the worker cores: each sleeps on a semaphore until a job is handed over (only blocks with many voices: SBX_MINV),
 * and never spins: the R36S has four cores for the audio thread, the UI and these, and a spinning worker would
 * take the audio thread's core (the sound then breaks up into a buzz) */
static struct {
    pthread_t th;
    sem_t wake, done;
    uint32_t mask, n;
    int pending;                           /* a job handed over, not yet waited for */
} sbx_w[SBX_NCORE];
static void *sbx_worker(void *arg)
{
    uint32_t w = (uint32_t)(uintptr_t)arg;
    for (;;) {
        while (sem_wait(&sbx_w[w].wake) != 0) {}
        sbx_unit_job(w, sbx_w[w].mask, sbx_w[w].n);
        sem_post(&sbx_w[w].done);
    }
    return 0;
}
static int sbx_job(uint32_t w, uint32_t mask, uint32_t n)
{
    if (!sbx_threads || w >= sbx_nuse) return 0;
    sbx_w[w].mask = mask;
    sbx_w[w].n = n;
    sbx_w[w].pending = 1;
    sem_post(&sbx_w[w].wake);              /* (a full barrier: the worker sees mask, n and the block's state) */
    return 1;
}
static void sbx_wait(uint32_t w)
{
    if (!sbx_w[w].pending) return;
    while (sem_wait(&sbx_w[w].done) != 0) {}
    sbx_w[w].pending = 0;
}
static void sb_chunk_begin(void) {}
static void sb_chunk_end(void) {}
static void sb_threads_start(void)
{
    if (sbx_threads || getenv("SLOOPBOX_NOTHREADS")) return;
    long nc = 1;                           /* one core unless asked (sloopbox.cfg audio_cores): a hand-over per block
                                            * costs more than it brings at the R36S's loads */
    if (getenv("SLOOPBOX_CORES")) nc = atoi(getenv("SLOOPBOX_CORES"));
    if (getenv("SLOOPBOX_MINV")) sbx_minv = (uint32_t)atoi(getenv("SLOOPBOX_MINV"));
    if (nc < 2) return;
    sbx_nuse = (uint32_t)(nc > SBX_NCORE ? SBX_NCORE : nc);
    for (uint32_t w = 1; w < sbx_nuse; w++) {
        sem_init(&sbx_w[w].wake, 0, 0);
        sem_init(&sbx_w[w].done, 0, 0);
        if (pthread_create(&sbx_w[w].th, 0, sbx_worker, (void *)(uintptr_t)w)) { sbx_nuse = w; break; }
    }
    sbx_threads = sbx_nuse > 1;
}

/* each drum track's LEVEL, REV, DLY (drums.c drg) */
static int sb_drum_g(uint32_t dt, uint32_t which) { return drg[dt % NDRUMT][which % 3]; }
static void sb_drum_g_set(uint32_t dt, uint32_t which, int v) { drg[dt % NDRUMT][which % 3] = (int16_t)v; }

static void sb_init(void)
{
    uint32_t i, k;
    sbx_mel_init();                              /* (Melodee's and the Juno's preset names, before any UI) */
    memset(user_flash, 0xFF, sizeof user_flash);
    for (i = 0; i < G_COUNT; i++) song.g[i] = GP[i].def;
    song.g[G_SYNC] = 0;
    song.g[G_MIDI] = 0;
    song.master_q12 = 3072;
    fm6_init();
    dsu_defaults();
    for (k = 0; k < NTRK; k++) {
        track_t *t = &trk[k];
        for (i = 0; i < P_COUNT; i++) t->p[i] = TP[i].def;
        if (k < NPART) {
            sb_set_engine(t, SB_TRK_DEF[k % 3][0]);
            sb_apply_preset(t, SB_TRK_DEF[k % 3][1]);
            t->engine = t->eng_req;
        } else {
            t->p[P_E0] = DRUM_DEFAULT_KIT;
            drg[k - NPART][0] = GP[G_DRLVL].def;
            drg[k - NPART][1] = GP[G_DRREV].def;
            drg[k - NPART][2] = GP[G_DRDLY].def;
        }
        steps_clear(t);
    }
    dk_cur = 0;
    cpu1_units = (int32_t)U_ALL;                     /* every unit that may leave core 0 does (fx.c) */
    song.sel = 0;
}

/* one CTL block, interleaved stereo int16 */
/* a user sample slot (USR1..4) from an image (header + zones + IMA ADPCM at +512, eng_sample.c); len 0 empties it */
static int sb_user_slot(uint32_t k, const uint8_t *img, uint32_t len)
{
    if (k >= SMP_USER_SLOTS || len > SMP_USER_SIZE) return 0;
    usr_nz[k] = 0;                              /* (no new voice takes it; the caller holds the audio lock) */
    for (uint32_t t = 0; t < NPART; t++)
        for (uint32_t v = 0; v < NVOICE; v++) trk[t].v[v].active = 0;   /* (a voice reading the old data stops) */
    felucca_memset(user_flash[k], 0xFF, 512);
    if (len) memcpy(user_flash[k], img, len);
    smp_user_scan(k);
    return usr_nz[k] != 0 || !len;
}
/* SLICE seen from the host (the CHOP view): the material's outline (np peaks 0..255), the slice starts (0..1023 of
 * its length), how many, which are playing (bits); 0 when track k is not on SLICE or has no material */
static int sb_slice_view(uint32_t k, uint8_t *peaks, int np, uint16_t *starts, int *ns, uint32_t *playing)
{
    static uint8_t pk[4][512];
    static uint32_t pk_gen[4] = {~0u, ~0u, ~0u, ~0u};
    if (k >= NTRK || np > 512) return 0;
    track_t *t = &trk[k];
    uint32_t src, div;
    if (k >= NPART) {                            /* a drum track on a CHOP kit: its slot, its slices */
        if ((uint32_t)t->p[P_E0] < DRUM_CHOP || (uint32_t)t->p[P_E0] >= DRUM_MEL) return 0;
        src = (uint32_t)t->p[P_E0] - DRUM_CHOP + 1u;
        div = SLC_DIV_AUTO;
    } else {
        if (ENGINES[t->eng_req % NENGINES] != &ENG_SLICE) return 0;
        src = (uint32_t)t->p[P_E0] % 4u;
        div = (uint32_t)t->p[P_E1] % 5u;
    }
    const slc_src_t *s = slc_get(src);
    if (!s || !s->len) return 0;
    uint32_t gen = src ? smp_user_gen : 1u;
    if (pk_gen[src] != gen) {                    /* the outline: decoded once per new material */
        slc_dec_t d;
        uint32_t m[512] = {0};
        slc_dec_at(&d, 0, s->grid[0]);
        for (uint32_t i = 0; i < s->len; i++) {
            int32_t x = slc_dec_next(s, &d);
            uint32_t b = (uint32_t)((uint64_t)i * 512u / s->len), a = (uint32_t)(x < 0 ? -x : x);
            if (a > m[b]) m[b] = a;
        }
        uint32_t top = 1;
        for (int i = 0; i < 512; i++) top = m[i] > top ? m[i] : top;
        for (int i = 0; i < 512; i++) pk[src][i] = (uint8_t)(m[i] * 255u / top);
        pk_gen[src] = gen;
    }
    for (int i = 0; i < np; i++) {
        uint8_t mx = 0;
        for (int j = i * 512 / np; j < (i + 1) * 512 / np; j++) mx = pk[src][j] > mx ? pk[src][j] : mx;
        peaks[i] = mx;
    }
    uint32_t n = slc_count(s, div), a, b, st;
    if (n > 32u) n = 32u;
    for (uint32_t j = 0; j < n; j++) { slc_bounds(s, div, j, &a, &b, &st); starts[j] = (uint16_t)((uint64_t)a * 1024u / s->len); }
    *ns = (int)n;
    *playing = 0;
    if (k >= NPART) {
        for (uint32_t v = 0; v < NDRUM; v++)
            if (drums_a[k - NPART].v[v].active && drums_a[k - NPART].synth[v] == 3u)
                *playing |= 1u << (lane_of_note(drums_a[k - NPART].v[v].note) & 31u);
    } else
        for (uint32_t v = 0; v < NVOICE; v++)
            if (t->v[v].active) *playing |= 1u << (((uint32_t)t->v[v].s[4] >> 8) & 31u);
    return (int)src + 1;                         /* (1 + the source: 1 BREAK, 2..4 USR1..3) */
}
/* the slices of user slot u (0..2) by hand: their starts (samples, sorted); n 0 = back to the onsets found.
 * Every start gets its decoder state (decoded from the grid point before it). Audio locked */
static int sb_chop_get(uint32_t u, uint32_t *pos, int max, uint32_t *len)
{
    if (u >= 3u || !usr_nz[u] || !slc_usr[u].len) return 0;
    const slc_src_t *s = &slc_usr[u];
    int n = (int)s->nauto < max ? (int)s->nauto : max;
    for (int i = 0; i < n; i++) pos[i] = s->apos[i];
    *len = s->len;
    return n;
}
static int sb_chop_set(uint32_t u, const uint32_t *pos, int n)
{
    if (u >= 3u || !usr_nz[u] || !slc_usr[u].len) return 0;
    slc_src_t *s = &slc_usr[u];
    if (n <= 0) { uint32_t len = s->len; s->len = 0; slc_scan(s, len); s->len = len; return (int)s->nauto; }
    uint32_t p[SLC_AUTO], m = 0;
    for (int i = 0; i < n && m < SLC_AUTO; i++) {
        uint32_t x = pos[i] < s->len - 16u ? pos[i] : s->len - 16u;
        if (!m || x > p[m - 1] + 64u) p[m++] = x;    /* (sorted, 1.5 ms apart at least) */
    }
    for (uint32_t i = 0; i < m; i++) {
        uint32_t g = (uint32_t)(((uint64_t)p[i] << SLC_GRID_LOG2) / s->len);
        while (g && slc_gpos(s, g) > p[i]) g--;
        slc_dec_t d;
        slc_dec_at(&d, slc_gpos(s, g), s->grid[g]);
        while (d.pos < p[i]) slc_dec_next(s, &d);
        s->apos[i] = p[i];
        s->ast[i] = slc_dec_st(&d);
    }
    s->nauto = m;
    return (int)m;
}
/* PUNCH-IN FX (punch.c): the whole mix through effect fx while it is held; -1 lets go */
static void sb_punch(int fx) { punch.req = (int8_t)(fx >= 0 && fx < (int)PUNCH_NFX ? fx : -1); punch.keybit = 0; }
static int sb_punch_cur(void) { return punch.req; }
static const char *sb_punch_name(int fx) { return fx >= 0 && fx < (int)PUNCH_NFX ? PUNCH_NAME[fx] : ""; }
static int sb_midi_out_pop(uint32_t *pkt)
{
    if (__atomic_load_n(&sbx_mo_w, __ATOMIC_ACQUIRE) == sbx_mo_r) return 0;
    *pkt = sbx_mo_q[sbx_mo_r % 512u];
    sbx_mo_r++;
    return 1;
}
static void sb_set_midi(uint32_t k, int ch, int local)   /* track k's MIDI OUT channel (0 OFF) and its own sound */
{
    if (k >= NTRK) return;
    if ((int)sbx_mch[k] != ch) { seq_out_track_off(&trk[k]); sbx_mch[k] = (uint8_t)(ch >= 0 && ch <= 16 ? ch : 0); }
    if (local) sbx_local_off &= ~(1u << k);
    else { sbx_local_off |= 1u << k; panic_req |= 1u << k; }
}
static void sb_get_midi(uint32_t k, int *ch, int *local) { *ch = k < NTRK ? sbx_mch[k] : 0; *local = k < NTRK ? !(sbx_local_off >> k & 1u) : 1; }
static void sb_render(int16_t *out)
{
    static int32_t block[CTL * 2];
    fm6_poll();
    mix_block(block, CTL);
    for (uint32_t i = 0; i < CTL * 2; i++) out[i] = (int16_t)clamp(block[i], -32768, 32767);
}

static void sb_play(int on) { transport_req = on ? 1 : 2; }

static void sb_panic(void)
{
    transport_req = 2;
    panic_req = (1u << NTRK) - 1u;
    for (uint32_t k = 0; k < NPART; k++) {
        trk[k].nheld = trk[k].arp_phys = trk[k].latched = 0;
        trk[k].arp_note = 0;
    }
}

/* the step of track k playing now, -1 = none */
static int sb_position(uint32_t k)
{
    if (k >= NTRK || !song.playing || trk[k].seq_abs == SEQ_NONE) return -1;
    return trk[k].seq_idx;
}
