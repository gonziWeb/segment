/* The single engine, worst case: 12 synth parts on 4-note chords, 4 drum tracks busy (each its own kit), AMB-1.
 * Prints the speed and a hash of the output (the same with or without the worker cores). */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "../src/engine.c"
#include "../src/sb_api.h"
#include "../src/amb_bridge.h"
int main(int argc, char **argv)
{
    const sb_api_t *e = &sb_api_0;
    int eng = argc > 1 ? atoi(argv[1]) : -1, secs = 10;
    if (!getenv("SLOOPBOX_NOTHREADS")) e->threads_start();
    e->init();
    e->set_g(G_BPM, 128);
    for (int k = 0; k < NPART; k++) {
        if (eng >= 0) e->set_engine((uint32_t)k, (uint32_t)eng);
        track_t *t = &e->tracks[k];
        t->p[P_VOICE] = V_POLY;
        for (int s = 0; s < 16; s += 2) {
            step_t *st = &t->step[s];
            st->time = ST_NOTE; st->n = 4; st->vel = 100;
            for (int j = 0; j < 4; j++) st->note[j] = (uint8_t)(40 + (k % 6) * 5 + j * 4 + (s % 4));
        }
    }
    for (int d = 0; d < NDRUMT; d++) {
        track_t *t = &e->tracks[NPART + d];
        t->p[P_E0] = (int16_t)(d * 3);
        for (int s = 0; s < 16; s++)
            for (int l = 0; l < 6; l++) if ((s + l + d) % 3 == 0) dstep_set(&t->dstep[s], (uint32_t)l, LV_NORM, 0);
    }
    ab_init();
    e->play(1);
    ab_play(1);
    int16_t buf[CTL * 2];
    uint32_t h = 2166136261u;
    double sum = 0, dsum[NDRUMT] = {0};
    clock_t c0 = clock();
    struct timespec w0, w1;
    clock_gettime(CLOCK_MONOTONIC, &w0);
    for (int b = 0; b < 44100 * secs / CTL; b++) {
        if (b % 16 == 0) e->chunk_begin();
        e->render(buf);
        if (b % 16 == 15) e->chunk_end();
        for (int j = 0; j < CTL * 2; j++) { h = (h ^ (uint16_t)buf[j]) * 16777619u; sum += (double)buf[j] * buf[j]; }
        int16_t ab[CTL * 2] = {0};
        ab_render_add(ab, CTL, 100, 0);
    }
    clock_gettime(CLOCK_MONOTONIC, &w1);
    double wall = (w1.tv_sec - w0.tv_sec) + (w1.tv_nsec - w0.tv_nsec) / 1e9;
    (void)c0; (void)dsum;
    printf("engine %d threads %d: %d s in %.2f s wall = %.1fx realtime, rms %.0f, hash %08x, voices busy %u\n", eng,
           !getenv("SLOOPBOX_NOTHREADS"), secs, wall, secs / wall, __builtin_sqrt(sum / (44100.0 * secs * 2)), h, voices_busy());
    return 0;
}
