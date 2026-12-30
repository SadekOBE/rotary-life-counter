#include "mtg_mod.h"
#include "game.h"
#include "timer.h"
#include "ui_1p.h"
#include "ui_mp.h"
#include "ui_player_menu.h"
#include "game_mode.h"
#include "damage_log.h"
#include "rename.h"
#include "profiles.h"
#include "../../core/hw.h"
#include "../../core/storage.h"
#include "../../core/settings.h"
#include "../../core/welcome.h"
#include "../../core/ff6_theme.h"
#include "../../../knobby_audio.h"

static lv_obj_t *mtg_previous_screen = NULL;

/* ---------- Home Screen MTG Card-Back Emblem ---------- */
static void mtg_add_mana_dot(lv_obj_t *parent, lv_coord_t x, lv_coord_t y,
                             uint32_t fill_hex, uint32_t rim_hex)
{
    lv_obj_t *dot = lv_obj_create(parent);
    lv_obj_remove_style_all(dot);
    lv_obj_set_size(dot, 16, 16);
    lv_obj_set_pos(dot, x, y);
    lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(dot, lv_color_hex(fill_hex), 0);
    lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(dot, 2, 0);
    lv_obj_set_style_border_color(dot, lv_color_hex(rim_hex), 0);
    lv_obj_clear_flag(dot, LV_OBJ_FLAG_CLICKABLE);
}

