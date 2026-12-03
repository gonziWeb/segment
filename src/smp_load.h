/* SEGMENT: user samples from the SD card (smp_load.c) */
#ifndef SMP_LOAD_H
#define SMP_LOAD_H
#include <stdint.h>
#define SMPL_NAME 96
/* the .wav files and folders ("name/") in dir, sorted; returns how many (at most max) */
int smpl_list(const char *dir, char names[][SMPL_NAME], int max);
/* a user slot image from dir/entry (a .wav, or "folder/": a kit) into img (cap bytes); its length, 0 on failure.
 * msg: what happened, for a toast */
uint32_t smpl_build(const char *dir, const char *entry, uint8_t *img, uint32_t cap, char *msg, int msglen);
#endif
