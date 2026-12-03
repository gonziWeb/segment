/* SPDX-License-Identifier: GPL-3.0-only
 * SLOOPBOX: Hortator's drum models (hz_bridge.c), plain types only. */
#ifndef HZ_BRIDGE_H
#define HZ_BRIDGE_H
#include <stdint.h>
#define HZ_NKITS 4
#define HZ_SLOTS 64                      /* voices: a drum track's drum voices, every drum track */
const char *hz_kit_name(int k);
void hz_trigger(int slot, int kit, int lane, int vel, int tune);
int hz_render(int slot, int32_t *out, uint32_t n);
void hz_stop(int slot);
#endif
