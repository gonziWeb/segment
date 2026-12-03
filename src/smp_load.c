/* SEGMENT: user samples from the SD card into SLOOP's user slots (USR1..4, eng_sample.c).
 * A .wav file becomes one zone across the keyboard (its own pitch on C4); a folder of up to 16 .wav files becomes a
 * kit, one per key from C2 (the order of their names): SAMPLE plays them, SLICE takes them as its slices.
 * The slot image: a header (magic "FSMP", the zones) then IMA ADPCM at +512, each zone from a fresh ADPCM state on
 * a byte of its own, as eng_sample.c decodes it. WAV: PCM 8/16/24/32 bits or float 32, mono or stereo (mixed down),
 * any rate up to 176.4 kHz (kept: the zone's rate). Each zone is brought to the same peak (-1 dBFS). */
#include "smp_load.h"
#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

typedef struct {
    uint32_t off, n, ls, le, rate;
    int16_t root16, pred;
    uint8_t idx, lo, hi, looped;
} zone_t;
typedef struct {
    uint32_t magic;
    uint16_t version;
    uint8_t nz, rsv;
    char name[8];
    uint32_t data_len, crc, rsv2[2];
    zone_t zone[16];
} hdr_t;
_Static_assert(sizeof(zone_t) == 28, "zone layout");
_Static_assert(sizeof(hdr_t) == 480, "header layout");

static uint32_t rd32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

/* a .wav file as mono float samples (malloc'd); 0 if it is not one we read */
static float *wav_read(const char *path, uint32_t *n_out, uint32_t *rate_out)
{
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 44 || sz > (256L << 20)) { fclose(f); return 0; }
    uint8_t *b = malloc((size_t)sz);
    if (!b || fread(b, 1, (size_t)sz, f) != (size_t)sz) { fclose(f); free(b); return 0; }
    fclose(f);
    float *out = 0;
    if (memcmp(b, "RIFF", 4) || memcmp(b + 8, "WAVE", 4)) goto done;
    uint32_t fmt = 0, ch = 0, rate = 0, bits = 0;
    const uint8_t *data = 0;
    uint32_t dlen = 0;
    for (long p = 12; p + 8 <= sz;) {
        uint32_t len = rd32(b + p + 4);
        if (!memcmp(b + p, "fmt ", 4) && len >= 16 && p + 8 + 16 <= sz) {
            fmt = rd16(b + p + 8);
            ch = rd16(b + p + 10);
            rate = rd32(b + p + 12);
            bits = rd16(b + p + 22);
            if (fmt == 0xFFFE && len >= 40) fmt = rd16(b + p + 8 + 24);   /* WAVE_FORMAT_EXTENSIBLE: the sub-format */
        } else if (!memcmp(b + p, "data", 4)) {
            data = b + p + 8;
            dlen = (uint32_t)((long)len <= sz - p - 8 ? len : (uint32_t)(sz - p - 8));
        }
        p += 8 + len + (len & 1u);
    }
    if (!data || !ch || ch > 8 || rate < 4000 || rate > 176400) goto done;
    if (!((fmt == 1 && (bits == 8 || bits == 16 || bits == 24 || bits == 32)) || (fmt == 3 && bits == 32))) goto done;
    uint32_t bps = bits / 8, frames = dlen / (bps * ch);
    if (!frames) goto done;
    out = malloc(sizeof(float) * frames);
    if (!out) goto done;
    for (uint32_t i = 0; i < frames; i++) {
        float acc = 0;
        for (uint32_t c = 0; c < ch; c++) {
            const uint8_t *q = data + ((size_t)i * ch + c) * bps;
            float v;
            if (fmt == 3) { uint32_t u = rd32(q); memcpy(&v, &u, 4); }
            else if (bits == 8) v = (q[0] - 128) / 128.0f;
            else if (bits == 16) v = (int16_t)rd16(q) / 32768.0f;
            else if (bits == 24) v = (float)((int32_t)((uint32_t)q[0] << 8 | (uint32_t)q[1] << 16 | (uint32_t)q[2] << 24) >> 8) / 8388608.0f;
            else v = (float)(int32_t)rd32(q) / 2147483648.0f;
            acc += v;
        }
        out[i] = acc / (float)ch;
    }
    *n_out = frames;
    *rate_out = rate;
done:
    free(b);
    return out;
}

/* IMA ADPCM (the standard tables, as eng_sample.c decodes) */
static const int16_t STEP[89] = {7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88,
    97, 107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060,
    1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845,
    8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767};
static const int8_t IDX[8] = {-1, -1, -1, -1, 2, 4, 6, 8};
static void ima_encode(const float *x, uint32_t n, float gain, uint8_t *out)
{
    int32_t pred = 0, idx = 0;
    memset(out, 0, (n + 1) / 2);
    for (uint32_t i = 0; i < n; i++) {
        int32_t s = (int32_t)lrintf(x[i] * gain * 32767.0f);
        s = s > 32767 ? 32767 : s < -32768 ? -32768 : s;
        int32_t step = STEP[idx], d = s - pred, code = 0, vd = step >> 3;
        if (d < 0) { code = 8; d = -d; }
        if (d >= step) { code |= 4; d -= step; vd += step; }
        if (d >= step >> 1) { code |= 2; d -= step >> 1; vd += step >> 1; }
        if (d >= step >> 2) { code |= 1; vd += step >> 2; }
        pred += (code & 8) ? -vd : vd;
        pred = pred > 32767 ? 32767 : pred < -32768 ? -32768 : pred;
        idx += IDX[code & 7];
        idx = idx < 0 ? 0 : idx > 88 ? 88 : idx;
        out[i >> 1] |= (uint8_t)((i & 1u) ? code << 4 : code);
    }
}

