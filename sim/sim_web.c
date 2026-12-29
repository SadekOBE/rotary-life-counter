#include <emscripten.h>
#include <lvgl.h>
#include "sim_stubs.h"
#include "board_detect.h"
#include "knobby_ota.h"
#include "knobby_audio.h"
#include "knobby_leds.h"
#include "knob.h"
#include "hw.h"
#include "storage.h"
#include "game.h"
#include "ui_1p.h"
#include "ui_mp.h"
#include "welcome.h"
#include "game_registry.h"
#include "settings.h"
#include "profiles.h"
#include "net_sync.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define SCREEN_W 360
#define SCREEN_H 360

static uint8_t rgba_fb[SCREEN_W * SCREEN_H * 4];
static lv_color_t draw_buf_data[SCREEN_W * 72];
static lv_disp_draw_buf_t draw_buf;
static lv_disp_drv_t disp_drv;
static int fb_dirty = 1;

static int ptr_x = SCREEN_W / 2;
static int ptr_y = SCREEN_H / 2;
static int ptr_pressed = 0;

extern void reset_all_values(void);

static void web_flush_cb(lv_disp_drv_t *drv, const lv_area_t *area, lv_color_t *color_p)
{
    int x, y;
    for (y = area->y1; y <= area->y2; y++) {
        for (x = area->x1; x <= area->x2; x++) {
            int dx, dy;
            switch (sim_display_rotation) {
            case 1:  dx = SCREEN_W - 1 - y; dy = x;                break;
            case 2:  dx = SCREEN_W - 1 - x; dy = SCREEN_H - 1 - y; break;
            case 3:  dx = y;                dy = SCREEN_H - 1 - x; break;
            default: dx = x;                dy = y;                break;
            }
            lv_color_t c = *color_p++;
            int idx = (dy * SCREEN_W + dx) * 4;
            rgba_fb[idx + 0] = (uint8_t)((c.ch.red * 255) / 31);
            rgba_fb[idx + 1] = (uint8_t)((c.ch.green * 255) / 63);
            rgba_fb[idx + 2] = (uint8_t)((c.ch.blue * 255) / 31);
            rgba_fb[idx + 3] = 255;
        }
    }
    fb_dirty = 1;
    lv_disp_flush_ready(drv);
}

static void web_pointer_read(lv_indev_drv_t *drv, lv_indev_data_t *data)
{
    int x = ptr_x;
    int y = ptr_y;
    int lx, ly;
    (void)drv;

    if (x < 0) x = 0;
    if (x >= SCREEN_W) x = SCREEN_W - 1;
    if (y < 0) y = 0;
    if (y >= SCREEN_H) y = SCREEN_H - 1;

    switch (sim_display_rotation) {
    case 1:  lx = y;                ly = SCREEN_W - 1 - x; break;
    case 2:  lx = SCREEN_W - 1 - x; ly = SCREEN_H - 1 - y; break;
    case 3:  lx = SCREEN_H - 1 - y; ly = x;                break;
    default: lx = x;                ly = y;                break;
    }

    data->point.x = (lv_coord_t)lx;
    data->point.y = (lv_coord_t)ly;
    data->state = ptr_pressed ? LV_INDEV_STATE_PR : LV_INDEV_STATE_REL;
}

static float battery_pct_to_voltage(int pct)
{
    static const float volts[] = { 3.35f, 3.55f, 3.68f, 3.74f, 3.80f, 3.88f, 3.96f, 4.06f, 4.18f };
    static const int   pcts[]  = { 0,     5,     12,    22,    34,    48,    64,    82,    100   };
    int n = (int)(sizeof(pcts) / sizeof(pcts[0]));
    if (pct <= 0) return volts[0];
    if (pct >= 100) return volts[n - 1];
    for (int i = 0; i < n - 1; i++) {
        if (pct >= pcts[i] && pct <= pcts[i + 1]) {
            float t = (float)(pct - pcts[i]) / (float)(pcts[i + 1] - pcts[i]);
            return volts[i] + t * (volts[i + 1] - volts[i]);
        }
    }
    return 4.0f;
}

