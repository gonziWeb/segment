#include <stdio.h>
#include <math.h>
#include "../src/engine.c"
#include "../src/sb_api.h"
#include "../src/smp_load.h"
static const sb_api_t *e = &sb_api_0;
int main(void)
{
    static uint8_t img[4u << 20];
    char msg[64];
    int16_t b[CTL * 2];
    e->init();
    uint32_t len = smpl_build("/tmp/smp", "break170.wav", img, sizeof img, msg, sizeof msg);
    printf("load %u %d\n", len, e->user_slot(0, img, len));
    e->set_engine(0, ENGI_SLICE);
    for (int i = 0; i < 100; i++) e->render(b);
    e->tracks[0].p[P_E0] = 1;                    /* SRC USR1 */
    for (int div = 0; div <= 4; div++) {
        e->tracks[0].p[P_E1] = (int16_t)div;
        { static const char *const DN[5] = {"4", "8", "16", "32", "AUTO"}; printf("DIV %-4s:", DN[div]); }
        for (int nt = 60; nt < 76; nt++) {
            double sum = 0;
            e->note_on(0, (uint32_t)nt, 100);
            for (int i = 0; i < 44100 / 10 / CTL; i++) { e->render(b); for (int j = 0; j < CTL; j++) sum += (double)b[2 * j] * b[2 * j]; }
            e->note_off(0, (uint32_t)nt);
            for (int i = 0; i < 44100 / 5 / CTL; i++) e->render(b);
            printf(" %5.0f", sqrt(sum / 4410));
        }
        printf("\n");
    }
    return 0;
}
