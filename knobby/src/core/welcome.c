/* 2-Step Welcome Flow:
 *   1) Game Selector (icon-only; MTG card-back icon, ready for future games)
 *   2) Mode Selector (Host ESP-NOW / Join ESP-NOW / Single Device)
 *   3) Join & Seat Picker (discovers host, lets player claim seat P1..P6) */

#include "welcome.h"
#include "game_registry.h"
#include "ff6_theme.h"
#include "../mods/mtg/game.h"
#include "hw.h"
#include "net_sync.h"
#include "../mods/mtg/profiles.h"
#include "storage.h"
#include "../mods/mtg/ui_mp.h"
#include "../mods/mtg/ui_1p.h"
#include "settings.h"
#include <stdio.h>
#include <string.h>

#include "../../knobby_haptics.h"
#include "../../knobby_leds.h"
#include "../../knobby_ota.h"

lv_obj_t *screen_welcome_game = NULL;
lv_obj_t *screen_welcome_mode = NULL;
lv_obj_t *screen_welcome_join = NULL;

static lv_obj_t *join_status_lbl = NULL;
static lv_obj_t *join_seat_box   = NULL;
static lv_obj_t *join_seat_btns[MAX_DISPLAY_PLAYERS];
static lv_obj_t *join_seat_lbls[MAX_DISPLAY_PLAYERS];
static lv_obj_t *join_enter_btn  = NULL;
static lv_obj_t *join_enter_lbl  = NULL;
static lv_obj_t *join_deck_btn   = NULL;
static lv_timer_t *join_poll_timer = NULL;
static int join_dots = 0;
static lv_obj_t *welcome_ota_pill_game = NULL;
static lv_obj_t *welcome_ota_lbl_game  = NULL;
static lv_obj_t *welcome_ota_pill_mode = NULL;
static lv_obj_t *welcome_ota_lbl_mode  = NULL;
static lv_obj_t *welcome_batt_pill     = NULL;
static lv_obj_t *welcome_batt_lbl      = NULL;
static lv_obj_t *welcome_sync_pill     = NULL;
static lv_obj_t *welcome_sync_bar      = NULL;
static lv_obj_t *welcome_sync_lbl      = NULL;
static lv_obj_t *welcome_page_dot      = NULL; /* Carousel dot bar container */
static lv_obj_t *welcome_game_hdr      = NULL;
static lv_obj_t *welcome_game_cards[GAME_MOD_MAX];
static lv_obj_t *welcome_game_dots[GAME_MOD_MAX];
static lv_obj_t *welcome_prev_btn      = NULL;
static lv_obj_t *welcome_next_btn      = NULL;
static int       welcome_carousel_idx  = 0;
static lv_timer_t *welcome_ota_timer   = NULL;

/* ---------- Helpers ---------- */

