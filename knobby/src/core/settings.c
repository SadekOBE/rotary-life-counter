#include "settings.h"
#include "../../knobby_audio.h"
#if !defined(SIMULATOR) && !defined(__EMSCRIPTEN__)
#include "../../knobby_scryfall.h"
#endif
#include "ff6_theme.h"
#include "hw.h"
#include "storage.h"
#include <string.h>
#include "../mods/mtg/timer.h"
#include "../mods/mtg/game_mode.h"
#include "../mods/mtg/damage_log.h"
#include "../mods/mtg/rename.h"
#include "../mods/mtg/game.h"
#include "net_sync.h"
#include "../../knobby_ota.h"
#include "../../knobby_web_bridge.h"
#include "../mods/mtg/ui_1p.h"
#include "../mods/mtg/ui_mp.h"
#include "../mods/mtg/ui_player_menu.h"
#include "welcome.h"
#include "../mods/mtg/profiles.h"
#include "../mods/mtg/profiles.h"

extern void knob_go_back(void);

// Forward declarations for cross-module calls
extern void reset_all_values(void);
extern void back_to_main(void);

// ---------- screens ----------
lv_obj_t *screen_quad_menu = NULL;
lv_obj_t *screen_tools_menu = NULL;
lv_obj_t *screen_settings = NULL;
lv_obj_t *screen_volume = NULL;
static lv_obj_t *settings_return_screen = NULL;
static lv_obj_t *battery_return_screen = NULL;
static lv_timer_t *cache_art_poll_timer = NULL;
lv_obj_t *screen_battery = NULL;
lv_obj_t *screen_sleep_charge = NULL;
static lv_obj_t *arc_sleep_charge = NULL;
static lv_obj_t *lbl_sleep_pct = NULL;
static lv_obj_t *lbl_sleep_status = NULL;
static lv_obj_t *lbl_sleep_eta = NULL;
lv_obj_t *screen_rotate = NULL;

// ---------- widgets ----------
static lv_obj_t *arc_brightness = NULL;
static lv_obj_t *label_settings_value = NULL;
static lv_obj_t *label_settings_hint = NULL;
static lv_obj_t *arc_volume = NULL;
static lv_obj_t *label_volume_title = NULL;
static lv_obj_t *label_volume_value = NULL;
static lv_obj_t *label_volume_hint = NULL;
static lv_obj_t *btn_volume_mute = NULL;
static lv_obj_t *lbl_volume_mute = NULL;
static int volume_last_nonzero = DEFAULT_VOLUME_PERCENT;
static lv_obj_t *arc_battery = NULL;
static lv_obj_t *label_settings_battery = NULL;
static lv_obj_t *label_settings_battery_status = NULL;
static lv_obj_t *label_settings_battery_detail = NULL;
static lv_timer_t *battery_screen_timer = NULL;
static lv_obj_t *label_rotate_value = NULL;

static void event_top_back_click(lv_event_t *e)
{
    (void)e;
    knob_go_back();
}