static int is_wav(const char *n)
{
    size_t l = strlen(n);
    return l > 4 && !strcasecmp(n + l - 4, ".wav") && n[0] != '.';
}
static int cmp_str(const void *a, const void *b) { return strcasecmp(*(char *const *)a, *(char *const *)b); }

int smpl_list(const char *dir, char names[][SMPL_NAME], int max)
{
    DIR *d = opendir(dir);
    if (!d) return 0;
    char *tmp[256];
    int n = 0;
    struct dirent *e;
    while ((e = readdir(d)) && n < 256) {
        if (e->d_name[0] == '.') continue;
        char p[1024];
        struct stat st;
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        if (stat(p, &st)) continue;
        if (S_ISDIR(st.st_mode)) {
            char *s = malloc(strlen(e->d_name) + 2);
            sprintf(s, "%s/", e->d_name);
            tmp[n++] = s;
        } else if (is_wav(e->d_name))
            tmp[n++] = strdup(e->d_name);
    }
    closedir(d);
    qsort(tmp, (size_t)n, sizeof tmp[0], cmp_str);
    int k = 0;
    for (int i = 0; i < n; i++) {
        if (k < max) snprintf(names[k++], SMPL_NAME, "%s", tmp[i]);
        free(tmp[i]);
    }
    return k;
}

uint32_t smpl_build(const char *dir, const char *entry, uint8_t *img, uint32_t cap, char *msg, int msglen)
{
    char path[1024];
    snprintf(path, sizeof path, "%s/%s", dir, entry);
    size_t el = strlen(entry);
    int kit = el && entry[el - 1] == '/';
    char files[16][SMPL_NAME];
    int nf = 0;
    if (kit) {
        path[strlen(path) - 1] = 0;
        char all[64][SMPL_NAME];
        int na = smpl_list(path, all, 64);
        for (int i = 0; i < na && nf < 16; i++)
            if (all[i][strlen(all[i]) - 1] != '/') snprintf(files[nf++], SMPL_NAME, "%s", all[i]);
        if (!nf) { snprintf(msg, (size_t)msglen, "NO .WAV IN THE FOLDER"); return 0; }
    } else {
        snprintf(files[0], SMPL_NAME, "%s", entry);
        path[0] = 0;
        snprintf(path, sizeof path, "%s", dir);
        nf = 1;
    }
    hdr_t h;
    memset(&h, 0, sizeof h);
    h.magic = 0x504D5346u;
    h.version = 1;
    uint32_t pos = 0, cut = 0, room = cap > 512 ? cap - 512 : 0;
    for (int i = 0; i < nf; i++) {
        char fp[1100];
        snprintf(fp, sizeof fp, "%s/%s", path, files[i]);
        uint32_t n = 0, rate = 0;
        float *x = wav_read(fp, &n, &rate);
        if (!x) { if (nf == 1) { snprintf(msg, (size_t)msglen, "CANNOT READ THIS WAV"); return 0; } continue; }
        float peak = 0;
        for (uint32_t j = 0; j < n; j++) peak = fabsf(x[j]) > peak ? fabsf(x[j]) : peak;
        float gain = peak > 1e-5f ? 0.89f / peak : 1.0f;
        if (pos + (n + 1) / 2 > room) {                 /* past the slot: shortened */
            uint32_t fit = room > pos ? (room - pos) * 2 : 0;
            if (fit < 64) { free(x); cut = 1; break; }
            n = fit;
            cut = 1;
        }
        zone_t *z = &h.zone[h.nz];
        z->off = pos;
        z->n = n;
        z->ls = 0;
        z->le = n - 1;
        z->rate = (uint32_t)(((uint64_t)rate << 16) / 44100u);
        z->looped = 0;
        if (kit) { z->lo = z->hi = (uint8_t)(36 + h.nz); z->root16 = (int16_t)((36 + h.nz) * 16); }
        else { z->lo = 0; z->hi = 127; z->root16 = 60 * 16; }
        ima_encode(x, n, gain, img + 512 + pos);
        pos += (n + 1) / 2;
        h.nz++;
        free(x);
    }
    if (!h.nz) { snprintf(msg, (size_t)msglen, "CANNOT READ THESE WAVS"); return 0; }
    if (h.nz) h.zone[h.nz - 1].hi = kit ? h.zone[h.nz - 1].hi : 127;
    h.data_len = pos;
    for (int i = 0; i < 8 && entry[i] && entry[i] != '.' && entry[i] != '/'; i++)
        h.name[i] = (char)(entry[i] >= 'a' && entry[i] <= 'z' ? entry[i] - 32 : entry[i]);
    memset(img, 0, 512);
    memcpy(img, &h, sizeof h);
    if (kit) snprintf(msg, (size_t)msglen, "KIT: %d SOUNDS FROM C2%s", h.nz, cut ? " (CUT: TOO LONG)" : "");
    else snprintf(msg, (size_t)msglen, "%s", cut ? "LOADED (CUT: TOO LONG)" : "LOADED");
    return 512 + pos;
}
