#include "src/types.h"
#include "src/hw.h"
#include "src/storage.h"
#include "src/game.h"
#include "src/timer.h"
#include "src/intro.h"
#include "src/ui_1p.h"
#include "src/ui_mp.h"
#include "src/ui_player_menu.h"
#include "src/settings.h"
#include "src/game_mode.h"
#include "src/damage_log.h"
#include "src/rename.h"
#include "src/profiles.h"
#include "src/welcome.h"
#include "knobby_haptics.h"
#include "knobby_audio.h"

// ---------- swipe state ----------
static lv_obj_t *previous_screen = NULL;
static lv_obj_t *swipe_hint = NULL;
static lv_obj_t *swipe_hint_icon = NULL;
static volatile bool swipe_up_pending = false;
static volatile bool swipe_down_pending = false;
static volatile bool swipe_left_pending = false;
static volatile bool swipe_right_pending = false;

#define SWIPE_HINT_SIZE 52
#define SWIPE_HINT_EDGE_INSET 12
#define SWIPE_HINT_TRAVEL 18
#define SWIPE_HINT_OPACITY_MAX 255
#define SWIPE_HINT_OPACITY_MIN 48
#define SWIPE_HINT_BG_OPACITY_MAX 120

// ---------- knob event queue ----------
static knob_input_event_t knob_event_queue[KNOB_EVENT_QUEUE_SIZE];
static uint8_t knob_event_head = 0;  /* producer (encoder task) owns */
static uint8_t knob_event_tail = 0;  /* consumer (main loop) owns */

// ---------- swipe notifications ----------
void knob_notify_swipe_up(void)
{
    swipe_up_pending = true;
}

void knob_notify_swipe_down(void)
{
    swipe_down_pending = true;
}

void knob_notify_swipe_left(void)
{
    swipe_left_pending = true;
}

void knob_notify_swipe_right(void)
{
    swipe_right_pending = true;
}

static bool is_player_screen(lv_obj_t *screen)
{
    return screen == screen_1p ||
           screen == screen_multiplayer;
}

bool knob_is_gameplay_screen(void)
{
    return is_player_screen(lv_scr_act());
}

void knob_on_gameplay_wake(void)
{
    if (lv_scr_act() == screen_multiplayer) {
        refresh_multiplayer_ui();
    }
}

static int clamp_value(int value, int min_value, int max_value)
{
    if (value < min_value) return min_value;
    if (value > max_value) return max_value;
    return value;
}

static int scale_value(int value, int input_max, int output_max)
{
    if (value < 0 || input_max <= 0 || output_max <= 0) return 0;
    return (int)((((int64_t)value * output_max) + (input_max / 2)) / input_max);
}

static int get_display_width(void)
{
    lv_disp_t *disp = lv_disp_get_default();
    return (disp != NULL) ? (int)lv_disp_get_hor_res(disp) : 360;
}

static int get_display_height(void)
{
    lv_disp_t *disp = lv_disp_get_default();
    return (disp != NULL) ? (int)lv_disp_get_ver_res(disp) : 360;
}

static bool is_axis_dominant(int primary, int secondary, int min_travel)
{
    if (primary < min_travel) return false;
    if (secondary > KNOB_SWIPE_MAX_LATERAL) return false;
    return (primary * KNOB_SWIPE_AXIS_BIAS_DEN) >=
           (secondary * KNOB_SWIPE_AXIS_BIAS_NUM);
}