EMSCRIPTEN_KEEPALIVE
void web_init(int initial_k718)
{
    memset(rgba_fb, 0, sizeof(rgba_fb));
    sim_set_board(initial_k718 ? "k718" : "k518");
    sim_battery_voltage = battery_pct_to_voltage(78);
    sim_usb_connected = false;
    board_detect();

    lv_init();
    lv_disp_draw_buf_init(&draw_buf, draw_buf_data, NULL, SCREEN_W * 72);
    lv_disp_drv_init(&disp_drv);
    disp_drv.hor_res = SCREEN_W;
    disp_drv.ver_res = SCREEN_H;
    disp_drv.flush_cb = web_flush_cb;
    disp_drv.draw_buf = &draw_buf;
    lv_disp_drv_register(&disp_drv);

    static lv_indev_drv_t indev_drv_tp;
    lv_indev_drv_init(&indev_drv_tp);
    indev_drv_tp.type = LV_INDEV_TYPE_POINTER;
    indev_drv_tp.read_cb = web_pointer_read;
    indev_drv_tp.long_press_time = 500;
    indev_drv_tp.long_press_repeat_time = 250;
    lv_indev_drv_register(&indev_drv_tp);

    knob_gui();
    nvs_set_players_to_track(4);
    open_welcome_game_screen();
    lv_timer_handler();
    lv_refr_now(NULL);
}

EMSCRIPTEN_KEEPALIVE
int web_step(uint32_t dt_ms)
{
    if (dt_ms > 100) dt_ms = 100;
    if (dt_ms > 0) {
        sim_tick_advance(dt_ms);
    }
    lv_timer_handler();
    knob_process_pending();
    int was_dirty = fb_dirty;
    fb_dirty = 0;
    return was_dirty;
}

EMSCRIPTEN_KEEPALIVE
uintptr_t web_get_fb_ptr(void)
{
    return (uintptr_t)rgba_fb;
}

