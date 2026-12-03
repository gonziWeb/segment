/* 4 SLOOP instances + AMB-1, mixed: they stay in step and AMB-1 sounds */
#include <stdio.h>
#include <time.h>
#include "../src/engine.c"
#include "../src/sb_api.h"
#include "../src/amb_bridge.h"
int main(void)
{
    const sb_api_t *in[4] = {&sb_api_0, &sb_api_1, &sb_api_2, &sb_api_3};
    for (int i = 0; i < 4; i++) { in[i]->init(); in[i]->set_g(G_BPM, 110); }
    ab_init();
    ab_set(ab_param_id(AB_TEMPO), 110);
    for (int i = 0; i < 4; i++) {           /* instance i: a kick on step i*4 */
        dstep_set(&in[i]->tracks[3].dstep[i * 4], 0, LV_NORM, 0);
        step_t *s = &in[i]->tracks[0].step[i * 4 + 2];
        s->time = ST_NOTE; s->n = 1; s->note[0] = (uint8_t)(48 + i * 7); s->vel = 100;
    }
    for (int i = 0; i < 4; i++) in[i]->play(1);
    ab_play(1);
    int16_t buf[CTL * 2], mix[CTL * 2];
    double sum[5] = {0}; long n = 0; int desync = 0;
    clock_t c0 = clock();
    for (int b = 0; b < 44100 * 10 / CTL; b++) {
        memset(mix, 0, sizeof mix);
        for (int i = 0; i < 4; i++) {
            in[i]->render(buf);
            for (int j = 0; j < CTL * 2; j++) { sum[i] += (double)buf[j] * buf[j]; mix[j] += buf[j] / 4; }
        }
        int16_t ab[CTL * 2] = {0};
        ab_render_add(ab, CTL, 100, 0);
        for (int j = 0; j < CTL * 2; j++) sum[4] += (double)ab[j] * ab[j];
        uint32_t b0, p0, bi, pi;
        in[0]->clock(&b0, &p0);
        for (int i = 1; i < 4; i++) { in[i]->clock(&bi, &pi); if (bi != b0 || pi != p0) desync++; }
        n += CTL * 2;
    }
    double el = (double)(clock() - c0) / CLOCKS_PER_SEC;
    for (int i = 0; i < 5; i++) printf("%s %d rms %.0f\n", i < 4 ? "inst" : "amb ", i, __builtin_sqrt(sum[i] / n));
    char cn[16];
    printf("desync blocks %d, 10 s in %.2f s (%.0fx), amb chord %s\n", desync, el, 10 / el, ab_chord_name(cn));
    return 0;
}
