#include "timer.h"
#include "game.h"
#include "../../core/storage.h"
#include "../../core/settings.h"

// Forward declarations
extern lv_obj_t *screen_1p;
extern void refresh_turn_ui(void);
extern void back_to_main(void);

// ---------- screens ----------
lv_obj_t *screen_timer_menu = NULL;

// ---------- state ----------
bool turn_timer_enabled = false;
bool turn_indicator_visible = true;
bool turn_ui_visible = false;
uint32_t turn_elapsed_ms = 0;
uint32_t turn_started_ms = 0;
int turn_number = 0;

static uint8_t turn_blink_steps_remaining = 0;

static lv_timer_t *turn_timer = NULL;
static lv_timer_t *turn_blink_timer = NULL;

// ---------- timer menu widgets ----------
static lv_obj_t *lbl_timer_status = NULL;
static lv_obj_t *btn_stopwatch = NULL;
static lv_obj_t *btn_chess_20 = NULL;
static lv_obj_t *btn_chess_30 = NULL;
static lv_obj_t *btn_chess_40 = NULL;
static lv_obj_t *btn_timer_reset = NULL;
static lv_obj_t *btn_timer_off = NULL;
static lv_obj_t *lbl_timer_hint = NULL;

// ---------- functions ----------
uint32_t get_turn_elapsed_ms(void)
{
    uint32_t elapsed = turn_elapsed_ms;

    if (turn_timer_enabled) {
        elapsed += lv_tick_elaps(turn_started_ms);
    }

    return elapsed;
}

void turn_timer_sync_pause(void)
{
    if (turn_timer == NULL) return;
    if (turn_timer_enabled && nvs_get_players_to_track() <= 1) {
        uint32_t rem_ms = 60000U - (get_turn_elapsed_ms() % 60000U);
        if (rem_ms < 250U) rem_ms = 250U;
        lv_timer_set_period(turn_timer, rem_ms);
        lv_timer_reset(turn_timer);
        lv_timer_resume(turn_timer);
    } else {
        lv_timer_pause(turn_timer);
    }
}

void turn_timer_start_fresh(void)
{
    turn_number = 1;
    turn_elapsed_ms = 0;
    turn_started_ms = lv_tick_get();
    turn_timer_enabled = true;
    turn_indicator_visible = true;
    turn_ui_visible = true;
    turn_blink_steps_remaining = 10;

    if (turn_blink_timer != NULL) {
        lv_timer_resume(turn_blink_timer);
    }
    turn_timer_sync_pause();

    refresh_turn_ui();
}

void turn_timer_reset(void)
{
    turn_timer_enabled = false;
    turn_elapsed_ms = 0;
    turn_started_ms = 0;
    turn_number = 0;
    turn_indicator_visible = true;
    turn_ui_visible = false;
    turn_blink_steps_remaining = 0;

    if (turn_blink_timer != NULL) {
        lv_timer_pause(turn_blink_timer);
    }
    turn_timer_sync_pause();

    refresh_turn_ui();
}

// ---------- timer callbacks ----------
static void turn_timer_tick_cb(lv_timer_t *timer)
{
    if (!turn_timer_enabled || nvs_get_players_to_track() > 1) {
        if (timer != NULL) lv_timer_pause(timer);
        return;
    }
    if (lv_scr_act() == screen_1p) {
        refresh_turn_ui();
    }
    if (timer != NULL) {
        uint32_t rem_ms = 60000U - (get_turn_elapsed_ms() % 60000U);
        if (rem_ms < 250U) rem_ms = 250U;
        lv_timer_set_period(timer, rem_ms);
        lv_timer_reset(timer);
    }
}

static void turn_blink_timer_cb(lv_timer_t *timer)
{
    (void)timer;

    if (turn_blink_steps_remaining == 0) {
        turn_indicator_visible = true;
        if (turn_blink_timer != NULL) {
            lv_timer_pause(turn_blink_timer);
        }
        refresh_turn_ui();
        return;
    }

    turn_indicator_visible = !turn_indicator_visible;
    turn_blink_steps_remaining--;
    refresh_turn_ui();
}

// ---------- timer menu UI & handlers ----------
static bool any_timer_is_active(void)
{
    if (nvs_get_players_to_track() <= 1) {
        return turn_ui_visible || turn_timer_enabled;
    }
    return chess_timer_mode != CHESS_TIMER_OFF;
}