EMSCRIPTEN_KEEPALIVE
void web_pointer_event(int x, int y, int pressed)
{
    ptr_x = x;
    ptr_y = y;
    ptr_pressed = pressed ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE
void web_knob_turn(int dir)
{
    if (dir > 0) {
        knob_change(KNOB_RIGHT);
    } else if (dir < 0) {
        knob_change(KNOB_LEFT);
    }
}

EMSCRIPTEN_KEEPALIVE
void web_swipe(int dir)
{
    switch (dir) {
    case 0: knob_notify_swipe_left();  break;
    case 1: knob_notify_swipe_right(); break;
    case 2: knob_notify_swipe_up();    break;
    case 3: knob_notify_swipe_down();  break;
    default: break;
    }
}

EMSCRIPTEN_KEEPALIVE
void web_set_board(int is_k718)
{
    sim_set_board(is_k718 ? "k718" : "k518");
    board_detect();
    volume_apply();
    if (lv_scr_act() == screen_multiplayer) {
        refresh_multiplayer_ui();
    } else if (lv_scr_act() == screen_ota_update) {
        open_ota_screen();
    } else {
        refresh_settings_pages_ui();
    }
    lv_refr_now(NULL);
}

EMSCRIPTEN_KEEPALIVE
int web_get_board_is_k718(void)
{
    return sim_board_is_k718() ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE
const char *web_get_board_name(void)
{
    return knobby_ota_get_board_name();
}

EMSCRIPTEN_KEEPALIVE
const char *web_get_fw_version(void)
{
    return KNOBBY_FW_VERSION;
}

EMSCRIPTEN_KEEPALIVE
int web_get_led_count(void)
{
    return sim_led_count;
}

EMSCRIPTEN_KEEPALIVE
uintptr_t web_get_led_ptr(void)
{
    return (uintptr_t)sim_led_rgb;
}

EMSCRIPTEN_KEEPALIVE
void web_set_battery_pct(int pct)
{
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    sim_battery_voltage = battery_pct_to_voltage(pct);
    update_battery_measurement(true);
    refresh_battery_ui();
    lv_refr_now(NULL);
}

EMSCRIPTEN_KEEPALIVE
void web_set_usb_charging(int charging)
{
    sim_usb_connected = (charging != 0);
    update_battery_measurement(true);
    refresh_battery_ui();
    lv_refr_now(NULL);
}

EMSCRIPTEN_KEEPALIVE
void web_set_ota_update(int enabled)
{
    if (enabled) {
        sim_set_ota_update("v0.57", "Simulated OTA update available");
    } else {
        sim_set_ota_update(NULL, NULL);
    }
    if (lv_scr_act() == screen_welcome_game) {
        open_welcome_game_screen();
    } else if (lv_scr_act() == screen_ota_update) {
        open_ota_screen();
    }
    lv_refr_now(NULL);
}

EMSCRIPTEN_KEEPALIVE
void web_set_boot_sync_demo(int stage, int art_done, int art_total)
{
    if (stage < 0 || stage > BOOT_SYNC_UPDATE_REQUIRED) stage = 0;
    profiles_sim_set_boot_sync((boot_sync_stage_t)stage, art_done, art_total);
    if (lv_scr_act() == screen_welcome_game) {
        open_welcome_game_screen();
    }
    lv_refr_now(NULL);
}

EMSCRIPTEN_KEEPALIVE
int web_get_volume(void)
{
    return knobby_audio_get_volume();
}

EMSCRIPTEN_KEEPALIVE
int web_get_audio_count(void)
{
    return sim_audio_play_count;
}

EMSCRIPTEN_KEEPALIVE
int web_get_audio_last_sfx(void)
{
    return sim_audio_last_sfx;
}

EMSCRIPTEN_KEEPALIVE
const char *web_get_audio_sfx_name(int sfx)
{
    return sim_audio_sfx_name(sfx);
}

EMSCRIPTEN_KEEPALIVE
int web_get_haptic_count(void)
{
    return sim_haptic_count;
}

EMSCRIPTEN_KEEPALIVE
int web_get_haptic_last_pattern(void)
{
    return sim_haptic_last_pattern;
}

EMSCRIPTEN_KEEPALIVE
const char *web_get_haptic_pattern_name(int pattern)
{
    return sim_haptic_pattern_name(pattern);
}

EMSCRIPTEN_KEEPALIVE
void web_set_espnow_seat(int seat)
{
    int track = nvs_get_players_to_track();
    if (seat >= 0 && seat < MAX_DISPLAY_PLAYERS) {
        if (net_sync_status() == NET_SYNC_OFF) {
            net_sync_start_game();
        }
        net_sync_set_local_seat(seat);
    } else {
        net_sync_leave_game();
    }
    if (track >= 2 && track <= MAX_DISPLAY_PLAYERS) {
        rebuild_multiplayer_layout(track);
    }
    if (lv_scr_act() == screen_multiplayer) {
        refresh_multiplayer_ui();
    }
    lv_timer_handler();
    lv_refr_now(NULL);
}

EMSCRIPTEN_KEEPALIVE
int web_get_espnow_seat(void)
{
    if (net_sync_status() == NET_SYNC_OFF) return -1;
    return net_sync_get_local_seat();
}

EMSCRIPTEN_KEEPALIVE
int web_get_sync_code(void)
{
    return net_sync_code();
}

EMSCRIPTEN_KEEPALIVE
void web_bridge_enter_live(uint32_t session_id)
{
    match_setup_pending = true;
    profiles_set_host_setup_pending(false);
    sim_bridge_enter_live(session_id);
    open_welcome_join_screen();
    lv_timer_handler();
    lv_refr_now(NULL);
}

EMSCRIPTEN_KEEPALIVE
int web_bridge_apply_snapshot(uintptr_t ptr, int len)
{
    if (ptr == 0 || len <= 0) return 0;
    int ok = sim_bridge_apply_snapshot((const uint8_t *)ptr, (uint32_t)len);
    if (ok) {
        lv_timer_handler();
        lv_refr_now(NULL);
    }
    return ok;
}

EMSCRIPTEN_KEEPALIVE
void web_jump_screen(int screen_id)
{
    switch (screen_id) {
    case 0:
        open_welcome_game_screen();
        break;
    case 1:
        match_setup_pending = false;
        nvs_set_players_to_track(1);
        reset_all_values();
        back_to_main();
        break;
    case 2:
        match_setup_pending = false;
        nvs_set_num_players(2);
        nvs_set_players_to_track(2);
        reset_all_values();
        rebuild_multiplayer_layout(2);
        back_to_main();
        break;
    case 3:
        match_setup_pending = false;
        nvs_set_num_players(4);
        nvs_set_players_to_track(4);
        reset_all_values();
        rebuild_multiplayer_layout(4);
        back_to_main();
        break;
    case 4:
        match_setup_pending = false;
        nvs_set_num_players(6);
        nvs_set_players_to_track(6);
        reset_all_values();
        rebuild_multiplayer_layout(6);
        back_to_main();
        break;
    case 5:
        refresh_settings_pages_ui();
        lv_scr_load(settings_pages[0]);
        break;
    case 6:
        open_volume_screen();
        break;
    case 7:
        open_battery_screen();
        break;
    case 8:
        open_ota_screen();
        break;
    case 9:
        match_setup_pending = false;
        nvs_set_num_players(3);
        nvs_set_players_to_track(3);
        reset_all_values();
        rebuild_multiplayer_layout(3);
        back_to_main();
        break;
    case 10:
        match_setup_pending = false;
        nvs_set_num_players(5);
        nvs_set_players_to_track(5);
        reset_all_values();
        rebuild_multiplayer_layout(5);
        back_to_main();
        break;
    case 11: {
        const game_mod_t *rm = game_registry_find_by_id(GAME_ID_ROOT);
        if (rm != NULL && rm->enter != NULL) {
            game_registry_set_active(rm);
            rm->enter();
        }
        break;
    }
    default:
        break;
    }
    lv_timer_handler();
    lv_refr_now(NULL);
}
