/* The worst case: 12 synth tracks playing 4-note chords on every 8th, 4 drum tracks busy, AMB-1 on. */
#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include "../src/engine.c"
#include "../src/sb_api.h"
#include "../src/amb_bridge.h"
int main(int argc, char **argv)
{
    const sb_api_t *in[4] = {&sb_api_0, &sb_api_1, &sb_api_2, &sb_api_3};
    int eng = argc > 1 ? atoi(argv[1]) : -1;          /* an engine for all synth tracks, -1 the defaults */
    for (int i = 0; i < 4; i++) {
        in[i]->init();
        in[i]->set_g(G_BPM, 128);
        for (int k = 0; k < 3; k++) {
            if (eng >= 0) in[i]->set_engine(k, (uint32_t)eng);
            track_t *t = &in[i]->tracks[k];
            t->p[P_VOICE] = V_POLY;
            for (int s = 0; s < 16; s += 2) {
                step_t *st = &t->step[s];
                st->time = ST_NOTE; st->n = 4; st->vel = 100;
                for (int j = 0; j < 4; j++) st->note[j] = (uint8_t)(48 + k * 5 + j * 4 + (s % 4));
            }
        }
        for (int s = 0; s < 16; s++)
            for (int l = 0; l < 6; l++) if ((s + l) % 3 == 0) dstep_set(&in[i]->tracks[3].dstep[s], (uint32_t)l, LV_NORM, 0);
    }
    ab_init();
    for (int i = 0; i < 4; i++) in[i]->play(1);
    ab_play(1);
    int16_t buf[CTL * 2];
    int secs = 10;
    clock_t c0 = clock();
    double sum = 0;
    for (int b = 0; b < 44100 * secs / CTL; b++) {
        for (int i = 0; i < 4; i++) { in[i]->render(buf); for (int j = 0; j < CTL * 2; j++) sum += (double)buf[j] * buf[j]; }
        int16_t ab[CTL * 2] = {0};
        ab_render_add(ab, CTL, 100, 0);
    }
    double el = (double)(clock() - c0) / CLOCKS_PER_SEC;
    printf("engine %d: %d s in %.2f s = %.1fx realtime (%.1f%% of this core), rms %.0f\n", eng, secs, el, secs / el, el * 100 / secs,
           __builtin_sqrt(sum / (44100.0 * secs * 8)));
    return 0;
}