static void style_mode_card(lv_obj_t *btn, bool active, uint32_t active_accent)
{
    if (btn == NULL) return;
    if (active) {
        lv_obj_set_style_bg_color(btn, lv_color_hex(0x1E2631), 0);
        lv_obj_set_style_border_width(btn, 2, 0);
        lv_obj_set_style_border_color(btn, lv_color_hex(active_accent), 0);
    } else {
        lv_obj_set_style_bg_color(btn, lv_color_hex(0x1C1C1E), 0);
        lv_obj_set_style_border_width(btn, 1, 0);
        lv_obj_set_style_border_color(btn, lv_color_hex(0x38383A), 0);
    }
}

void refresh_timer_menu_ui(void)
{
    int track = nvs_get_players_to_track();
    bool active = any_timer_is_active();
    bool sw_active = (track <= 1) ? (turn_ui_visible || turn_timer_enabled)
                                  : (chess_timer_mode == CHESS_TIMER_STOPWATCH);

    style_mode_card(btn_stopwatch, sw_active, 0x06D6A0);
    style_mode_card(btn_chess_20, chess_timer_mode == CHESS_TIMER_20M, 0x29B6F6);
    style_mode_card(btn_chess_30, chess_timer_mode == CHESS_TIMER_30M, 0x29B6F6);
    style_mode_card(btn_chess_40, chess_timer_mode == CHESS_TIMER_40M, 0x29B6F6);

    if (lbl_timer_status != NULL) {
        if (track <= 1) {
            lv_label_set_text(lbl_timer_status,
                sw_active ? "Active: Turn Stopwatch" : "No Timer Running");
        } else if (chess_timer_mode != CHESS_TIMER_OFF) {
            char sbuf[40];
            snprintf(sbuf, sizeof(sbuf), "Active: %s", chess_mode_label());
            lv_label_set_text(lbl_timer_status, sbuf);
        } else {
            lv_label_set_text(lbl_timer_status, "No Timer Running");
        }
    }

    if (active) {
        if (btn_timer_reset != NULL) lv_obj_clear_flag(btn_timer_reset, LV_OBJ_FLAG_HIDDEN);
        if (btn_timer_off != NULL) lv_obj_clear_flag(btn_timer_off, LV_OBJ_FLAG_HIDDEN);
        if (lbl_timer_hint != NULL) lv_obj_add_flag(lbl_timer_hint, LV_OBJ_FLAG_HIDDEN);
    } else {
        if (btn_timer_reset != NULL) lv_obj_add_flag(btn_timer_reset, LV_OBJ_FLAG_HIDDEN);
        if (btn_timer_off != NULL) lv_obj_add_flag(btn_timer_off, LV_OBJ_FLAG_HIDDEN);
        if (lbl_timer_hint != NULL) lv_obj_clear_flag(lbl_timer_hint, LV_OBJ_FLAG_HIDDEN);
    }
}

void open_timer_menu(void)
{
    refresh_timer_menu_ui();
    load_screen_if_needed(screen_timer_menu);
}

static void event_select_stopwatch(lv_event_t *e)
{
    (void)e;
    if (nvs_get_players_to_track() <= 1) {
        turn_timer_start_fresh();
    } else {
        chess_set_mode(CHESS_TIMER_STOPWATCH, 0);
    }
    back_to_main();
}

static void event_select_chess_bank(lv_event_t *e)
{
    int mode = (int)(intptr_t)lv_event_get_user_data(e);
    if (nvs_get_players_to_track() <= 1) {
        /* Fallback in 1P mode: start 1P turn timer if only 1 player is tracked */
        turn_timer_start_fresh();
    } else {
        chess_set_mode(mode, 0);
    }
    back_to_main();
}

static void event_timer_menu_reset(lv_event_t *e)
{
    (void)e;
    if (nvs_get_players_to_track() <= 1) {
        turn_timer_start_fresh();
    } else {
        chess_reset_clocks();
    }
    back_to_main();
}

static void event_timer_menu_off(lv_event_t *e)
{
    (void)e;
    turn_timer_reset();
    chess_set_mode(CHESS_TIMER_OFF, 0);
    refresh_timer_menu_ui();
}

