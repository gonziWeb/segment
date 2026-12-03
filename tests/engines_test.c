/* every engine and preset of track 1: a note, 0.4 s, its level */
#include <stdio.h>
#include "../src/engine.c"
int main(void)
{
    sb_init();
    int total = 0, silent = 0;
    for (uint32_t e = 0; e < NENGINES; e++) {
        const engine_t *en = ENGINES[e];
        sb_set_engine(&trk[0], e);
        int16_t buf[CTL * 2];
        for (uint32_t p = 0; p < en->npresets; p++) {
            sb_apply_preset(&trk[0], p);
            for (int i = 0; i < 200; i++) sb_render(buf);          /* the switch fades */
            input_on(&trk[0], 48, 100);
            double sum = 0; int n = 0;
            for (int i = 0; i < FS * 4 / 10 / CTL; i++) { sb_render(buf); for (int j = 0; j < CTL * 2; j++) sum += (double)buf[j] * buf[j]; n += CTL * 2; }
            input_off(&trk[0], 48);
            for (int i = 0; i < 400; i++) sb_render(buf);
            int rms = (int)__builtin_sqrt(sum / n);
            total++;
            if (rms < 30) { silent++; printf("quiet: %s / %s rms %d\n", en->name, en->presets[p].name, rms); }
        }
        printf("%-8s %2u presets ok\n", N_ENGNAME[e], en->npresets);
    }
    printf("%d presets, %d quiet\n", total, silent);
    return 0;
}