static void mtg_build_home_symbol(lv_obj_t *card_btn)
{
    /* Leather brown inner border */
    lv_obj_t *leather = lv_obj_create(card_btn);
    lv_obj_remove_style_all(leather);
    lv_obj_set_size(leather, 102, 150);
    lv_obj_center(leather);
    lv_obj_set_style_radius(leather, 8, 0);
    lv_obj_set_style_bg_color(leather, lv_color_hex(0x6B3E22), 0);
    lv_obj_set_style_bg_grad_color(leather, lv_color_hex(0x3D2111), 0);
    lv_obj_set_style_bg_grad_dir(leather, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(leather, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(leather, 2, 0);
    lv_obj_set_style_border_color(leather, lv_color_hex(0xC99852), 0);
    lv_obj_clear_flag(leather, LV_OBJ_FLAG_CLICKABLE);

    /* Central classic MTG oval medallion */
    lv_obj_t *oval = lv_obj_create(leather);
    lv_obj_remove_style_all(oval);
    lv_obj_set_size(oval, 82, 122);
    lv_obj_center(oval);
    lv_obj_set_style_radius(oval, 41, 0);
    lv_obj_set_style_bg_color(oval, lv_color_hex(0x8F6238), 0);
    lv_obj_set_style_bg_grad_color(oval, lv_color_hex(0x5A361A), 0);
    lv_obj_set_style_bg_grad_dir(oval, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(oval, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(oval, 2, 0);
    lv_obj_set_style_border_color(oval, lv_color_hex(0xE0B76A), 0);
    lv_obj_clear_flag(oval, LV_OBJ_FLAG_CLICKABLE);

    /* Classic 5-color WUBRG mana pentagon inside the oval */
    mtg_add_mana_dot(oval, 31, 30, 0xF6F2DC, 0xD4C89A); /* White (top) */
    mtg_add_mana_dot(oval, 53, 47, 0x2D8CEB, 0x9AD2FF); /* Blue  (upper-right) */
    mtg_add_mana_dot(oval, 45, 74, 0x241F29, 0x9EA4B0); /* Black (lower-right) */
    mtg_add_mana_dot(oval, 17, 74, 0xE0463A, 0xFF9E94); /* Red   (lower-left) */
    mtg_add_mana_dot(oval,  9, 47, 0x2C9E54, 0x8EF0AE); /* Green (upper-left) */
}

/* ---------- Menu-Facing & Gameplay Timer Hooks ---------- */
static void mtg_menu_facing_screen_event(lv_event_t *e)
{
    (void)e;
    menu_facing_refresh();
}

static void mtg_gameplay_screen_loaded_event(lv_event_t *e)
{
    (void)e;
    timers_resume_from_menu();
}

static void mtg_gameplay_screen_unloaded_event(lv_event_t *e)
{
    (void)e;
    timers_pause_for_menu();
}

static void mtg_hook_screens(void)
{
    lv_obj_t *scoped[] = {
        screen_player_menu, screen_eliminated_player_menu,
        screen_player_all_damage, screen_counter_menu, screen_counter_edit,
        screen_player_color_menu, screen_player_color_picker,
        screen_profiles_menu, screen_profile_decks, screen_commander_picker, screen_commander_custom,
        screen_player_name, screen_select, screen_damage,
    };
    for (size_t i = 0; i < sizeof(scoped) / sizeof(scoped[0]); i++) {
        if (scoped[i] == NULL) continue;
        lv_obj_add_event_cb(scoped[i], mtg_menu_facing_screen_event,
                            LV_EVENT_SCREEN_LOADED, NULL);
        lv_obj_add_event_cb(scoped[i], mtg_menu_facing_screen_event,
                            LV_EVENT_SCREEN_UNLOADED, NULL);
    }

    if (screen_multiplayer != NULL) {
        lv_obj_add_event_cb(screen_multiplayer, mtg_gameplay_screen_loaded_event,
                            LV_EVENT_SCREEN_LOADED, NULL);
        lv_obj_add_event_cb(screen_multiplayer, mtg_gameplay_screen_unloaded_event,
                            LV_EVENT_SCREEN_UNLOADED, NULL);
    }
    if (screen_1p != NULL) {
        lv_obj_add_event_cb(screen_1p, mtg_gameplay_screen_loaded_event,
                            LV_EVENT_SCREEN_LOADED, NULL);
        lv_obj_add_event_cb(screen_1p, mtg_gameplay_screen_unloaded_event,
                            LV_EVENT_SCREEN_UNLOADED, NULL);
    }
}

/* ---------- Lifecycle ---------- */
static void mtg_init(void)
{
    profiles_init();
    build_timer_menu_screen();
    build_main_screen();
    build_multiplayer_screen();
    build_player_menu_screen();
    build_eliminated_player_menu_screen();
    build_rename_screen();
    build_all_damage_screen();
    build_counter_menu_screen();
    build_counter_edit_screen();
    build_player_color_menu_screen();
    build_player_color_picker_screen();
    build_select_screen();
    build_damage_screen();
    build_damage_log_screen();
    build_quad_menus();
    build_game_mode_menu_screen();
    build_custom_life_screen();
    build_profiles_screens();
    build_stats_screen();
    build_match_setup_screen();
    build_wifi_setup_screen();
    mtg_hook_screens();

    refresh_main_ui();
    refresh_multiplayer_ui();
    refresh_rename_ui();
    refresh_select_ui();
    refresh_damage_ui();
    refresh_all_damage_ui();
    refresh_counter_edit_ui();

    knob_timer_init();
    knob_life_init();
}

static void mtg_enter(void)
{
    open_welcome_mode_screen();
}

static void mtg_exit(void)
{
    timers_pause_for_menu();
}

/* ---------- Screen Ownership & Input Routing ---------- */
static bool mtg_is_gameplay_screen(lv_obj_t *scr)
{
    return (scr != NULL) && (scr == screen_1p || scr == screen_multiplayer);
}

static void mtg_on_gameplay_wake(void)
{
    if (lv_scr_act() == screen_multiplayer) {
        refresh_multiplayer_ui();
    }
}

static bool mtg_owns_screen(lv_obj_t *scr)
{
    if (scr == NULL) return false;
    return scr == screen_1p ||
           scr == screen_multiplayer ||
           scr == screen_quad_menu ||
           scr == screen_tools_menu ||
           scr == screen_timer_menu ||
           scr == screen_damage_log ||
           scr == screen_select ||
           scr == screen_damage ||
           scr == screen_game_mode_menu ||
           scr == screen_custom_life ||
           scr == screen_player_menu ||
           scr == screen_eliminated_player_menu ||
           scr == screen_player_name ||
           scr == screen_counter_menu ||
           scr == screen_counter_edit ||
           scr == screen_player_all_damage ||
           scr == screen_player_color_menu ||
           scr == screen_player_color_picker ||
           scr == screen_profiles_menu ||
           scr == screen_profile_decks ||
           scr == screen_commander_picker ||
           scr == screen_commander_custom ||
           scr == screen_seat_editor ||
           scr == screen_table_setup ||
           scr == screen_match_setup ||
           scr == screen_stats ||
           scr == screen_stats_overall ||
           scr == screen_stats_winner ||
           scr == screen_match_detail ||
           scr == screen_phone_join;
}

static bool mtg_suppress_touch_click_sfx(lv_obj_t *scr)
{
    return mtg_is_gameplay_screen(scr);
}

static bool mtg_on_back(lv_obj_t *screen)
{
    if (screen == screen_quad_menu && mtg_previous_screen != NULL) {
        refresh_multiplayer_ui();
        lv_scr_load(mtg_previous_screen);
        return true;
    } else if (screen == screen_tools_menu) {
        lv_scr_load(screen_quad_menu);
        return true;
    } else if (screen == screen_timer_menu) {
        lv_scr_load(screen_tools_menu);
        return true;
    } else if (screen == screen_damage_log) {
        lv_scr_load(screen_tools_menu);
        return true;
    } else if (screen == screen_select) {
        back_to_main();
        return true;
    } else if (screen == screen_damage) {
        damage_cancel();
        open_select_screen();
        return true;
    } else if (screen == screen_game_mode_menu) {
        lv_scr_load(screen_quad_menu);
        return true;
    } else if (screen == screen_custom_life) {
        refresh_game_mode_menu_ui();
        lv_scr_load(screen_game_mode_menu);
        return true;
    } else if (profiles_handle_back(screen)) {
        return true;
    } else if (screen == screen_player_menu || screen == screen_eliminated_player_menu) {
        back_to_main();
        return true;
    } else if (screen == screen_profiles_menu) {
        open_player_menu(menu_player);
        return true;
    } else if (screen == screen_commander_picker) {
        open_profiles_menu();
        return true;
    } else if (screen == screen_commander_custom) {
        open_commander_picker();
        return true;
    } else if (screen == screen_stats || screen == screen_stats_overall) {
        lv_scr_load(screen_tools_menu);
        return true;
    } else if (screen == screen_stats_winner) {
        open_stats_screen();
        return true;
    } else if (screen == screen_match_setup) {
        open_welcome_mode_screen();
        return true;
    } else if (screen == screen_player_name) {
        if (!name_screen_handle_back()) {
            open_player_menu(menu_player);
        }
        return true;
    } else if (screen == screen_counter_menu) {
        open_player_menu(menu_player);
        return true;
    } else if (screen == screen_counter_edit) {
        open_counter_menu();
        return true;
    } else if (screen == screen_player_all_damage) {
        open_player_menu(menu_player);
        return true;
    } else if (screen == screen_player_color_menu) {
        open_player_menu(menu_player);
        return true;
    } else if (screen == screen_player_color_picker) {
        load_screen_if_needed(screen_player_color_menu);
        return true;
    }
    return false;
}

static bool mtg_on_swipe(lv_obj_t *screen, knob_swipe_direction_t direction)
{
    if (screen == screen_multiplayer && ui_mp_combat_modal_active()) {
        ui_mp_combat_close();
        return true;
    }
    if (screen == screen_multiplayer && ui_mp_counter_modal_active()) {
        ui_mp_counter_modal_close();
        return true;
    }
    if (mtg_is_gameplay_screen(screen)) {
        mtg_previous_screen = screen;
        open_quad_menu();
        return true;
    }
    if (direction == KNOB_SWIPE_LEFT || direction == KNOB_SWIPE_DOWN) {
        return mtg_on_back(screen);
    }
    return false;
}

static bool mtg_on_knob(lv_obj_t *scr, knob_event_t k, int dir, int step)
{
    if (scr == screen_1p) {
        selection_set_single(0);
        if (step != 0) change_player_life(step);
        return true;
    }
    if (scr == screen_damage) {
        if (step != 0) add_damage_to_selected_enemy(step);
        return true;
    }
    if (scr == screen_multiplayer) {
        if (ui_mp_combat_modal_active()) {
            if (step != 0) ui_mp_combat_knob_delta(step);
        } else if (ui_mp_counter_modal_active()) {
            if (step != 0) ui_mp_counter_modal_knob_delta(step);
        } else {
            if (step != 0) change_player_life(step);
        }
        return true;
    }
    if (scr == screen_player_all_damage) {
        if (step != 0) change_all_damage(step);
        return true;
    }
    if (scr == screen_custom_life) {
        if (step != 0) {
            change_custom_life(step);
            knobby_audio_play(SFX_MENU_NAV);
        }
        return true;
    }
    if (scr == screen_counter_edit) {
        if (step != 0) change_counter_edit(step);
        refresh_counter_edit_ui();
        return true;
    }
    if (scr == screen_damage_log) {
        if (k == KNOB_LEFT)       damage_log_select_prev();
        else if (k == KNOB_RIGHT) damage_log_select_next();
        if (dir != 0) knobby_audio_play(SFX_MENU_NAV);
        return true;
    }
    if (scr == screen_player_name) {
        if (k == KNOB_LEFT)       mru_select_prev();
        else if (k == KNOB_RIGHT) mru_select_next();
        if (dir != 0) knobby_audio_play(SFX_MENU_NAV);
        return true;
    }
    if (scr == screen_player_color_picker) {
        if (k == KNOB_LEFT)       change_player_color(-1);
        else if (k == KNOB_RIGHT) change_player_color(+1);
        if (dir != 0) knobby_audio_play(SFX_MENU_NAV);
        return true;
    }
    if (scr == screen_stats || scr == screen_stats_overall) {
        if (k == KNOB_LEFT)       stats_knob_scroll(-1);
        else if (k == KNOB_RIGHT) stats_knob_scroll(+1);
        if (dir != 0) knobby_audio_play(SFX_MENU_NAV);
        return true;
    }
    if (scr == screen_profiles_menu ||
        scr == screen_profile_decks ||
        scr == screen_commander_picker ||
        scr == screen_seat_editor ||
        scr == screen_commander_custom) {
        if (k == KNOB_LEFT)       profiles_knob_scroll(-1);
        else if (k == KNOB_RIGHT) profiles_knob_scroll(+1);
        if (dir != 0) knobby_audio_play(SFX_MENU_NAV);
        return true;
    }
    if (scr == screen_match_setup) {
        if (k == KNOB_LEFT)       match_setup_knob_players(-1);
        else if (k == KNOB_RIGHT) match_setup_knob_players(+1);
        if (dir != 0) knobby_audio_play(SFX_MENU_NAV);
        return true;
    }
    return false;
}

static void mtg_on_reset(void)
{
    bool had_1p_timer = (turn_ui_visible || turn_timer_enabled);
    knob_life_reset();

    brightness_percent = nvs_get_brightness();
    brightness_apply();

    turn_timer_reset();
    if (had_1p_timer) {
        turn_timer_start_fresh();
    }

    refresh_main_ui();
    refresh_select_ui();
    refresh_damage_ui();
    refresh_settings_ui();
    refresh_multiplayer_ui();

    refresh_rename_ui();
    refresh_all_damage_ui();
    refresh_counter_edit_ui();

    start_player_selection_animation();
}

static void mtg_on_boot_sync(void)
{
    profiles_start_boot_sync();
}

static const game_mod_t mtg_game_mod = {
    .id                       = GAME_ID_MTG,
    .name                     = "Magic: The Gathering",
    .short_name               = "MAGIC",
    .accent_hex               = FF6_CYAN,
    .build_symbol             = mtg_build_home_symbol,
    .init                     = mtg_init,
    .enter                    = mtg_enter,
    .exit                     = mtg_exit,
    .owns_screen              = mtg_owns_screen,
    .is_gameplay_screen       = mtg_is_gameplay_screen,
    .on_gameplay_wake         = mtg_on_gameplay_wake,
    .on_knob                  = mtg_on_knob,
    .on_swipe                 = mtg_on_swipe,
    .on_back                  = mtg_on_back,
    .suppress_touch_click_sfx = mtg_suppress_touch_click_sfx,
    .on_reset                 = mtg_on_reset,
    .on_boot_sync             = mtg_on_boot_sync,
};

const game_mod_t *mtg_mod_get(void)
{
    return &mtg_game_mod;
}
