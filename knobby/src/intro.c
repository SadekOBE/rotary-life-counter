#include "intro.h"
#include <string.h>

#if !defined(SIMULATOR) && !defined(__EMSCRIPTEN__)
#include <esp_heap_caps.h>
#include "../knobby_intro_gif.h"
#include "../knobby_haptics.h"
#else
#include <stdlib.h>
static inline int knobby_intro_gif_frame_count(void) { return 0; }
static inline bool knobby_intro_gif_decode(int idx, uint16_t *dst) { (void)idx; (void)dst; return false; }
static inline void knobby_haptics_play(int p) { (void)p; }
#define HAPTIC_TURN_PASS 1
#define INTRO_GIF_W 240
#define INTRO_GIF_H 240
#endif

#include "welcome.h"
extern void back_to_main(void);

lv_obj_t *screen_intro = NULL;

static lv_obj_t *intro_img = NULL;
static uint16_t *intro_fb = NULL;
static lv_img_dsc_t intro_dsc;
static int intro_frame = 0;
static int intro_total = 0;
static lv_timer_t *intro_timer = NULL;

static void finish_intro(void)
{
    if (intro_timer != NULL) {
        lv_timer_pause(intro_timer);
    }
    if (intro_img != NULL) {
        lv_obj_add_flag(intro_img, LV_OBJ_FLAG_HIDDEN);
    }
    if (intro_fb != NULL) {
#if !defined(SIMULATOR) && !defined(__EMSCRIPTEN__)
        heap_caps_free(intro_fb);
#else
        free(intro_fb);
#endif
        intro_fb = NULL;
    }
    open_welcome_game_screen();
}

static void event_intro_skip(lv_event_t *e)
{
    (void)e;
    finish_intro();
}

void refresh_intro_ui(void)
{
    if (intro_img == NULL || intro_fb == NULL || intro_total <= 0) return;
    if (intro_frame < 0 || intro_frame >= intro_total) return;

    if (knobby_intro_gif_decode(intro_frame, intro_fb)) {
        lv_img_cache_invalidate_src(&intro_dsc);
        lv_obj_clear_flag(intro_img, LV_OBJ_FLAG_HIDDEN);
        lv_obj_invalidate(intro_img);
    }
}

static void intro_timer_cb(lv_timer_t *timer)
{
    (void)timer;

    if (lv_scr_act() != screen_intro) {
        if (intro_timer != NULL) lv_timer_pause(intro_timer);
        return;
    }

    if (intro_frame == 4) {
        knobby_haptics_play(HAPTIC_TURN_PASS);
    }

    if (intro_frame < intro_total) {
        refresh_intro_ui();
        intro_frame++;
        return;
    }

    finish_intro();
}

void build_intro_screen(void)
{
    screen_intro = lv_obj_create(NULL);
    lv_obj_set_size(screen_intro, 360, 360);
    lv_obj_set_style_bg_color(screen_intro, lv_color_black(), 0);
    lv_obj_set_style_border_width(screen_intro, 0, 0);
    lv_obj_set_scrollbar_mode(screen_intro, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_flag(screen_intro, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(screen_intro, event_intro_skip, LV_EVENT_CLICKED, NULL);

    intro_total = knobby_intro_gif_frame_count();
    if (intro_total > 0) {
        size_t bytes = (size_t)INTRO_GIF_W * (size_t)INTRO_GIF_H * sizeof(uint16_t);
#if !defined(SIMULATOR) && !defined(__EMSCRIPTEN__)
        intro_fb = (uint16_t *)heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
        intro_fb = (uint16_t *)malloc(bytes);
#endif
        if (intro_fb != NULL) {
            memset(intro_fb, 0, bytes);
            memset(&intro_dsc, 0, sizeof(intro_dsc));
            intro_dsc.header.always_zero = 0;
            intro_dsc.header.w = INTRO_GIF_W;
            intro_dsc.header.h = INTRO_GIF_H;
            intro_dsc.header.cf = LV_IMG_CF_TRUE_COLOR;
            intro_dsc.data_size = (uint32_t)bytes;
            intro_dsc.data = (const uint8_t *)intro_fb;

            intro_img = lv_img_create(screen_intro);
            lv_img_set_src(intro_img, &intro_dsc);
            lv_img_set_antialias(intro_img, false);
            lv_img_set_zoom(intro_img, 384); /* 240 * 1.5 = full 360x360 round screen */
            lv_obj_center(intro_img);
            lv_obj_clear_flag(intro_img, LV_OBJ_FLAG_CLICKABLE);
        }
    }
}

void knob_intro_init(void)
{
    intro_frame = 0;
    if (intro_total <= 0 || intro_fb == NULL) {
        finish_intro();
        return;
    }
    refresh_intro_ui();
    intro_frame = 1;
    intro_timer = lv_timer_create(intro_timer_cb, 72, NULL);
}
