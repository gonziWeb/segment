/* step chance and A:B: a kick on every step of D1; 1:2 sounds on odd passes only; 50% about half the steps */
#include <stdio.h>
#include "../src/engine.c"
#include "../src/sb_api.h"
static void run(const sb_api_t *e, int tcond, int prob, const char *what)
{
    e->init();
    e->set_g(G_BPM, 120);
    track_t *t = &e->tracks[NPART];
    for (int s = 0; s < 16; s++) { dstep_set(&t->dstep[s], 0, LV_NORM, 0); t->tcond[s] = (uint8_t)tcond; t->prob[s] = (uint8_t)prob; }
    e->play(1);
    int16_t b[CTL * 2];
    int per_bar = 44100 * 2 / CTL;                       /* a 16-step bar at 120 BPM: 2 s */
    printf("%-8s", what);
    for (int bar = 0; bar < 4; bar++) {
        double sum = 0;
        for (int i = 0; i < per_bar; i++) { e->render(b); for (int j = 0; j < CTL * 2; j++) sum += (double)b[j] * b[j]; }
        printf("  bar %d rms %5.0f", bar + 1, __builtin_sqrt(sum / (per_bar * CTL * 2.0)));
    }
    printf("\n");
}
int main(void)
{
    const sb_api_t *e = &sb_api_0;
    run(e, 0, 0, "always");
    run(e, 0x12, 0, "1:2");
    run(e, 0x22, 0, "2:2");
    run(e, 0, 50, "50%");
    run(e, 0, 10, "10%");
    return 0;
}
