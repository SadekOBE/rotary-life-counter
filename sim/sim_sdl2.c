#include <SDL2/SDL.h>
#include <lvgl.h>
#include "sim_stubs.h"
#include "board_detect.h"
#include "knobby_ota.h"
#include "knob.h"
#include "hw.h"
#include "storage.h"
#include "game.h"
#include "ui_1p.h"
#include "welcome.h"
#include "settings.h"

#include <math.h>
#include <stdio.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

#define millis sim_millis
#define SCREEN_W 360
#define SCREEN_H 360
#define BEZEL_PAD 24
#define WIN_W (SCREEN_W + BEZEL_PAD * 2)
#define WIN_H (SCREEN_H + BEZEL_PAD * 2)

static SDL_Window *window = NULL;
static SDL_Renderer *renderer = NULL;
static SDL_Texture *texture = NULL;
static bool quit = false;

static lv_color_t framebuffer[SCREEN_W * SCREEN_H];
static lv_color_t draw_buf_data[SCREEN_W * 72];
static lv_disp_draw_buf_t draw_buf;
static lv_disp_drv_t disp_drv;

static uint32_t last_tick = 0;

static void update_window_title(void)
{
    if (window == NULL) return;
    char title[128];
    snprintf(title, sizeof(title), "Rotary Life Counter %s — %s (%s)%s",
             KNOBBY_FW_VERSION,
             board ? board->name : "JC3636K518",
             sim_board_is_k718() ? "13 LEDs + I2S Audio + ERM" : "LRA Haptics",
             sim_usb_connected ? " [USB CHG]" : "");
    SDL_SetWindowTitle(window, title);
}

static void sim_flush_cb(lv_disp_drv_t *drv, const lv_area_t *area, lv_color_t *color_p)
{
    int x, y;
    for (y = area->y1; y <= area->y2; y++) {
        for (x = area->x1; x <= area->x2; x++) {
            /* Remap to mimic the panel's MADCTL rotation (see
               display_apply_rotation in scr_st77916.h); sdl_mouse_read
               applies the inverse so clicks track the rotated image. */
            switch (sim_display_rotation) {
            case 1:  framebuffer[x * SCREEN_W + (SCREEN_W - 1 - y)] = *color_p++; break;
            case 2:  framebuffer[(SCREEN_H - 1 - y) * SCREEN_W + (SCREEN_W - 1 - x)] = *color_p++; break;
            case 3:  framebuffer[(SCREEN_H - 1 - x) * SCREEN_W + y] = *color_p++; break;
            default: framebuffer[y * SCREEN_W + x] = *color_p++; break;
            }
        }
    }
    lv_disp_flush_ready(drv);
}

