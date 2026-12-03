/* ANIMAL (JIANT), CHOIR (GR!MM): every preset a note; the Hortator kits (H.ANALOG .. H.MODERN): every lane a hit */
#include <stdio.h>
#include "../src/engine.c"
#include "../src/sb_api.h"
static double note(const sb_api_t *e, int secs10)
{
    int16_t b[CTL * 2];
    double sum = 0;
    for (int i = 0; i < 200; i++) e->render(b);
    e->note_on(0, 55, 100);
    for (int i = 0; i < 44100 * secs10 / 10 / CTL; i++) { e->render(b); for (int j = 0; j < CTL * 2; j++) sum += (double)b[j] * b[j]; }
    e->note_off(0, 55);
    for (int i = 0; i < 44100 * 3 / CTL; i++) e->render(b);
    return __builtin_sqrt(sum / (44100.0 * secs10 / 10 * 2));
}
int main(void)
{
    const sb_api_t *e = &sb_api_0;
    e->init();
    for (uint32_t eng = ENGI_EXT0 + EXT_N; eng < NENGINES; eng++) {
        e->set_engine(0, eng);
        const engine_t *en = ENGINES[eng];
        printf("%s:", en->name);
        for (int p = 0; p < en->npresets; p++) { e->apply_preset(0, (uint32_t)p); printf(" %s %.0f,", en->presets[p].name, note(e, 15)); }
        printf("\n");
    }
    printf("reference ANALOG 808 BOOM: %.0f, VOICE: ", (e->set_engine(0, 0), note(e, 15)));
    e->set_engine(0, 5);
    printf("%.0f\n", note(e, 15));
    for (int kit = DRUM_SAMPLED; kit < (int)DRUM_KITS; kit++) {
        if (kit != DRUM_SAMPLED && kit < (int)DRUM_HZ) continue;
        e->tracks[NPART].p[P_E0] = (int16_t)kit;
        printf("%-9s", DRUM_KIT_NAMES[kit]);
        for (int l = 0; l < DRUM_LANES; l++) {
            int16_t b[CTL * 2];
            double sum = 0;
            e->drum_hit(NPART, (uint32_t)l, 100);
            for (int i = 0; i < 44100 / 2 / CTL; i++) { e->render(b); for (int j = 0; j < CTL * 2; j++) sum += (double)b[j] * b[j]; }
            printf(" %s %.0f", LANE_SHORT[l], __builtin_sqrt(sum / 44100.0));
        }
        printf("\n");
    }
    return 0;
}
