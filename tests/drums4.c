/* each of the 4 drum tracks alone: it sounds, with its own kit (different kits, different sound) */
#include <stdio.h>
#include "../src/engine.c"
#include "../src/sb_api.h"
static double run(const sb_api_t *e, int only, int kit)
{
    e->init();
    for (int d = 0; d < NDRUMT; d++) {
        track_t *t = &e->tracks[NPART + d];
        t->p[P_E0] = (int16_t)kit;
        if (d == only) for (int s = 0; s < 16; s += 2) dstep_set(&t->dstep[s], (uint32_t)(s % 6), LV_NORM, 0);
    }
    e->play(1);
    int16_t b[CTL * 2];
    double sum = 0;
    for (int i = 0; i < 44100 * 2 / CTL; i++) { e->render(b); for (int j = 0; j < CTL * 2; j++) sum += (double)b[j] * b[j]; }
    e->play(0);
    return __builtin_sqrt(sum / (44100.0 * 4));
}
int main(void)
{
    const sb_api_t *e = &sb_api_0;
    for (int d = 0; d < NDRUMT; d++) printf("drum track %d: kit 5 rms %.0f, kit 9 rms %.0f\n", d + 1, run(e, d, 5), run(e, d, 9));
    printf("none: %.0f\n", run(e, -1, 5));
    return 0;
}
