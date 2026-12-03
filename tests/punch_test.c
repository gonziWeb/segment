#include <stdio.h>
#include <math.h>
#include "../src/engine.c"
#include "../src/sb_api.h"
static const sb_api_t *e = &sb_api_0;
static void meas(int fx)
{
    int16_t b[CTL * 2];
    double s = 0, d = 0;
    int16_t prev = 0;
    e->note_off(0, 48);
    e->punch(fx);
    e->note_on(0, 48, 110);
    for (int i = 0; i < 44100 / 20 / CTL; i++) e->render(b);    /* (its crossfade) */
    for (int i = 0; i < 44100 / 5 / CTL; i++) {
        e->render(b);
        for (int j = 0; j < CTL; j++) { s += (double)b[2 * j] * b[2 * j]; d += (double)(b[2 * j] - prev) * (b[2 * j] - prev); prev = b[2 * j]; }
    }
    printf("%-10s rms %6.0f  brightness %5.2f\n", fx < 0 ? "(none)" : e->punch_name(fx), sqrt(s / 8820), sqrt(d / (s + 1)));
}
int main(void)
{
    int16_t b[CTL * 2];
    e->init();
    e->set_engine(0, 0);
    e->apply_preset(0, 1);
    for (int i = 0; i < 100; i++) e->render(b);
    e->note_on(0, 48, 110);
    int fx[] = {-1, 8, 9, 10, 11, 16, 18, 20, 26, -1};
    for (unsigned i = 0; i < sizeof fx / sizeof fx[0]; i++) meas(fx[i]);
    return 0;
}