knob_swipe_direction_t knob_classify_swipe_direction(lv_obj_t *screen,
                                                     int start_x, int start_y,
                                                     int dx, int dy,
                                                     int min_travel)
{
    int width = get_display_width();
    int height = get_display_height();
    int abs_dx = dx >= 0 ? dx : -dx;
    int abs_dy = dy >= 0 ? dy : -dy;

    if (screen == NULL || screen == screen_intro) return KNOB_SWIPE_NONE;

    if (is_player_screen(screen)) {
        if (start_x <= KNOB_SWIPE_LEFT_EDGE_ZONE &&
            dx > 0 &&
            is_axis_dominant(dx, abs_dy, min_travel)) {
            return KNOB_SWIPE_RIGHT;
        }
        if (start_x >= (width - KNOB_SWIPE_RIGHT_EDGE_ZONE) &&
            dx < 0 &&
            is_axis_dominant(-dx, abs_dy, min_travel)) {
            return KNOB_SWIPE_LEFT;
        }
        if (start_y <= KNOB_SWIPE_TOP_EDGE_ZONE &&
            dy > 0 &&
            is_axis_dominant(dy, abs_dx, min_travel)) {
            return KNOB_SWIPE_DOWN;
        }
        if (start_y >= (height - KNOB_SWIPE_BOTTOM_EDGE_ZONE) &&
            dy < 0 &&
            is_axis_dominant(-dy, abs_dx, min_travel)) {
            return KNOB_SWIPE_UP;
        }
    } else {
        if (start_x >= (width - KNOB_SWIPE_RIGHT_EDGE_ZONE) &&
            dx < 0 &&
            is_axis_dominant(-dx, abs_dy, min_travel)) {
            return KNOB_SWIPE_LEFT;
        }
        if (start_y <= KNOB_SWIPE_TOP_EDGE_ZONE &&
            dy > 0 &&
            is_axis_dominant(dy, abs_dx, min_travel)) {
            return KNOB_SWIPE_DOWN;
        }
    }

    return KNOB_SWIPE_NONE;
}

static int get_swipe_hint_distance(knob_swipe_direction_t direction, int dx, int dy)
{
    switch (direction) {
    case KNOB_SWIPE_LEFT:
        return -dx;
    case KNOB_SWIPE_RIGHT:
        return dx;
    case KNOB_SWIPE_UP:
        return -dy;
    case KNOB_SWIPE_DOWN:
        return dy;
    default:
        return 0;
    }
}

static int get_swipe_hint_progress(knob_swipe_direction_t direction, int dx, int dy)
{
    int distance = get_swipe_hint_distance(direction, dx, dy);

    return clamp_value(scale_value(distance - KNOB_SWIPE_HINT_REVEAL_START,
                                   KNOB_SWIPE_THRESHOLD - KNOB_SWIPE_HINT_REVEAL_START,
                                   SWIPE_HINT_OPACITY_MAX),
                       SWIPE_HINT_OPACITY_MIN,
                       SWIPE_HINT_OPACITY_MAX);
}

bool knob_swipe_hint_fully_revealed(lv_obj_t *screen,
                                    int start_x, int start_y,
                                    int cur_x, int cur_y)
{
    knob_swipe_direction_t direction;
    int dx = cur_x - start_x;
    int dy = cur_y - start_y;

    direction = knob_classify_swipe_direction(screen, start_x, start_y,
                                              dx, dy,
                                              KNOB_SWIPE_HINT_REVEAL_START);
    if (direction == KNOB_SWIPE_NONE) return false;

    return get_swipe_hint_progress(direction, dx, dy) >= SWIPE_HINT_OPACITY_MAX;
}

