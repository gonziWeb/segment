/* an audio tour of the engines new in 0.3: a short phrase on each Tonitor engine, ANIMAL, CHOIR, then a bar on each
 * Hortator kit. Writes raw s16 stereo 44.1 kHz to stdout (ffmpeg -f s16le -ar 44100 -ac 2 -i - out.mp3) */
#include <stdio.h>
#include "../src/engine.c"
#include "../src/sb_api.h"
#include "../src/tn_bridge.h"

static const sb_api_t *e = &sb_api_0;
static void run(int ms)
{
    int16_t b[CTL * 2];
    for (int i = 0; i < 44100 * ms / 1000 / CTL; i++) { e->render(b); fwrite(b, sizeof b, 1, stdout); }
}
static void phrase(void)
{
    static const int N[] = {48, 55, 60, 63, 67, 63, 60, 55};
    for (int i = 0; i < 8; i++) {
        if (i == 0) { e->note_on(0, 36, 100); }
        e->note_on(0, N[i], 100);
        run(220);
        e->note_off(0, N[i]);
        run(30);
    }
    e->note_off(0, 36);
    run(900);
}
int main(void)
{
    static uint8_t scratch[TN_DESIGN_BYTES] __attribute__((aligned(16)));
    e->init();
    for (uint32_t x = 0; x < EXT_N + 2; x++) {
        uint32_t eng = ENGI_EXT0 + x;
        e->set_engine(0, eng);
        e->apply_preset(0, x < EXT_N ? 1u : 0u);
        if (x < EXT_N) {
            int16_t key[4];
            e->ext_build(0, scratch, key);
            e->ext_commit(0, scratch, key);
        }
        fprintf(stderr, "%s / %s\n", ENGINES[eng]->name, ENGINES[eng]->npresets ? ENGINES[eng]->presets[x < EXT_N ? 1 : 0].name : "");
        phrase();
    }
    e->set_engine(0, 0);
    static const uint8_t K[16] = {1, 0, 0, 0, 0, 0, 1, 0, 1, 0, 0, 0, 0, 0, 0, 0},
                         S[16] = {0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 1},
                         T[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 1, 0};
    for (int kit = DRUM_HZ; kit < (int)DRUM_KITS; kit++) {
        e->tracks[NPART].p[P_E0] = (int16_t)kit;
        fprintf(stderr, "%s\n", DRUM_KIT_NAMES[kit]);
        for (int bar = 0; bar < 2; bar++)
            for (int s = 0; s < 16; s++) {
                if (K[s]) e->drum_hit(NPART, 0, 110);
                if (S[s]) e->drum_hit(NPART, 2, 100);
                if (T[s]) e->drum_hit(NPART, 9, 90);
                e->drum_hit(NPART, s % 4 == 2 ? 5 : 4, s & 1 ? 60 : 90);
                run(150);
            }
        run(400);
    }
    return 0;
}
