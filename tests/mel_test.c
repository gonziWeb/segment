/* Melodee's PROPHET, CZ-1, SID (src/eng_mel.c): a note per preset (a sample of them), the level against SLOOP's;
 * the EDIT names; CPU per second of sound */
#include <stdio.h>
#include <time.h>
#include "../src/sb_inst.c"
static double note(const sb_api_t *e, int secs10, double *cpu)
{
    int16_t b[CTL * 2];
    double sum = 0;
    for (int i = 0; i < 50; i++) e->render(b);
    e->note_on(0, 55, 100); e->note_on(0, 62, 100);
    clock_t c0 = clock();
    for (int i = 0; i < 44100 * secs10 / 10 / CTL; i++) { e->render(b); for (int j = 0; j < CTL * 2; j++) sum += (double)b[j] * b[j]; }
    if (cpu) *cpu = (double)(clock() - c0) / CLOCKS_PER_SEC / (secs10 / 10.0);
    e->note_off(0, 55); e->note_off(0, 62);
    for (int i = 0; i < 44100 * 2 / CTL; i++) e->render(b);
    return __builtin_sqrt(sum / (44100.0 * secs10 / 10 * 2));
}
int main(int argc, char **argv)
{
    const sb_api_t *e = &sb_api_0;
    int all = argc > 1;
    e->init();
    double cpu;
    double ref = (e->set_engine(0, 0), note(e, 10, &cpu));
    FILE *tf = all ? fopen("src/mel_trim.h", "w") : 0;   /* all: every preset, the trims written (at MEL_TRIM 160) */
    if (tf) fprintf(tf, "/* tests/mel_test.c all: each Melodee preset's gain (Q8) to SLOOP's ANALOG level */\nstatic const uint16_t MEL_TRIM[3][201] = {\n");
    printf("reference ANALOG: %.0f", ref);
    printf(" (cpu %.4f)\n", cpu);
    for (uint32_t eng = ENGI_MEL0; eng < ENGI_MEL0 + SBX_MEL; eng++) {
        e->set_engine(0, eng);
        const engine_t *en = ENGINES[eng];
        double s = 0; int n = 0, step = all ? 1 : en->npresets / 8 + 1;
        printf("%s (%d presets):\n", en->name, en->npresets);
        if (tf) fprintf(tf, "    {");
        for (int p = all ? 0 : 1; p < en->npresets; p += step) {
            e->apply_preset(0, (uint32_t)p);
            double r = note(e, 10, &cpu);
            s += r; n++;
            if (tf) { double g = r > 1 ? (double)MEL_TRIM[eng - ENGI_MEL0][p] * ref * 0.85 / r : 160; fprintf(tf, "%d,%s", (int)(g < 80 ? 80 : g > 900 ? 900 : g), p % 16 == 15 ? "\n     " : ""); }
            printf("  %-18s %6.0f  cpu %.4f\n", en->presets[p].name, r, cpu);
        }
        if (tf) { for (int p = en->npresets; p < 201; p++) fprintf(tf, "160,"); fprintf(tf, "},\n"); }
        printf("  mean %.0f;  EDIT:", s / n);
        for (int k = 0; k < 8; k++) { const param_desc_t *d = e->tdesc(0, P_E0 + k); printf(" %s=%d", d->label, e->tracks[0].p[P_E0 + k]); }
        printf("\n");
    }
    if (tf) { fprintf(tf, "};\n"); fclose(tf); }
    {   /* FM6 with the DX7 library (PTCH after B27) */
        e->set_engine(0, ENGI_FM6);
        static const int L[] = {0, 35, 36, 40, 99, 163, 200, 300, 500, 700, 900, 994};
        for (unsigned i = 0; i < sizeof L / sizeof L[0]; i++) {
            e->tracks[0].p[P_E7] = (int16_t)L[i];
            e->param_changed(0, P_E7);
            const param_desc_t *d = e->tdesc(0, P_E7);
            printf("FM6 PTCH %3d %-16s %6.0f\n", L[i], d->names ? d->names[L[i]] : "?", note(e, 10, &cpu));
        }
    }
    {   /* JUNO-106: a chord per patch (a sample of them) */
        e->set_engine(0, ENGI_J106);
        double tot = 0; int n = 0;
        FILE *jf = all ? fopen("src/j106_trim.h", "w") : 0;
        if (jf) fprintf(jf, "/* tests/mel_test.c all: each JUNO-106 patch's gain (Q8) to SLOOP's ANALOG level */\nstatic const uint16_t J106_TRIM[128] = {\n    ");
        for (int p = 0; p < 128; p += all ? 1 : 9) {
            e->apply_preset(0, (uint32_t)p);
            double r = note(e, 10, &cpu);
            if (jf) { double g = r > 1 ? (double)J106_TRIM[p] * ref * 0.85 / r : 256; fprintf(jf, "%d,%s", (int)(g < 64 ? 64 : g > 4000 ? 4000 : g), p % 16 == 15 ? "\n    " : ""); }
            tot += r; n++;
            printf("JUNO %-16s %6.0f  cpu %.4f\n", ENG_J106.presets[p].name, r, cpu);
        }
        if (jf) { fprintf(jf, "};\n"); fclose(jf); }
        printf("JUNO mean %.0f  EDIT:", tot / n);
        for (int k = 0; k < 8; k++) printf(" %d", e->tracks[0].p[P_E0 + k]);
        printf("\n");
    }
    {   /* TB-303: a line with accents and slides */
        e->set_engine(0, ENGI_303);
        for (int p = 0; p < (int)ENG_303.npresets; p++) {
            e->apply_preset(0, (uint32_t)p);
            int16_t b[CTL * 2]; double sum = 0; int on = -1, pk = 0;
            static const int L[8] = {36, 36, 48, 36, 39, 36, 43, 41};
            clock_t c0 = clock();
            for (int st = 0; st < 16; st++) {
                int nn = L[st % 8];
                if (on >= 0 && st % 4 != 2) e->note_off(0, (uint32_t)on);
                e->note_on(0, (uint32_t)nn, st % 3 == 0 ? 120 : 90);
                if (on >= 0 && st % 4 == 2) e->note_off(0, (uint32_t)on);   /* (overlap: a slide) */
                on = nn;
                for (int i = 0; i < 5512 / CTL; i++) { e->render(b); for (int j = 0; j < CTL * 2; j++) { sum += (double)b[j] * b[j]; if (abs(b[j]) > pk) pk = abs(b[j]); } }
            }
            e->note_off(0, (uint32_t)on);
            double c = (double)(clock() - c0) / CLOCKS_PER_SEC / 2.0;
            for (int i = 0; i < 44100 / CTL; i++) e->render(b);
            printf("TB-303 %-14s %6.0f peak %5d cpu %.4f\n", ENG_303.presets[p].name, __builtin_sqrt(sum / (5512.0 * 16 * 2)), pk, c);
        }
    }
    for (int kit = DRUM_SAMPLED; kit < (int)DRUM_KITS; kit++) {   /* the kits: kick, snare, hat, each lane */
        if (kit != DRUM_SAMPLED && kit < (int)DRUM_MEL) continue;
        e->tracks[NPART].p[P_E0] = (int16_t)kit;
        double tot = 0;
        printf("%-9s", DRUM_KIT_NAMES[kit]);
        for (int l = 0; l < DRUM_LANES; l++) {
            int16_t b[CTL * 2];
            double sum = 0;
            e->drum_hit(NPART, (uint32_t)l, 100);
            for (int i = 0; i < 44100 / 2 / CTL; i++) { e->render(b); for (int j = 0; j < CTL * 2; j++) sum += (double)b[j] * b[j]; }
            tot += __builtin_sqrt(sum / 44100.0);
            if (l < 6) printf(" %s %.0f", LANE_SHORT[l], __builtin_sqrt(sum / 44100.0));
        }
        printf("  mean %.0f\n", tot / DRUM_LANES);
    }
    return 0;
}
