/* every kind of every engine from the other firmwares, through SLOOP: a note held 1.2 s then let go; its level,
 * that it ends, and the time it takes (the engine table's names and presets too) */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "../src/engine.c"
#include "../src/sb_api.h"
int main(int argc, char **argv)
{
    const sb_api_t *e = &sb_api_0;
    static uint8_t scratch[TN_DESIGN_BYTES] __attribute__((aligned(16)));
    int only = argc > 1 ? atoi(argv[1]) : -1, quiet = 0, total = 0;
    e->init();
    for (int x = 0; x < EXT_N; x++) {
        if (only >= 0 && x != only) continue;
        uint32_t eng = ENGI_EXT0 + x;
        e->set_engine(0, eng);
        const engine_t *en = ENGINES[eng];
        double tdesign = 0, trender = 0, minr = 1e9, maxr = 0;
        for (int p = 0; p < en->npresets; p++) {
            e->apply_preset(0, (uint32_t)p);
            int16_t key[4];
            clock_t c0 = clock();
            e->ext_build(0, scratch, key);
            e->ext_commit(0, scratch, key);
            tdesign += (double)(clock() - c0) / CLOCKS_PER_SEC;
            int16_t b[CTL * 2];
            for (int i = 0; i < 300; i++) e->render(b);
            e->note_on(0, 48, 100);
            double sum = 0;
            c0 = clock();
            for (int i = 0; i < 44100 * 12 / 10 / CTL; i++) { e->render(b); for (int j = 0; j < CTL * 2; j++) sum += (double)b[j] * b[j]; }
            e->note_off(0, 48);
            for (int i = 0; i < 44100 * 6 / CTL; i++) e->render(b);
            trender += (double)(clock() - c0) / CLOCKS_PER_SEC;
            double rms = __builtin_sqrt(sum / (44100 * 1.2 * 2));
            int still = 0;
            for (int v = 0; v < NVOICE; v++) still += trk[0].v[v].active;
            total++;
            if (rms < 100) quiet++;
            if (rms < minr) minr = rms;
            if (rms > maxr) maxr = rms;
            if (rms < 100 || still) printf("  %s / %s: rms %.0f%s\n", en->name, en->presets[p].name, rms, still ? " (still sounding 6 s after)" : "");
        }
        printf("%-9s %2u kinds: rms %5.0f .. %5.0f, design %.1f ms each, render %.2f%% of realtime\n", en->name, en->npresets, minr,
               maxr, tdesign * 1000 / en->npresets, trender * 100 / (en->npresets * 7.2));
    }
    printf("%d sounds, %d quiet\n", total, quiet);
    return 0;
}