static lv_obj_t *make_ios_card(lv_obj_t *parent, lv_coord_t w, lv_coord_t h,
                               lv_coord_t x, lv_coord_t y, lv_coord_t radius,
                               lv_event_cb_t cb, void *user_data)
{
    lv_obj_t *btn = lv_btn_create(parent);
    lv_obj_remove_style_all(btn);
    lv_obj_set_size(btn, w, h);
    lv_obj_set_pos(btn, x, y);
    lv_obj_set_style_radius(btn, radius, 0);
    lv_obj_set_style_bg_color(btn, lv_color_hex(0x1C1C1E), 0);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(btn, 1, 0);
    lv_obj_set_style_border_color(btn, lv_color_hex(0x38383A), 0);
    lv_obj_set_style_bg_color(btn, lv_color_hex(0x2C2C2E), LV_STATE_PRESSED);
    lv_obj_set_style_border_color(btn, lv_color_hex(0x4A4A5E), LV_STATE_PRESSED);
    if (cb != NULL) {
        lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, user_data);
    }
    return btn;
}

void build_timer_menu_screen(void)
{
    screen_timer_menu = lv_obj_create(NULL);
    lv_obj_set_size(screen_timer_menu, 360, 360);
    lv_obj_set_style_bg_color(screen_timer_menu, lv_color_black(), 0);
    lv_obj_set_style_border_width(screen_timer_menu, 0, 0);
    lv_obj_set_scrollbar_mode(screen_timer_menu, LV_SCROLLBAR_MODE_OFF);

    /* Header */
    lv_obj_t *title = lv_label_create(screen_timer_menu);
    lv_label_set_text(title, "Timer");
    lv_obj_set_style_text_color(title, lv_color_white(), 0);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_22, 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 22);

    lbl_timer_status = lv_label_create(screen_timer_menu);
    lv_label_set_text(lbl_timer_status, "No Timer Running");
    lv_obj_set_style_text_color(lbl_timer_status, lv_color_hex(0x8E8E98), 0);
    lv_obj_set_style_text_font(lbl_timer_status, &lv_font_montserrat_14, 0);
    lv_obj_align(lbl_timer_status, LV_ALIGN_TOP_MID, 0, 48);

    /* Card 1: Stopwatch (full-width iOS card) */
    btn_stopwatch = make_ios_card(screen_timer_menu, 244, 54, 58, 74, 16,
                                  event_select_stopwatch, NULL);

    lv_obj_t *sw_icon = lv_label_create(btn_stopwatch);
    lv_label_set_text(sw_icon, LV_SYMBOL_PLAY);
    lv_obj_set_style_text_color(sw_icon, lv_color_hex(0x30D158), 0);
    lv_obj_set_style_text_font(sw_icon, &lv_font_montserrat_16, 0);
    lv_obj_align(sw_icon, LV_ALIGN_LEFT_MID, 16, 0);

    lv_obj_t *sw_title = lv_label_create(btn_stopwatch);
    lv_label_set_text(sw_title, "Stopwatch");
    lv_obj_set_style_text_color(sw_title, lv_color_white(), 0);
    lv_obj_set_style_text_font(sw_title, &lv_font_montserrat_16, 0);
    lv_obj_align(sw_title, LV_ALIGN_LEFT_MID, 42, -9);

    lv_obj_t *sw_sub = lv_label_create(btn_stopwatch);
    lv_label_set_text(sw_sub, "Count up per player");
    lv_obj_set_style_text_color(sw_sub, lv_color_hex(0x8E8E98), 0);
    lv_obj_set_style_text_font(sw_sub, &lv_font_montserrat_14, 0);
    lv_obj_align(sw_sub, LV_ALIGN_LEFT_MID, 42, 10);

    /* Section label: Chess Timer */
    lv_obj_t *sec_chess = lv_label_create(screen_timer_menu);
    lv_label_set_text(sec_chess, "CHESS TIMER (PER PLAYER)");
    lv_obj_set_style_text_color(sec_chess, lv_color_hex(0x8E8E98), 0);
    lv_obj_set_style_text_font(sec_chess, &lv_font_montserrat_14, 0);
    lv_obj_align(sec_chess, LV_ALIGN_TOP_MID, 0, 140);

    /* 3-column Chess Timer duration cards: 20m, 30m, 40m */
    const lv_coord_t card_w = 76;
    const lv_coord_t card_h = 64;
    const lv_coord_t card_y = 162;
    const lv_coord_t card_x[3] = {58, 142, 226};
    const int modes[3] = {CHESS_TIMER_20M, CHESS_TIMER_30M, CHESS_TIMER_40M};
    const char *mins_txt[3] = {"Blitz", "30m", "40m"};
    lv_obj_t **card_ptrs[3] = {&btn_chess_20, &btn_chess_30, &btn_chess_40};

    for (int i = 0; i < 3; i++) {
        lv_obj_t *c = make_ios_card(screen_timer_menu, card_w, card_h,
                                    card_x[i], card_y, 16,
                                    event_select_chess_bank, (void *)(intptr_t)modes[i]);
        lv_obj_t *m_lbl = lv_label_create(c);
        lv_label_set_text(m_lbl, mins_txt[i]);
        lv_obj_set_style_text_color(m_lbl, lv_color_white(), 0);
        lv_obj_set_style_text_font(m_lbl, &lv_font_montserrat_22, 0);
        lv_obj_align(m_lbl, LV_ALIGN_CENTER, 0, -9);

        lv_obj_t *sub_lbl = lv_label_create(c);
        lv_label_set_text(sub_lbl, "each");
        lv_obj_set_style_text_color(sub_lbl, lv_color_hex(0x8E8E98), 0);
        lv_obj_set_style_text_font(sub_lbl, &lv_font_montserrat_14, 0);
        lv_obj_align(sub_lbl, LV_ALIGN_CENTER, 0, 14);

        *card_ptrs[i] = c;
    }

    /* Bottom action pills when timer is active */
    btn_timer_reset = make_ios_card(screen_timer_menu, 116, 40, 58, 240, 20,
                                    event_timer_menu_reset, NULL);
    lv_obj_add_flag(btn_timer_reset, LV_OBJ_FLAG_HIDDEN);
    lv_obj_t *rst_lbl = lv_label_create(btn_timer_reset);
    lv_label_set_text(rst_lbl, LV_SYMBOL_REFRESH " Reset");
    lv_obj_set_style_text_color(rst_lbl, lv_color_white(), 0);
    lv_obj_set_style_text_font(rst_lbl, &lv_font_montserrat_14, 0);
    lv_obj_center(rst_lbl);

    btn_timer_off = make_ios_card(screen_timer_menu, 116, 40, 186, 240, 20,
                                  event_timer_menu_off, NULL);
    lv_obj_set_style_bg_color(btn_timer_off, lv_color_hex(0x3B151B), 0);
    lv_obj_set_style_border_color(btn_timer_off, lv_color_hex(0xFF5252), 0);
    lv_obj_add_flag(btn_timer_off, LV_OBJ_FLAG_HIDDEN);
    lv_obj_t *off_lbl = lv_label_create(btn_timer_off);
    lv_label_set_text(off_lbl, LV_SYMBOL_CLOSE " Turn Off");
    lv_obj_set_style_text_color(off_lbl, lv_color_hex(0xFF8A80), 0);
    lv_obj_set_style_text_font(off_lbl, &lv_font_montserrat_14, 0);
    lv_obj_center(off_lbl);

    lbl_timer_hint = lv_label_create(screen_timer_menu);
    lv_label_set_text(lbl_timer_hint, "Tap Turn or Clock in game to pass");
    lv_obj_set_style_text_color(lbl_timer_hint, lv_color_hex(0x6E6E78), 0);
    lv_obj_set_style_text_font(lbl_timer_hint, &lv_font_montserrat_14, 0);
    lv_obj_align(lbl_timer_hint, LV_ALIGN_BOTTOM_MID, 0, -56);

    make_top_back_btn(screen_timer_menu);
}

// ---------- event callbacks ----------
void event_tool_timer(lv_event_t *e)
{
    (void)e;
    open_timer_menu();
}

void event_turn_tap(lv_event_t *e)
{
    (void)e;

    if (turn_number <= 0) {
        turn_number = 1;
        turn_elapsed_ms = 0;
    } else {
        turn_elapsed_ms = get_turn_elapsed_ms();
        turn_number++;
    }

    turn_started_ms = lv_tick_get();
    turn_timer_enabled = true;
    turn_timer_sync_pause();
    refresh_turn_ui();
}

// ---------- init ----------
void knob_timer_init(void)
{
    turn_timer = lv_timer_create(turn_timer_tick_cb, 1000, NULL);
    if (turn_timer != NULL) {
        lv_timer_pause(turn_timer);
    }

    turn_blink_timer = lv_timer_create(turn_blink_timer_cb, 500, NULL);
    if (turn_blink_timer != NULL) {
        lv_timer_pause(turn_blink_timer);
    }
}
