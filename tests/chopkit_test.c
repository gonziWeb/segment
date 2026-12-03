/* the CHOP drum kits (a lane per slice), slices by hand, and a kit folder on a drum track */
#include <stdio.h>
#include <math.h>
#include "../src/engine.c"
#include "../src/sb_api.h"
#include "../src/smp_load.h"
static const sb_api_t *e = &sb_api_0;
static double hit(int lane)
{
    int16_t b[CTL * 2];
    double s = 0;
    e->drum_hit(NPART, (uint32_t)lane, 110);
    for (int i = 0; i < 44100 / 8 / CTL; i++) { e->render(b); for (int j = 0; j < CTL; j++) s += (double)b[2 * j] * b[2 * j]; }
    for (int i = 0; i < 44100 / 4 / CTL; i++) e->render(b);
    return sqrt(s / (44100 / 8));
}
int main(void)
{
    static uint8_t img[4u << 20];
    char msg[64];
    e->init();
    uint32_t len = smpl_build("/tmp/smp", "break170.wav", img, sizeof img, msg, sizeof msg);
    e->user_slot(0, img, len);
    len = smpl_build("/tmp/smp", "kit/", img, sizeof img, msg, sizeof msg);
    e->user_slot(1, img, len);
    e->tracks[NPART].p[P_E0] = (int16_t)DRUM_KITS - 3;      /* CHOP U1 */
    printf("808 ref lane0 %.0f\n", (e->tracks[NPART].p[P_E0] = 5, hit(0)));
    e->tracks[NPART].p[P_E0] = (int16_t)(DRUM_KITS - 3);
    printf("CHOP U1 (found):");
    for (int l = 0; l < 11; l++) printf(" %.0f", hit(l));
    printf("\n");
    uint32_t pos[32], L = 0;
    int n = e->chop_get(0, pos, 32, &L);
    printf("found %d slices, len %u, starts:", n, L);
    for (int i = 0; i < n; i++) printf(" %u", pos[i]);
    printf("\n");
    uint32_t mine[4] = {0, L / 4, L / 2, 3 * L / 4};
    printf("set by hand: %d\n", e->chop_set(0, mine, 4));
    printf("CHOP U1 (by hand):");
    for (int l = 0; l < 6; l++) printf(" %.0f", hit(l));
    printf("\n");
    printf("back to found: %d\n", e->chop_set(0, 0, 0));
    e->tracks[NPART].p[P_E0] = (int16_t)(DRUM_USR + 1);     /* USR2: the kit folder */
    printf("USR2 kit folder:");
    for (int l = 0; l < 5; l++) printf(" %.0f", hit(l));
    printf("\n");
    return 0;
}