static void ensure_swipe_hint(void)
{
    if (swipe_hint != NULL) return;

    swipe_hint = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(swipe_hint);
    lv_obj_set_size(swipe_hint, SWIPE_HINT_SIZE, SWIPE_HINT_SIZE);
    lv_obj_set_style_radius(swipe_hint, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(swipe_hint, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(swipe_hint, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(swipe_hint, 0, 0);
    lv_obj_set_style_outline_width(swipe_hint, 0, 0);
    lv_obj_set_style_pad_all(swipe_hint, 0, 0);
    lv_obj_clear_flag(swipe_hint, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(swipe_hint, LV_OBJ_FLAG_HIDDEN);

    swipe_hint_icon = lv_label_create(swipe_hint);
    lv_label_set_text(swipe_hint_icon, LV_SYMBOL_LEFT);
    lv_obj_set_style_text_font(swipe_hint_icon, &lv_font_montserrat_32, 0);
    lv_obj_set_style_text_color(swipe_hint_icon, lv_color_white(), 0);
    lv_obj_set_style_text_opa(swipe_hint_icon, LV_OPA_TRANSP, 0);
    lv_obj_center(swipe_hint_icon);
}

void knob_swipe_hint_clear(void)
{
    if (swipe_hint == NULL) return;
    lv_obj_add_flag(swipe_hint, LV_OBJ_FLAG_HIDDEN);
}

void knob_swipe_hint_update(int start_x, int start_y, int cur_x, int cur_y)
{
    lv_obj_t *screen = lv_scr_act();
    knob_swipe_direction_t direction;
    int dx = cur_x - start_x;
    int dy = cur_y - start_y;
    int distance;
    int width;
    int height;
    int progress;
    int inset;
    int pos_x;
    int pos_y;
    const char *symbol;

    ensure_swipe_hint();
    direction = knob_classify_swipe_direction(screen, start_x, start_y, dx, dy,
                                              KNOB_SWIPE_HINT_REVEAL_START);
    if (direction == KNOB_SWIPE_NONE) {
        knob_swipe_hint_clear();
        return;
    }

    distance = get_swipe_hint_distance(direction, dx, dy);
    if (distance <= KNOB_SWIPE_HINT_REVEAL_START) {
        knob_swipe_hint_clear();
        return;
    }

    width = get_display_width();
    height = get_display_height();
    progress = get_swipe_hint_progress(direction, dx, dy);
    inset = SWIPE_HINT_EDGE_INSET +
            scale_value(distance - KNOB_SWIPE_HINT_REVEAL_START,
                        KNOB_SWIPE_THRESHOLD,
                        SWIPE_HINT_TRAVEL);
    if (inset > (SWIPE_HINT_EDGE_INSET + SWIPE_HINT_TRAVEL)) {
        inset = SWIPE_HINT_EDGE_INSET + SWIPE_HINT_TRAVEL;
    }

    pos_x = clamp_value(start_x - (SWIPE_HINT_SIZE / 2), SWIPE_HINT_EDGE_INSET, width - SWIPE_HINT_SIZE - SWIPE_HINT_EDGE_INSET);
    pos_y = clamp_value(start_y - (SWIPE_HINT_SIZE / 2), SWIPE_HINT_EDGE_INSET, height - SWIPE_HINT_SIZE - SWIPE_HINT_EDGE_INSET);
    symbol = LV_SYMBOL_LEFT;

    switch (direction) {
    case KNOB_SWIPE_RIGHT:
        symbol = LV_SYMBOL_RIGHT;
        pos_x = inset;
        break;
    case KNOB_SWIPE_LEFT:
        symbol = LV_SYMBOL_LEFT;
        pos_x = width - SWIPE_HINT_SIZE - inset;
        break;
    case KNOB_SWIPE_DOWN:
        symbol = LV_SYMBOL_DOWN;
        pos_y = inset;
        break;
    case KNOB_SWIPE_UP:
        symbol = LV_SYMBOL_UP;
        pos_y = height - SWIPE_HINT_SIZE - inset;
        break;
    default:
        break;
    }

    lv_label_set_text(swipe_hint_icon, symbol);
    lv_obj_set_pos(swipe_hint, pos_x, pos_y);
    lv_obj_set_style_bg_opa(swipe_hint,
                            (lv_opa_t)scale_value(progress, SWIPE_HINT_OPACITY_MAX, SWIPE_HINT_BG_OPACITY_MAX),
                            0);
    lv_obj_set_style_text_opa(swipe_hint_icon, (lv_opa_t)progress, 0);
    lv_obj_clear_flag(swipe_hint, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(swipe_hint);
}

static void open_menu_for_screen(lv_obj_t *screen)
{
    if (is_player_screen(screen)) {
        previous_screen = screen;
        open_quad_menu();
    }
}

static void handle_back_navigation(lv_obj_t *screen);

static void handle_swipe_navigation(knob_swipe_direction_t direction, lv_obj_t *screen)
{
    if (screen == NULL) return;

    if (direction == KNOB_SWIPE_NONE) return;

    if (screen == screen_multiplayer && ui_mp_combat_modal_active()) {
        ui_mp_combat_close();
    } else if (screen == screen_multiplayer && ui_mp_counter_modal_active()) {
        ui_mp_counter_modal_close();
    } else if (is_player_screen(screen)) {
        open_menu_for_screen(screen);
    } else if (direction == KNOB_SWIPE_LEFT || direction == KNOB_SWIPE_DOWN) {
        handle_back_navigation(screen);
    }
}

static void handle_back_navigation(lv_obj_t *screen)
{
    if (screen == screen_quad_menu && previous_screen != NULL) {
        refresh_multiplayer_ui();
        lv_scr_load(previous_screen);
    } else if (screen == screen_tools_menu) {
        lv_scr_load(screen_quad_menu);
    } else if (settings_handle_back(screen)) {
        /* settings pages and their sub-screens (brightness, battery) */
    } else if (screen == screen_timer_menu) {
        lv_scr_load(screen_tools_menu);
    } else if (screen == screen_damage_log) {
        lv_scr_load(screen_tools_menu);
    } else if (screen == screen_select) {
        back_to_main();
    } else if (screen == screen_damage) {
        damage_cancel();
        open_select_screen();
    } else if (screen == screen_game_mode_menu) {
        lv_scr_load(screen_quad_menu);
    } else if (screen == screen_custom_life) {
        refresh_game_mode_menu_ui();
        lv_scr_load(screen_game_mode_menu);
    } else if (profiles_handle_back(screen)) {
        /* handled by pre-match table setup / seat editor / match detail */
    } else if (screen == screen_player_menu || screen == screen_eliminated_player_menu) {
        back_to_main();
    } else if (screen == screen_profiles_menu) {
        open_player_menu(menu_player);
    } else if (screen == screen_commander_picker) {
        open_profiles_menu();
    } else if (screen == screen_commander_custom) {
        open_commander_picker();
    } else if (screen == screen_stats || screen == screen_stats_overall) {
        lv_scr_load(screen_tools_menu);
    } else if (screen == screen_stats_winner) {
        open_stats_screen();
    } else if (screen == screen_wifi_setup) {
        lv_scr_load(settings_pages[settings_item_page("wifi-setup")]);
    } else if (welcome_handle_back(screen)) {
        return;
    } else if (screen == screen_match_setup) {
        open_welcome_mode_screen();
    } else if (screen == screen_player_name) {
        if (!name_screen_handle_back())
            open_player_menu(menu_player);
    } else if (screen == screen_counter_menu) {
        open_player_menu(menu_player);
    } else if (screen == screen_counter_edit) {
        open_counter_menu();
    } else if (screen == screen_player_all_damage) {
        open_player_menu(menu_player);
    } else if (screen == screen_player_color_menu) {
        open_player_menu(menu_player);
    } else if (screen == screen_player_color_picker) {
        load_screen_if_needed(screen_player_color_menu);
    }
}

void knob_go_back(void)
{
    handle_back_navigation(lv_scr_act());
}

// ---------- reset ----------
void reset_all_values(void)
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


/* Recompute the effective display rotation whenever a player-scoped menu
   screen loads or unloads, so menus can face the acting player (menu
   facing setting). The callback is idempotent; hooking both events covers
   every navigation path in and out. */
static void menu_facing_screen_event(lv_event_t *e)
{
    (void)e;
    menu_facing_refresh();
}

static void gameplay_screen_loaded_event(lv_event_t *e)
{
    (void)e;
    timers_resume_from_menu();
}

static void gameplay_screen_unloaded_event(lv_event_t *e)
{
    (void)e;
    timers_pause_for_menu();
}

static void menu_facing_hook_screens(void)
{
    lv_obj_t *scoped[] = {
        screen_player_menu, screen_eliminated_player_menu,
        screen_player_all_damage, screen_counter_menu, screen_counter_edit,
        screen_player_color_menu, screen_player_color_picker,
        screen_profiles_menu, screen_profile_decks, screen_commander_picker, screen_commander_custom,
        screen_player_name, screen_select, screen_damage,
    };
    size_t i;

    for (i = 0; i < sizeof(scoped) / sizeof(scoped[0]); i++) {
        lv_obj_add_event_cb(scoped[i], menu_facing_screen_event,
                            LV_EVENT_SCREEN_LOADED, NULL);
        lv_obj_add_event_cb(scoped[i], menu_facing_screen_event,
                            LV_EVENT_SCREEN_UNLOADED, NULL);
    }

    if (screen_multiplayer != NULL) {
        lv_obj_add_event_cb(screen_multiplayer, gameplay_screen_loaded_event,
                            LV_EVENT_SCREEN_LOADED, NULL);
        lv_obj_add_event_cb(screen_multiplayer, gameplay_screen_unloaded_event,
                            LV_EVENT_SCREEN_UNLOADED, NULL);
    }
    if (screen_1p != NULL) {
        lv_obj_add_event_cb(screen_1p, gameplay_screen_loaded_event,
                            LV_EVENT_SCREEN_LOADED, NULL);
        lv_obj_add_event_cb(screen_1p, gameplay_screen_unloaded_event,
                            LV_EVENT_SCREEN_UNLOADED, NULL);
    }
}

// ---------- init ----------
void knob_gui(void)
{
    knob_hw_init();
    display_apply_rotation(nvs_get_display_rotation());
    ensure_swipe_hint();

    profiles_init();
    build_intro_screen();
    lv_scr_load(screen_intro);
    lv_refr_now(NULL);
    scr_display_on();
    brightness_apply();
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
    build_settings_screen();
    build_volume_screen();
    build_battery_screen();
    build_rotate_screen();
    build_table_sync_screen();
    build_damage_log_screen();
    build_quad_menus();
    build_game_mode_menu_screen();
    build_custom_life_screen();
    build_profiles_screens();
    build_stats_screen();
    build_welcome_screens();
    build_match_setup_screen();
    build_wifi_setup_screen();
    build_ota_screen();
    menu_facing_hook_screens();

    refresh_main_ui();
    refresh_multiplayer_ui();

    refresh_rename_ui();
    refresh_select_ui();
    refresh_damage_ui();
    refresh_all_damage_ui();
    refresh_counter_edit_ui();
    refresh_settings_ui();
    refresh_volume_ui();

    knob_timer_init();
    knob_life_init();
    knob_intro_init();
    profiles_start_boot_sync();
}

// ---------- knob event handler ----------
static void handle_knob_event(knob_event_t k)
{
    static uint32_t accel_ring[3] = {0, 0, 0};
    static int accel_dir = 0;
    static int accel_cnt = 0;
    int dir = (k == KNOB_LEFT) ? -1 : ((k == KNOB_RIGHT) ? 1 : 0);
    int step = dir;

    bool was_dimmed = activity_kick();
    bool on_gameplay = is_player_screen(lv_scr_act());
    if (!on_gameplay && in_undim_grace()) return;
    if (was_dimmed && lv_scr_act() == screen_multiplayer) {
        refresh_multiplayer_ui();
    }

    if (dir != 0) {
        uint32_t now = lv_tick_get();
        if (dir != accel_dir) {
            accel_dir = dir;
            accel_cnt = 1;
            accel_ring[0] = now;
        } else if (accel_cnt >= 3) {
            if ((uint32_t)(now - accel_ring[0]) <= 180U) {
                step = dir * 5;
            }
            accel_ring[0] = accel_ring[1];
            accel_ring[1] = accel_ring[2];
            accel_ring[2] = now;
        } else {
            accel_ring[accel_cnt++] = now;
        }
    }

    if (dir != 0) {
        knobby_haptics_play((step == 5 || step == -5) ? HAPTIC_TICK_FIRM : HAPTIC_TICK);
    }

    if (lv_scr_act() == screen_intro)
    {
        return;
    }
    else if (lv_scr_act() == screen_1p)
    {
        selection_set_single(0);
        if (step != 0) change_player_life(step);
    }
    else if (lv_scr_act() == screen_damage)
    {
        if (step != 0) add_damage_to_selected_enemy(step);
    }
    else if (lv_scr_act() == screen_settings)
    {
        if (k == KNOB_LEFT)      change_brightness(-1);
        else if (k == KNOB_RIGHT) change_brightness(+1);
        if (dir != 0) knobby_audio_play(SFX_MENU_NAV);
        refresh_settings_ui();
    }
    else if (lv_scr_act() == screen_volume)
    {
        if (k == KNOB_LEFT)      change_volume(-5);
        else if (k == KNOB_RIGHT) change_volume(+5);
        if (dir != 0) knobby_audio_play(SFX_MENU_NAV);
        refresh_volume_ui();
    }
    else if (lv_scr_act() == screen_rotate)
    {
        if (k == KNOB_LEFT)      change_display_rotation(-1);
        else if (k == KNOB_RIGHT) change_display_rotation(+1);
        if (dir != 0) knobby_audio_play(SFX_MENU_NAV);
    }
    else if (lv_scr_act() == screen_multiplayer)
    {
        if (ui_mp_combat_modal_active()) {
            if (step != 0) ui_mp_combat_knob_delta(step);
        } else if (ui_mp_counter_modal_active()) {
            if (step != 0) ui_mp_counter_modal_knob_delta(step);
        } else {
            if (step != 0) change_player_life(step);
        }
    }
    else if (lv_scr_act() == screen_player_all_damage)
    {
        if (step != 0) change_all_damage(step);
    }
    else if (lv_scr_act() == screen_custom_life)
    {
        if (step != 0) {
            change_custom_life(step);
            knobby_audio_play(SFX_MENU_NAV);
        }
    }
    else if (lv_scr_act() == screen_counter_edit)
    {
        if (step != 0) change_counter_edit(step);
        refresh_counter_edit_ui();
    }
    else if (lv_scr_act() == screen_damage_log)
    {
        if (k == KNOB_LEFT)      damage_log_select_prev();
        else if (k == KNOB_RIGHT) damage_log_select_next();
        if (dir != 0) knobby_audio_play(SFX_MENU_NAV);
    }
    else if (lv_scr_act() == screen_player_name)
    {
        if (k == KNOB_LEFT)      mru_select_prev();
        else if (k == KNOB_RIGHT) mru_select_next();
        if (dir != 0) knobby_audio_play(SFX_MENU_NAV);
    }
    else if (lv_scr_act() == screen_player_color_picker)
    {
        if (k == KNOB_LEFT)      change_player_color(-1);
        else if (k == KNOB_RIGHT) change_player_color(+1);
        if (dir != 0) knobby_audio_play(SFX_MENU_NAV);
    }
    else if (lv_scr_act() == screen_sleep_charge)
    {
        if (k == KNOB_LEFT || k == KNOB_RIGHT) exit_sleep_charge_screen();
    }
    else if (lv_scr_act() == screen_stats || lv_scr_act() == screen_stats_overall)
    {
        if (k == KNOB_LEFT)       stats_knob_scroll(-1);
        else if (k == KNOB_RIGHT) stats_knob_scroll(+1);
        if (dir != 0) knobby_audio_play(SFX_MENU_NAV);
    }
    else if (lv_scr_act() == screen_profiles_menu ||
             lv_scr_act() == screen_profile_decks ||
             lv_scr_act() == screen_commander_picker ||
             lv_scr_act() == screen_seat_editor ||
             lv_scr_act() == screen_commander_custom ||
             lv_scr_act() == screen_wifi_setup)
    {
        if (k == KNOB_LEFT)       profiles_knob_scroll(-1);
        else if (k == KNOB_RIGHT) profiles_knob_scroll(+1);
        if (dir != 0) knobby_audio_play(SFX_MENU_NAV);
    }
    else if (lv_scr_act() == screen_match_setup)
    {
        if (k == KNOB_LEFT)      match_setup_knob_players(-1);
        else if (k == KNOB_RIGHT) match_setup_knob_players(+1);
        if (dir != 0) knobby_audio_play(SFX_MENU_NAV);
    }
    else if (k == KNOB_LEFT || k == KNOB_RIGHT)
    {
        /* Settings pages: knob flips between pages (no-op elsewhere) */
        if (settings_knob_page(k == KNOB_RIGHT ? +1 : -1)) {
            knobby_audio_play(SFX_MENU_NAV);
        }
    }
}

void knob_on_touch_click(void)
{
    lv_obj_t *scr = lv_scr_act();
    lv_obj_t *act = lv_indev_get_obj_act();

    if (scr == NULL || act == NULL || act == scr) return;
    if (scr == screen_intro || scr == screen_1p ||
        scr == screen_multiplayer || scr == screen_sleep_charge) {
        return;
    }
    knobby_audio_play(SFX_MENU_NAV);
}

/* Producer: runs in the encoder esp_timer task, possibly on the other
   core. Single-producer/single-consumer ring — only this side writes head,
   only the consumer writes tail. On overflow the new detent is dropped
   rather than advancing the consumer's tail (which would race it). */
void knob_change(knob_event_t k)
{
    uint8_t head = __atomic_load_n(&knob_event_head, __ATOMIC_RELAXED);
    uint8_t tail = __atomic_load_n(&knob_event_tail, __ATOMIC_ACQUIRE);
    uint8_t next_head = (uint8_t)((head + 1U) % KNOB_EVENT_QUEUE_SIZE);

    if (next_head == tail) {
        return;  /* queue full: drop the newest detent */
    }

    knob_event_queue[head].event = k;
    /* Release so the consumer's acquire-load of head sees the slot write. */
    __atomic_store_n(&knob_event_head, next_head, __ATOMIC_RELEASE);
}

void knob_process_pending(void)
{
    uint8_t processed = 0;
    lv_obj_t *cur = lv_scr_act();

    if (swipe_up_pending) {
        swipe_up_pending = false;
        handle_swipe_navigation(KNOB_SWIPE_UP, cur);
    }

    if (swipe_down_pending) {
        swipe_down_pending = false;
        handle_swipe_navigation(KNOB_SWIPE_DOWN, cur);
    }

    if (swipe_left_pending) {
        swipe_left_pending = false;
        handle_swipe_navigation(KNOB_SWIPE_LEFT, cur);
    }

    if (swipe_right_pending) {
        swipe_right_pending = false;
        handle_swipe_navigation(KNOB_SWIPE_RIGHT, cur);
    }

    uint8_t head = __atomic_load_n(&knob_event_head, __ATOMIC_ACQUIRE);
    uint8_t tail = __atomic_load_n(&knob_event_tail, __ATOMIC_RELAXED);
    while (tail != head && processed < 8U) {
        knob_event_t event = knob_event_queue[tail].event;
        tail = (uint8_t)((tail + 1U) % KNOB_EVENT_QUEUE_SIZE);
        __atomic_store_n(&knob_event_tail, tail, __ATOMIC_RELEASE);
        handle_knob_event(event);
        processed++;
    }
}