static void update_sdl_display(void)
{
    void *pixels;
    int pitch;
    const int cx = WIN_W / 2;
    const int cy = WIN_H / 2;
    const int scr_r = SCREEN_W / 2;
    const int scr_rr = scr_r * scr_r;
    const int bez_r = WIN_W / 2;
    const int bez_rr = bez_r * bez_r;
    const uint32_t bg_outer = 0xFF14161A;
    SDL_LockTexture(texture, NULL, &pixels, &pitch);

    uint32_t *p = (uint32_t *)pixels;
    for (int y = 0; y < WIN_H; y++) {
        for (int x = 0; x < WIN_W; x++) {
            int i = y * WIN_W + x;
            int dx = x - cx;
            int dy = y - cy;
            int d2 = dx * dx + dy * dy;
            if (d2 <= scr_rr) {
                int sx = x - BEZEL_PAD;
                int sy = y - BEZEL_PAD;
                if (sx >= 0 && sx < SCREEN_W && sy >= 0 && sy < SCREEN_H) {
                    lv_color_t c = framebuffer[sy * SCREEN_W + sx];
                    uint8_t r = (uint8_t)((c.ch.red * 255) / 31);
                    uint8_t g = (uint8_t)((c.ch.green * 255) / 63);
                    uint8_t b = (uint8_t)((c.ch.blue * 255) / 31);
                    p[i] = (0xFFu << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
                } else {
                    p[i] = 0xFF181A20;
                }
            } else if (d2 <= bez_rr) {
                uint8_t shade = (d2 > (bez_r - 3) * (bez_r - 3)) ? 0x38 : 0x1A;
                p[i] = (0xFFu << 24) | ((uint32_t)shade << 16) | ((uint32_t)(shade + 2) << 8) | (uint32_t)(shade + 6);
            } else {
                p[i] = bg_outer;
            }
        }
    }

    if (sim_led_count > 0) {
        const double ring_r = (double)scr_r + (double)BEZEL_PAD * 0.5;
        const double pi2 = 6.28318530717958647692;
        for (int li = 0; li < sim_led_count; li++) {
            double ang = -1.57079632679489661923 + (pi2 * (double)li) / (double)sim_led_count;
            int lx = cx + (int)lround(cos(ang) * ring_r);
            int ly = cy + (int)lround(sin(ang) * ring_r);
            uint8_t lr = sim_led_rgb[li][0];
            uint8_t lg = sim_led_rgb[li][1];
            uint8_t lb = sim_led_rgb[li][2];
            int lit = (lr > 0 || lg > 0 || lb > 0);
            int rad = lit ? 9 : 4;
            for (int oy = -rad; oy <= rad; oy++) {
                for (int ox = -rad; ox <= rad; ox++) {
                    int px = lx + ox;
                    int py = ly + oy;
                    if (px < 0 || px >= WIN_W || py < 0 || py >= WIN_H) continue;
                    int bdx = px - cx;
                    int bdy = py - cy;
                    int bd2 = bdx * bdx + bdy * bdy;
                    if (bd2 <= scr_rr || bd2 > bez_rr) continue;
                    double dist = sqrt((double)(ox * ox + oy * oy));
                    if (dist > (double)rad) continue;
                    int idx = py * WIN_W + px;
                    if (lit) {
                        double a = (dist <= 3.5) ? 1.0 : (1.0 - (dist - 3.5) / ((double)rad - 3.5));
                        if (a < 0.0) a = 0.0;
                        uint32_t base = p[idx];
                        uint8_t br = (uint8_t)((base >> 16) & 0xFF);
                        uint8_t bg = (uint8_t)((base >> 8) & 0xFF);
                        uint8_t bb = (uint8_t)(base & 0xFF);
                        uint8_t nr = (uint8_t)(br * (1.0 - a) + lr * a);
                        uint8_t ng = (uint8_t)(bg * (1.0 - a) + lg * a);
                        uint8_t nb = (uint8_t)(bb * (1.0 - a) + lb * a);
                        p[idx] = (0xFFu << 24) | ((uint32_t)nr << 16) | ((uint32_t)ng << 8) | (uint32_t)nb;
                    } else if (dist <= 3.2) {
                        p[idx] = 0xFF363A44;
                    }
                }
            }
        }
    }

    SDL_UnlockTexture(texture);
    SDL_RenderClear(renderer);
    SDL_RenderCopy(renderer, texture, NULL, NULL);
    SDL_RenderPresent(renderer);
}

static void handle_sdl_events(void);
static void main_loop(void);
void sdl_mouse_read(lv_indev_drv_t * drv, lv_indev_data_t * data);

static void main_loop(void)
{
    uint32_t current_tick = SDL_GetTicks();
    uint32_t diff = current_tick - last_tick;

    handle_sdl_events();

#ifdef __EMSCRIPTEN__
    if (quit) {
        emscripten_cancel_main_loop();
        return;
    }
#endif

    if (diff > 0) {
        sim_tick_advance(diff);
        last_tick = current_tick;
    }

    lv_timer_handler();
    knob_process_pending();
    update_sdl_display();

#ifndef __EMSCRIPTEN__
    SDL_Delay(5);
#endif
}

int main(int argc, char *argv[])
{
    int i;
    int do_random_log = 0;
    int start_welcome = 1;
    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--board") == 0 && i + 1 < argc) {
            if (!sim_set_board(argv[++i])) {
                fprintf(stderr, "GUI sim: unknown board (expected k518 or k718)\n");
                return 1;
            }
        } else if (strcmp(argv[i], "--battery-voltage") == 0 && i + 1 < argc) {
            sim_battery_voltage = (float)atof(argv[++i]);
        } else if (strcmp(argv[i], "--usb-charging") == 0 && i + 1 < argc) {
            sim_usb_connected = (atoi(argv[++i]) != 0);
        } else if (strcmp(argv[i], "--volume") == 0 && i + 1 < argc) {
            sim_nvs_preset_i8("volume", (int8_t)clamp_volume(atoi(argv[++i])));
        } else if (strcmp(argv[i], "--ota-update") == 0 && i + 1 < argc) {
            sim_set_ota_update(argv[++i], NULL);
        } else if (strcmp(argv[i], "--verbose-hw") == 0) {
            sim_verbose_hw = true;
        } else if (strcmp(argv[i], "--random-log") == 0) {
            do_random_log = 1;
        } else if (strcmp(argv[i], "--4p") == 0) {
            start_welcome = 0;
        } else {
            fprintf(stderr, "GUI sim: ignoring unsupported option %s\n", argv[i]);
        }
    }

    if (SDL_Init(SDL_INIT_VIDEO) < 0) {
        fprintf(stderr, "SDL could not initialize! SDL_Error: %s\n", SDL_GetError());
        return 1;
    }

    window = SDL_CreateWindow("Rotary Life Counter Simulator", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, WIN_W, WIN_H, SDL_WINDOW_SHOWN);
    if (!window) {
        fprintf(stderr, "Window could not be created! SDL_Error: %s\n", SDL_GetError());
        return 1;
    }

    renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED);
    texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, WIN_W, WIN_H);

    board_detect();
    update_window_title();
    lv_init();
    lv_disp_draw_buf_init(&draw_buf, draw_buf_data, NULL, SCREEN_W * 72);
    lv_disp_drv_init(&disp_drv);
    disp_drv.hor_res = SCREEN_W;
    disp_drv.ver_res = SCREEN_H;
    disp_drv.flush_cb = sim_flush_cb;
    disp_drv.draw_buf = &draw_buf;
    lv_disp_drv_register(&disp_drv);

    /* Register mouse as touchpad */
    static lv_indev_drv_t indev_drv_tp;
    lv_indev_drv_init(&indev_drv_tp);
    indev_drv_tp.type = LV_INDEV_TYPE_POINTER;
    indev_drv_tp.read_cb = sdl_mouse_read;
    indev_drv_tp.long_press_time = 500;
    indev_drv_tp.long_press_repeat_time = 250;
    lv_indev_drv_register(&indev_drv_tp);

    knob_gui();

    nvs_set_players_to_track(4);
    if (do_random_log) sim_populate_random_log();
    if (start_welcome) {
        open_welcome_game_screen();
    } else {
        back_to_main();
    }

    last_tick = SDL_GetTicks();

