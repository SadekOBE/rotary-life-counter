#ifndef _ROOT_ART_H
#define _ROOT_ART_H

#include <stdint.h>
#include <stdbool.h>
#include <lvgl.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ROOT_ART_COUNT   13
#define ROOT_ART_W       160
#define ROOT_ART_H       108
#define ROOT_PARCHMENT_HEX 0xE8DBB8

/* Decodes faction `faction_idx` (0..12) from local Flash 8-bit indexed art
   into a caller-supplied RGB565 buffer (ROOT_ART_W * ROOT_ART_H uint16_t),
   honoring LV_COLOR_16_SWAP automatically for both ESP32-S3 and Simulator. */
bool root_art_decode(int faction_idx, uint16_t *dst_rgb565);

#ifdef __cplusplus
}
#endif

#endif /* _ROOT_ART_H */