// ---------- Premium iOS Rounded Quadrant Card Builder ----------
void build_quad_screen(lv_obj_t **screen, quad_item_t items[4])
{
    int i;
    static const lv_coord_t qx[4] = {46, 184,  46, 184};
    static const lv_coord_t qy[4] = {54,  54, 184, 184};
    static const uint32_t default_accents[4] = {0x0A84FF, 0xBF5AF2, 0xFF9F0A, 0x30D158};

    *screen = lv_obj_create(NULL);
    lv_obj_set_size(*screen, 360, 360);
    ff6_style_screen(*screen);
    lv_obj_set_style_border_width(*screen, 0, 0);
    lv_obj_set_scrollbar_mode(*screen, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_pad_all(*screen, 0, 0);

    for (i = 0; i < 4; i++) {
        bool has_icon = (items[i].icon != NULL);
        const lv_font_t *icon_font = (items[i].icon_font != NULL)
                                         ? items[i].icon_font
                                         : &lv_font_montserrat_22;

        lv_obj_t *btn = lv_btn_create(*screen);
        lv_obj_remove_style_all(btn);
        lv_obj_clear_flag(btn, LV_OBJ_FLAG_PRESS_LOCK);
        lv_obj_set_size(btn, 130, 122);
        lv_obj_set_style_radius(btn, 24, 0);
        lv_obj_set_pos(btn, qx[i], qy[i]);
        lv_obj_set_style_shadow_width(btn, 0, 0);
        lv_obj_set_style_border_width(btn, 1, 0);
        lv_obj_set_style_border_color(btn, lv_color_hex(0x38383A), 0);
        lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);

        if (items[i].cb != NULL && items[i].enabled) {
            lv_obj_add_event_cb(btn, items[i].cb, items[i].event, items[i].user_data);
            ff6_style_btn(btn, 8);
            lv_obj_set_style_bg_color(btn, lv_color_hex(FF6_WIN_ELEV_TOP), LV_STATE_PRESSED);
            lv_obj_set_style_border_color(btn, lv_color_hex(0x545458), LV_STATE_PRESSED);
        } else {
            lv_obj_set_style_bg_color(btn, lv_color_hex(FF6_BG_BOT), 0);
            lv_obj_set_style_bg_opa(btn, LV_OPA_80, 0);
            lv_obj_clear_flag(btn, LV_OBJ_FLAG_CLICKABLE);
        }

        /* Primary label MUST remain child 0 so callers using lv_obj_get_child(btn, 0) work */
        lv_obj_t *lbl = lv_label_create(btn);
        lv_label_set_text(lbl, items[i].label);
        lv_obj_set_style_text_color(lbl,
            items[i].enabled ? lv_color_white() : lv_color_hex(0x636366), 0);
        lv_obj_set_style_text_font(lbl, &lv_font_montserrat_16, 0);
        lv_obj_set_style_text_align(lbl, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(lbl, LV_ALIGN_CENTER, 0, has_icon ? 20 : 0);

        if (has_icon) {
            /* Minimalistic iOS circular icon pill */
            lv_obj_t *badge = make_plain_box(btn, 36, 36);
            lv_obj_set_style_radius(badge, LV_RADIUS_CIRCLE, 0);
            lv_obj_set_style_bg_color(badge, lv_color_hex(FF6_WIN_ELEV_TOP), 0);
            lv_obj_set_style_bg_opa(badge, LV_OPA_COVER, 0);
            lv_obj_align(badge, LV_ALIGN_CENTER, 0, -20);

            lv_obj_t *icon_lbl = lv_label_create(badge);
            lv_label_set_text(icon_lbl, items[i].icon);
            lv_obj_set_style_text_font(icon_lbl, icon_font, 0);
            lv_obj_set_style_text_color(icon_lbl,
                items[i].enabled ? lv_color_hex(default_accents[i]) : lv_color_hex(0x636366), 0);
            lv_obj_center(icon_lbl);
        }
    }

    /* Central circular iOS Back / Close hub button (child index 4, preserving 0..3) */
    {
        lv_obj_t *hub = lv_btn_create(*screen);
        lv_obj_remove_style_all(hub);
        lv_obj_clear_flag(hub, LV_OBJ_FLAG_PRESS_LOCK);
        lv_obj_add_flag(hub, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(hub, 54, 54);
        lv_obj_set_ext_click_area(hub, 10);
        lv_obj_set_style_radius(hub, LV_RADIUS_CIRCLE, 0);
        ff6_style_hub(hub);
        lv_obj_set_style_bg_opa(hub, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(hub, 3, 0);
        lv_obj_set_style_border_color(hub, lv_color_black(), 0);
        lv_obj_set_style_bg_color(hub, lv_color_hex(FF6_WIN_PRESS_TOP), LV_STATE_PRESSED);
        lv_obj_align(hub, LV_ALIGN_CENTER, 0, 0);
        lv_obj_add_event_cb(hub, event_top_back_click, LV_EVENT_CLICKED, NULL);
        lv_obj_move_foreground(hub);

        lv_obj_t *hlbl = lv_label_create(hub);
        lv_label_set_text(hlbl, LV_SYMBOL_LEFT);
        lv_obj_set_style_text_color(hlbl, lv_color_white(), 0);
        lv_obj_set_style_text_font(hlbl, &lv_font_montserrat_22, 0);
        lv_obj_center(hlbl);
    }
}

lv_obj_t *make_top_back_btn(lv_obj_t *parent)
{
    /* Positioned at (104, 24) — guaranteed inside 360x360 circular bezel (r = 173.5 < 178) */
    lv_obj_t *btn = lv_btn_create(parent);
    lv_obj_remove_style_all(btn);
    lv_obj_clear_flag(btn, LV_OBJ_FLAG_PRESS_LOCK);
    lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(btn, 34, 34);
    lv_obj_set_ext_click_area(btn, 10);
    lv_obj_set_pos(btn, 104, 24);
    lv_obj_set_style_radius(btn, LV_RADIUS_CIRCLE, 0);
    ff6_style_btn(btn, 8);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(btn, 1, 0);
    lv_obj_set_style_border_color(btn, lv_color_hex(0x38383A), 0);
    lv_obj_set_style_bg_color(btn, lv_color_hex(FF6_WIN_PRESS_TOP), LV_STATE_PRESSED);
    lv_obj_add_event_cb(btn, event_top_back_click, LV_EVENT_CLICKED, NULL);

    lv_obj_t *lbl = lv_label_create(btn);
    lv_label_set_text(lbl, LV_SYMBOL_LEFT);
    lv_obj_set_style_text_color(lbl, lv_color_white(), 0);
    lv_obj_set_style_text_font(lbl, &lv_font_montserrat_16, 0);
    lv_obj_center(lbl);
    return btn;
}

// ---------- refresh ----------
static void refresh_brightness_ring(void)
{
    lv_arc_set_value(arc_brightness, brightness_percent);

    lv_obj_set_style_arc_color(arc_brightness, lv_color_hex(0x202020), LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc_brightness, 18, LV_PART_MAIN);

    lv_obj_set_style_arc_color(arc_brightness, lv_palette_main(LV_PALETTE_BLUE), LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(arc_brightness, 18, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(arc_brightness, true, LV_PART_INDICATOR);
}

void refresh_settings_ui(void)
{
    char buf[32];
    snprintf(buf, sizeof(buf), "Brightness: %d%%", brightness_percent);
    lv_label_set_text(label_settings_value, buf);
    refresh_brightness_ring();
}

static void refresh_volume_ring(void)
{
    uint32_t accent = (volume_percent <= 0) ? 0x636366 : FF6_CYAN;
    if (arc_volume == NULL) return;

    lv_arc_set_value(arc_volume, volume_percent);
    lv_obj_set_style_arc_color(arc_volume, lv_color_hex(0x202020), LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc_volume, 18, LV_PART_MAIN);
    lv_obj_set_style_arc_color(arc_volume, lv_color_hex(accent), LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(arc_volume, 18, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(arc_volume, true, LV_PART_INDICATOR);
}

void refresh_volume_ui(void)
{
    char buf[32];
    bool muted = (volume_percent <= 0);
    const char *sym = muted ? LV_SYMBOL_MUTE
                            : (volume_percent >= 60 ? LV_SYMBOL_VOLUME_MAX : LV_SYMBOL_VOLUME_MID);

    if (volume_percent > 0) {
        volume_last_nonzero = volume_percent;
    }

    if (label_volume_title != NULL) {
        snprintf(buf, sizeof(buf), "%s Volume", sym);
        lv_label_set_text(label_volume_title, buf);
        lv_obj_set_style_text_color(label_volume_title,
                                    lv_color_hex(muted ? 0x98989F : FF6_CYAN), 0);
    }
    if (label_volume_value != NULL) {
        snprintf(buf, sizeof(buf), "%d%%", volume_percent);
        lv_label_set_text(label_volume_value, buf);
        lv_obj_set_style_text_color(label_volume_value,
                                    muted ? lv_color_hex(0x636366) : lv_color_white(), 0);
    }
    if (label_volume_hint != NULL) {
        lv_label_set_text(label_volume_hint, muted ? "Muted (turn knob)" : "Turn knob for volume");
    }
    if (btn_volume_mute != NULL && lbl_volume_mute != NULL) {
        if (muted) {
            lv_label_set_text(lbl_volume_mute, LV_SYMBOL_VOLUME_MAX " Unmute");
            lv_obj_set_style_text_color(lbl_volume_mute, lv_color_hex(FF6_CYAN), 0);
            lv_obj_set_style_bg_color(btn_volume_mute, lv_color_hex(0x0D2B4C), 0);
            lv_obj_set_style_border_color(btn_volume_mute, lv_color_hex(FF6_CYAN), 0);
        } else {
            lv_label_set_text(lbl_volume_mute, LV_SYMBOL_MUTE " Mute");
            lv_obj_set_style_text_color(lbl_volume_mute, lv_color_hex(0xFF9F0A), 0);
            lv_obj_set_style_bg_color(btn_volume_mute, lv_color_hex(0x3D260A), 0);
            lv_obj_set_style_border_color(btn_volume_mute, lv_color_hex(0xFF9F0A), 0);
        }
    }
    refresh_volume_ring();
}

static uint32_t battery_accent_hex(int pct)
{
    if (pct < 0) return 0x636366;
    if (pct <= LOW_BATTERY_INDICATOR_PCT) return 0xFF453A;
    if (pct < 30) return 0xFF9F0A;
    return 0x30D158;
}

void refresh_battery_ui(void)
{
    char buf[32];
    char status_buf[36];
    char detail_buf[48];
    uint32_t accent;
    int arc_val = 0;

    battery_percent = read_battery_percent();
    bool chg = battery_is_charging();
    bool full = battery_is_full();
    int eta = battery_get_charge_eta_min();

    if (chg) {
        if (full) {
            accent = 0x30D158;
            arc_val = 100;
            snprintf(buf, sizeof(buf), "100%%");
            snprintf(status_buf, sizeof(status_buf), LV_SYMBOL_OK " Fully Charged");
            snprintf(detail_buf, sizeof(detail_buf), "Ready to unplug (%.2fV)", battery_voltage);
        } else if (battery_percent >= 0) {
            accent = 0x0A84FF;
            arc_val = battery_percent;
            snprintf(buf, sizeof(buf), "%d%%", battery_percent);
            snprintf(status_buf, sizeof(status_buf), LV_SYMBOL_CHARGE " Charging");
            if (eta > 60) {
                snprintf(detail_buf, sizeof(detail_buf), "~%dh %dm left (%.2fV)", eta / 60, eta % 60, battery_voltage);
            } else if (eta > 0) {
                snprintf(detail_buf, sizeof(detail_buf), "~%dm to full (%.2fV)", eta, battery_voltage);
            } else {
                snprintf(detail_buf, sizeof(detail_buf), "Finishing charge (%.2fV)", battery_voltage);
            }
        } else {
            accent = 0x0A84FF;
            arc_val = 50;
            snprintf(buf, sizeof(buf), LV_SYMBOL_CHARGE);
            snprintf(status_buf, sizeof(status_buf), "Charging");
            snprintf(detail_buf, sizeof(detail_buf), "%.2fV (unplug 2s for %%)", battery_voltage);
        }
    } else if (battery_percent < 0) {
        accent = 0x98989F;
        arc_val = 0;
        snprintf(buf, sizeof(buf), "--%%");
        snprintf(status_buf, sizeof(status_buf), "Unavailable");
        snprintf(detail_buf, sizeof(detail_buf), "No calibrated reading");
    } else {
        accent = battery_accent_hex(battery_percent);
        arc_val = battery_percent;
        snprintf(buf, sizeof(buf), "%d%%", battery_percent);
        snprintf(status_buf, sizeof(status_buf), "%s",
                 (battery_percent <= LOW_BATTERY_INDICATOR_PCT) ? "Low Battery!"
                 : (battery_percent < 30) ? "Moderate" : "Good");
        snprintf(detail_buf, sizeof(detail_buf), "%.2fV calibrated", battery_voltage);
    }

    if (label_settings_battery != NULL) {
        lv_label_set_text(label_settings_battery, buf);
        lv_obj_set_style_text_color(label_settings_battery, lv_color_hex(accent), 0);
    }
    if (arc_battery != NULL) {
        lv_arc_set_value(arc_battery, arc_val);
        lv_obj_set_style_arc_color(arc_battery, lv_color_hex(accent), LV_PART_INDICATOR);
    }
    if (label_settings_battery_status != NULL) {
        lv_label_set_text(label_settings_battery_status, status_buf);
        lv_obj_set_style_text_color(label_settings_battery_status, lv_color_hex(accent), 0);
    }
    if (label_settings_battery_detail != NULL) {
        lv_label_set_text(label_settings_battery_detail, detail_buf);
    }

    if (arc_sleep_charge != NULL) {
        lv_arc_set_value(arc_sleep_charge, arc_val);
        lv_obj_set_style_arc_color(arc_sleep_charge, lv_color_hex(accent), LV_PART_INDICATOR);
    }
    if (lbl_sleep_pct != NULL) {
        lv_label_set_text(lbl_sleep_pct, buf);
        lv_obj_set_style_text_color(lbl_sleep_pct, lv_color_hex(accent), 0);
    }
    if (lbl_sleep_status != NULL) {
        lv_label_set_text(lbl_sleep_status, status_buf);
        lv_obj_set_style_text_color(lbl_sleep_status, lv_color_hex(accent), 0);
    }
    if (lbl_sleep_eta != NULL) {
        lv_label_set_text(lbl_sleep_eta, detail_buf);
    }
}

static void battery_screen_timer_cb(lv_timer_t *t)
{
    if (lv_scr_act() != screen_battery && lv_scr_act() != screen_sleep_charge) {
        lv_timer_pause(t);
        return;
    }
    update_battery_measurement(true);
    refresh_battery_ui();
}

void refresh_rotate_ui(void)
{
    char buf[16];
    if (label_rotate_value == NULL) return;
    snprintf(buf, sizeof(buf), "%d°", nvs_get_display_rotation() * 90);
    lv_label_set_text(label_rotate_value, buf);
}

// ---------- navigation ----------
void open_quad_menu(void)
{
    knobby_audio_play(SFX_MENU_NAV);
    load_screen_if_needed(screen_quad_menu);
}

void open_settings_from_welcome(void)
{
    settings_return_screen = lv_scr_act();
    refresh_settings_pages_ui();
    if (settings_page_count > 0 && settings_pages[0] != NULL) {
        load_screen_if_needed(settings_pages[0]);
    }
}

static void cache_art_poll_cb(lv_timer_t *t)
{
    (void)t;
    int done = 0, total = 0;
    bool active = false;
#if !defined(SIMULATOR) && !defined(__EMSCRIPTEN__)
    knobby_scryfall_get_precache_progress(&done, &total, &active);
#endif
    lv_obj_t *act = lv_scr_act();
    bool on_settings = false;
    for (int p = 0; p < settings_page_count; p++) {
        if (settings_pages[p] != NULL && act == settings_pages[p]) {
            on_settings = true;
            break;
        }
    }
    if (on_settings) {
        refresh_settings_pages_ui();
    }
    if (!active && cache_art_poll_timer != NULL) {
        lv_timer_pause(cache_art_poll_timer);
    }
}

static void trigger_cache_all_art_from_settings(void)
{
    profiles_precache_all_art();
    if (cache_art_poll_timer == NULL) {
        cache_art_poll_timer = lv_timer_create(cache_art_poll_cb, 800, NULL);
    } else {
        lv_timer_resume(cache_art_poll_timer);
    }
    refresh_settings_pages_ui();
}

void open_settings_screen(void)
{
    // No forced battery read here – the brightness settings page does not display
    // battery info. The battery screen entry point forces its own sample.
    refresh_settings_ui();
    load_screen_if_needed(screen_settings);
}

void open_volume_screen(void)
{
    refresh_volume_ui();
    load_screen_if_needed(screen_volume);
}

static void event_toggle_volume_mute(lv_event_t *e)
{
    (void)e;
    if (volume_percent > 0) {
        volume_last_nonzero = volume_percent;
        change_volume(-volume_percent);
    } else {
        int restore = (volume_last_nonzero > 0) ? volume_last_nonzero : DEFAULT_VOLUME_PERCENT;
        change_volume(restore);
        knobby_audio_play(SFX_MENU_NAV);
    }
    refresh_volume_ui();
}

// ---------- events ----------
// ---------- toggle colors ----------
static const uint32_t TOGGLE_ON  = 0x1B5E20;  /* dark green */
static const uint32_t TOGGLE_OFF = 0x4A1010;  /* dark red */

static void set_btn_color(lv_obj_t *btn, uint32_t color)
{
    if (btn != NULL) lv_obj_set_style_bg_color(btn, lv_color_hex(color), 0);
}

static uint32_t autodim_color(int index)
{
    static const uint32_t colors[AUTO_DIM_COUNT] = {
        0x37474F, 0x1B5E20, 0x0D47A1, 0x4A148C  /* grey, green, blue, purple */
    };
    return (index >= 0 && index < AUTO_DIM_COUNT) ? colors[index] : 0x37474F;
}
static uint32_t orientation_color(int mode)
{
    switch (mode) {
        case ORIENTATION_MODE_CENTRIC: return TOGGLE_ON;
        case ORIENTATION_MODE_TABLETOP:  return 0x0D47A1;
        default:                   return TOGGLE_OFF;
    }
}

static uint32_t deselect_color(int index)
{
    static const uint32_t colors[DESELECT_COUNT] = {
        0x37474F, 0x1B5E20, 0x0D47A1, 0x4A148C  /* grey, green, blue, purple */
    };
    return (index >= 0 && index < DESELECT_COUNT) ? colors[index] : 0x1A1A2E;
}

static void event_quad_screen_settings(lv_event_t *e)
{
    (void)e;
    update_battery_measurement(true);
    refresh_settings_pages_ui();
    lv_scr_load(settings_pages[0]);
}

static const char *autodim_label(int index)
{
    switch (index) {
        case AUTO_DIM_15S: return "Auto-dim\n15s";
        case AUTO_DIM_30S: return "Auto-dim\n30s";
        case AUTO_DIM_60S: return "Auto-dim\n60s";
        default:           return "Auto-dim\nOFF";
    }
}

static const char *deselect_label(int index)
{
    switch (index) {
        case DESELECT_5S:    return "Deselect\n5s";
        case DESELECT_15S:   return "Deselect\n15s";
        case DESELECT_30S:   return "Deselect\n30s";
        default:             return "Deselect\nNever";
    }
}

static const char *orientation_mode_label(int mode)
{
    switch (mode) {
        case ORIENTATION_MODE_CENTRIC: return "Orientation\nCentric";
        case ORIENTATION_MODE_TABLETOP:  return "Orientation\nTabletop";
        default:                   return "Orientation\nAbsolute";
    }
}

static const char *auto_eliminate_label(int val)
{
    return val ? "Auto\nElimination\nON" : "Auto\nElimination\nOFF";
}

// ---------- declarative settings ----------
/* Every user setting lives in this one table. Pages, "More" chaining,
   back-navigation, and sim navigation are all derived from it: to add,
   remove, or reorder a setting, edit only this table (plus its label,
   color, and NVS functions). Label fns must return strings that
   lv_label_set_text may copy — never switch the refresh to
   lv_label_set_text_static. */

static int autodim_get(void) { return nvs_get_auto_dim(); }
static void autodim_set(int v)
{
    nvs_set_auto_dim(v);
    if (v == AUTO_DIM_OFF && dimmed) {
        dimmed = false;
        brightness_apply();
    }
    hw_reschedule_auto_dim();
}

static uint32_t toggle_color(int val)
{
    return val ? TOGGLE_ON : TOGGLE_OFF;
}

void open_battery_screen(void)
{
    lv_obj_t *cur = lv_scr_act();
    if (cur != NULL && cur != screen_battery && cur != screen_sleep_charge) {
        battery_return_screen = cur;
    }
    update_battery_measurement(true);
    refresh_battery_ui();
    if (battery_screen_timer != NULL) {
        lv_timer_set_period(battery_screen_timer, 2000);
        lv_timer_reset(battery_screen_timer);
        lv_timer_resume(battery_screen_timer);
    }
    lv_scr_load(screen_battery);
}

void open_sleep_charge_screen(void)
{
    if (screen_sleep_charge == NULL) return;
    hw_set_sleep_charge_mode(true);
    update_battery_measurement(true);
    refresh_battery_ui();
    if (battery_screen_timer != NULL) {
        lv_timer_set_period(battery_screen_timer, 10000);
        lv_timer_reset(battery_screen_timer);
        lv_timer_resume(battery_screen_timer);
    }
    lv_scr_load(screen_sleep_charge);
}

void exit_sleep_charge_screen(void)
{
    hw_set_sleep_charge_mode(false);
    open_battery_screen();
}

static void event_open_sleep_charge(lv_event_t *e)
{
    (void)e;
    open_sleep_charge_screen();
}

static void event_exit_sleep_charge(lv_event_t *e)
{
    (void)e;
    exit_sleep_charge_screen();
}

void open_rotate_screen(void)
{
    refresh_rotate_ui();
    lv_scr_load(screen_rotate);
}

void change_display_rotation(int dir)
{
    int v = (nvs_get_display_rotation() +
             (dir > 0 ? 1 : DISPLAY_ROTATION_COUNT - 1)) % DISPLAY_ROTATION_COUNT;
    nvs_set_display_rotation(v);
    refresh_rotate_ui();
    menu_facing_refresh();
}

/* Player-scoped menu screens that should face the acting player when
   menu facing is enabled. screen_select/screen_damage are the commander
   damage picker and editor: player-scoped in multiplayer (opened from the
   player menu, which sets cmd_damage_target), and a no-op in 1-player
   since mp_player_seat_rotation() returns 0 there. */
static bool screen_is_player_menu(lv_obj_t *screen)
{
    return screen == screen_player_menu ||
           screen == screen_eliminated_player_menu ||
           screen == screen_player_all_damage ||
           screen == screen_counter_menu ||
           screen == screen_counter_edit ||
           screen == screen_player_color_menu ||
           screen == screen_player_color_picker ||
           screen == screen_profiles_menu ||
           screen == screen_profile_decks ||
           screen == screen_commander_picker ||
           screen == screen_commander_custom ||
           screen == screen_player_name ||
           screen == screen_select ||
           screen == screen_damage;
}

/* Single applier for the effective display rotation: the user's physical
   rotation, plus the acting player's seat on player menus when the
   "Menus: Face Player" toggle is on. Idempotent — recomputes from the
   active screen, so any navigation path can call it safely. */
void menu_facing_refresh(void)
{
    static int applied = -1;
    int target = nvs_get_display_rotation();

    if (nvs_get_menu_facing() && screen_is_player_menu(lv_scr_act()))
        target = (target + mp_player_seat_rotation(menu_player)) & 3;
    if (target == applied) return;
    applied = target;
    display_apply_rotation(target);
    /* Repaint the whole frame immediately: the panel's GRAM still holds the
       old orientation the instant the MADCTL flags change. */
    lv_obj_invalidate(lv_scr_act());
    lv_refr_now(NULL);
}

static const char *random_first_label(int val)
{
    return val ? "Random\nFirst\nON" : "Random\nFirst\nOFF";
}

static const char *menu_facing_label(int val)
{
    return val ? "Menus\nFace\nPlayer" : "Menus\nFixed";
}

static const char *multi_select_label(int val)
{
    return val ? "Multi-\nSelect\nON" : "Multi-\nSelect\nOFF";
}

static void multi_select_set(int v)
{
    nvs_set_multi_select(v);
    if (v == 0) {
        /* Turning multi-select off: drop any lingering multi-selection so the
           single-select rules apply cleanly on return to the life screen. */
        selection_clear();
    }
}

// ---------- table sync screen ----------
lv_obj_t *screen_table_sync = NULL;
lv_obj_t *screen_ota_update = NULL;
static lv_obj_t *ota_meta_lbl = NULL;
static lv_obj_t *ota_url_lbl = NULL;
static lv_obj_t *ota_status_lbl = NULL;
static lv_obj_t *ota_notes_lbl = NULL;
static lv_obj_t *ota_bar = NULL;
static lv_obj_t *ota_check_btn = NULL;
static lv_obj_t *ota_check_lbl = NULL;
static lv_obj_t *ota_install_btn = NULL;
static lv_obj_t *ota_install_lbl = NULL;
static lv_obj_t *ota_back_btn = NULL;
static lv_obj_t *ota_return_screen = NULL;
static lv_timer_t *ota_poll_timer = NULL;
static lv_obj_t *table_sync_action_lbl; /* Start <-> Invite quadrant */
static lv_obj_t *table_sync_status_lbl; /* status tile */
static lv_timer_t *table_sync_timer;
static bool table_sync_radio_error;

void refresh_table_sync_ui(void)
{
    static char status_buf[40];
    int status = net_sync_status();
    int code = net_sync_code();
    bool is_host = net_sync_is_host();

    switch (status) {
        case NET_SYNC_JOINING:
            snprintf(status_buf, sizeof(status_buf), "Joining...");
            break;
        case NET_SYNC_HOSTING:
            if (knobby_web_bridge_is_active())
                snprintf(status_buf, sizeof(status_buf), "Phones: %d\nTap: QR", knobby_web_bridge_client_count());
            else if (is_host)
                snprintf(status_buf, sizeof(status_buf), "Host #%04d\nTap: Phones", code);
            else
                snprintf(status_buf, sizeof(status_buf), "Inviting\n#%04d", code);
            break;
        case NET_SYNC_IN_GAME:
            if (is_host && knobby_web_bridge_is_active())
                snprintf(status_buf, sizeof(status_buf), "Phones: %d\nTap: QR", knobby_web_bridge_client_count());
            else if (is_host)
                snprintf(status_buf, sizeof(status_buf), "#%04d\nTap: Phones", code);
            else
                snprintf(status_buf, sizeof(status_buf), "In Game\n#%04d", code);
            break;
        default:
            /* Sync is mirror-mode: a 1p view can't represent the shared
               game, so pairing refuses below and the tile says why. */
            if (nvs_get_players_to_track() <= 1)
                snprintf(status_buf, sizeof(status_buf), "1P View:\nNo Sync");
            else
                snprintf(status_buf, sizeof(status_buf),
                         table_sync_radio_error ? "Radio\nError" : "Sync Off");
            break;
    }
    lv_label_set_text(table_sync_status_lbl, status_buf);
    /* In a game the host action re-opens the invite window for the same
       session (late joiners, rebooted devices) instead of re-keying. */
    lv_label_set_text(table_sync_action_lbl,
        (status == NET_SYNC_HOSTING || status == NET_SYNC_IN_GAME)
            ? "Hold to\nInvite" : "Hold to\nStart");
}

static void event_table_sync_phones(lv_event_t *e)
{
    (void)e;
    if (!net_sync_is_host()) return;
    open_phone_join_screen(screen_table_sync);
}

static void event_table_sync_start(lv_event_t *e)
{
    (void)e;
    if (nvs_get_players_to_track() <= 1) return;
    table_sync_radio_error = !net_sync_start_game();
    refresh_table_sync_ui();
}

static void event_table_sync_join(lv_event_t *e)
{
    (void)e;
    if (nvs_get_players_to_track() <= 1) return;
    table_sync_radio_error = !net_sync_join_game();
    refresh_table_sync_ui();
}

static void event_table_sync_leave(lv_event_t *e)
{
    (void)e;
    net_sync_leave_game();
    table_sync_radio_error = false;
    refresh_table_sync_ui();
}

/* Pairing runs in the background (invite window, join listening), so the
   status tile has to track it while the screen is up. The timer pauses
   itself when the user navigates away and is resumed on open. */
static void table_sync_timer_cb(lv_timer_t *timer)
{
    if (lv_scr_act() != screen_table_sync) {
        lv_timer_pause(timer);
        return;
    }
    refresh_table_sync_ui();
}

void open_table_sync_screen(void)
{
    refresh_table_sync_ui();
    lv_timer_resume(table_sync_timer);
    lv_scr_load(screen_table_sync);
}

void build_table_sync_screen(void)
{
    quad_item_t items[4];

    /* All three actions are destructive to a live game (Start opens or
       re-invites, Join drops the current session, Leave exits), so they
       require a long press. Quadrant 3 shows status & opens Phone Join for Host. */
    memset(items, 0, sizeof(items));
    items[0].label = "Hold to\nStart";
    items[0].cb = event_table_sync_start;
    items[0].enabled = true;
    items[0].event = LV_EVENT_LONG_PRESSED;
    items[1].label = "Hold to\nJoin";
    items[1].cb = event_table_sync_join;
    items[1].enabled = true;
    items[1].event = LV_EVENT_LONG_PRESSED;
    items[2].label = "Hold to\nLeave";
    items[2].cb = event_table_sync_leave;
    items[2].enabled = true;
    items[2].event = LV_EVENT_LONG_PRESSED;
    items[3].label = "Sync Off"; /* status tile + Host Phone Join shortcut */
    items[3].cb = event_table_sync_phones;
    items[3].enabled = true;
    items[3].event = LV_EVENT_CLICKED;

    build_quad_screen(&screen_table_sync, items);
    table_sync_action_lbl =
        lv_obj_get_child(lv_obj_get_child(screen_table_sync, 0), 0);
    table_sync_status_lbl =
        lv_obj_get_child(lv_obj_get_child(screen_table_sync, 3), 0);
    table_sync_timer = lv_timer_create(table_sync_timer_cb, 500, NULL);
    lv_timer_pause(table_sync_timer);
}

static void open_welcome_mode_from_menu(void)
{
    timers_pause_for_menu();
    net_sync_leave_game();
    match_setup_pending = false;
    open_welcome_mode_screen();
}


static const setting_item_t settings_items[] = {
    { .id = "home",           .fixed_label = LV_SYMBOL_HOME "\nHome", .navigate = open_match_setup_screen, .nav_screen = &screen_match_setup },
    { .id = "welcome-mode",   .fixed_label = LV_SYMBOL_WIFI "\nMode /\nNew Game", .navigate = open_welcome_mode_from_menu, .nav_screen = &screen_welcome_mode },
    { .id = "brightness",     .fixed_label = "Brightness", .navigate = open_settings_screen, .nav_screen = &screen_settings },
    { .id = "volume",         .fixed_label = "Volume",     .navigate = open_volume_screen,   .nav_screen = &screen_volume },
    { .id = "wifi-setup",     .fixed_label = "Wi-Fi /\nHotspot", .navigate = open_wifi_setup_screen, .nav_screen = &screen_wifi_setup },
    { .id = "wifi-ota",       .fixed_label = "Wi-Fi\nUpdate", .navigate = open_ota_screen, .nav_screen = &screen_ota_update },
    { .id = "cache-art",      .fixed_label = LV_SYMBOL_DOWNLOAD "\nCache\nAll Art", .navigate = trigger_cache_all_art_from_settings },
    { .id = "battery",        .fixed_label = "Battery",    .navigate = open_battery_screen, .nav_screen = &screen_battery },
    { .id = "deselect",       .label = deselect_label,         .color = deselect_color,    .get = nvs_get_deselect_timeout, .set = nvs_set_deselect_timeout, .count = DESELECT_COUNT },
    { .id = "orientation",    .label = orientation_mode_label, .color = orientation_color, .get = nvs_get_orientation,      .set = nvs_set_orientation,      .count = ORIENTATION_MODE_COUNT },
    { .id = "auto-eliminate", .label = auto_eliminate_label,   .color = toggle_color,      .get = nvs_get_auto_eliminate,   .set = nvs_set_auto_eliminate,   .count = 2 },
    { .id = "random-first",   .label = random_first_label,     .color = toggle_color,      .get = nvs_get_random_first,     .set = nvs_set_random_first,     .count = 2 },
    { .id = "multi-select",   .label = multi_select_label,     .color = toggle_color,      .get = nvs_get_multi_select,     .set = multi_select_set,         .count = 2 },
    { .id = "autodim",        .label = autodim_label,          .color = autodim_color,     .get = autodim_get,              .set = autodim_set,              .count = AUTO_DIM_COUNT },
    { .id = "table-sync",     .fixed_label = "Table Sync\n(Experimental)", .navigate = open_table_sync_screen, .nav_screen = &screen_table_sync },
    { .id = "rotate",         .fixed_label = "Rotate\nScreen", .navigate = open_rotate_screen, .nav_screen = &screen_rotate },
    { .id = "menu-facing",    .label = menu_facing_label,      .color = toggle_color,      .get = nvs_get_menu_facing,      .set = nvs_set_menu_facing,      .count = 2 },
};
#define SETTINGS_ITEM_COUNT ((int)(sizeof(settings_items) / sizeof(settings_items[0])))
#define MAX_SETTINGS_PAGES  ((SETTINGS_ITEM_COUNT + 2) / 3)

lv_obj_t *settings_pages[MAX_SETTINGS_PAGES];
int settings_page_count = 0;
static lv_obj_t *setting_btns[SETTINGS_ITEM_COUNT];
static lv_obj_t *setting_lbls[SETTINGS_ITEM_COUNT];
static lv_obj_t *settings_page_hdr_lbls[MAX_SETTINGS_PAGES];
static int setting_page_of[SETTINGS_ITEM_COUNT];

void refresh_settings_pages_ui(void)
{
    int i;
    int pct = read_battery_percent();
    char bbuf[32];

    for (i = 0; i < SETTINGS_ITEM_COUNT; i++) {
        const setting_item_t *it = &settings_items[i];
        int v;
        if (setting_btns[i] == NULL) continue;
        if (strcmp(it->id, "volume") == 0) {
            if (volume_percent <= 0) {
                snprintf(bbuf, sizeof(bbuf), LV_SYMBOL_MUTE "\nVolume\nMuted");
                set_btn_color(setting_btns[i], 0x4A1010);
            } else {
                snprintf(bbuf, sizeof(bbuf), LV_SYMBOL_VOLUME_MAX "\nVolume\n%d%%", volume_percent);
                set_btn_color(setting_btns[i], 0x0D2B4C);
            }
            lv_label_set_text(setting_lbls[i], bbuf);
            continue;
        }
        if (strcmp(it->id, "battery") == 0) {
            if (pct >= 0) {
                snprintf(bbuf, sizeof(bbuf), "Battery\n%d%%", pct);
            } else {
                snprintf(bbuf, sizeof(bbuf), "Battery\n--%%");
            }
            lv_label_set_text(setting_lbls[i], bbuf);
            if (pct >= 0 && pct <= LOW_BATTERY_INDICATOR_PCT) {
                set_btn_color(setting_btns[i], 0x4A1010);
            } else if (pct >= 0 && pct < 30) {
                set_btn_color(setting_btns[i], 0x4D3300);
            } else if (pct >= 30) {
                set_btn_color(setting_btns[i], 0x133820);
            }
            continue;
        }
        if (strcmp(it->id, "wifi-setup") == 0) {
            bool w_on = wifi_is_enabled();
            lv_label_set_text(setting_lbls[i], w_on ? "Wi-Fi\nON" : "Wi-Fi\nOFF");
            set_btn_color(setting_btns[i], w_on ? TOGGLE_ON : TOGGLE_OFF);
            continue;
        }
        if (strcmp(it->id, "cache-art") == 0) {
            int done = 0, total = 0;
            bool active = false;
#if !defined(SIMULATOR) && !defined(__EMSCRIPTEN__)
            knobby_scryfall_get_precache_progress(&done, &total, &active);
#endif
            if (active && total > 0) {
                char cbuf[32];
                snprintf(cbuf, sizeof(cbuf), "Caching\n%d / %d", done, total);
                lv_label_set_text(setting_lbls[i], cbuf);
                set_btn_color(setting_btns[i], 0x0D47A1);
            } else if (total > 0 && done >= total) {
                char cbuf[32];
                snprintf(cbuf, sizeof(cbuf), LV_SYMBOL_OK " Cached\n%d / %d", done, total);
                lv_label_set_text(setting_lbls[i], cbuf);
                set_btn_color(setting_btns[i], TOGGLE_ON);
            } else {
                lv_label_set_text(setting_lbls[i], LV_SYMBOL_DOWNLOAD "\nCache\nAll Art");
                set_btn_color(setting_btns[i], 0x1A1A2E);
            }
            continue;
        }
        if (it->get == NULL) continue;
        v = it->get();
        lv_label_set_text(setting_lbls[i], it->label(v));
        set_btn_color(setting_btns[i], it->color ? it->color(v) : 0x1A1A2E);
    }

    for (i = 0; i < settings_page_count; i++) {
        if (settings_page_hdr_lbls[i] == NULL) continue;
        if (pct >= 0) {
            snprintf(bbuf, sizeof(bbuf), "Settings %d/%d  " LV_SYMBOL_BATTERY_FULL " %d%%",
                     i + 1, settings_page_count, pct);
            lv_obj_set_style_text_color(settings_page_hdr_lbls[i],
                (pct <= LOW_BATTERY_INDICATOR_PCT) ? lv_color_hex(0xFF453A) : lv_color_hex(0x98989F), 0);
        } else {
            snprintf(bbuf, sizeof(bbuf), "Settings  %d/%d", i + 1, settings_page_count);
            lv_obj_set_style_text_color(settings_page_hdr_lbls[i], lv_color_hex(0x98989F), 0);
        }
        lv_label_set_text(settings_page_hdr_lbls[i], bbuf);
    }
}

static void event_setting_item(lv_event_t *e)
{
    const setting_item_t *it = lv_event_get_user_data(e);
    if (it == NULL) return;
    if (it->navigate != NULL) {
        it->navigate();
        return;
    }
    it->set((it->get() + 1) % it->count);
    refresh_settings_pages_ui();
}

static void event_setting_more(lv_event_t *e)
{
    int page = (int)(intptr_t)lv_event_get_user_data(e);
    if (page >= 0 && page < settings_page_count)
        lv_scr_load(settings_pages[page]);
}

/* Chunk the flat item list into quad pages: 3 items + "More" per page.
   "More" always advances and wraps from the last page to the first, so
   tap navigation cycles just like the knob. */
static void build_settings_pages(void)
{
    int idx = 0;
    int page = 0;
    int total_pages = (SETTINGS_ITEM_COUNT + 2) / 3;

    while (idx < SETTINGS_ITEM_COUNT) {
        int remaining = SETTINGS_ITEM_COUNT - idx;
        int on_page = (remaining < 3) ? remaining : 3;
        int first = idx;
        int s;
        quad_item_t q[4];

        memset(q, 0, sizeof(q));
        for (s = 0; s < 4; s++) q[s].label = "";
        for (s = 0; s < on_page; s++, idx++) {
            const setting_item_t *it = &settings_items[idx];
            q[s].label = (it->label != NULL) ? it->label(it->get()) : it->fixed_label;
            q[s].cb = event_setting_item;
            q[s].enabled = true;
            q[s].event = (it->event != 0) ? it->event : LV_EVENT_CLICKED;
            q[s].user_data = (void *)it;
            setting_page_of[idx] = page;
        }
        q[3].label = "More";
        q[3].cb = event_setting_more;
        q[3].enabled = true;
        q[3].event = LV_EVENT_CLICKED;
        q[3].icon = LV_SYMBOL_RIGHT;
        q[3].user_data = (void *)(intptr_t)((page + 1) % total_pages);
        build_quad_screen(&settings_pages[page], q);
        for (s = 0; s < on_page; s++) {
            setting_btns[first + s] = lv_obj_get_child(settings_pages[page], s);
            setting_lbls[first + s] = lv_obj_get_child(setting_btns[first + s], 0);
        }
        {
            char pbuf[32];
            lv_obj_t *pg_lbl = lv_label_create(settings_pages[page]);
            snprintf(pbuf, sizeof(pbuf), "Settings  %d/%d", page + 1, total_pages);
            lv_label_set_text(pg_lbl, pbuf);
            lv_obj_set_style_text_color(pg_lbl, lv_color_hex(0x98989F), 0);
            lv_obj_set_style_text_font(pg_lbl, &lv_font_montserrat_12, 0);
            lv_obj_align(pg_lbl, LV_ALIGN_TOP_MID, 0, 20);
            settings_page_hdr_lbls[page] = pg_lbl;
        }
        page++;
    }
    settings_page_count = page;
    refresh_settings_pages_ui();
}

bool settings_handle_back(lv_obj_t *screen)
{
    int i;

    if (screen == screen_ota_update) {
        if (knobby_ota_is_pull_installing()) return true;
        knobby_ota_stop();
        if (ota_poll_timer != NULL) lv_timer_pause(ota_poll_timer);
        if (ota_return_screen != NULL && ota_return_screen != screen_ota_update) {
            lv_obj_t *ret = ota_return_screen;
            ota_return_screen = NULL;
            if (ret == screen_welcome_game) {
                open_welcome_game_screen();
            } else if (ret == screen_welcome_mode) {
                open_welcome_mode_screen();
            } else {
                lv_scr_load(ret);
            }
        } else {
            lv_scr_load(settings_pages[settings_item_page("wifi-ota")]);
        }
        return true;
    }
    if (screen == screen_battery) {
        if (battery_screen_timer != NULL) lv_timer_pause(battery_screen_timer);
        if (battery_return_screen != NULL &&
            battery_return_screen != screen_battery &&
            battery_return_screen != screen_sleep_charge) {
            lv_obj_t *ret = battery_return_screen;
            battery_return_screen = NULL;
            if (ret == screen_welcome_game) {
                open_welcome_game_screen();
            } else if (ret == screen_welcome_mode) {
                open_welcome_mode_screen();
            } else {
                refresh_settings_pages_ui();
                lv_scr_load(ret);
            }
        } else {
            refresh_settings_pages_ui();
            lv_scr_load(settings_pages[settings_item_page("battery")]);
        }
        return true;
    }
    for (i = 0; i < SETTINGS_ITEM_COUNT; i++) {
        if (settings_items[i].nav_screen != NULL && screen == *settings_items[i].nav_screen) {
            if (screen == screen_settings || screen == screen_volume || screen == screen_rotate) settings_save();
            refresh_settings_pages_ui();
            lv_scr_load(settings_pages[setting_page_of[i]]);
            return true;
        }
    }
    /* Back from any settings page exits to the quad menu — back means
       "leave settings", not "previous page" (the knob flips pages). */
    for (i = 0; i < settings_page_count; i++) {
        if (screen == settings_pages[i]) {
            settings_save();
            if (settings_return_screen != NULL) {
                lv_obj_t *ret = settings_return_screen;
                settings_return_screen = NULL;
                if (ret == screen_welcome_game) {
                    open_welcome_game_screen();
                } else if (ret == screen_welcome_mode) {
                    open_welcome_mode_screen();
                } else {
                    lv_scr_load(ret);
                }
            } else if (match_setup_pending && screen_match_setup != NULL) {
                lv_scr_load(screen_match_setup);
            } else {
                lv_scr_load(screen_quad_menu);
            }
            return true;
        }
    }
    return false;
}

/* Knob left/right flips between settings pages, with wraparound.
   Returns false when the active screen is not a settings page. */
bool settings_knob_page(int dir)
{
    int i;

    for (i = 0; i < settings_page_count; i++) {
        if (lv_scr_act() == settings_pages[i]) {
            refresh_settings_pages_ui();
            lv_scr_load(settings_pages[(i + dir + settings_page_count) % settings_page_count]);
            return true;
        }
    }
    return false;
}

int settings_item_page(const char *id)
{
    int i;
    for (i = 0; i < SETTINGS_ITEM_COUNT; i++) {
        if (strcmp(settings_items[i].id, id) == 0)
            return setting_page_of[i];
    }
    return -1;
}

static void event_quad_tools(lv_event_t *e)
{
    (void)e;
    lv_scr_load(screen_tools_menu);
}

static void event_general_game_mode(lv_event_t *e)
{
    (void)e;
    open_game_mode_menu();
}

static void event_open_damage_log(lv_event_t *e)
{
    (void)e;
    open_damage_log_screen();
}

static void event_tool_stats(lv_event_t *e)
{
    (void)e;
    open_stats_screen();
}

static void event_general_reset(lv_event_t *e)
{
    (void)e;
    reset_all_values();
    back_to_main();
    lv_indev_wait_release(lv_indev_get_act());
}

// ---------- screen builders ----------
static void event_close_to_main_click(lv_event_t *e)
{
    (void)e;
    back_to_main();
}

void build_quad_menus(void)
{
    quad_item_t main_items[4] = {
        {"Settings",      event_quad_screen_settings, true, LV_EVENT_CLICKED,      LV_SYMBOL_SETTINGS, NULL, NULL},
        {"Game\nSetup",   event_general_game_mode,    true, LV_EVENT_CLICKED,      "\xEE\xA6\x87",   &mana_counter_icons_16, NULL},
        {"Tools",         event_quad_tools,           true, LV_EVENT_CLICKED,      LV_SYMBOL_CHARGE,   NULL, NULL},
        {"Reset\n(Hold)", event_general_reset,        true, LV_EVENT_LONG_PRESSED, LV_SYMBOL_REFRESH,  NULL, NULL},
    };
    build_quad_screen(&screen_quad_menu, main_items);

    /* Tint Reset icon badge iOS system red to signal destructive action */
    {
        lv_obj_t *rst_btn = lv_obj_get_child(screen_quad_menu, 3);
        lv_obj_t *rst_badge = lv_obj_get_child(rst_btn, 1);
        ff6_style_danger_btn(rst_btn, 8);
        lv_obj_set_style_border_color(rst_btn, lv_color_hex(0x5C232C), 0);
        if (rst_badge != NULL) {
            lv_obj_set_style_bg_color(rst_badge, lv_color_hex(0x3D1A1E), 0);
            lv_obj_t *rst_ico = lv_obj_get_child(rst_badge, 0);
            if (rst_ico != NULL) lv_obj_set_style_text_color(rst_ico, lv_color_hex(0xFF453A), 0);
        }
    }

    /* Root quad menu hub shows Close (X) icon and returns straight to match */
    {
        lv_obj_t *hub = lv_obj_get_child(screen_quad_menu, 4);
        if (hub != NULL) {
            lv_obj_remove_event_cb(hub, event_top_back_click);
            lv_obj_add_event_cb(hub, event_close_to_main_click, LV_EVENT_CLICKED, NULL);
            lv_obj_t *hlbl = lv_obj_get_child(hub, 0);
            if (hlbl != NULL) lv_label_set_text(hlbl, LV_SYMBOL_CLOSE);
        }
    }

    /* Clean 3-Card iOS Tools Menu: Timer, Statistics, Event Log (Dice & Mana Pool removed) */
    screen_tools_menu = lv_obj_create(NULL);
    lv_obj_set_size(screen_tools_menu, 360, 360);
    ff6_style_screen(screen_tools_menu);
    lv_obj_set_style_border_width(screen_tools_menu, 0, 0);
    lv_obj_set_scrollbar_mode(screen_tools_menu, LV_SCROLLBAR_MODE_OFF);

    {
        lv_obj_t *ttitle = lv_label_create(screen_tools_menu);
        lv_label_set_text(ttitle, "Tools");
        lv_obj_set_style_text_color(ttitle, lv_color_white(), 0);
        lv_obj_set_style_text_font(ttitle, &lv_font_montserrat_22, 0);
        lv_obj_align(ttitle, LV_ALIGN_TOP_MID, 14, 26);

        static const struct {
            const char *name;
            const char *sub;
            const char *icon;
            uint32_t accent;
            lv_event_cb_t cb;
        } tool_cards[3] = {
            {"Timer",      "Chess Clock & Stopwatch", LV_SYMBOL_BELL, 0xFF9F0A, event_tool_timer},
            {"Statistics", "Matches & Overall Win %", LV_SYMBOL_BARS, 0xBF5AF2, event_tool_stats},
            {"Event Log",  "Damage History & Undo",   LV_SYMBOL_LIST, 0x0A84FF, event_open_damage_log},
        };

        for (int i = 0; i < 3; i++) {
            lv_obj_t *card = lv_btn_create(screen_tools_menu);
            lv_obj_remove_style_all(card);
            lv_obj_clear_flag(card, LV_OBJ_FLAG_PRESS_LOCK);
            lv_obj_set_size(card, 236, 58);
            lv_obj_set_pos(card, 62, (lv_coord_t)(84 + i * 68));
            lv_obj_set_style_radius(card, 16, 0);
            ff6_style_btn(card, 8);
            lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(card, 1, 0);
            lv_obj_set_style_border_color(card, lv_color_hex(0x38383A), 0);
            lv_obj_set_style_bg_color(card, lv_color_hex(FF6_WIN_ELEV_TOP), LV_STATE_PRESSED);
            lv_obj_add_event_cb(card, tool_cards[i].cb, LV_EVENT_CLICKED, NULL);

            lv_obj_t *badge = make_plain_box(card, 36, 36);
            lv_obj_set_style_radius(badge, LV_RADIUS_CIRCLE, 0);
            lv_obj_set_style_bg_color(badge, lv_color_hex(FF6_WIN_ELEV_TOP), 0);
            lv_obj_set_style_bg_opa(badge, LV_OPA_COVER, 0);
            lv_obj_align(badge, LV_ALIGN_LEFT_MID, 12, 0);

            lv_obj_t *ico = lv_label_create(badge);
            lv_label_set_text(ico, tool_cards[i].icon);
            lv_obj_set_style_text_color(ico, lv_color_hex(tool_cards[i].accent), 0);
            lv_obj_set_style_text_font(ico, &lv_font_montserrat_16, 0);
            lv_obj_center(ico);

            lv_obj_t *nl = lv_label_create(card);
            lv_label_set_text(nl, tool_cards[i].name);
            lv_obj_set_style_text_color(nl, lv_color_white(), 0);
            lv_obj_set_style_text_font(nl, &lv_font_montserrat_16, 0);
            lv_obj_align(nl, LV_ALIGN_LEFT_MID, 58, -9);

            lv_obj_t *sl = lv_label_create(card);
            lv_label_set_text(sl, tool_cards[i].sub);
            lv_obj_set_style_text_color(sl, lv_color_hex(0x98989F), 0);
            lv_obj_set_style_text_font(sl, &lv_font_montserrat_12, 0);
            lv_obj_align(sl, LV_ALIGN_LEFT_MID, 58, 10);
        }

        make_top_back_btn(screen_tools_menu);
    }

    build_settings_pages();
}

void build_settings_screen(void)
{
    screen_settings = lv_obj_create(NULL);
    lv_obj_set_size(screen_settings, 360, 360);
    ff6_style_screen(screen_settings);
    lv_obj_set_style_border_width(screen_settings, 0, 0);
    lv_obj_set_scrollbar_mode(screen_settings, LV_SCROLLBAR_MODE_OFF);

    arc_brightness = lv_arc_create(screen_settings);
    lv_obj_set_size(arc_brightness, 280, 280);
    lv_obj_align(arc_brightness, LV_ALIGN_CENTER, 0, 0);
    lv_arc_set_rotation(arc_brightness, 90);
    lv_arc_set_bg_angles(arc_brightness, 0, 360);
    lv_arc_set_range(arc_brightness, 0, 100);
    lv_arc_set_value(arc_brightness, brightness_percent);
    lv_obj_remove_style(arc_brightness, NULL, LV_PART_KNOB);
    lv_obj_clear_flag(arc_brightness, LV_OBJ_FLAG_CLICKABLE);

    label_settings_value = lv_label_create(screen_settings);
    lv_label_set_text(label_settings_value, "Brightness: 80%");
    lv_obj_set_style_text_color(label_settings_value, lv_color_white(), 0);
    lv_obj_set_style_text_font(label_settings_value, &lv_font_montserrat_32, 0);
    lv_obj_align(label_settings_value, LV_ALIGN_CENTER, 0, -14);

    label_settings_hint = lv_label_create(screen_settings);
    lv_label_set_text(label_settings_hint, "Turn knob for brightness");
    lv_obj_set_style_text_color(label_settings_hint, lv_color_hex(0x6A6A6A), 0);
    lv_obj_set_style_text_font(label_settings_hint, &lv_font_montserrat_14, 0);
    lv_obj_align(label_settings_hint, LV_ALIGN_CENTER, 0, 24);

    make_top_back_btn(screen_settings);
}

void build_volume_screen(void)
{
    screen_volume = lv_obj_create(NULL);
    lv_obj_set_size(screen_volume, 360, 360);
    ff6_style_screen(screen_volume);
    lv_obj_set_style_border_width(screen_volume, 0, 0);
    lv_obj_set_scrollbar_mode(screen_volume, LV_SCROLLBAR_MODE_OFF);

    arc_volume = lv_arc_create(screen_volume);
    lv_obj_set_size(arc_volume, 280, 280);
    lv_obj_align(arc_volume, LV_ALIGN_CENTER, 0, 0);
    lv_arc_set_rotation(arc_volume, 270);
    lv_arc_set_bg_angles(arc_volume, 0, 360);
    lv_arc_set_range(arc_volume, 0, 100);
    lv_arc_set_value(arc_volume, volume_percent);
    lv_obj_remove_style(arc_volume, NULL, LV_PART_KNOB);
    lv_obj_clear_flag(arc_volume, LV_OBJ_FLAG_CLICKABLE);

    label_volume_title = lv_label_create(screen_volume);
    lv_label_set_text(label_volume_title, LV_SYMBOL_VOLUME_MID " Volume");
    lv_obj_set_style_text_color(label_volume_title, lv_color_hex(FF6_CYAN), 0);
    lv_obj_set_style_text_font(label_volume_title, &lv_font_montserrat_16, 0);
    lv_obj_align(label_volume_title, LV_ALIGN_CENTER, 0, -56);

    label_volume_value = lv_label_create(screen_volume);
    lv_label_set_text(label_volume_value, "20%");
    lv_obj_set_style_text_color(label_volume_value, lv_color_white(), 0);
    lv_obj_set_style_text_font(label_volume_value, &lv_font_montserrat_32, 0);
    lv_obj_align(label_volume_value, LV_ALIGN_CENTER, 0, -4);

    label_volume_hint = lv_label_create(screen_volume);
    lv_label_set_text(label_volume_hint, "Turn knob for volume");
    lv_obj_set_style_text_color(label_volume_hint, lv_color_hex(0x98989F), 0);
    lv_obj_set_style_text_font(label_volume_hint, &lv_font_montserrat_14, 0);
    lv_obj_align(label_volume_hint, LV_ALIGN_CENTER, 0, 44);

    btn_volume_mute = lv_btn_create(screen_volume);
    lv_obj_remove_style_all(btn_volume_mute);
    lv_obj_set_size(btn_volume_mute, 112, 32);
    lv_obj_align(btn_volume_mute, LV_ALIGN_CENTER, 0, 86);
    lv_obj_set_style_radius(btn_volume_mute, 16, 0);
    lv_obj_set_style_bg_color(btn_volume_mute, lv_color_hex(0x3D260A), 0);
    lv_obj_set_style_bg_opa(btn_volume_mute, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(btn_volume_mute, 1, 0);
    lv_obj_set_style_border_color(btn_volume_mute, lv_color_hex(0xFF9F0A), 0);
    lv_obj_add_event_cb(btn_volume_mute, event_toggle_volume_mute, LV_EVENT_CLICKED, NULL);

    lbl_volume_mute = lv_label_create(btn_volume_mute);
    lv_label_set_text(lbl_volume_mute, LV_SYMBOL_MUTE " Mute");
    lv_obj_set_style_text_color(lbl_volume_mute, lv_color_hex(0xFF9F0A), 0);
    lv_obj_set_style_text_font(lbl_volume_mute, &lv_font_montserrat_12, 0);
    lv_obj_center(lbl_volume_mute);

    make_top_back_btn(screen_volume);
}

void build_battery_screen(void)
{
    screen_battery = lv_obj_create(NULL);
    lv_obj_set_size(screen_battery, 360, 360);
    ff6_style_screen(screen_battery);
    lv_obj_set_style_border_width(screen_battery, 0, 0);
    lv_obj_set_scrollbar_mode(screen_battery, LV_SCROLLBAR_MODE_OFF);

    arc_battery = lv_arc_create(screen_battery);
    lv_obj_set_size(arc_battery, 276, 276);
    lv_obj_align(arc_battery, LV_ALIGN_CENTER, 0, 0);
    lv_arc_set_rotation(arc_battery, 270);
    lv_arc_set_bg_angles(arc_battery, 0, 360);
    lv_arc_set_range(arc_battery, 0, 100);
    lv_arc_set_value(arc_battery, 0);
    lv_obj_remove_style(arc_battery, NULL, LV_PART_KNOB);
    lv_obj_clear_flag(arc_battery, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_color(arc_battery, lv_color_hex(0x242428), LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc_battery, 16, LV_PART_MAIN);
    lv_obj_set_style_arc_color(arc_battery, lv_color_hex(0x30D158), LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(arc_battery, 16, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(arc_battery, true, LV_PART_INDICATOR);

    lv_obj_t *title = lv_label_create(screen_battery);
    lv_label_set_text(title, "Battery");
    lv_obj_set_style_text_color(title, lv_color_hex(0x98989F), 0);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_16, 0);
    lv_obj_align(title, LV_ALIGN_CENTER, 0, -56);

    label_settings_battery = lv_label_create(screen_battery);
    lv_label_set_text(label_settings_battery, "--%");
    lv_obj_set_style_text_color(label_settings_battery, lv_color_hex(0x30D158), 0);
    lv_obj_set_style_text_font(label_settings_battery, &lv_font_montserrat_bold_56, 0);
    lv_obj_align(label_settings_battery, LV_ALIGN_CENTER, 0, -4);

    label_settings_battery_status = lv_label_create(screen_battery);
    lv_label_set_text(label_settings_battery_status, "Good");
    lv_obj_set_style_text_color(label_settings_battery_status, lv_color_hex(0x30D158), 0);
    lv_obj_set_style_text_font(label_settings_battery_status, &lv_font_montserrat_16, 0);
    lv_obj_align(label_settings_battery_status, LV_ALIGN_CENTER, 0, 42);

    label_settings_battery_detail = lv_label_create(screen_battery);
    lv_label_set_text(label_settings_battery_detail, "No calibrated reading");
    lv_obj_set_style_text_color(label_settings_battery_detail, lv_color_hex(0x7A7A7A), 0);
    lv_obj_set_style_text_font(label_settings_battery_detail, &lv_font_montserrat_12, 0);
    lv_obj_align(label_settings_battery_detail, LV_ALIGN_CENTER, 0, 68);

    /* Sleep-Charge Mode button at bottom of Battery screen */
    {
        lv_obj_t *btn_sc = lv_btn_create(screen_battery);
        lv_obj_remove_style_all(btn_sc);
        lv_obj_set_size(btn_sc, 136, 32);
        lv_obj_align(btn_sc, LV_ALIGN_CENTER, 0, 104);
        lv_obj_set_style_radius(btn_sc, 16, 0);
        lv_obj_set_style_bg_color(btn_sc, lv_color_hex(0x0D2B4C), 0);
        lv_obj_set_style_bg_opa(btn_sc, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(btn_sc, 1, 0);
        lv_obj_set_style_border_color(btn_sc, lv_color_hex(0x0A84FF), 0);
        lv_obj_add_event_cb(btn_sc, event_open_sleep_charge, LV_EVENT_CLICKED, NULL);
        lv_obj_t *lsc = lv_label_create(btn_sc);
        lv_label_set_text(lsc, LV_SYMBOL_CHARGE " Sleep-Charge");
        lv_obj_set_style_text_color(lsc, lv_color_hex(0x0A84FF), 0);
        lv_obj_set_style_text_font(lsc, &lv_font_montserrat_12, 0);
        lv_obj_center(lsc);
    }

    make_top_back_btn(screen_battery);

    /* Dedicated Full-Screen Low-Power Sleep-Charge Screen */
    screen_sleep_charge = lv_obj_create(NULL);
    lv_obj_set_size(screen_sleep_charge, 360, 360);
    ff6_style_screen(screen_sleep_charge);
    lv_obj_set_style_border_width(screen_sleep_charge, 0, 0);
    lv_obj_set_scrollbar_mode(screen_sleep_charge, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_flag(screen_sleep_charge, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(screen_sleep_charge, event_exit_sleep_charge, LV_EVENT_CLICKED, NULL);

    arc_sleep_charge = lv_arc_create(screen_sleep_charge);
    lv_obj_set_size(arc_sleep_charge, 316, 316);
    lv_obj_align(arc_sleep_charge, LV_ALIGN_CENTER, 0, 0);
    lv_arc_set_rotation(arc_sleep_charge, 270);
    lv_arc_set_bg_angles(arc_sleep_charge, 0, 360);
    lv_arc_set_range(arc_sleep_charge, 0, 100);
    lv_arc_set_value(arc_sleep_charge, 0);
    lv_obj_remove_style(arc_sleep_charge, NULL, LV_PART_KNOB);
    lv_obj_clear_flag(arc_sleep_charge, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_color(arc_sleep_charge, lv_color_hex(0x1C1C1E), LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc_sleep_charge, 18, LV_PART_MAIN);
    lv_obj_set_style_arc_color(arc_sleep_charge, lv_color_hex(0x0A84FF), LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(arc_sleep_charge, 18, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(arc_sleep_charge, true, LV_PART_INDICATOR);

    lbl_sleep_pct = lv_label_create(screen_sleep_charge);
    lv_label_set_text(lbl_sleep_pct, "--%");
    lv_obj_set_style_text_color(lbl_sleep_pct, lv_color_hex(0x0A84FF), 0);
    lv_obj_set_style_text_font(lbl_sleep_pct, &lv_font_montserrat_bold_56, 0);
    lv_obj_align(lbl_sleep_pct, LV_ALIGN_CENTER, 0, -18);

    lbl_sleep_status = lv_label_create(screen_sleep_charge);
    lv_label_set_text(lbl_sleep_status, LV_SYMBOL_CHARGE " Charging");
    lv_obj_set_style_text_color(lbl_sleep_status, lv_color_hex(0x0A84FF), 0);
    lv_obj_set_style_text_font(lbl_sleep_status, &lv_font_montserrat_16, 0);
    lv_obj_align(lbl_sleep_status, LV_ALIGN_CENTER, 0, 32);

    lbl_sleep_eta = lv_label_create(screen_sleep_charge);
    lv_label_set_text(lbl_sleep_eta, "");
    lv_obj_set_style_text_color(lbl_sleep_eta, lv_color_hex(0x98989F), 0);
    lv_obj_set_style_text_font(lbl_sleep_eta, &lv_font_montserrat_14, 0);
    lv_obj_align(lbl_sleep_eta, LV_ALIGN_CENTER, 0, 58);

    lv_obj_t *hint = lv_label_create(screen_sleep_charge);
    lv_label_set_text(hint, "Tap anywhere to wake");
    lv_obj_set_style_text_color(hint, lv_color_hex(0x555558), 0);
    lv_obj_set_style_text_font(hint, &lv_font_montserrat_12, 0);
    lv_obj_align(hint, LV_ALIGN_CENTER, 0, 96);

    battery_screen_timer = lv_timer_create(battery_screen_timer_cb, 1000, NULL);
    lv_timer_pause(battery_screen_timer);
}

void build_rotate_screen(void)
{
    screen_rotate = lv_obj_create(NULL);
    lv_obj_set_size(screen_rotate, 360, 360);
    ff6_style_screen(screen_rotate);
    lv_obj_set_style_border_width(screen_rotate, 0, 0);
    lv_obj_set_scrollbar_mode(screen_rotate, LV_SCROLLBAR_MODE_OFF);

    lv_obj_t *title = lv_label_create(screen_rotate);
    lv_label_set_text(title, "Rotate Screen");
    lv_obj_set_style_text_color(title, lv_color_white(), 0);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_22, 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 60);

    label_rotate_value = lv_label_create(screen_rotate);
    lv_label_set_text(label_rotate_value, "0°");
    lv_obj_set_style_text_color(label_rotate_value, lv_color_white(), 0);
    lv_obj_set_style_text_font(label_rotate_value, &lv_font_montserrat_32, 0);
    lv_obj_align(label_rotate_value, LV_ALIGN_CENTER, 0, -10);

    lv_obj_t *hint = lv_label_create(screen_rotate);
    lv_label_set_text(hint, "Turn knob to rotate");
    lv_obj_set_style_text_color(hint, lv_color_hex(0x6A6A6A), 0);
    lv_obj_set_style_text_font(hint, &lv_font_montserrat_14, 0);
    lv_obj_align(hint, LV_ALIGN_CENTER, 0, 40);

    make_top_back_btn(screen_rotate);
}

/* ---------- Wi-Fi OTA Firmware Update Screen ---------- */
static void ota_refresh_ui(void)
{
    char ip[32], st[96], url[64], rlbl[24], notes[96];
    knobby_ota_get_ip(ip, sizeof(ip));
    knobby_ota_get_status(st, sizeof(st));
    knobby_ota_get_remote_label(rlbl, sizeof(rlbl));
    knobby_ota_get_remote_notes(notes, sizeof(notes));

    bool installing = knobby_ota_is_pull_installing();
    bool checking   = knobby_ota_is_checking();
    bool avail      = knobby_ota_update_available();

    if (knobby_ota_is_active()) {
        snprintf(url, sizeof(url), "Local: http://%s/", ip);
    } else if (wifi_is_enabled()) {
        if (knobby_ota_start()) {
            knobby_ota_get_ip(ip, sizeof(ip));
            snprintf(url, sizeof(url), "Local: http://%s/", ip);
            knobby_ota_get_status(st, sizeof(st));
        } else {
            snprintf(url, sizeof(url), "Connecting Wi-Fi...");
        }
    } else {
        snprintf(url, sizeof(url), "Enable Wi-Fi first");
    }

    if (ota_meta_lbl != NULL) {
        char mbuf[48];
        snprintf(mbuf, sizeof(mbuf), "Rotary Life Counter %s | %s", KNOBBY_FW_VERSION, knobby_ota_get_board_name());
        lv_label_set_text(ota_meta_lbl, mbuf);
    }
    if (ota_url_lbl != NULL) lv_label_set_text(ota_url_lbl, url);
    if (ota_status_lbl != NULL) lv_label_set_text(ota_status_lbl, st);
    if (ota_bar != NULL) lv_bar_set_value(ota_bar, knobby_ota_get_progress(), LV_ANIM_OFF);

    if (ota_notes_lbl != NULL) {
        if (avail && notes[0] != '\0') {
            lv_label_set_text(ota_notes_lbl, notes);
            lv_obj_clear_flag(ota_notes_lbl, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(ota_notes_lbl, LV_OBJ_FLAG_HIDDEN);
        }
    }

    if (ota_check_btn != NULL && ota_install_btn != NULL) {
        if (installing) {
            lv_obj_add_flag(ota_check_btn, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(ota_install_btn, LV_OBJ_FLAG_HIDDEN);
        } else if (avail) {
            lv_obj_clear_flag(ota_check_btn, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_pos(ota_check_btn, 58, 224);
            lv_obj_clear_flag(ota_install_btn, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_pos(ota_install_btn, 178, 224);
            if (ota_install_lbl != NULL) {
                char ibuf[32];
                if (rlbl[0] != '\0') {
                    snprintf(ibuf, sizeof(ibuf), LV_SYMBOL_DOWNLOAD " Install %s", rlbl);
                } else {
                    snprintf(ibuf, sizeof(ibuf), LV_SYMBOL_DOWNLOAD " Install");
                }
                lv_label_set_text(ota_install_lbl, ibuf);
            }
        } else {
            lv_obj_clear_flag(ota_check_btn, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_pos(ota_check_btn, 124, 224);
            lv_obj_add_flag(ota_install_btn, LV_OBJ_FLAG_HIDDEN);
        }
    }

    if (ota_check_lbl != NULL) {
        lv_label_set_text(ota_check_lbl, checking ? "Checking..." : LV_SYMBOL_REFRESH " Check");
    }

    if (ota_back_btn != NULL) {
        if (installing) {
            lv_obj_add_flag(ota_back_btn, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_clear_flag(ota_back_btn, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static void ota_poll_cb(lv_timer_t *t)
{
    (void)t;
    if (lv_scr_act() != screen_ota_update) {
        if (!knobby_ota_is_pull_installing()) {
            knobby_ota_stop();
        }
        if (ota_poll_timer != NULL) lv_timer_pause(ota_poll_timer);
        return;
    }
    ota_refresh_ui();
}

static void cb_ota_check_now(lv_event_t *e)
{
    (void)e;
    if (knobby_ota_is_checking() || knobby_ota_is_pull_installing()) return;
    if (!wifi_is_enabled()) wifi_set_enabled(true);
    knobby_ota_check_now();
    ota_refresh_ui();
}

static void cb_ota_install_now(lv_event_t *e)
{
    (void)e;
    if (knobby_ota_is_pull_installing()) return;
    knobby_ota_start_pull_install();
    ota_refresh_ui();
}

static void cb_ota_back(lv_event_t *e)
{
    (void)e;
    if (knobby_ota_is_pull_installing()) return;
    knobby_ota_stop();
    if (ota_poll_timer != NULL) lv_timer_pause(ota_poll_timer);
    if (ota_return_screen != NULL && ota_return_screen != screen_ota_update) {
        lv_obj_t *ret = ota_return_screen;
        ota_return_screen = NULL;
        if (ret == screen_welcome_game) {
            open_welcome_game_screen();
        } else if (ret == screen_welcome_mode) {
            open_welcome_mode_screen();
        } else {
            lv_scr_load(ret);
        }
    } else {
        lv_scr_load(settings_pages[settings_item_page("wifi-ota")]);
    }
}

void build_ota_screen(void)
{
    screen_ota_update = lv_obj_create(NULL);
    lv_obj_set_size(screen_ota_update, 360, 360);
    lv_obj_set_style_bg_color(screen_ota_update, lv_color_hex(FF6_BG_TOP), 0);
    lv_obj_set_style_bg_opa(screen_ota_update, LV_OPA_COVER, 0);
    lv_obj_set_scrollbar_mode(screen_ota_update, LV_SCROLLBAR_MODE_OFF);

    lv_obj_t *title = lv_label_create(screen_ota_update);
    lv_label_set_text(title, "WI-FI UPDATE");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(FF6_CYAN), 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 30);

    ota_meta_lbl = lv_label_create(screen_ota_update);
    char mbuf[48];
    snprintf(mbuf, sizeof(mbuf), "Rotary Life Counter %s | %s", KNOBBY_FW_VERSION, knobby_ota_get_board_name());
    lv_label_set_text(ota_meta_lbl, mbuf);
    lv_obj_set_style_text_font(ota_meta_lbl, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(ota_meta_lbl, lv_color_hex(FF6_SUBTEXT), 0);
    lv_obj_align(ota_meta_lbl, LV_ALIGN_TOP_MID, 0, 52);

    ota_url_lbl = lv_label_create(screen_ota_update);
    lv_label_set_text(ota_url_lbl, "Starting...");
    lv_obj_set_style_text_font(ota_url_lbl, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(ota_url_lbl, lv_color_hex(0x64FF96), 0);
    lv_obj_set_style_text_align(ota_url_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(ota_url_lbl, LV_ALIGN_TOP_MID, 0, 78);

    ota_bar = lv_bar_create(screen_ota_update);
    lv_obj_set_size(ota_bar, 220, 12);
    lv_obj_align(ota_bar, LV_ALIGN_TOP_MID, 0, 108);
    lv_bar_set_range(ota_bar, 0, 100);
    lv_bar_set_value(ota_bar, 0, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(ota_bar, lv_color_hex(0x162C52), LV_PART_MAIN);
    lv_obj_set_style_bg_color(ota_bar, lv_color_hex(FF6_CYAN), LV_PART_INDICATOR);

    ota_status_lbl = lv_label_create(screen_ota_update);
    lv_label_set_text(ota_status_lbl, "Ready");
    lv_obj_set_width(ota_status_lbl, 260);
    lv_label_set_long_mode(ota_status_lbl, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(ota_status_lbl, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(ota_status_lbl, lv_color_white(), 0);
    lv_obj_set_style_text_align(ota_status_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(ota_status_lbl, LV_ALIGN_TOP_MID, 0, 132);

    ota_notes_lbl = lv_label_create(screen_ota_update);
    lv_label_set_text(ota_notes_lbl, "");
    lv_obj_set_width(ota_notes_lbl, 250);
    lv_label_set_long_mode(ota_notes_lbl, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(ota_notes_lbl, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(ota_notes_lbl, lv_color_hex(FF6_SUBTEXT), 0);
    lv_obj_set_style_text_align(ota_notes_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(ota_notes_lbl, LV_ALIGN_TOP_MID, 0, 174);
    lv_obj_add_flag(ota_notes_lbl, LV_OBJ_FLAG_HIDDEN);

    ota_check_btn = lv_btn_create(screen_ota_update);
    lv_obj_remove_style_all(ota_check_btn);
    lv_obj_set_size(ota_check_btn, 112, 36);
    lv_obj_set_pos(ota_check_btn, 124, 224);
    lv_obj_set_style_radius(ota_check_btn, 12, 0);
    lv_obj_set_style_bg_color(ota_check_btn, lv_color_hex(0x13385C), 0);
    lv_obj_set_style_bg_opa(ota_check_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(ota_check_btn, 2, 0);
    lv_obj_set_style_border_color(ota_check_btn, lv_color_hex(FF6_CYAN), 0);
    lv_obj_add_event_cb(ota_check_btn, cb_ota_check_now, LV_EVENT_CLICKED, NULL);
    ota_check_lbl = lv_label_create(ota_check_btn);
    lv_label_set_text(ota_check_lbl, LV_SYMBOL_REFRESH " Check");
    lv_obj_set_style_text_font(ota_check_lbl, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(ota_check_lbl, lv_color_hex(FF6_CYAN), 0);
    lv_obj_center(ota_check_lbl);

    ota_install_btn = lv_btn_create(screen_ota_update);
    lv_obj_remove_style_all(ota_install_btn);
    lv_obj_set_size(ota_install_btn, 124, 36);
    lv_obj_set_pos(ota_install_btn, 178, 224);
    lv_obj_set_style_radius(ota_install_btn, 12, 0);
    lv_obj_set_style_bg_color(ota_install_btn, lv_color_hex(0x134B32), 0);
    lv_obj_set_style_bg_opa(ota_install_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(ota_install_btn, 2, 0);
    lv_obj_set_style_border_color(ota_install_btn, lv_color_hex(0x64FF96), 0);
    lv_obj_add_event_cb(ota_install_btn, cb_ota_install_now, LV_EVENT_CLICKED, NULL);
    lv_obj_add_flag(ota_install_btn, LV_OBJ_FLAG_HIDDEN);
    ota_install_lbl = lv_label_create(ota_install_btn);
    lv_label_set_text(ota_install_lbl, LV_SYMBOL_DOWNLOAD " Install");
    lv_obj_set_style_text_font(ota_install_lbl, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(ota_install_lbl, lv_color_hex(0x64FF96), 0);
    lv_obj_center(ota_install_lbl);

    ota_back_btn = lv_btn_create(screen_ota_update);
    lv_obj_remove_style_all(ota_back_btn);
    lv_obj_set_size(ota_back_btn, 104, 34);
    lv_obj_align(ota_back_btn, LV_ALIGN_BOTTOM_MID, 0, -28);
    lv_obj_set_style_radius(ota_back_btn, 17, 0);
    lv_obj_set_style_bg_color(ota_back_btn, lv_color_hex(0x16243E), 0);
    lv_obj_set_style_bg_opa(ota_back_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(ota_back_btn, 1, 0);
    lv_obj_set_style_border_color(ota_back_btn, lv_color_hex(FF6_BORDER_SILVER), 0);
    lv_obj_add_event_cb(ota_back_btn, cb_ota_back, LV_EVENT_CLICKED, NULL);
    lv_obj_t *bl = lv_label_create(ota_back_btn);
    lv_label_set_text(bl, LV_SYMBOL_LEFT " Back");
    lv_obj_set_style_text_font(bl, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(bl, lv_color_white(), 0);
    lv_obj_center(bl);

    ota_poll_timer = lv_timer_create(ota_poll_cb, 400, NULL);
    lv_timer_pause(ota_poll_timer);
}

void open_ota_screen(void)
{
    lv_obj_t *cur = lv_scr_act();
    if (cur != NULL && cur != screen_ota_update) {
        ota_return_screen = cur;
    }
    if (!wifi_is_enabled()) {
        wifi_set_enabled(true);
    }
    knobby_ota_start();
    if (knobby_ota_has_manifest_url() && !knobby_ota_update_available() && !knobby_ota_is_checking()) {
        knobby_ota_check_now();
    }
    ota_refresh_ui();
    if (ota_poll_timer != NULL) lv_timer_resume(ota_poll_timer);
    if (screen_ota_update != NULL) {
        lv_scr_load(screen_ota_update);
    }
}