#ifdef __EMSCRIPTEN__
    emscripten_set_main_loop(main_loop, 0, 1);
#else
    while (!quit) {
        main_loop();
    }

    SDL_DestroyTexture(texture);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
#endif

    return 0;
}

static void handle_sdl_events(void)
{
    SDL_Event event;

    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_QUIT) {
            quit = true;
        } else if (event.type == SDL_MOUSEBUTTONDOWN || event.type == SDL_MOUSEBUTTONUP || event.type == SDL_MOUSEMOTION) {
            /* Handled by sdl_mouse_read */
        } else if (event.type == SDL_MOUSEWHEEL) {
            if (event.wheel.y > 0) {
                knob_change(KNOB_RIGHT);
            } else if (event.wheel.y < 0) {
                knob_change(KNOB_LEFT);
            }
        } else if (event.type == SDL_KEYDOWN) {
            if (event.key.keysym.sym == SDLK_RIGHT) {
                knob_change(KNOB_RIGHT);
            } else if (event.key.keysym.sym == SDLK_LEFT) {
                knob_change(KNOB_LEFT);
            } else if (event.key.keysym.sym == SDLK_UP) {
                knob_notify_swipe_up();
            } else if (event.key.keysym.sym == SDLK_DOWN) {
                knob_notify_swipe_down();
            } else if (event.key.keysym.sym == SDLK_l) {
                knob_notify_swipe_left();
            } else if (event.key.keysym.sym == SDLK_r) {
                knob_notify_swipe_right();
            } else if (event.key.keysym.sym == SDLK_b) {
                sim_set_board(sim_board_is_k718() ? "k518" : "k718");
                board_detect();
                volume_apply();
                update_window_title();
                sim_print_hw_summary();
            } else if (event.key.keysym.sym == SDLK_c) {
                sim_usb_connected = !sim_usb_connected;
                update_battery_measurement(true);
                refresh_battery_ui();
                update_window_title();
            } else if (event.key.keysym.sym == SDLK_ESCAPE) {
                quit = true;
            }
        }
    }
}

void sdl_mouse_read(lv_indev_drv_t * drv, lv_indev_data_t * data)
{
    int raw_x, raw_y;
    int x, y;
    int lx, ly;
    uint32_t buttons = SDL_GetMouseState(&raw_x, &raw_y);
    (void)drv;

    x = raw_x - BEZEL_PAD;
    y = raw_y - BEZEL_PAD;
    if (x < 0) x = 0;
    if (x >= SCREEN_W) x = SCREEN_W - 1;
    if (y < 0) y = 0;
    if (y >= SCREEN_H) y = SCREEN_H - 1;

    /* Window coords are "physical panel" coords; map back to LVGL's logical
       space (inverse of the sim_flush_cb remap), like the touch controller
       does on hardware. */
    switch (sim_display_rotation) {
    case 1:  lx = y;                ly = SCREEN_W - 1 - x; break;
    case 2:  lx = SCREEN_W - 1 - x; ly = SCREEN_H - 1 - y; break;
    case 3:  lx = SCREEN_H - 1 - y; ly = x;                break;
    default: lx = x;                ly = y;                break;
    }

    data->point.x = (lv_coord_t)lx;
    data->point.y = (lv_coord_t)ly;
    data->state = (buttons & SDL_BUTTON(SDL_BUTTON_LEFT)) ? LV_INDEV_STATE_PR : LV_INDEV_STATE_REL;
}

