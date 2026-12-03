/* user samples: smp_load.c images into USR1..4, played by SAMPLE (pitch checked) and SLICE */
#include <stdio.h>
#include <math.h>
#include "../src/engine.c"
#include "../src/sb_api.h"
#include "../src/smp_load.h"
static const sb_api_t *e = &sb_api_0;
static double play(int note, int ms, double *freq)
{
    int16_t b[CTL * 2];
    static int16_t rec[44100 * 2];
    int n = 0;
    double sum = 0;
    e->note_on(0, (uint32_t)note, 100);
    for (int i = 0; i < 44100 * ms / 1000 / CTL; i++) {
        e->render(b);
        for (int j = 0; j < CTL; j++) { sum += (double)b[2 * j] * b[2 * j]; if (n < 44100) rec[n++] = b[2 * j]; }
    }
    e->note_off(0, (uint32_t)note);
    for (int i = 0; i < 44100 / 2 / CTL; i++) e->render(b);
    int zc = 0;                                  /* frequency from zero crossings over the first 0.3 s */
    for (int i = 1; i < 13230 && i < n; i++) if ((rec[i - 1] < 0) != (rec[i] < 0)) zc++;
    if (freq) *freq = zc / 2.0 / 0.3;
    return sqrt(sum / (44100.0 * ms / 1000));
}
int main(void)
{
    static uint8_t img[4u << 20];
    char msg[64], names[32][SMPL_NAME];
    e->init();
    int n = smpl_list("/tmp/smp", names, 32);
    printf("list:"); for (int i = 0; i < n; i++) printf(" [%s]", names[i]); printf("\n");
    const char *files[4] = {"sine16.wav", "saw24st.wav", "float.wav", "lofi8.wav"};
    e->set_engine(0, 4);                          /* SAMPLE */
    { int16_t b[CTL * 2]; for (int i = 0; i < 100; i++) e->render(b); }
    for (int k = 0; k < 4; k++) {
        uint32_t len = smpl_build("/tmp/smp", files[k], img, sizeof img, msg, sizeof msg);
        int ok = e->user_slot((uint32_t)k, img, len);
        e->tracks[0].p[P_E0] = (int16_t)(SMP_NSETS + k);
        double f60, f72;
        double r = play(60, 400, &f60);
        play(72, 400, &f72);
        printf("USR%d %-12s len %7u ok %d [%s]  C4: rms %5.0f ~%4.0f Hz, C5 ~%4.0f Hz\n", k + 1, files[k], len, ok, msg, r, f60, f72);
    }
    uint32_t len = smpl_build("/tmp/smp", "kit/", img, sizeof img, msg, sizeof msg);
    printf("kit len %u [%s] ok %d\n", len, msg, e->user_slot(0, img, len));
    e->tracks[0].p[P_E0] = (int16_t)SMP_NSETS;
    for (int nt = 35; nt <= 39; nt++) printf("  key %d: rms %.0f\n", nt, play(nt, 300, 0));
    printf("bad: %u [%s]\n", smpl_build("/tmp/smp", "notes.txt", img, sizeof img, msg, sizeof msg), msg);
    printf("empty slot: %d\n", e->user_slot(0, 0, 0));
    printf("  after emptying, key 36: rms %.0f\n", play(36, 300, 0));
    return 0;
}
