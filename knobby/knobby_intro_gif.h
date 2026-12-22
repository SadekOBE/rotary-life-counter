#ifndef KNOBBY_INTRO_GIF_H
#define KNOBBY_INTRO_GIF_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define INTRO_GIF_W 240
#define INTRO_GIF_H 240

int knobby_intro_gif_frame_count(void);
bool knobby_intro_gif_decode(int frame_idx, uint16_t *dst_rgb565);

#ifdef __cplusplus
}
#endif

#endif /* KNOBBY_INTRO_GIF_H */
