/* Headless check: a 4-track pattern rendered to WAV through the SLOOPBOX engine wrapper. */
#include <stdio.h>
#include <time.h>
#include "../src/engine.c"

static void wav_hdr(FILE *f, uint32_t frames)
{
    uint32_t data = frames * 4, v;
    fwrite("RIFF", 1, 4, f); v = 36 + data; fwrite(&v, 4, 1, f);
    fwrite("WAVEfmt ", 1, 8, f); v = 16; fwrite(&v, 4, 1, f);
    uint16_t s = 1; fwrite(&s, 2, 1, f); s = 2; fwrite(&s, 2, 1, f);
    v = FS; fwrite(&v, 4, 1, f); v = FS * 4; fwrite(&v, 4, 1, f);
    s = 4; fwrite(&s, 2, 1, f); s = 16; fwrite(&s, 2, 1, f);
    fwrite("data", 1, 4, f); fwrite(&data, 4, 1, f);
}

static void note_step(track_t *t, int i, int note)
{
    step_t *s = &t->step[i];
    memset(s, 0, sizeof *s);
    s->note[0] = (uint8_t)note; s->n = 1; s->time = ST_NOTE; s->vel = 100;
}

int main(int argc, char **argv)
{
    const char *out = argc > 1 ? argv[1] : "test.wav";
    sb_init();
    song.g[G_BPM] = 120;
    /* drums: four on the floor, snare on 2/4, hats on the offbeats */
    for (int i = 0; i < 16; i++) {
        if (i % 4 == 0) dstep_set(&TDRUM->dstep[i], 0, LV_NORM, 0);
        if (i % 8 == 4) dstep_set(&TDRUM->dstep[i], 2, LV_NORM, 0);
        if (i % 4 == 2) dstep_set(&TDRUM->dstep[i], 4, LV_NORM, 0);
    }
    int bass[16] = {36, 0, 36, 0, 39, 0, 36, 0, 41, 0, 36, 0, 43, 0, 39, 0};
    for (int i = 0; i < 16; i++) if (bass[i]) note_step(&trk[0], i, bass[i]);
    note_step(&trk[1], 0, 60); trk[1].step[0].note[1] = 63; trk[1].step[0].note[2] = 67; trk[1].step[0].n = 3;
    note_step(&trk[1], 8, 58); trk[1].step[8].note[1] = 62; trk[1].step[8].note[2] = 65; trk[1].step[8].n = 3;
    for (int i = 0; i < 16; i += 3) note_step(&trk[2], i, 72 + (i % 5));
    sb_play(1);
    uint32_t secs = 8, frames = secs * FS / CTL * CTL;
    int16_t buf[CTL * 2];
    FILE *f = fopen(out, "wb");
    wav_hdr(f, frames);
    int32_t peak = 0; double sum = 0;
    clock_t c0 = clock();
    for (uint32_t i = 0; i < frames; i += CTL) {
        sb_render(buf);
        for (int j = 0; j < CTL * 2; j++) { int32_t a = buf[j] < 0 ? -buf[j] : buf[j]; if (a > peak) peak = a; sum += (double)buf[j] * buf[j]; }
        fwrite(buf, sizeof buf, 1, f);
    }
    double el = (double)(clock() - c0) / CLOCKS_PER_SEC;
    fclose(f);
    printf("rendered %u s in %.2f s (%.1fx realtime), peak %d, rms %.0f, pos drums %d\n", secs, el, secs / el, peak,
           __builtin_sqrt(sum / (frames * 2.0)), sb_position(3));
    return 0;
}