static void style_welcome_bg(lv_obj_t *scr)
{
    lv_obj_set_size(scr, 360, 360);
    lv_obj_set_style_bg_color(scr, lv_color_hex(FF6_BG_TOP), 0);
    lv_obj_set_style_bg_grad_color(scr, lv_color_hex(0x040914), 0);
    lv_obj_set_style_bg_grad_dir(scr, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(scr, 0, 0);
    lv_obj_set_scrollbar_mode(scr, LV_SCROLLBAR_MODE_OFF);
}

/* ---------- Events ---------- */

static void cb_open_ota_from_welcome(lv_event_t *e)
{
    (void)e;
    knobby_haptics_play(HAPTIC_TICK);
    if (welcome_ota_timer != NULL) lv_timer_pause(welcome_ota_timer);
    open_ota_screen();
}

static void refresh_welcome_ota_pills(void)
{
    static int8_t last_avail = -1;
    static char last_text[40] = "";

    bool avail = knobby_ota_update_available();
    char rlbl[24] = "";
    char text[40] = "";
    if (avail) {
        knobby_ota_get_remote_label(rlbl, sizeof(rlbl));
        if (rlbl[0] != '\0') {
            snprintf(text, sizeof(text), LV_SYMBOL_DOWNLOAD " Update %s!", rlbl);
        } else {
            snprintf(text, sizeof(text), LV_SYMBOL_DOWNLOAD " Update Ready!");
        }
    }
    if (last_avail == (int8_t)(avail ? 1 : 0) && strcmp(last_text, text) == 0) {
        return;
    }
    last_avail = avail ? 1 : 0;
    strncpy(last_text, text, sizeof(last_text) - 1);
    last_text[sizeof(last_text) - 1] = '\0';

    if (welcome_ota_pill_game != NULL) {
        if (avail) {
            if (welcome_ota_lbl_game != NULL) lv_label_set_text(welcome_ota_lbl_game, text);
            lv_obj_clear_flag(welcome_ota_pill_game, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(welcome_ota_pill_game, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (welcome_ota_pill_mode != NULL) {
        if (avail) {
            if (welcome_ota_lbl_mode != NULL) lv_label_set_text(welcome_ota_lbl_mode, text);
            lv_obj_clear_flag(welcome_ota_pill_mode, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(welcome_ota_pill_mode, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static void refresh_welcome_battery(void)
{
    static char last_buf[24] = "";
    static uint32_t last_accent = 0xFFFFFFFFUL;
    static uint32_t last_border = 0xFFFFFFFFUL;

    if (welcome_batt_pill == NULL || welcome_batt_lbl == NULL) return;

    int pct = read_battery_percent();
    bool chg = battery_is_charging();
    bool full = battery_is_full();
    char buf[24];
    uint32_t accent;
    uint32_t border_hex;

    if (chg) {
        if (full) {
            accent = 0x30D158;
            border_hex = 0x30D158;
            snprintf(buf, sizeof(buf), LV_SYMBOL_CHARGE " 100%%");
        } else if (pct >= 0) {
            accent = FF6_CYAN;
            border_hex = FF6_CYAN;
            snprintf(buf, sizeof(buf), LV_SYMBOL_CHARGE " %d%%", pct);
        } else {
            accent = FF6_CYAN;
            border_hex = FF6_CYAN;
            snprintf(buf, sizeof(buf), LV_SYMBOL_CHARGE " Charging");
        }
    } else if (pct < 0) {
        accent = 0x98989F;
        border_hex = FF6_BORDER_MUTED;
        snprintf(buf, sizeof(buf), LV_SYMBOL_BATTERY_EMPTY " --%%");
    } else {
        const char *sym;
        if (pct >= 85) {
            sym = LV_SYMBOL_BATTERY_FULL;
        } else if (pct >= 60) {
            sym = LV_SYMBOL_BATTERY_3;
        } else if (pct >= 35) {
            sym = LV_SYMBOL_BATTERY_2;
        } else if (pct > LOW_BATTERY_INDICATOR_PCT) {
            sym = LV_SYMBOL_BATTERY_1;
        } else {
            sym = LV_SYMBOL_BATTERY_EMPTY;
        }

        if (pct <= LOW_BATTERY_INDICATOR_PCT) {
            accent = 0xFF453A;
        } else if (pct < 30) {
            accent = 0xFF9F0A;
        } else {
            accent = 0x30D158;
        }
        border_hex = accent;
        snprintf(buf, sizeof(buf), "%s %d%%", sym, pct);
    }

    if (strcmp(last_buf, buf) == 0 && last_accent == accent && last_border == border_hex) {
        return;
    }
    strncpy(last_buf, buf, sizeof(last_buf) - 1);
    last_buf[sizeof(last_buf) - 1] = '\0';
    last_accent = accent;
    last_border = border_hex;

    lv_label_set_text(welcome_batt_lbl, buf);
    lv_obj_set_style_text_color(welcome_batt_lbl, lv_color_hex(accent), 0);
    lv_obj_set_style_border_color(welcome_batt_pill, lv_color_hex(border_hex), 0);
}

static void cb_open_battery_from_welcome(lv_event_t *e)
{
    (void)e;
    knobby_haptics_play(HAPTIC_TICK);
    if (welcome_ota_timer != NULL) lv_timer_pause(welcome_ota_timer);
    open_battery_screen();
}

static void cb_welcome_sync_pill_click(lv_event_t *e)
{
    (void)e;
    if (knobby_ota_update_available()) {
        cb_open_ota_from_welcome(NULL);
    }
}

static void refresh_welcome_sync_pill(void)
{
    static int last_st = -1;
    static int last_pct = -1;
    static char last_msg[40] = "";

    if (welcome_sync_pill == NULL || welcome_sync_lbl == NULL) return;

    char msg[40] = {0};
    int pct = 0;
    boot_sync_stage_t st = profiles_get_boot_sync_progress(msg, sizeof(msg), &pct);

    if (st == BOOT_SYNC_NONE || msg[0] == '\0') {
        if (last_st == (int)BOOT_SYNC_NONE && last_msg[0] == '\0') return;
        last_st = (int)BOOT_SYNC_NONE;
        last_pct = 0;
        last_msg[0] = '\0';
        lv_obj_add_flag(welcome_sync_pill, LV_OBJ_FLAG_HIDDEN);
        if (welcome_page_dot != NULL) lv_obj_clear_flag(welcome_page_dot, LV_OBJ_FLAG_HIDDEN);
        return;
    }

    if (last_st == (int)st && last_pct == pct && strcmp(last_msg, msg) == 0) {
        return;
    }
    last_st = (int)st;
    last_pct = pct;
    strncpy(last_msg, msg, sizeof(last_msg) - 1);
    last_msg[sizeof(last_msg) - 1] = '\0';

    uint32_t border_hex = FF6_CYAN;
    uint32_t fill_hex   = 0x0E4A6B;
    uint32_t text_hex   = 0xE8F6FF;

    switch (st) {
    case BOOT_SYNC_WIFI_SCAN:
    case BOOT_SYNC_WIFI_CONNECT:
        border_hex = 0x38BDF8;
        fill_hex   = 0x164E63;
        text_hex   = 0xE0F2FE;
        break;
    case BOOT_SYNC_OTA:
        border_hex = FF6_CYAN;
        fill_hex   = 0x0E4A6B;
        text_hex   = 0xE8F6FF;
        break;
    case BOOT_SYNC_UPDATE_REQUIRED:
        border_hex = 0xFF9F0A;
        fill_hex   = 0x4A2B06;
        text_hex   = 0xFFE599;
        break;
    case BOOT_SYNC_ART:
        border_hex = 0xFFD60A;
        fill_hex   = 0x523E08;
        text_hex   = 0xFFF4CC;
        break;
    case BOOT_SYNC_DONE:
        border_hex = 0x30D158;
        fill_hex   = 0x134B32;
        text_hex   = 0x86EFAC;
        break;
    case BOOT_SYNC_OFFLINE:
        border_hex = FF6_BORDER_MUTED;
        fill_hex   = 0x1C2433;
        text_hex   = 0x98989F;
        break;
    default:
        break;
    }

    if (st == BOOT_SYNC_UPDATE_REQUIRED) {
        lv_obj_add_flag(welcome_sync_pill, LV_OBJ_FLAG_CLICKABLE);
    } else {
        lv_obj_clear_flag(welcome_sync_pill, LV_OBJ_FLAG_CLICKABLE);
    }

    lv_obj_set_style_border_color(welcome_sync_pill, lv_color_hex(border_hex), 0);
    if (welcome_sync_bar != NULL) {
        lv_obj_set_style_bg_color(welcome_sync_bar, lv_color_hex(fill_hex), LV_PART_INDICATOR);
        lv_bar_set_value(welcome_sync_bar, pct, LV_ANIM_OFF);
    }
    lv_label_set_text(welcome_sync_lbl, msg);
    lv_obj_set_style_text_color(welcome_sync_lbl, lv_color_hex(text_hex), 0);
    lv_obj_clear_flag(welcome_sync_pill, LV_OBJ_FLAG_HIDDEN);
    if (welcome_page_dot != NULL) lv_obj_add_flag(welcome_page_dot, LV_OBJ_FLAG_HIDDEN);
}

static bool welcome_boot_sync_fast(void)
{
    boot_sync_stage_t st = profiles_get_boot_sync_progress(NULL, 0, NULL);
    return (st != BOOT_SYNC_NONE && st != BOOT_SYNC_OFFLINE);
}

static void welcome_ota_timer_cb(lv_timer_t *t)
{
    lv_obj_t *act = lv_scr_act();
    if (act != screen_welcome_game && act != screen_welcome_mode) {
        if (welcome_ota_timer != NULL) lv_timer_pause(welcome_ota_timer);
        return;
    }
    refresh_welcome_ota_pills();
    if (act == screen_welcome_game) {
        refresh_welcome_battery();
        refresh_welcome_sync_pill();
    }
    if (t != NULL) {
        bool fast = (act == screen_welcome_game && welcome_boot_sync_fast());
        lv_timer_set_period(t, fast ? 500 : 2000);
    }
}

static lv_obj_t *make_ota_badge_pill(lv_obj_t *parent, lv_align_t align, lv_coord_t y_ofs,
                                     lv_coord_t h, lv_obj_t **out_lbl)
{
    lv_obj_t *pill = lv_btn_create(parent);
    lv_obj_remove_style_all(pill);
    lv_obj_set_size(pill, 160, h);
    lv_obj_align(pill, align, 0, y_ofs);
    lv_obj_set_style_radius(pill, h / 2, 0);
    lv_obj_set_style_bg_color(pill, lv_color_hex(0x0E3559), 0);
    lv_obj_set_style_bg_opa(pill, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(pill, 2, 0);
    lv_obj_set_style_border_color(pill, lv_color_hex(FF6_CYAN), 0);
    lv_obj_set_style_shadow_width(pill, 12, 0);
    lv_obj_set_style_shadow_color(pill, lv_color_hex(FF6_CYAN), 0);
    lv_obj_set_style_shadow_opa(pill, LV_OPA_40, 0);
    lv_obj_add_event_cb(pill, cb_open_ota_from_welcome, LV_EVENT_CLICKED, NULL);
    lv_obj_add_flag(pill, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *lbl = lv_label_create(pill);
    lv_label_set_text(lbl, LV_SYMBOL_DOWNLOAD " Update Ready!");
    lv_obj_set_style_text_font(lbl, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(lbl, lv_color_hex(0x9DF6FF), 0);
    lv_obj_center(lbl);
    if (out_lbl != NULL) *out_lbl = lbl;
    return pill;
}

static void cb_open_settings_from_welcome(lv_event_t *e)
{
    (void)e;
    knobby_haptics_play(HAPTIC_TICK);
    if (welcome_ota_timer != NULL) lv_timer_pause(welcome_ota_timer);
    open_settings_from_welcome();
}

static void welcome_carousel_refresh(void)
{
    int count = game_registry_count();
    if (count <= 0) return;
    if (welcome_carousel_idx < 0 || welcome_carousel_idx >= count) {
        welcome_carousel_idx = 0;
    }

    const game_mod_t *cur = game_registry_get(welcome_carousel_idx);
    uint32_t accent = (cur != NULL && cur->accent_hex != 0) ? cur->accent_hex : FF6_CYAN;

    if (welcome_game_hdr != NULL) {
        if (count > 1 && cur != NULL && cur->short_name != NULL && cur->short_name[0] != '\0') {
            lv_label_set_text(welcome_game_hdr, cur->short_name);
            lv_obj_set_style_text_color(welcome_game_hdr, lv_color_hex(accent), 0);
        } else {
            lv_label_set_text(welcome_game_hdr, "SELECT GAME");
            lv_obj_set_style_text_color(welcome_game_hdr, lv_color_hex(FF6_CYAN), 0);
        }
    }

    for (int i = 0; i < count && i < GAME_MOD_MAX; i++) {
        if (welcome_game_cards[i] != NULL) {
            if (i == welcome_carousel_idx) {
                lv_obj_clear_flag(welcome_game_cards[i], LV_OBJ_FLAG_HIDDEN);
            } else {
                lv_obj_add_flag(welcome_game_cards[i], LV_OBJ_FLAG_HIDDEN);
            }
        }
        if (welcome_game_dots[i] != NULL) {
            bool active = (i == welcome_carousel_idx);
            lv_obj_set_size(welcome_game_dots[i], active ? 8 : 6, active ? 8 : 6);
            lv_obj_set_style_bg_color(welcome_game_dots[i],
                active ? lv_color_hex(accent) : lv_color_hex(0x475569), 0);
        }
    }

    if (welcome_prev_btn != NULL) {
        if (count > 1) lv_obj_clear_flag(welcome_prev_btn, LV_OBJ_FLAG_HIDDEN);
        else           lv_obj_add_flag(welcome_prev_btn, LV_OBJ_FLAG_HIDDEN);
    }
    if (welcome_next_btn != NULL) {
        if (count > 1) lv_obj_clear_flag(welcome_next_btn, LV_OBJ_FLAG_HIDDEN);
        else           lv_obj_add_flag(welcome_next_btn, LV_OBJ_FLAG_HIDDEN);
    }
}

void welcome_carousel_step(int delta)
{
    int count = game_registry_count();
    if (count <= 1 || delta == 0) return;
    welcome_carousel_idx = (welcome_carousel_idx + delta) % count;
    if (welcome_carousel_idx < 0) welcome_carousel_idx += count;
    welcome_carousel_refresh();
}

static void cb_carousel_step_btn(lv_event_t *e)
{
    int delta = (int)(intptr_t)lv_event_get_user_data(e);
    knobby_haptics_play(HAPTIC_TICK);
    welcome_carousel_step(delta);
}

static void cb_select_active_game(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    const game_mod_t *mod = game_registry_get(idx);
    if (mod == NULL) return;
    knobby_haptics_play(HAPTIC_TICK);
    game_registry_set_active(mod);
    if (mod->enter != NULL) {
        mod->enter();
    }
}

static void cb_mode_back(lv_event_t *e)
{
    (void)e;
    knobby_haptics_play(HAPTIC_TICK);
    open_welcome_game_screen();
}

static void cb_mode_host(lv_event_t *e)
{
    (void)e;
    knobby_haptics_play(HAPTIC_TURN_PASS);
    profiles_cancel_boot_sync();
    net_sync_leave_game();
    match_setup_pending = true;
    profiles_set_host_setup_pending(true);
    open_match_setup_screen();
}

static void cb_mode_join(lv_event_t *e)
{
    (void)e;
    knobby_haptics_play(HAPTIC_TICK);
    profiles_cancel_boot_sync();
    match_setup_pending = true;
    profiles_set_host_setup_pending(false);
    net_sync_join_game();
    open_welcome_join_screen();
}

static void cb_mode_single(lv_event_t *e)
{
    (void)e;
    knobby_haptics_play(HAPTIC_TICK);
    profiles_set_host_setup_pending(false);
    net_sync_leave_game();
    net_sync_set_local_seat(-1);
    open_match_setup_screen();
}

static void cb_join_cancel(lv_event_t *e)
{
    (void)e;
    knobby_haptics_play(HAPTIC_TICK);
    if (join_poll_timer != NULL) lv_timer_pause(join_poll_timer);
    net_sync_leave_game();
    open_welcome_mode_screen();
}

static void refresh_join_screen(void)
{
    int st = net_sync_status();
    int code = net_sync_code();
    int track = nvs_get_players_to_track();
    int my_seat = net_sync_get_local_seat();
    uint8_t claims = net_sync_get_seat_claims();

    if (track < 2) track = 4;
    if (track > MAX_DISPLAY_PLAYERS) track = MAX_DISPLAY_PLAYERS;

    if (st == NET_SYNC_JOINING) {
        static const char *dots[4] = {"", ".", "..", "..."};
        char buf[48];
        snprintf(buf, sizeof(buf), "Searching for Host%s", dots[join_dots & 3]);
        if (join_status_lbl != NULL) {
            lv_label_set_text(join_status_lbl, buf);
            lv_obj_set_style_text_color(join_status_lbl, lv_color_hex(FF6_CYAN), 0);
        }
        if (join_seat_box != NULL) lv_obj_add_flag(join_seat_box, LV_OBJ_FLAG_HIDDEN);
        if (join_enter_btn != NULL) lv_obj_add_flag(join_enter_btn, LV_OBJ_FLAG_HIDDEN);
        if (join_deck_btn != NULL) lv_obj_add_flag(join_deck_btn, LV_OBJ_FLAG_HIDDEN);
        return;
    }

    if (st == NET_SYNC_OFF) {
        if (join_status_lbl != NULL) {
            lv_label_set_text(join_status_lbl, "No Host Found.\nTap Back to retry.");
            lv_obj_set_style_text_color(join_status_lbl, lv_color_hex(FF6_RED), 0);
        }
        if (join_seat_box != NULL) lv_obj_add_flag(join_seat_box, LV_OBJ_FLAG_HIDDEN);
        if (join_enter_btn != NULL) lv_obj_add_flag(join_enter_btn, LV_OBJ_FLAG_HIDDEN);
        if (join_deck_btn != NULL) lv_obj_add_flag(join_deck_btn, LV_OBJ_FLAG_HIDDEN);
        return;
    }

    /* Joined! Show table code & seat buttons */
    if (join_status_lbl != NULL) {
        char buf[64];
        snprintf(buf, sizeof(buf), "Joined Table #%04d\nChoose Your Seat", code >= 0 ? code : 0);
        lv_label_set_text(join_status_lbl, buf);
        lv_obj_set_style_text_color(join_status_lbl, lv_color_hex(0x64FF96), 0);
    }
    if (join_seat_box != NULL) {
        lv_obj_clear_flag(join_seat_box, LV_OBJ_FLAG_HIDDEN);
        bool grid = (track > 4);
        lv_obj_set_flex_flow(join_seat_box, grid ? LV_FLEX_FLOW_ROW_WRAP : LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(join_seat_box, 6, 0);
        lv_obj_set_style_pad_column(join_seat_box, grid ? 6 : 0, 0);
    }

    for (int i = 0; i < MAX_DISPLAY_PLAYERS; i++) {
        if (join_seat_btns[i] == NULL || join_seat_lbls[i] == NULL) continue;
        if (i >= track) {
            lv_obj_add_flag(join_seat_btns[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        bool grid = (track > 4);
        lv_obj_set_size(join_seat_btns[i], grid ? 116 : 232, grid ? 48 : 34);
        lv_obj_set_style_text_font(join_seat_lbls[i],
                                   grid ? &lv_font_montserrat_12 : &lv_font_montserrat_14, 0);
        lv_obj_set_style_text_align(join_seat_lbls[i], LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_clear_flag(join_seat_btns[i], LV_OBJ_FLAG_HIDDEN);
        bool mine  = (my_seat == i);
        bool taken = (!mine && ((claims & (1u << i)) != 0));
        char sbuf[40];
        if (mine) {
            if (grid) snprintf(sbuf, sizeof(sbuf), "P%d (YOU)\n%s", i + 1, player_names[i]);
            else      snprintf(sbuf, sizeof(sbuf), "P%d: %s (YOU)", i + 1, player_names[i]);
            lv_obj_set_style_border_color(join_seat_btns[i], lv_color_hex(FF6_CYAN), 0);
            lv_obj_set_style_border_width(join_seat_btns[i], 2, 0);
            lv_obj_set_style_bg_color(join_seat_btns[i], lv_color_hex(0x13385C), 0);
        } else if (taken) {
            if (grid) snprintf(sbuf, sizeof(sbuf), "P%d [Taken]\n%s", i + 1, player_names[i]);
            else      snprintf(sbuf, sizeof(sbuf), "P%d: %s [Taken]", i + 1, player_names[i]);
            lv_obj_set_style_border_color(join_seat_btns[i], lv_color_hex(0x455068), 0);
            lv_obj_set_style_border_width(join_seat_btns[i], 1, 0);
            lv_obj_set_style_bg_color(join_seat_btns[i], lv_color_hex(0x141A29), 0);
        } else {
            if (grid) snprintf(sbuf, sizeof(sbuf), "P%d\n%s", i + 1, player_names[i]);
            else      snprintf(sbuf, sizeof(sbuf), "P%d: %s", i + 1, player_names[i]);
            lv_obj_set_style_border_color(join_seat_btns[i], lv_color_hex(FF6_BORDER_SILVER), 0);
            lv_obj_set_style_border_width(join_seat_btns[i], 1, 0);
            lv_obj_set_style_bg_color(join_seat_btns[i], lv_color_hex(FF6_WIN_TOP), 0);
        }
        lv_label_set_text(join_seat_lbls[i], sbuf);
    }

    if (my_seat >= 0) {
        bool started = net_sync_host_match_started();
        if (join_deck_btn != NULL) lv_obj_clear_flag(join_deck_btn, LV_OBJ_FLAG_HIDDEN);
        if (join_enter_btn != NULL) {
            lv_obj_clear_flag(join_enter_btn, LV_OBJ_FLAG_HIDDEN);
            if (started) {
                lv_obj_add_flag(join_enter_btn, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_set_style_bg_color(join_enter_btn, lv_color_hex(0x134B32), 0);
                lv_obj_set_style_border_color(join_enter_btn, lv_color_hex(0x64FF96), 0);
                if (join_enter_lbl != NULL) {
                    lv_label_set_text(join_enter_lbl, "Enter Table");
                    lv_obj_set_style_text_color(join_enter_lbl, lv_color_hex(0x64FF96), 0);
                }
            } else {
                lv_obj_clear_flag(join_enter_btn, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_set_style_bg_color(join_enter_btn, lv_color_hex(0x1C2433), 0);
                lv_obj_set_style_border_color(join_enter_btn, lv_color_hex(0x38BDF8), 0);
                if (join_enter_lbl != NULL) {
                    lv_label_set_text(join_enter_lbl, "Wait for Host");
                    lv_obj_set_style_text_color(join_enter_lbl, lv_color_hex(0x9DF6FF), 0);
                }
            }
        }
    } else {
        if (join_deck_btn != NULL) lv_obj_add_flag(join_deck_btn, LV_OBJ_FLAG_HIDDEN);
        if (join_enter_btn != NULL) lv_obj_add_flag(join_enter_btn, LV_OBJ_FLAG_HIDDEN);
    }
}

static void cb_join_pick_seat(lv_event_t *e)
{
    int seat = (int)(intptr_t)lv_event_get_user_data(e);
    if (seat < 0 || seat >= MAX_DISPLAY_PLAYERS) return;
    knobby_haptics_play(HAPTIC_TURN_PASS);
    net_sync_set_local_seat(seat);
    refresh_join_screen();
}

static void cb_join_pick_deck(lv_event_t *e)
{
    (void)e;
    int seat = net_sync_get_local_seat();
    if (seat < 0) return;
    knobby_haptics_play(HAPTIC_TICK);
    if (join_poll_timer != NULL) lv_timer_pause(join_poll_timer);
    open_seat_editor(seat);
}

static void enter_live_table_as_joiner(void)
{
    if (join_poll_timer != NULL) lv_timer_pause(join_poll_timer);
    match_setup_pending = false;
    {
        int track = nvs_get_players_to_track();
        if (track >= 2 && track <= MAX_DISPLAY_PLAYERS) {
            rebuild_multiplayer_layout(track);
        }
    }
    refresh_multiplayer_ui();
    lv_scr_load(screen_multiplayer);
}

static void cb_join_enter_table(lv_event_t *e)
{
    (void)e;
    if (!net_sync_host_match_started()) return;
    knobby_haptics_play(HAPTIC_TURN_PASS);
    enter_live_table_as_joiner();
}

void welcome_auto_enter_table_from_host(void)
{
    lv_obj_t *act = lv_scr_act();
    if (act != screen_welcome_join &&
        act != screen_table_setup &&
        act != screen_seat_editor &&
        act != screen_match_setup) {
        return;
    }
    knobby_haptics_play(HAPTIC_TURN_PASS);
    enter_live_table_as_joiner();
}

static void join_poll_cb(lv_timer_t *t)
{
    (void)t;
    if (lv_scr_act() != screen_welcome_join) {
        if (join_poll_timer != NULL) lv_timer_pause(join_poll_timer);
        return;
    }
    join_dots++;
    refresh_join_screen();
}

/* ---------- Screen Builders ---------- */

static lv_obj_t *make_mode_btn(lv_obj_t *parent, const char *title, const char *sub,
                               lv_coord_t y, uint32_t accent_hex, lv_event_cb_t cb)
{
    lv_obj_t *btn = lv_btn_create(parent);
    lv_obj_remove_style_all(btn);
    lv_obj_set_size(btn, 232, 62);
    lv_obj_set_pos(btn, 64, y);
    lv_obj_set_style_radius(btn, 14, 0);
    lv_obj_set_style_bg_color(btn, lv_color_hex(FF6_WIN_TOP), 0);
    lv_obj_set_style_bg_grad_color(btn, lv_color_hex(FF6_WIN_BOT), 0);
    lv_obj_set_style_bg_grad_dir(btn, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(btn, 2, 0);
    lv_obj_set_style_border_color(btn, lv_color_hex(accent_hex), 0);
    lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *lt = lv_label_create(btn);
    lv_label_set_text(lt, title);
    lv_obj_set_style_text_font(lt, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(lt, lv_color_hex(accent_hex), 0);
    lv_obj_align(lt, LV_ALIGN_TOP_MID, 0, 10);

    lv_obj_t *ls = lv_label_create(btn);
    lv_label_set_text(ls, sub);
    lv_obj_set_style_text_font(ls, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(ls, lv_color_hex(FF6_SUBTEXT), 0);
    lv_obj_align(ls, LV_ALIGN_BOTTOM_MID, 0, -9);

    return btn;
}

void build_welcome_screens(void)
{
    /* ---- 1. Game Selection Home Screen (dial-scrollable game carousel) ---- */
    screen_welcome_game = lv_obj_create(NULL);
    style_welcome_bg(screen_welcome_game);

    welcome_game_hdr = lv_label_create(screen_welcome_game);
    lv_label_set_text(welcome_game_hdr, "SELECT GAME");
    lv_obj_set_style_text_font(welcome_game_hdr, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(welcome_game_hdr, lv_color_hex(FF6_CYAN), 0);
    lv_obj_align(welcome_game_hdr, LV_ALIGN_TOP_MID, 0, 40);

    /* Battery life pill (below header, above game emblem; tap opens full Battery screen) */
    welcome_batt_pill = lv_btn_create(screen_welcome_game);
    lv_obj_remove_style_all(welcome_batt_pill);
    lv_obj_set_size(welcome_batt_pill, 92, 22);
    lv_obj_align(welcome_batt_pill, LV_ALIGN_TOP_MID, 0, 64);
    lv_obj_set_ext_click_area(welcome_batt_pill, 6);
    lv_obj_set_style_radius(welcome_batt_pill, 11, 0);
    lv_obj_set_style_bg_color(welcome_batt_pill, lv_color_hex(FF6_WIN_TOP), 0);
    lv_obj_set_style_bg_grad_color(welcome_batt_pill, lv_color_hex(FF6_WIN_BOT), 0);
    lv_obj_set_style_bg_grad_dir(welcome_batt_pill, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(welcome_batt_pill, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(welcome_batt_pill, 1, 0);
    lv_obj_set_style_border_color(welcome_batt_pill, lv_color_hex(FF6_BORDER_MUTED), 0);
    lv_obj_add_event_cb(welcome_batt_pill, cb_open_battery_from_welcome, LV_EVENT_CLICKED, NULL);

    welcome_batt_lbl = lv_label_create(welcome_batt_pill);
    lv_label_set_text(welcome_batt_lbl, LV_SYMBOL_BATTERY_EMPTY " --%");
    lv_obj_set_style_text_font(welcome_batt_lbl, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(welcome_batt_lbl, lv_color_hex(0x98989F), 0);
    lv_obj_center(welcome_batt_lbl);

    /* Left / Right carousel chevron buttons (shown automatically when 2+ games are registered) */
    welcome_prev_btn = lv_btn_create(screen_welcome_game);
    lv_obj_remove_style_all(welcome_prev_btn);
    lv_obj_set_size(welcome_prev_btn, 36, 54);
    lv_obj_align(welcome_prev_btn, LV_ALIGN_CENTER, -92, 0);
    lv_obj_set_ext_click_area(welcome_prev_btn, 8);
    lv_obj_add_event_cb(welcome_prev_btn, cb_carousel_step_btn, LV_EVENT_CLICKED, (void *)(intptr_t)-1);
    {
        lv_obj_t *l = lv_label_create(welcome_prev_btn);
        lv_label_set_text(l, LV_SYMBOL_LEFT);
        lv_obj_set_style_text_font(l, &lv_font_montserrat_22, 0);
        lv_obj_set_style_text_color(l, lv_color_hex(FF6_SUBTEXT), 0);
        lv_obj_center(l);
    }

    welcome_next_btn = lv_btn_create(screen_welcome_game);
    lv_obj_remove_style_all(welcome_next_btn);
    lv_obj_set_size(welcome_next_btn, 36, 54);
    lv_obj_align(welcome_next_btn, LV_ALIGN_CENTER, 92, 0);
    lv_obj_set_ext_click_area(welcome_next_btn, 8);
    lv_obj_add_event_cb(welcome_next_btn, cb_carousel_step_btn, LV_EVENT_CLICKED, (void *)(intptr_t)+1);
    {
        lv_obj_t *l = lv_label_create(welcome_next_btn);
        lv_label_set_text(l, LV_SYMBOL_RIGHT);
        lv_obj_set_style_text_font(l, &lv_font_montserrat_22, 0);
        lv_obj_set_style_text_color(l, lv_color_hex(FF6_SUBTEXT), 0);
        lv_obj_center(l);
    }

    /* Build one 118x166 emblem card per registered game mod */
    memset(welcome_game_cards, 0, sizeof(welcome_game_cards));
    memset(welcome_game_dots, 0, sizeof(welcome_game_dots));
    int mod_count = game_registry_count();
    for (int i = 0; i < mod_count && i < GAME_MOD_MAX; i++) {
        const game_mod_t *mod = game_registry_get(i);
        if (mod == NULL) continue;
        uint32_t accent = (mod->accent_hex != 0) ? mod->accent_hex : FF6_CYAN;

        lv_obj_t *card = lv_btn_create(screen_welcome_game);
        lv_obj_remove_style_all(card);
        lv_obj_set_size(card, 118, 166);
        lv_obj_center(card);
        lv_obj_set_style_radius(card, 12, 0);
        lv_obj_set_style_bg_color(card, lv_color_hex(0x14100D), 0);
        lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(card, 3, 0);
        lv_obj_set_style_border_color(card, lv_color_hex(accent), 0);
        lv_obj_set_style_shadow_width(card, 18, 0);
        lv_obj_set_style_shadow_color(card, lv_color_hex(accent), 0);
        lv_obj_set_style_shadow_opa(card, LV_OPA_40, 0);
        lv_obj_add_event_cb(card, cb_select_active_game, LV_EVENT_CLICKED, (void *)(intptr_t)i);

        if (mod->build_symbol != NULL) {
            mod->build_symbol(card);
        }
        welcome_game_cards[i] = card;
    }

    /* Page dot bar (hidden while boot sync progress pill is active) */
    welcome_page_dot = lv_obj_create(screen_welcome_game);
    lv_obj_remove_style_all(welcome_page_dot);
    lv_obj_set_size(welcome_page_dot, LV_SIZE_CONTENT, 10);
    lv_obj_align(welcome_page_dot, LV_ALIGN_BOTTOM_MID, 0, -64);
    lv_obj_set_flex_flow(welcome_page_dot, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(welcome_page_dot, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(welcome_page_dot, 6, 0);
    lv_obj_clear_flag(welcome_page_dot, LV_OBJ_FLAG_CLICKABLE);

    for (int i = 0; i < mod_count && i < GAME_MOD_MAX; i++) {
        lv_obj_t *dot = lv_obj_create(welcome_page_dot);
        lv_obj_remove_style_all(dot);
        lv_obj_set_size(dot, 8, 8);
        lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(dot, lv_color_hex(FF6_CYAN), 0);
        lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
        lv_obj_clear_flag(dot, LV_OBJ_FLAG_CLICKABLE);
        welcome_game_dots[i] = dot;
    }

    welcome_carousel_idx = 0;
    welcome_carousel_refresh();

    /* Boot & background sync progress pill (between MTG card y=263 and Settings y=304) */
    welcome_sync_pill = lv_obj_create(screen_welcome_game);
    lv_obj_remove_style_all(welcome_sync_pill);
    lv_obj_set_size(welcome_sync_pill, 184, 24);
    lv_obj_align(welcome_sync_pill, LV_ALIGN_BOTTOM_MID, 0, -62);
    lv_obj_set_style_radius(welcome_sync_pill, 12, 0);
    lv_obj_set_style_bg_color(welcome_sync_pill, lv_color_hex(0x0A1529), 0);
    lv_obj_set_style_bg_opa(welcome_sync_pill, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(welcome_sync_pill, 1, 0);
    lv_obj_set_style_border_color(welcome_sync_pill, lv_color_hex(FF6_CYAN), 0);
    lv_obj_set_style_clip_corner(welcome_sync_pill, true, 0);
    lv_obj_clear_flag(welcome_sync_pill, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(welcome_sync_pill, cb_welcome_sync_pill_click, LV_EVENT_CLICKED, NULL);
    lv_obj_add_flag(welcome_sync_pill, LV_OBJ_FLAG_HIDDEN);

    welcome_sync_bar = lv_bar_create(welcome_sync_pill);
    lv_obj_remove_style_all(welcome_sync_bar);
    lv_obj_set_size(welcome_sync_bar, 180, 20);
    lv_obj_center(welcome_sync_bar);
    lv_bar_set_range(welcome_sync_bar, 0, 100);
    lv_bar_set_value(welcome_sync_bar, 0, LV_ANIM_OFF);
    lv_obj_set_style_radius(welcome_sync_bar, 10, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(welcome_sync_bar, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_radius(welcome_sync_bar, 10, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(welcome_sync_bar, lv_color_hex(0x0E4A6B), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(welcome_sync_bar, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_clear_flag(welcome_sync_bar, LV_OBJ_FLAG_CLICKABLE);

    welcome_sync_lbl = lv_label_create(welcome_sync_pill);
    lv_label_set_text(welcome_sync_lbl, LV_SYMBOL_REFRESH " Syncing...");
    lv_obj_set_style_text_font(welcome_sync_lbl, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(welcome_sync_lbl, lv_color_hex(0xE8F6FF), 0);
    lv_obj_center(welcome_sync_lbl);

    /* Settings button on Game Select opening page */
    {
        lv_obj_t *sbtn = lv_btn_create(screen_welcome_game);
        lv_obj_remove_style_all(sbtn);
        lv_obj_set_size(sbtn, 122, 32);
        lv_obj_align(sbtn, LV_ALIGN_BOTTOM_MID, 0, -24);
        lv_obj_set_style_radius(sbtn, 16, 0);
        lv_obj_set_style_bg_color(sbtn, lv_color_hex(FF6_WIN_TOP), 0);
        lv_obj_set_style_bg_grad_color(sbtn, lv_color_hex(FF6_WIN_BOT), 0);
        lv_obj_set_style_bg_grad_dir(sbtn, LV_GRAD_DIR_VER, 0);
        lv_obj_set_style_bg_opa(sbtn, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(sbtn, 1, 0);
        lv_obj_set_style_border_color(sbtn, lv_color_hex(FF6_BORDER_SILVER), 0);
        lv_obj_add_event_cb(sbtn, cb_open_settings_from_welcome, LV_EVENT_CLICKED, NULL);
        lv_obj_t *slbl = lv_label_create(sbtn);
        lv_label_set_text(slbl, LV_SYMBOL_SETTINGS " Settings");
        lv_obj_set_style_text_font(slbl, &lv_font_montserrat_14, 0);
        lv_obj_set_style_text_color(slbl, lv_color_hex(FF6_TEXT), 0);
        lv_obj_center(slbl);
    }

    welcome_ota_pill_game = make_ota_badge_pill(screen_welcome_game, LV_ALIGN_TOP_MID, 10, 24, &welcome_ota_lbl_game);

    /* ---- 2. Mode Selection Screen (Host / Join / Single Device) ---- */
    screen_welcome_mode = lv_obj_create(NULL);
    style_welcome_bg(screen_welcome_mode);

    welcome_ota_pill_mode = make_ota_badge_pill(screen_welcome_mode, LV_ALIGN_TOP_MID, 10, 24, &welcome_ota_lbl_mode);

    lv_obj_t *mhdr = lv_label_create(screen_welcome_mode);
    lv_label_set_text(mhdr, "SELECT MODE");
    lv_obj_set_style_text_font(mhdr, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(mhdr, lv_color_hex(FF6_CYAN), 0);
    lv_obj_align(mhdr, LV_ALIGN_TOP_MID, 0, 40);

    make_mode_btn(screen_welcome_mode, "HOST",          "Host ESP-NOW Table",  68,  FF6_CYAN,   cb_mode_host);
    make_mode_btn(screen_welcome_mode, "JOIN",          "Join Nearby Host",    142, 0x64FF96,   cb_mode_join);
    make_mode_btn(screen_welcome_mode, "SINGLE DEVICE", "Play on One Knob",    216, 0xE8F4FF,   cb_mode_single);

    lv_obj_t *mback = lv_btn_create(screen_welcome_mode);
    lv_obj_remove_style_all(mback);
    lv_obj_set_size(mback, 96, 32);
    lv_obj_align(mback, LV_ALIGN_BOTTOM_MID, 0, -26);
    lv_obj_set_style_radius(mback, 16, 0);
    lv_obj_set_style_bg_color(mback, lv_color_hex(0x16243E), 0);
    lv_obj_set_style_bg_opa(mback, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(mback, 1, 0);
    lv_obj_set_style_border_color(mback, lv_color_hex(FF6_BORDER_SILVER), 0);
    lv_obj_add_event_cb(mback, cb_mode_back, LV_EVENT_CLICKED, NULL);
    lv_obj_t *mbl = lv_label_create(mback);
    lv_label_set_text(mbl, LV_SYMBOL_LEFT " Back");
    lv_obj_set_style_text_font(mbl, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(mbl, lv_color_white(), 0);
    lv_obj_center(mbl);

    /* ---- 3. Join & Seat Picker Screen ---- */
    screen_welcome_join = lv_obj_create(NULL);
    style_welcome_bg(screen_welcome_join);

    join_status_lbl = lv_label_create(screen_welcome_join);
    lv_label_set_text(join_status_lbl, "Searching for Host...");
    lv_obj_set_style_text_font(join_status_lbl, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_align(join_status_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(join_status_lbl, lv_color_hex(FF6_CYAN), 0);
    lv_obj_align(join_status_lbl, LV_ALIGN_TOP_MID, 0, 38);

    join_seat_box = lv_obj_create(screen_welcome_join);
    lv_obj_remove_style_all(join_seat_box);
    lv_obj_set_size(join_seat_box, 240, 160);
    lv_obj_align(join_seat_box, LV_ALIGN_CENTER, 0, -4);
    lv_obj_set_flex_flow(join_seat_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(join_seat_box, 6, 0);
    lv_obj_set_scrollbar_mode(join_seat_box, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_add_flag(join_seat_box, LV_OBJ_FLAG_HIDDEN);

    for (int i = 0; i < MAX_DISPLAY_PLAYERS; i++) {
        lv_obj_t *sb = lv_btn_create(join_seat_box);
        lv_obj_remove_style_all(sb);
        lv_obj_set_size(sb, 232, 34);
        lv_obj_set_style_radius(sb, 10, 0);
        lv_obj_set_style_bg_opa(sb, LV_OPA_COVER, 0);
        lv_obj_add_event_cb(sb, cb_join_pick_seat, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_t *sl = lv_label_create(sb);
        lv_obj_set_style_text_font(sl, &lv_font_montserrat_14, 0);
        lv_obj_set_style_text_color(sl, lv_color_white(), 0);
        lv_obj_center(sl);
        join_seat_btns[i] = sb;
        join_seat_lbls[i] = sl;
    }

    join_deck_btn = lv_btn_create(screen_welcome_join);
    lv_obj_remove_style_all(join_deck_btn);
    lv_obj_set_size(join_deck_btn, 112, 34);
    lv_obj_set_pos(join_deck_btn, 62, 266);
    lv_obj_set_style_radius(join_deck_btn, 10, 0);
    lv_obj_set_style_bg_color(join_deck_btn, lv_color_hex(0x1D2D50), 0);
    lv_obj_set_style_bg_opa(join_deck_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(join_deck_btn, 1, 0);
    lv_obj_set_style_border_color(join_deck_btn, lv_color_hex(FF6_BORDER_SILVER), 0);
    lv_obj_add_event_cb(join_deck_btn, cb_join_pick_deck, LV_EVENT_CLICKED, NULL);
    lv_obj_add_flag(join_deck_btn, LV_OBJ_FLAG_HIDDEN);
    {
        lv_obj_t *dl = lv_label_create(join_deck_btn);
        lv_label_set_text(dl, "Pick Deck");
        lv_obj_set_style_text_font(dl, &lv_font_montserrat_14, 0);
        lv_obj_set_style_text_color(dl, lv_color_white(), 0);
        lv_obj_center(dl);
    }

    join_enter_btn = lv_btn_create(screen_welcome_join);
    lv_obj_remove_style_all(join_enter_btn);
    lv_obj_set_size(join_enter_btn, 112, 34);
    lv_obj_set_pos(join_enter_btn, 186, 266);
    lv_obj_set_style_radius(join_enter_btn, 10, 0);
    lv_obj_set_style_bg_color(join_enter_btn, lv_color_hex(0x134B32), 0);
    lv_obj_set_style_bg_opa(join_enter_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(join_enter_btn, 2, 0);
    lv_obj_set_style_border_color(join_enter_btn, lv_color_hex(0x64FF96), 0);
    lv_obj_add_event_cb(join_enter_btn, cb_join_enter_table, LV_EVENT_CLICKED, NULL);
    lv_obj_add_flag(join_enter_btn, LV_OBJ_FLAG_HIDDEN);
    {
        join_enter_lbl = lv_label_create(join_enter_btn);
        lv_label_set_text(join_enter_lbl, "Wait for Host");
        lv_obj_set_style_text_font(join_enter_lbl, &lv_font_montserrat_12, 0);
        lv_obj_set_style_text_color(join_enter_lbl, lv_color_hex(0x9DF6FF), 0);
        lv_obj_center(join_enter_lbl);
    }

    lv_obj_t *jback = lv_btn_create(screen_welcome_join);
    lv_obj_remove_style_all(jback);
    lv_obj_set_size(jback, 96, 30);
    lv_obj_align(jback, LV_ALIGN_BOTTOM_MID, 0, -20);
    lv_obj_set_style_radius(jback, 15, 0);
    lv_obj_set_style_bg_color(jback, lv_color_hex(0x16243E), 0);
    lv_obj_set_style_bg_opa(jback, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(jback, 1, 0);
    lv_obj_set_style_border_color(jback, lv_color_hex(FF6_BORDER_SILVER), 0);
    lv_obj_add_event_cb(jback, cb_join_cancel, LV_EVENT_CLICKED, NULL);
    {
        lv_obj_t *jbl = lv_label_create(jback);
        lv_label_set_text(jbl, LV_SYMBOL_LEFT " Back");
        lv_obj_set_style_text_font(jbl, &lv_font_montserrat_14, 0);
        lv_obj_set_style_text_color(jbl, lv_color_white(), 0);
        lv_obj_center(jbl);
    }

    join_poll_timer = lv_timer_create(join_poll_cb, 350, NULL);
    lv_timer_pause(join_poll_timer);

    welcome_ota_timer = lv_timer_create(welcome_ota_timer_cb, 500, NULL);
    lv_timer_pause(welcome_ota_timer);
}

void open_welcome_game_screen(void)
{
    knobby_leds_off();
    refresh_welcome_ota_pills();
    refresh_welcome_battery();
    refresh_welcome_sync_pill();
    if (welcome_ota_timer != NULL) {
        lv_timer_set_period(welcome_ota_timer, welcome_boot_sync_fast() ? 500 : 2000);
        lv_timer_resume(welcome_ota_timer);
    }
    if (screen_welcome_game != NULL) {
        lv_scr_load(screen_welcome_game);
    }
}

void open_welcome_mode_screen(void)
{
    knobby_leds_off();
    refresh_welcome_ota_pills();
    if (welcome_ota_timer != NULL) {
        lv_timer_set_period(welcome_ota_timer, 2000);
        lv_timer_resume(welcome_ota_timer);
    }
    if (screen_welcome_mode != NULL) {
        lv_scr_load(screen_welcome_mode);
    }
}

void open_welcome_join_screen(void)
{
    knobby_leds_off();
    join_dots = 0;
    refresh_join_screen();
    if (join_poll_timer != NULL) lv_timer_resume(join_poll_timer);
    if (screen_welcome_join != NULL) {
        lv_scr_load(screen_welcome_join);
    }
}

bool welcome_handle_back(lv_obj_t *screen)
{
    if (screen == screen_welcome_join) {
        if (join_poll_timer != NULL) lv_timer_pause(join_poll_timer);
        net_sync_leave_game();
        open_welcome_mode_screen();
        return true;
    }
    if (screen == screen_welcome_mode) {
        open_welcome_game_screen();
        return true;
    }
    if (screen == screen_welcome_game) {
        return true;
    }
    return false;
}
