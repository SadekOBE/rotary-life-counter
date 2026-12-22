#include <Arduino.h>
#include <TJpg_Decoder.h>
#include <lvgl.h>
#include <string.h>
#include "knobby_intro_gif.h"
#include "bolas_gif_frames.h"

static uint16_t *gif_dst_buf = NULL;

static bool intro_tjpgd_cb(int16_t x, int16_t y, uint16_t w, uint16_t h, uint16_t *bitmap)
{
    if (gif_dst_buf == NULL) return false;
    if (y >= BOLAS_GIF_H || x >= BOLAS_GIF_W) return true;
    uint16_t copy_w = w;
    if (x + copy_w > BOLAS_GIF_W) copy_w = BOLAS_GIF_W - x;
    for (uint16_t row = 0; row < h; row++) {
        int16_t dy = y + row;
        if (dy < 0 || dy >= BOLAS_GIF_H) continue;
        memcpy(&gif_dst_buf[(size_t)dy * BOLAS_GIF_W + x],
               &bitmap[(size_t)row * w],
               (size_t)copy_w * sizeof(uint16_t));
    }
    return true;
}

int knobby_intro_gif_frame_count(void)
{
    return BOLAS_GIF_FRAME_COUNT;
}

bool knobby_intro_gif_decode(int frame_idx, uint16_t *dst_rgb565)
{
    if (dst_rgb565 == NULL || frame_idx < 0 || frame_idx >= BOLAS_GIF_FRAME_COUNT) return false;
    gif_dst_buf = dst_rgb565;
    TJpgDec.setJpgScale(1);
#if LV_COLOR_16_SWAP
    TJpgDec.setSwapBytes(true);
#else
    TJpgDec.setSwapBytes(false);
#endif
    TJpgDec.setCallback(intro_tjpgd_cb);
    JRESULT rc = TJpgDec.drawJpg(0, 0, bolas_gif_frames[frame_idx], bolas_gif_sizes[frame_idx]);
    gif_dst_buf = NULL;
    return (rc == JDR_OK);
}
