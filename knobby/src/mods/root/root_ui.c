#include "root_ui.h"
#include "root_game.h"
#include "root_art.h"
#include "../../core/hw.h"
#include "../../core/welcome.h"
#include "../../core/knobby_kb.h"
#include "../../../knobby_haptics.h"
#include "../../../knobby_audio.h"
#include "../../../knobby_leds.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------- Woodland Theme Palette ---------- */
#define ROOT_BG_TOP          0x15251B
#define ROOT_BG_BOT          0x08110B
#define ROOT_PANEL_TOP       0x1F3427
#define ROOT_PANEL_BOT       0x122018
#define ROOT_GOLD            0xE2B76E
#define ROOT_MOSS            0x5EC27E
#define ROOT_MOSS_DARK       0x1E6A3A
#define ROOT_TEXT            0xF4EFE2
#define ROOT_SUBTEXT         0xB3C5B7
#define ROOT_BORDER_MUTED    0x3A5442
#define ROOT_RIBBON_BG       0xF3E7C8
#define ROOT_RIBBON_BORDER   0x5A452A
#define ROOT_RIBBON_TEXT     0x1E160D
#define ROOT_MILITANT_HEX    0x7A1919
#define ROOT_INSURGENT_HEX   0x143C6E
#define ROOT_DANGER_HEX      0xC83E3B

/* ---------- Screens ---------- */
lv_obj_t *root_scr_hub         = NULL;
lv_obj_t *root_scr_players     = NULL;
lv_obj_t *root_scr_kb          = NULL;
lv_obj_t *root_scr_adset_map   = NULL;
lv_obj_t *root_scr_adset_deck  = NULL;
lv_obj_t *root_scr_adset_seats = NULL;
lv_obj_t *root_scr_adset_draft = NULL;
lv_obj_t *root_scr_ready       = NULL;
lv_obj_t *root_scr_play        = NULL;
lv_obj_t *root_scr_menu        = NULL;
lv_obj_t *root_scr_winner      = NULL;
lv_obj_t *root_scr_stats       = NULL;

static bool root_ui_built = false;

/* Reusable decoded RGB565 faction art buffers (PSRAM via lv_mem_alloc) */
static uint16_t     *root_art_buf_draft = NULL;
static lv_img_dsc_t  root_art_dsc_draft;
static int           root_art_draft_loaded = -1;

static uint16_t     *root_art_buf_play = NULL;
static lv_img_dsc_t  root_art_dsc_play;
static int           root_art_play_loaded = -1;

/* Shared 1 Hz timer (ONLY active on root_scr_play while match running & unpaused) */
static lv_timer_t   *root_play_timer = NULL;

/* Hub widgets */
static lv_obj_t *hub_resume_btn  = NULL;
static lv_obj_t *hub_players_lbl = NULL;
static lv_obj_t *hub_stats_lbl   = NULL;

/* Players screen widgets */
static bool      players_manage_mode = false;
static lv_obj_t *players_hdr_lbl     = NULL;
static lv_obj_t *players_sub_lbl     = NULL;
static lv_obj_t *players_list        = NULL;
static lv_obj_t *players_go_btn      = NULL;
static lv_obj_t *players_go_lbl      = NULL;

/* Keyboard widgets */
static knobby_kb_t *root_kb = NULL;
static char         root_kb_buf[ROOT_NAME_LEN];

/* ADSET Step A: Map */
static lv_obj_t *map_card       = NULL;
static lv_obj_t *map_name_lbl   = NULL;
static lv_obj_t *map_sub_lbl    = NULL;

/* ADSET Step B: Deck */
static lv_obj_t *deck_card      = NULL;
static lv_obj_t *deck_name_lbl  = NULL;
static lv_obj_t *deck_sub_lbl   = NULL;
static lv_obj_t *deck_map_lbl   = NULL;

/* ADSET Step C: Seats */
static lv_obj_t *seats_list     = NULL;
static lv_obj_t *seats_hint_lbl = NULL;

/* ADSET Step D: Faction Draft */
static lv_obj_t *draft_hdr_lbl      = NULL;
static lv_obj_t *draft_picker_lbl   = NULL;
static lv_obj_t *draft_art_img      = NULL;
static lv_obj_t *draft_extra_pill   = NULL;
static lv_obj_t *draft_extra_lbl    = NULL;
static lv_obj_t *draft_name_lbl     = NULL;
static lv_obj_t *draft_align_bar    = NULL;
static lv_obj_t *draft_align_lbl    = NULL;
static lv_obj_t *draft_overlay      = NULL;
static lv_obj_t *draft_overlay_lbl  = NULL;
static lv_obj_t *draft_dots_row     = NULL;
static lv_obj_t *draft_pick_btn     = NULL;
static lv_obj_t *draft_pick_lbl     = NULL;
static lv_obj_t *draft_redeal_btn   = NULL;

/* Ready to Start */
static lv_obj_t *ready_meta_lbl = NULL;
static lv_obj_t *ready_list     = NULL;

/* Active Gameplay */
static lv_obj_t *play_bg_img      = NULL;
static lv_obj_t *play_ring        = NULL;
static lv_obj_t *play_top_hud     = NULL;
static lv_obj_t *play_timer_lbl   = NULL;
static lv_obj_t *play_player_lbl  = NULL;
static lv_obj_t *play_faction_lbl = NULL;
static lv_obj_t *play_pass_btn    = NULL;

/* In-Match Menu */
static lv_obj_t *menu_pause_lbl  = NULL;
static lv_obj_t *menu_info_lbl   = NULL;

/* Declare Winner */
static lv_obj_t *winner_list     = NULL;

/* Stats & History */
static lv_obj_t *stats_list      = NULL;
static lv_obj_t *stats_banner    = NULL;
static char      stats_banner_msg[48] = "";

/* Forward declarations */
static void refresh_hub(void);
static void open_players_screen(bool manage_only);
static void refresh_players_list(void);
static void open_adset_map(void);
static void refresh_adset_map(void);
static void open_adset_deck(void);
static void refresh_adset_deck(void);
static void open_adset_seats(void);
static void refresh_adset_seats(void);
static void open_adset_draft(void);
static void refresh_adset_draft(void);
static void open_ready_screen(void);
static void refresh_ready_screen(void);
static void open_play_screen(void);
static void refresh_play_screen(bool reload_art);
static void open_menu_screen(void);
static void open_winner_screen(void);
static void open_stats_screen(const char *banner_text);

/* ---------- Art Buffer Helpers ---------- */

static void ensure_art_buffers(void)
{
    const size_t bytes = (size_t)ROOT_ART_W * (size_t)ROOT_ART_H * sizeof(uint16_t);
    if (root_art_buf_draft == NULL) {
        root_art_buf_draft = (uint16_t *)lv_mem_alloc(bytes);
        if (root_art_buf_draft != NULL) {
            memset(&root_art_dsc_draft, 0, sizeof(root_art_dsc_draft));
            root_art_dsc_draft.header.always_zero = 0;
            root_art_dsc_draft.header.w  = ROOT_ART_W;
            root_art_dsc_draft.header.h  = ROOT_ART_H;
            root_art_dsc_draft.header.cf = LV_IMG_CF_TRUE_COLOR;
            root_art_dsc_draft.data_size = (uint32_t)bytes;
            root_art_dsc_draft.data      = (const uint8_t *)root_art_buf_draft;
        }
    }
    if (root_art_buf_play == NULL) {
        root_art_buf_play = (uint16_t *)lv_mem_alloc(bytes);
        if (root_art_buf_play != NULL) {
            memset(&root_art_dsc_play, 0, sizeof(root_art_dsc_play));
            root_art_dsc_play.header.always_zero = 0;
            root_art_dsc_play.header.w  = ROOT_ART_W;
            root_art_dsc_play.header.h  = ROOT_ART_H;
            root_art_dsc_play.header.cf = LV_IMG_CF_TRUE_COLOR;
            root_art_dsc_play.data_size = (uint32_t)bytes;
            root_art_dsc_play.data      = (const uint8_t *)root_art_buf_play;
        }
    }
}

static void load_draft_art(int faction_idx)
{
    ensure_art_buffers();
    if (root_art_buf_draft == NULL || draft_art_img == NULL) return;
    if (faction_idx < 0 || faction_idx >= ROOT_FACTION_COUNT) return;
    int art_idx = root_faction_art_idx(faction_idx);
    if (root_art_draft_loaded != art_idx) {
        root_art_decode(art_idx, root_art_buf_draft);
        root_art_draft_loaded = art_idx;
    }
    lv_img_set_src(draft_art_img, &root_art_dsc_draft);
    lv_obj_invalidate(draft_art_img);
}

static void load_play_art(int faction_idx)
{
    ensure_art_buffers();
    if (root_art_buf_play == NULL || play_bg_img == NULL) return;
    if (faction_idx < 0 || faction_idx >= ROOT_FACTION_COUNT) return;
    int art_idx = root_faction_art_idx(faction_idx);
    if (root_art_play_loaded != art_idx) {
        root_art_decode(art_idx, root_art_buf_play);
        root_art_play_loaded = art_idx;
    }
    lv_img_set_src(play_bg_img, &root_art_dsc_play);
    lv_obj_invalidate(play_bg_img);
}

/* ---------- Common Styling Helpers ---------- */

static void style_woodland_scr(lv_obj_t *scr)
{
    lv_obj_set_size(scr, 360, 360);
    lv_obj_set_style_bg_color(scr, lv_color_hex(ROOT_BG_TOP), 0);
    lv_obj_set_style_bg_grad_color(scr, lv_color_hex(ROOT_BG_BOT), 0);
    lv_obj_set_style_bg_grad_dir(scr, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(scr, 0, 0);
    lv_obj_set_scrollbar_mode(scr, LV_SCROLLBAR_MODE_OFF);
}

static lv_obj_t *make_pill_btn(lv_obj_t *parent, const char *text,
                               lv_coord_t w, lv_coord_t h,
                               uint32_t bg_top, uint32_t bg_bot, uint32_t border_hex,
                               uint32_t text_hex, const lv_font_t *font,
                               lv_event_cb_t cb, void *user_data, lv_obj_t **out_lbl)
{
    lv_obj_t *btn = lv_btn_create(parent);
    lv_obj_remove_style_all(btn);
    lv_obj_set_size(btn, w, h);
    lv_obj_set_style_radius(btn, h / 2, 0);
    lv_obj_set_style_bg_color(btn, lv_color_hex(bg_top), 0);
    lv_obj_set_style_bg_grad_color(btn, lv_color_hex(bg_bot), 0);
    lv_obj_set_style_bg_grad_dir(btn, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(btn, 2, 0);
    lv_obj_set_style_border_color(btn, lv_color_hex(border_hex), 0);
    if (cb != NULL) {
        lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, user_data);
    }

    lv_obj_t *lbl = lv_label_create(btn);
    lv_label_set_text(lbl, text);
    lv_obj_set_style_text_font(lbl, font, 0);
    lv_obj_set_style_text_color(lbl, lv_color_hex(text_hex), 0);
    lv_obj_center(lbl);
    if (out_lbl) *out_lbl = lbl;
    return btn;
}

static void scroll_list_by_knob(lv_obj_t *list, int dir)
{
    if (list == NULL || dir == 0) return;
    lv_coord_t dy = (dir > 0) ? 48 : -48;
    lv_obj_scroll_by_bounded(list, 0, -dy, LV_ANIM_OFF);
}

static void format_mmss(uint32_t sec, char *out, size_t sz)
{
    uint32_t h = sec / 3600U;
    uint32_t m = (sec % 3600U) / 60U;
    uint32_t s = sec % 60U;
    if (h > 0) {
        snprintf(out, sz, "%u:%02u:%02u", (unsigned)h, (unsigned)m, (unsigned)s);
    } else {
        snprintf(out, sz, "%02u:%02u", (unsigned)m, (unsigned)s);
    }
}

/* ---------- Timer Management ---------- */

static void root_play_timer_cb(lv_timer_t *t)
{
    (void)t;
    if (lv_scr_act() != root_scr_play || !root_match.active || root_match.paused) {
        if (root_play_timer != NULL) lv_timer_pause(root_play_timer);
        return;
    }
    root_match_tick_sec();
    if (root_match_is_turn_overtime()) {
        if (root_match.turn_elapsed_sec == ROOT_TURN_OVERTIME_SEC + 1U) {
            knobby_haptics_play(HAPTIC_LOW_CLOCK);
        }
        knobby_audio_play(SFX_CLOCK_TICK);
    }
    refresh_play_screen(false);
}

void root_ui_pause_timers(void)
{
    if (root_play_timer != NULL) {
        lv_timer_pause(root_play_timer);
    }
}

static void sync_play_timer_state(void)
{
    if (root_play_timer == NULL) return;
    if (lv_scr_act() == root_scr_play && root_match.active && !root_match.paused) {
        lv_timer_resume(root_play_timer);
    } else {
        lv_timer_pause(root_play_timer);
    }
}

static void play_screen_loaded_cb(lv_event_t *e)
{
    (void)e;
    sync_play_timer_state();
}

static void play_screen_unloaded_cb(lv_event_t *e)
{
    (void)e;
    root_ui_pause_timers();
}

/* ---------- Callbacks: Hub ---------- */

static void cb_hub_resume(lv_event_t *e)
{
    (void)e;
    if (!root_match.active) return;
    knobby_haptics_play(HAPTIC_TICK);
    open_play_screen();
}

static void cb_hub_new_game(lv_event_t *e)
{
    (void)e;
    knobby_haptics_play(HAPTIC_TICK);
    open_players_screen(false);
}

static void cb_hub_players(lv_event_t *e)
{
    (void)e;
    knobby_haptics_play(HAPTIC_TICK);
    open_players_screen(true);
}

static void cb_hub_stats(lv_event_t *e)
{
    (void)e;
    knobby_haptics_play(HAPTIC_TICK);
    open_stats_screen(NULL);
}

static void cb_hub_home(lv_event_t *e)
{
    (void)e;
    knobby_haptics_play(HAPTIC_TICK);
    root_ui_pause_timers();
    knobby_leds_off();
    open_welcome_game_screen();
}

/* ---------- Callbacks: Players & Keyboard ---------- */

static void cb_player_row_click(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (idx < 0 || idx >= root_db.saved_count) return;
    if (players_manage_mode) return;
    knobby_haptics_play(HAPTIC_TICK);
    root_roster_toggle(root_db.players[idx].name);
    refresh_players_list();
}

static void cb_player_delete_click(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (idx < 0 || idx >= root_db.saved_count) return;
    knobby_haptics_play(HAPTIC_TICK_FIRM);
    root_db_remove_player(idx);
    refresh_players_list();
}

static void kb_on_char(char ch, void *ud)
{
    (void)ud;
    size_t len = strlen(root_kb_buf);
    if (len + 1 < sizeof(root_kb_buf)) {
        root_kb_buf[len]     = ch;
        root_kb_buf[len + 1] = '\0';
        knobby_kb_set_text(root_kb, root_kb_buf);
    }
}

static void kb_on_bksp(void *ud)
{
    (void)ud;
    size_t len = strlen(root_kb_buf);
    if (len > 0) {
        root_kb_buf[len - 1] = '\0';
        knobby_kb_set_text(root_kb, root_kb_buf);
    }
}

static void kb_on_clear(void *ud)
{
    (void)ud;
    root_kb_buf[0] = '\0';
    knobby_kb_set_text(root_kb, root_kb_buf);
}

static void kb_on_cancel(void *ud)
{
    (void)ud;
    knobby_haptics_play(HAPTIC_TICK);
    open_players_screen(players_manage_mode);
}

static void kb_on_save(void *ud)
{
    (void)ud;
    int idx = root_db_add_player(root_kb_buf);
    if (idx >= 0) {
        knobby_haptics_play(HAPTIC_TICK_FIRM);
        if (!players_manage_mode && root_match.roster_count < ROOT_MAX_PLAYERS) {
            root_roster_add(root_db.players[idx].name);
        }
    }
    open_players_screen(players_manage_mode);
}

static void cb_open_add_player(lv_event_t *e)
{
    (void)e;
    knobby_haptics_play(HAPTIC_TICK);
    root_kb_buf[0] = '\0';
    knobby_kb_set_text(root_kb, "");
    knobby_kb_set_visible(root_kb, true);
    lv_scr_load(root_scr_kb);
}

static void cb_begin_adset(lv_event_t *e)
{
    (void)e;
    if (root_match.roster_count < ROOT_MIN_PLAYERS) return;
    knobby_haptics_play(HAPTIC_TURN_PASS);
    knobby_audio_play(SFX_MENU_NAV);
    root_adset_begin();
    open_adset_map();
}

static void cb_players_back(lv_event_t *e)
{
    (void)e;
    knobby_haptics_play(HAPTIC_TICK);
    root_ui_open_hub();
}

/* ---------- Callbacks: ADSET Steps A-D & Ready ---------- */

static void cb_map_reroll(lv_event_t *e)
{
    (void)e;
    int prev = root_match.map_idx;
    for (int tries = 0; tries < 5 && root_match.map_idx == prev; tries++) {
        root_adset_roll_map();
    }
    knobby_haptics_play(HAPTIC_TICK_FIRM);
    knobby_audio_play(SFX_MENU_NAV);
    refresh_adset_map();
}

static void cb_map_next(lv_event_t *e)
{
    (void)e;
    knobby_haptics_play(HAPTIC_TICK);
    open_adset_deck();
}

static void cb_map_back(lv_event_t *e)
{
    (void)e;
    knobby_haptics_play(HAPTIC_TICK);
    open_players_screen(false);
}

static void cb_deck_reroll(lv_event_t *e)
{
    (void)e;
    int prev = root_match.deck_idx;
    for (int tries = 0; tries < 5 && root_match.deck_idx == prev; tries++) {
        root_adset_roll_deck();
    }
    knobby_haptics_play(HAPTIC_TICK_FIRM);
    knobby_audio_play(SFX_MENU_NAV);
    refresh_adset_deck();
}

static void cb_deck_next(lv_event_t *e)
{
    (void)e;
    knobby_haptics_play(HAPTIC_TICK);
    open_adset_seats();
}

static void cb_deck_back(lv_event_t *e)
{
    (void)e;
    knobby_haptics_play(HAPTIC_TICK);
    open_adset_map();
}

static void cb_seats_reroll(lv_event_t *e)
{
    (void)e;
    root_adset_roll_seats();
    knobby_haptics_play(HAPTIC_TICK_FIRM);
    knobby_audio_play(SFX_MENU_NAV);
    refresh_adset_seats();
}

static void cb_seats_next(lv_event_t *e)
{
    (void)e;
    knobby_haptics_play(HAPTIC_TICK);
    root_adset_deal_factions();
    open_adset_draft();
}

static void cb_seats_back(lv_event_t *e)
{
    (void)e;
    knobby_haptics_play(HAPTIC_TICK);
    open_adset_deck();
}

static void cb_draft_step(lv_event_t *e)
{
    int delta = (int)(intptr_t)lv_event_get_user_data(e);
    root_adset_step_cursor(delta);
    knobby_haptics_play(HAPTIC_TICK);
    knobby_audio_play(SFX_MENU_NAV);
    refresh_adset_draft();
}

static void cb_draft_dot_click(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (idx < 0 || idx >= root_match.pool_count) return;
    root_match.draft_cursor = idx;
    knobby_haptics_play(HAPTIC_TICK);
    refresh_adset_draft();
}

static void cb_draft_redeal(lv_event_t *e)
{
    (void)e;
    if (root_match.draft_pick_step > 0) return;
    root_adset_deal_factions();
    knobby_haptics_play(HAPTIC_TICK_FIRM);
    knobby_audio_play(SFX_MENU_NAV);
    refresh_adset_draft();
}

static void cb_draft_select(lv_event_t *e)
{
    (void)e;
    if (!root_adset_can_pick(root_match.draft_cursor)) {
        knobby_haptics_play(HAPTIC_TICK);
        return;
    }
    bool all_done = root_adset_pick_faction(root_match.draft_cursor);
    knobby_haptics_play(HAPTIC_TURN_PASS);
    knobby_audio_play(SFX_TURN_PASS);
    if (all_done) {
        open_ready_screen();
    } else {
        refresh_adset_draft();
    }
}

static void cb_draft_back(lv_event_t *e)
{
    (void)e;
    knobby_haptics_play(HAPTIC_TICK);
    open_adset_seats();
}

static void cb_ready_start(lv_event_t *e)
{
    (void)e;
    knobby_haptics_play(HAPTIC_VICTORY);
    knobby_audio_play(SFX_LIFE_GAIN);
    root_match_start();
    open_play_screen();
}

static void cb_ready_redraft(lv_event_t *e)
{
    (void)e;
    knobby_haptics_play(HAPTIC_TICK);
    root_adset_deal_factions();
    open_adset_draft();
}

/* ---------- Callbacks: Active Gameplay, Menu, Winner, Stats ---------- */

static void cb_play_pass_turn(lv_event_t *e)
{
    (void)e;
    if (!root_match.active) return;
    root_match_pass_turn();
    knobby_haptics_play(HAPTIC_TURN_PASS);
    knobby_audio_play(SFX_TURN_PASS);
    refresh_play_screen(true);
}

static void cb_play_open_menu(lv_event_t *e)
{
    (void)e;
    knobby_haptics_play(HAPTIC_TICK);
    open_menu_screen();
}

static void cb_menu_winner(lv_event_t *e)
{
    (void)e;
    knobby_haptics_play(HAPTIC_TICK);
    open_winner_screen();
}

static void cb_menu_pause_toggle(lv_event_t *e)
{
    (void)e;
    root_match.paused = !root_match.paused;
    knobby_haptics_play(HAPTIC_TICK);
    open_play_screen();
}

static void cb_menu_end_match(lv_event_t *e)
{
    (void)e;
    knobby_haptics_play(HAPTIC_TICK_FIRM);
    root_match_end();
    root_ui_pause_timers();
    knobby_leds_off();
    root_ui_open_hub();
}

static void cb_menu_back(lv_event_t *e)
{
    (void)e;
    knobby_haptics_play(HAPTIC_TICK);
    open_play_screen();
}

static void cb_winner_pick(lv_event_t *e)
{
    int seat = (int)(intptr_t)lv_event_get_user_data(e);
    if (seat < 0 || seat >= root_match.player_count) return;
    char msg[48];
    snprintf(msg, sizeof(msg), LV_SYMBOL_OK " %s (%s) Won!",
             root_match.seat_names[seat], root_ordinal(seat + 1));
    root_db_record_match(seat);
    root_match_end();
    root_ui_pause_timers();
    knobby_leds_off();
    knobby_haptics_play(HAPTIC_VICTORY);
    knobby_audio_play(SFX_LIFE_GAIN);
    open_stats_screen(msg);
}

static void cb_winner_back(lv_event_t *e)
{
    (void)e;
    knobby_haptics_play(HAPTIC_TICK);
    open_menu_screen();
}

static void cb_stats_back(lv_event_t *e)
{
    (void)e;
    knobby_haptics_play(HAPTIC_TICK);
    root_ui_open_hub();
}

/* ---------- Screen Builders ---------- */

static void build_hub_screen(void)
{
    root_scr_hub = lv_obj_create(NULL);
    style_woodland_scr(root_scr_hub);

    lv_obj_t *hdr = lv_label_create(root_scr_hub);
    lv_label_set_text(hdr, "ROOT");
    lv_obj_set_style_text_font(hdr, &lv_font_montserrat_22, 0);
    lv_obj_set_style_text_color(hdr, lv_color_hex(ROOT_GOLD), 0);
    lv_obj_align(hdr, LV_ALIGN_TOP_MID, 0, 26);

    lv_obj_t *sub = lv_label_create(root_scr_hub);
    lv_label_set_text(sub, "ADSET & Turn Companion");
    lv_obj_set_style_text_font(sub, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(sub, lv_color_hex(ROOT_SUBTEXT), 0);
    lv_obj_align(sub, LV_ALIGN_TOP_MID, 0, 52);

    lv_obj_t *col = lv_obj_create(root_scr_hub);
    lv_obj_remove_style_all(col);
    lv_obj_set_size(col, 240, 214);
    lv_obj_align(col, LV_ALIGN_CENTER, 0, 8);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(col, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(col, 10, 0);

    hub_resume_btn = make_pill_btn(col, LV_SYMBOL_PLAY " Resume Match", 224, 42,
                                   ROOT_MOSS_DARK, 0x134224, ROOT_MOSS,
                                   ROOT_TEXT, &lv_font_montserrat_16,
                                   cb_hub_resume, NULL, NULL);
    lv_obj_add_flag(hub_resume_btn, LV_OBJ_FLAG_HIDDEN);

    make_pill_btn(col, LV_SYMBOL_SHUFFLE " New Game (ADSET)", 224, 44,
                  0x2D4B34, 0x1B3122, ROOT_GOLD,
                  ROOT_GOLD, &lv_font_montserrat_16,
                  cb_hub_new_game, NULL, NULL);

    make_pill_btn(col, "Players", 224, 40,
                  ROOT_PANEL_TOP, ROOT_PANEL_BOT, ROOT_BORDER_MUTED,
                  ROOT_TEXT, &lv_font_montserrat_14,
                  cb_hub_players, NULL, &hub_players_lbl);

    make_pill_btn(col, "Stats & History", 224, 40,
                  ROOT_PANEL_TOP, ROOT_PANEL_BOT, ROOT_BORDER_MUTED,
                  ROOT_TEXT, &lv_font_montserrat_14,
                  cb_hub_stats, NULL, &hub_stats_lbl);

    lv_obj_t *home_btn = make_pill_btn(root_scr_hub, LV_SYMBOL_LEFT " Home", 116, 30,
                                       ROOT_PANEL_TOP, ROOT_PANEL_BOT, ROOT_BORDER_MUTED,
                                       ROOT_SUBTEXT, &lv_font_montserrat_12,
                                       cb_hub_home, NULL, NULL);
    lv_obj_align(home_btn, LV_ALIGN_BOTTOM_MID, 0, -22);
}

static void build_players_screen(void)
{
    root_scr_players = lv_obj_create(NULL);
    style_woodland_scr(root_scr_players);

    players_hdr_lbl = lv_label_create(root_scr_players);
    lv_label_set_text(players_hdr_lbl, "SELECT PLAYERS");
    lv_obj_set_style_text_font(players_hdr_lbl, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(players_hdr_lbl, lv_color_hex(ROOT_GOLD), 0);
    lv_obj_align(players_hdr_lbl, LV_ALIGN_TOP_MID, 0, 22);

    players_sub_lbl = lv_label_create(root_scr_players);
    lv_label_set_text(players_sub_lbl, "Selected: 0 / 6 (2-6)");
    lv_obj_set_style_text_font(players_sub_lbl, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(players_sub_lbl, lv_color_hex(ROOT_SUBTEXT), 0);
    lv_obj_align(players_sub_lbl, LV_ALIGN_TOP_MID, 0, 44);

    players_list = lv_obj_create(root_scr_players);
    lv_obj_remove_style_all(players_list);
    lv_obj_set_size(players_list, 268, 192);
    lv_obj_set_pos(players_list, 46, 64);
    lv_obj_set_flex_flow(players_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(players_list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(players_list, 6, 0);
    lv_obj_set_style_pad_top(players_list, 4, 0);
    lv_obj_set_style_pad_bottom(players_list, 8, 0);
    lv_obj_set_scroll_dir(players_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(players_list, LV_SCROLLBAR_MODE_OFF);

    lv_obj_t *add_btn = make_pill_btn(root_scr_players, LV_SYMBOL_PLUS " New Player", 124, 34,
                                      ROOT_PANEL_TOP, ROOT_PANEL_BOT, ROOT_GOLD,
                                      ROOT_GOLD, &lv_font_montserrat_12,
                                      cb_open_add_player, NULL, NULL);
    lv_obj_set_pos(add_btn, 50, 264);

    players_go_btn = make_pill_btn(root_scr_players, "ADSET " LV_SYMBOL_RIGHT, 124, 34,
                                   ROOT_MOSS_DARK, 0x134224, ROOT_MOSS,
                                   ROOT_TEXT, &lv_font_montserrat_14,
                                   cb_begin_adset, NULL, &players_go_lbl);
    lv_obj_set_pos(players_go_btn, 186, 264);

    lv_obj_t *back_btn = make_pill_btn(root_scr_players, LV_SYMBOL_LEFT " Back", 104, 28,
                                       ROOT_PANEL_TOP, ROOT_PANEL_BOT, ROOT_BORDER_MUTED,
                                       ROOT_SUBTEXT, &lv_font_montserrat_12,
                                       cb_players_back, NULL, NULL);
    lv_obj_align(back_btn, LV_ALIGN_BOTTOM_MID, 0, -18);
}

static void build_kb_screen(void)
{
    root_scr_kb = lv_obj_create(NULL);
    style_woodland_scr(root_scr_kb);
    root_kb = knobby_kb_create(root_scr_kb, 0, "Save",
                               kb_on_char, kb_on_bksp, kb_on_save, NULL);
    knobby_kb_set_callbacks(root_kb, kb_on_clear, kb_on_cancel);
    knobby_kb_set_placeholder(root_kb, "Player name...");
    knobby_kb_set_visible(root_kb, true);
}

static void build_adset_map_screen(void)
{
    root_scr_adset_map = lv_obj_create(NULL);
    style_woodland_scr(root_scr_adset_map);

    lv_obj_t *hdr = lv_label_create(root_scr_adset_map);
    lv_label_set_text(hdr, "ADSET 1 / 4  •  MAP");
    lv_obj_set_style_text_font(hdr, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(hdr, lv_color_hex(ROOT_GOLD), 0);
    lv_obj_align(hdr, LV_ALIGN_TOP_MID, 0, 28);

    map_card = lv_obj_create(root_scr_adset_map);
    lv_obj_remove_style_all(map_card);
    lv_obj_set_size(map_card, 264, 152);
    lv_obj_align(map_card, LV_ALIGN_CENTER, 0, -16);
    lv_obj_set_style_radius(map_card, 18, 0);
    lv_obj_set_style_bg_color(map_card, lv_color_hex(0x3A210D), 0);
    lv_obj_set_style_bg_opa(map_card, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(map_card, 3, 0);
    lv_obj_set_style_border_color(map_card, lv_color_hex(ROOT_GOLD), 0);

    lv_obj_t *tag = lv_label_create(map_card);
    lv_label_set_text(tag, "WOODLAND MAP");
    lv_obj_set_style_text_font(tag, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(tag, lv_color_hex(ROOT_SUBTEXT), 0);
    lv_obj_align(tag, LV_ALIGN_TOP_MID, 0, 18);

    map_name_lbl = lv_label_create(map_card);
    lv_label_set_text(map_name_lbl, "Autumn");
    lv_obj_set_style_text_font(map_name_lbl, &lv_font_montserrat_32, 0);
    lv_obj_set_style_text_color(map_name_lbl, lv_color_hex(ROOT_TEXT), 0);
    lv_obj_align(map_name_lbl, LV_ALIGN_CENTER, 0, 0);

    map_sub_lbl = lv_label_create(map_card);
    lv_label_set_text(map_sub_lbl, "Classic woodland clearings");
    lv_obj_set_style_text_font(map_sub_lbl, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(map_sub_lbl, lv_color_hex(ROOT_GOLD), 0);
    lv_obj_align(map_sub_lbl, LV_ALIGN_BOTTOM_MID, 0, -20);

    lv_obj_t *reroll_btn = make_pill_btn(root_scr_adset_map, LV_SYMBOL_SHUFFLE " Re-roll", 112, 38,
                                         ROOT_PANEL_TOP, ROOT_PANEL_BOT, ROOT_GOLD,
                                         ROOT_GOLD, &lv_font_montserrat_14,
                                         cb_map_reroll, NULL, NULL);
    lv_obj_set_pos(reroll_btn, 52, 250);

    lv_obj_t *next_btn = make_pill_btn(root_scr_adset_map, "Deck " LV_SYMBOL_RIGHT, 132, 38,
                                       ROOT_MOSS_DARK, 0x134224, ROOT_MOSS,
                                       ROOT_TEXT, &lv_font_montserrat_14,
                                       cb_map_next, NULL, NULL);
    lv_obj_set_pos(next_btn, 174, 250);

    lv_obj_t *back_btn = make_pill_btn(root_scr_adset_map, LV_SYMBOL_LEFT " Players", 110, 28,
                                       ROOT_PANEL_TOP, ROOT_PANEL_BOT, ROOT_BORDER_MUTED,
                                       ROOT_SUBTEXT, &lv_font_montserrat_12,
                                       cb_map_back, NULL, NULL);
    lv_obj_align(back_btn, LV_ALIGN_BOTTOM_MID, 0, -20);
}

static void build_adset_deck_screen(void)
{
    root_scr_adset_deck = lv_obj_create(NULL);
    style_woodland_scr(root_scr_adset_deck);

    lv_obj_t *hdr = lv_label_create(root_scr_adset_deck);
    lv_label_set_text(hdr, "ADSET 2 / 4  •  DECK");
    lv_obj_set_style_text_font(hdr, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(hdr, lv_color_hex(ROOT_GOLD), 0);
    lv_obj_align(hdr, LV_ALIGN_TOP_MID, 0, 28);

    deck_card = lv_obj_create(root_scr_adset_deck);
    lv_obj_remove_style_all(deck_card);
    lv_obj_set_size(deck_card, 272, 152);
    lv_obj_align(deck_card, LV_ALIGN_CENTER, 0, -16);
    lv_obj_set_style_radius(deck_card, 18, 0);
    lv_obj_set_style_bg_color(deck_card, lv_color_hex(ROOT_PANEL_TOP), 0);
    lv_obj_set_style_bg_grad_color(deck_card, lv_color_hex(ROOT_PANEL_BOT), 0);
    lv_obj_set_style_bg_grad_dir(deck_card, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(deck_card, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(deck_card, 3, 0);
    lv_obj_set_style_border_color(deck_card, lv_color_hex(ROOT_GOLD), 0);

    deck_map_lbl = lv_label_create(deck_card);
    lv_label_set_text(deck_map_lbl, "MAP: AUTUMN");
    lv_obj_set_style_text_font(deck_map_lbl, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(deck_map_lbl, lv_color_hex(ROOT_SUBTEXT), 0);
    lv_obj_align(deck_map_lbl, LV_ALIGN_TOP_MID, 0, 16);

    deck_name_lbl = lv_label_create(deck_card);
    lv_label_set_text(deck_name_lbl, "Exiles & Partisans");
    lv_obj_set_style_text_font(deck_name_lbl, &lv_font_montserrat_22, 0);
    lv_obj_set_style_text_color(deck_name_lbl, lv_color_hex(ROOT_TEXT), 0);
    lv_obj_set_style_text_align(deck_name_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(deck_name_lbl, 250);
    lv_obj_align(deck_name_lbl, LV_ALIGN_CENTER, 0, -2);

    deck_sub_lbl = lv_label_create(deck_card);
    lv_label_set_text(deck_sub_lbl, "Tactical faction powers");
    lv_obj_set_style_text_font(deck_sub_lbl, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(deck_sub_lbl, lv_color_hex(ROOT_GOLD), 0);
    lv_obj_align(deck_sub_lbl, LV_ALIGN_BOTTOM_MID, 0, -18);

    lv_obj_t *reroll_btn = make_pill_btn(root_scr_adset_deck, LV_SYMBOL_SHUFFLE " Re-roll", 112, 38,
                                         ROOT_PANEL_TOP, ROOT_PANEL_BOT, ROOT_GOLD,
                                         ROOT_GOLD, &lv_font_montserrat_14,
                                         cb_deck_reroll, NULL, NULL);
    lv_obj_set_pos(reroll_btn, 52, 250);

    lv_obj_t *next_btn = make_pill_btn(root_scr_adset_deck, "Seats " LV_SYMBOL_RIGHT, 132, 38,
                                       ROOT_MOSS_DARK, 0x134224, ROOT_MOSS,
                                       ROOT_TEXT, &lv_font_montserrat_14,
                                       cb_deck_next, NULL, NULL);
    lv_obj_set_pos(next_btn, 174, 250);

    lv_obj_t *back_btn = make_pill_btn(root_scr_adset_deck, LV_SYMBOL_LEFT " Map", 104, 28,
                                       ROOT_PANEL_TOP, ROOT_PANEL_BOT, ROOT_BORDER_MUTED,
                                       ROOT_SUBTEXT, &lv_font_montserrat_12,
                                       cb_deck_back, NULL, NULL);
    lv_obj_align(back_btn, LV_ALIGN_BOTTOM_MID, 0, -20);
}

static void build_adset_seats_screen(void)
{
    root_scr_adset_seats = lv_obj_create(NULL);
    style_woodland_scr(root_scr_adset_seats);

    lv_obj_t *hdr = lv_label_create(root_scr_adset_seats);
    lv_label_set_text(hdr, "ADSET 3 / 4  •  SEATS");
    lv_obj_set_style_text_font(hdr, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(hdr, lv_color_hex(ROOT_GOLD), 0);
    lv_obj_align(hdr, LV_ALIGN_TOP_MID, 0, 20);

    seats_hint_lbl = lv_label_create(root_scr_adset_seats);
    lv_label_set_text(seats_hint_lbl, "Clockwise turn order (last drafts 1st)");
    lv_obj_set_style_text_font(seats_hint_lbl, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(seats_hint_lbl, lv_color_hex(ROOT_SUBTEXT), 0);
    lv_obj_align(seats_hint_lbl, LV_ALIGN_TOP_MID, 0, 40);

    seats_list = lv_obj_create(root_scr_adset_seats);
    lv_obj_remove_style_all(seats_list);
    lv_obj_set_size(seats_list, 268, 184);
    lv_obj_set_pos(seats_list, 46, 60);
    lv_obj_set_flex_flow(seats_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(seats_list, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(seats_list, 6, 0);
    lv_obj_set_scroll_dir(seats_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(seats_list, LV_SCROLLBAR_MODE_OFF);

    lv_obj_t *reroll_btn = make_pill_btn(root_scr_adset_seats, LV_SYMBOL_SHUFFLE " Re-roll", 108, 36,
                                         ROOT_PANEL_TOP, ROOT_PANEL_BOT, ROOT_GOLD,
                                         ROOT_GOLD, &lv_font_montserrat_12,
                                         cb_seats_reroll, NULL, NULL);
    lv_obj_set_pos(reroll_btn, 48, 254);

    lv_obj_t *next_btn = make_pill_btn(root_scr_adset_seats, "Draft Factions " LV_SYMBOL_RIGHT, 146, 36,
                                       ROOT_MOSS_DARK, 0x134224, ROOT_MOSS,
                                       ROOT_TEXT, &lv_font_montserrat_12,
                                       cb_seats_next, NULL, NULL);
    lv_obj_set_pos(next_btn, 164, 254);

    lv_obj_t *back_btn = make_pill_btn(root_scr_adset_seats, LV_SYMBOL_LEFT " Deck", 104, 28,
                                       ROOT_PANEL_TOP, ROOT_PANEL_BOT, ROOT_BORDER_MUTED,
                                       ROOT_SUBTEXT, &lv_font_montserrat_12,
                                       cb_seats_back, NULL, NULL);
    lv_obj_align(back_btn, LV_ALIGN_BOTTOM_MID, 0, -20);
}

static void build_adset_draft_screen(void)
{
    root_scr_adset_draft = lv_obj_create(NULL);
    style_woodland_scr(root_scr_adset_draft);

    draft_hdr_lbl = lv_label_create(root_scr_adset_draft);
    lv_label_set_text(draft_hdr_lbl, "REACH 0/21+  •  CARD 1/5");
    lv_obj_set_style_text_font(draft_hdr_lbl, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(draft_hdr_lbl, lv_color_hex(ROOT_GOLD), 0);
    lv_obj_align(draft_hdr_lbl, LV_ALIGN_TOP_MID, 0, 16);

    /* Active reverse-order picker pill */
    lv_obj_t *picker_pill = lv_obj_create(root_scr_adset_draft);
    lv_obj_remove_style_all(picker_pill);
    lv_obj_set_size(picker_pill, 204, 24);
    lv_obj_align(picker_pill, LV_ALIGN_TOP_MID, 0, 36);
    lv_obj_set_style_radius(picker_pill, 12, 0);
    lv_obj_set_style_bg_color(picker_pill, lv_color_hex(ROOT_PANEL_TOP), 0);
    lv_obj_set_style_bg_opa(picker_pill, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(picker_pill, 1, 0);
    lv_obj_set_style_border_color(picker_pill, lv_color_hex(ROOT_GOLD), 0);

    draft_picker_lbl = lv_label_create(picker_pill);
    lv_label_set_text(draft_picker_lbl, "PICK 1/4: PLAYER (4th)");
    lv_obj_set_style_text_font(draft_picker_lbl, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(draft_picker_lbl, lv_color_hex(ROOT_TEXT), 0);
    lv_obj_center(draft_picker_lbl);

    /* Left / Right browse arrows */
    lv_obj_t *prev_btn = lv_btn_create(root_scr_adset_draft);
    lv_obj_remove_style_all(prev_btn);
    lv_obj_set_size(prev_btn, 36, 60);
    lv_obj_set_pos(prev_btn, 16, 122);
    lv_obj_set_ext_click_area(prev_btn, 8);
    lv_obj_add_event_cb(prev_btn, cb_draft_step, LV_EVENT_CLICKED, (void *)(intptr_t)-1);
    {
        lv_obj_t *l = lv_label_create(prev_btn);
        lv_label_set_text(l, LV_SYMBOL_LEFT);
        lv_obj_set_style_text_font(l, &lv_font_montserrat_22, 0);
        lv_obj_set_style_text_color(l, lv_color_hex(ROOT_GOLD), 0);
        lv_obj_center(l);
    }

    lv_obj_t *next_btn = lv_btn_create(root_scr_adset_draft);
    lv_obj_remove_style_all(next_btn);
    lv_obj_set_size(next_btn, 36, 60);
    lv_obj_set_pos(next_btn, 308, 122);
    lv_obj_set_ext_click_area(next_btn, 8);
    lv_obj_add_event_cb(next_btn, cb_draft_step, LV_EVENT_CLICKED, (void *)(intptr_t)+1);
    {
        lv_obj_t *l = lv_label_create(next_btn);
        lv_label_set_text(l, LV_SYMBOL_RIGHT);
        lv_obj_set_style_text_font(l, &lv_font_montserrat_22, 0);
        lv_obj_set_style_text_color(l, lv_color_hex(ROOT_GOLD), 0);
        lv_obj_center(l);
    }

    /* Parchment faction card modeled after photo-1.jpg */
    lv_obj_t *card = lv_obj_create(root_scr_adset_draft);
    lv_obj_remove_style_all(card);
    lv_obj_set_size(card, 236, 174);
    lv_obj_set_pos(card, 62, 66);
    lv_obj_set_style_radius(card, 14, 0);
    lv_obj_set_style_bg_color(card, lv_color_hex(ROOT_PARCHMENT_HEX), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(card, 2, 0);
    lv_obj_set_style_border_color(card, lv_color_hex(ROOT_RIBBON_BORDER), 0);
    lv_obj_set_style_clip_corner(card, true, 0);

    draft_art_img = lv_img_create(card);
    lv_obj_align(draft_art_img, LV_ALIGN_TOP_MID, 0, 2);

    /* Optional top-of-card badge for A.8.2 Rule III (Vagabond Char) & Rule IV (Knaves 4 Captains) */
    draft_extra_pill = lv_obj_create(card);
    lv_obj_remove_style_all(draft_extra_pill);
    lv_obj_set_size(draft_extra_pill, 224, LV_SIZE_CONTENT);
    lv_obj_align(draft_extra_pill, LV_ALIGN_TOP_MID, 0, 4);
    lv_obj_set_style_radius(draft_extra_pill, 6, 0);
    lv_obj_set_style_bg_color(draft_extra_pill, lv_color_hex(0x1B140C), 0);
    lv_obj_set_style_bg_opa(draft_extra_pill, LV_OPA_80, 0);
    lv_obj_set_style_border_width(draft_extra_pill, 1, 0);
    lv_obj_set_style_border_color(draft_extra_pill, lv_color_hex(ROOT_GOLD), 0);
    lv_obj_set_style_pad_ver(draft_extra_pill, 2, 0);
    lv_obj_set_style_pad_hor(draft_extra_pill, 5, 0);
    lv_obj_add_flag(draft_extra_pill, LV_OBJ_FLAG_HIDDEN);

    draft_extra_lbl = lv_label_create(draft_extra_pill);
    lv_label_set_text(draft_extra_lbl, "");
    lv_obj_set_style_text_font(draft_extra_lbl, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(draft_extra_lbl, lv_color_hex(0xFFF3D6), 0);
    lv_obj_set_style_text_align(draft_extra_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(draft_extra_lbl, 212);
    lv_label_set_long_mode(draft_extra_lbl, LV_LABEL_LONG_WRAP);
    lv_obj_center(draft_extra_lbl);

    /* Parchment name scroll banner */
    lv_obj_t *name_ribbon = lv_obj_create(card);
    lv_obj_remove_style_all(name_ribbon);
    lv_obj_set_size(name_ribbon, 218, 28);
    lv_obj_align(name_ribbon, LV_ALIGN_TOP_MID, 0, 110);
    lv_obj_set_style_radius(name_ribbon, 5, 0);
    lv_obj_set_style_bg_color(name_ribbon, lv_color_hex(ROOT_RIBBON_BG), 0);
    lv_obj_set_style_bg_opa(name_ribbon, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(name_ribbon, 2, 0);
    lv_obj_set_style_border_color(name_ribbon, lv_color_hex(ROOT_RIBBON_BORDER), 0);

    draft_name_lbl = lv_label_create(name_ribbon);
    lv_label_set_text(draft_name_lbl, "Marquise de Cat");
    lv_obj_set_style_text_font(draft_name_lbl, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(draft_name_lbl, lv_color_hex(ROOT_RIBBON_TEXT), 0);
    lv_obj_center(draft_name_lbl);

    /* Militant (Crimson) / Insurgent (Navy) + Reach banner underneath */
    draft_align_bar = lv_obj_create(card);
    lv_obj_remove_style_all(draft_align_bar);
    lv_obj_set_size(draft_align_bar, 186, 22);
    lv_obj_align(draft_align_bar, LV_ALIGN_TOP_MID, 0, 141);
    lv_obj_set_style_radius(draft_align_bar, 4, 0);
    lv_obj_set_style_bg_color(draft_align_bar, lv_color_hex(ROOT_MILITANT_HEX), 0);
    lv_obj_set_style_bg_opa(draft_align_bar, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(draft_align_bar, 1, 0);
    lv_obj_set_style_border_color(draft_align_bar, lv_color_hex(0x2B1410), 0);

    draft_align_lbl = lv_label_create(draft_align_bar);
    lv_label_set_text(draft_align_lbl, "Militant  •  Reach 10");
    lv_obj_set_style_text_font(draft_align_lbl, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(draft_align_lbl, lv_color_hex(0xFFF6E5), 0);
    lv_obj_center(draft_align_lbl);

    /* Lock / Taken overlay inside card */
    draft_overlay = lv_obj_create(card);
    lv_obj_remove_style_all(draft_overlay);
    lv_obj_set_size(draft_overlay, 236, 174);
    lv_obj_center(draft_overlay);
    lv_obj_set_style_bg_color(draft_overlay, lv_color_hex(0x100E0A), 0);
    lv_obj_set_style_bg_opa(draft_overlay, LV_OPA_70, 0);
    lv_obj_add_flag(draft_overlay, LV_OBJ_FLAG_HIDDEN);

    draft_overlay_lbl = lv_label_create(draft_overlay);
    lv_label_set_text(draft_overlay_lbl, "LOCKED\nDraft Militant 1st");
    lv_obj_set_style_text_font(draft_overlay_lbl, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(draft_overlay_lbl, lv_color_hex(ROOT_GOLD), 0);
    lv_obj_set_style_text_align(draft_overlay_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(draft_overlay_lbl);

    /* Pool indicator strip (shows all N+1 revealed factions at once) */
    draft_dots_row = lv_obj_create(root_scr_adset_draft);
    lv_obj_remove_style_all(draft_dots_row);
    lv_obj_set_size(draft_dots_row, 240, 22);
    lv_obj_align(draft_dots_row, LV_ALIGN_TOP_MID, 0, 246);
    lv_obj_set_flex_flow(draft_dots_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(draft_dots_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(draft_dots_row, 8, 0);

    /* Primary Select + optional Re-deal */
    draft_pick_btn = make_pill_btn(root_scr_adset_draft, "SELECT FACTION", 164, 36,
                                   ROOT_MOSS_DARK, 0x134224, ROOT_MOSS,
                                   ROOT_TEXT, &lv_font_montserrat_14,
                                   cb_draft_select, NULL, &draft_pick_lbl);
    lv_obj_set_pos(draft_pick_btn, 78, 274);

    draft_redeal_btn = make_pill_btn(root_scr_adset_draft, LV_SYMBOL_REFRESH, 36, 36,
                                     ROOT_PANEL_TOP, ROOT_PANEL_BOT, ROOT_GOLD,
                                     ROOT_GOLD, &lv_font_montserrat_14,
                                     cb_draft_redeal, NULL, NULL);
    lv_obj_set_pos(draft_redeal_btn, 250, 274);

    lv_obj_t *back_btn = make_pill_btn(root_scr_adset_draft, LV_SYMBOL_LEFT " Seats", 96, 26,
                                       ROOT_PANEL_TOP, ROOT_PANEL_BOT, ROOT_BORDER_MUTED,
                                       ROOT_SUBTEXT, &lv_font_montserrat_12,
                                       cb_draft_back, NULL, NULL);
    lv_obj_align(back_btn, LV_ALIGN_BOTTOM_MID, 0, -14);
}

static void build_ready_screen(void)
{
    root_scr_ready = lv_obj_create(NULL);
    style_woodland_scr(root_scr_ready);

    lv_obj_t *hdr = lv_label_create(root_scr_ready);
    lv_label_set_text(hdr, "ALL FACTIONS READY");
    lv_obj_set_style_text_font(hdr, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(hdr, lv_color_hex(ROOT_GOLD), 0);
    lv_obj_align(hdr, LV_ALIGN_TOP_MID, 0, 20);

    ready_meta_lbl = lv_label_create(root_scr_ready);
    lv_label_set_text(ready_meta_lbl, "Autumn  •  Base Deck");
    lv_obj_set_style_text_font(ready_meta_lbl, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(ready_meta_lbl, lv_color_hex(ROOT_SUBTEXT), 0);
    lv_obj_align(ready_meta_lbl, LV_ALIGN_TOP_MID, 0, 42);

    ready_list = lv_obj_create(root_scr_ready);
    lv_obj_remove_style_all(ready_list);
    lv_obj_set_size(ready_list, 272, 180);
    lv_obj_set_pos(ready_list, 44, 62);
    lv_obj_set_flex_flow(ready_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(ready_list, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(ready_list, 5, 0);
    lv_obj_set_scroll_dir(ready_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(ready_list, LV_SCROLLBAR_MODE_OFF);

    lv_obj_t *start_btn = make_pill_btn(root_scr_ready, LV_SYMBOL_PLAY "  START GAME!", 204, 44,
                                        0x2B8C4E, 0x18552E, ROOT_GOLD,
                                        ROOT_TEXT, &lv_font_montserrat_16,
                                        cb_ready_start, NULL, NULL);
    lv_obj_align(start_btn, LV_ALIGN_BOTTOM_MID, 0, -56);

    lv_obj_t *redraft_btn = make_pill_btn(root_scr_ready, LV_SYMBOL_LEFT " Re-draft", 112, 26,
                                          ROOT_PANEL_TOP, ROOT_PANEL_BOT, ROOT_BORDER_MUTED,
                                          ROOT_SUBTEXT, &lv_font_montserrat_12,
                                          cb_ready_redraft, NULL, NULL);
    lv_obj_align(redraft_btn, LV_ALIGN_BOTTOM_MID, 0, -20);
}

static void build_play_screen(void)
{
    root_scr_play = lv_obj_create(NULL);
    lv_obj_set_size(root_scr_play, 360, 360);
    lv_obj_set_style_bg_color(root_scr_play, lv_color_hex(ROOT_PARCHMENT_HEX), 0);
    lv_obj_set_style_bg_opa(root_scr_play, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(root_scr_play, 0, 0);
    lv_obj_set_scrollbar_mode(root_scr_play, LV_SCROLLBAR_MODE_OFF);

    /* Large local faction illustration filling the center of the parchment display */
    play_bg_img = lv_img_create(root_scr_play);
    lv_obj_align(play_bg_img, LV_ALIGN_CENTER, 0, 10);
    lv_img_set_zoom(play_bg_img, 430); /* crisp upscale on seamless parchment */
    lv_img_set_antialias(play_bg_img, true);

    /* Faction-colored perimeter ring framing the 360x360 round bezel */
    play_ring = lv_obj_create(root_scr_play);
    lv_obj_remove_style_all(play_ring);
    lv_obj_set_size(play_ring, 360, 360);
    lv_obj_center(play_ring);
    lv_obj_set_style_radius(play_ring, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(play_ring, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(play_ring, 7, 0);
    lv_obj_set_style_border_color(play_ring, lv_color_hex(ROOT_GOLD), 0);
    lv_obj_clear_flag(play_ring, LV_OBJ_FLAG_CLICKABLE);

    /* Top HUD glass card: Timer + Active Player Name + Faction Name */
    play_top_hud = lv_obj_create(root_scr_play);
    lv_obj_remove_style_all(play_top_hud);
    lv_obj_set_size(play_top_hud, 196, 72);
    lv_obj_align(play_top_hud, LV_ALIGN_TOP_MID, 0, 22);
    lv_obj_set_style_radius(play_top_hud, 20, 0);
    lv_obj_set_style_bg_color(play_top_hud, lv_color_hex(0x131D16), 0);
    lv_obj_set_style_bg_opa(play_top_hud, LV_OPA_80, 0);
    lv_obj_set_style_border_width(play_top_hud, 2, 0);
    lv_obj_set_style_border_color(play_top_hud, lv_color_hex(ROOT_GOLD), 0);
    lv_obj_clear_flag(play_top_hud, LV_OBJ_FLAG_CLICKABLE);

    play_timer_lbl = lv_label_create(play_top_hud);
    lv_label_set_text(play_timer_lbl, "RD 1  •  00:00  (00:00)");
    lv_obj_set_style_text_font(play_timer_lbl, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(play_timer_lbl, lv_color_hex(ROOT_GOLD), 0);
    lv_obj_align(play_timer_lbl, LV_ALIGN_TOP_MID, 0, 6);

    play_player_lbl = lv_label_create(play_top_hud);
    lv_label_set_text(play_player_lbl, "ALEX (1st)");
    lv_obj_set_style_text_font(play_player_lbl, &lv_font_montserrat_22, 0);
    lv_obj_set_style_text_color(play_player_lbl, lv_color_hex(ROOT_TEXT), 0);
    lv_obj_align(play_player_lbl, LV_ALIGN_CENTER, 0, 3);

    play_faction_lbl = lv_label_create(play_top_hud);
    lv_label_set_text(play_faction_lbl, "Marquise de Cat");
    lv_obj_set_style_text_font(play_faction_lbl, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(play_faction_lbl, lv_color_hex(0xDFD5BE), 0);
    lv_obj_align(play_faction_lbl, LV_ALIGN_BOTTOM_MID, 0, -5);

    /* Bottom Pass Turn CTA */
    play_pass_btn = make_pill_btn(root_scr_play, LV_SYMBOL_NEXT "  PASS TURN", 196, 44,
                                  0x21763F, 0x134A26, ROOT_GOLD,
                                  ROOT_TEXT, &lv_font_montserrat_16,
                                  cb_play_pass_turn, NULL, NULL);
    lv_obj_align(play_pass_btn, LV_ALIGN_BOTTOM_MID, 0, -54);

    /* Compact Menu pill underneath Pass Turn */
    lv_obj_t *menu_btn = make_pill_btn(root_scr_play, LV_SYMBOL_BARS " Menu", 104, 28,
                                       0x131D16, 0x0C130E, ROOT_GOLD,
                                       ROOT_GOLD, &lv_font_montserrat_12,
                                       cb_play_open_menu, NULL, NULL);
    lv_obj_set_style_bg_opa(menu_btn, LV_OPA_80, 0);
    lv_obj_align(menu_btn, LV_ALIGN_BOTTOM_MID, 0, -18);

    lv_obj_add_event_cb(root_scr_play, play_screen_loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);
    lv_obj_add_event_cb(root_scr_play, play_screen_unloaded_cb, LV_EVENT_SCREEN_UNLOADED, NULL);
}

static void build_menu_screen(void)
{
    root_scr_menu = lv_obj_create(NULL);
    style_woodland_scr(root_scr_menu);

    lv_obj_t *hdr = lv_label_create(root_scr_menu);
    lv_label_set_text(hdr, "MATCH MENU");
    lv_obj_set_style_text_font(hdr, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(hdr, lv_color_hex(ROOT_GOLD), 0);
    lv_obj_align(hdr, LV_ALIGN_TOP_MID, 0, 24);

    menu_info_lbl = lv_label_create(root_scr_menu);
    lv_label_set_text(menu_info_lbl, "Autumn • Base Deck");
    lv_obj_set_style_text_font(menu_info_lbl, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(menu_info_lbl, lv_color_hex(ROOT_SUBTEXT), 0);
    lv_obj_align(menu_info_lbl, LV_ALIGN_TOP_MID, 0, 48);

    lv_obj_t *col = lv_obj_create(root_scr_menu);
    lv_obj_remove_style_all(col);
    lv_obj_set_size(col, 232, 200);
    lv_obj_align(col, LV_ALIGN_CENTER, 0, 4);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(col, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(col, 10, 0);

    make_pill_btn(col, LV_SYMBOL_OK " Declare Winner", 216, 44,
                  0x5C3D12, 0x3A2408, ROOT_GOLD,
                  ROOT_GOLD, &lv_font_montserrat_16,
                  cb_menu_winner, NULL, NULL);

    make_pill_btn(col, LV_SYMBOL_PAUSE " Pause Timer", 216, 40,
                  ROOT_PANEL_TOP, ROOT_PANEL_BOT, ROOT_MOSS,
                  ROOT_TEXT, &lv_font_montserrat_14,
                  cb_menu_pause_toggle, NULL, &menu_pause_lbl);

    make_pill_btn(col, LV_SYMBOL_CLOSE " End Match", 216, 40,
                  0x441B1A, 0x29100F, ROOT_DANGER_HEX,
                  0xFF9F9A, &lv_font_montserrat_14,
                  cb_menu_end_match, NULL, NULL);

    lv_obj_t *back_btn = make_pill_btn(root_scr_menu, LV_SYMBOL_LEFT " Back to Game", 138, 30,
                                       ROOT_PANEL_TOP, ROOT_PANEL_BOT, ROOT_BORDER_MUTED,
                                       ROOT_TEXT, &lv_font_montserrat_12,
                                       cb_menu_back, NULL, NULL);
    lv_obj_align(back_btn, LV_ALIGN_BOTTOM_MID, 0, -22);
}

static void build_winner_screen(void)
{
    root_scr_winner = lv_obj_create(NULL);
    style_woodland_scr(root_scr_winner);

    lv_obj_t *hdr = lv_label_create(root_scr_winner);
    lv_label_set_text(hdr, "WHO WON?");
    lv_obj_set_style_text_font(hdr, &lv_font_montserrat_22, 0);
    lv_obj_set_style_text_color(hdr, lv_color_hex(ROOT_GOLD), 0);
    lv_obj_align(hdr, LV_ALIGN_TOP_MID, 0, 22);

    lv_obj_t *sub = lv_label_create(root_scr_winner);
    lv_label_set_text(sub, "Tap winner to record player & turn-order win");
    lv_obj_set_style_text_font(sub, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(sub, lv_color_hex(ROOT_SUBTEXT), 0);
    lv_obj_align(sub, LV_ALIGN_TOP_MID, 0, 48);

    winner_list = lv_obj_create(root_scr_winner);
    lv_obj_remove_style_all(winner_list);
    lv_obj_set_size(winner_list, 272, 212);
    lv_obj_set_pos(winner_list, 44, 68);
    lv_obj_set_flex_flow(winner_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(winner_list, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(winner_list, 7, 0);
    lv_obj_set_scroll_dir(winner_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(winner_list, LV_SCROLLBAR_MODE_OFF);

    lv_obj_t *back_btn = make_pill_btn(root_scr_winner, LV_SYMBOL_LEFT " Back", 104, 28,
                                       ROOT_PANEL_TOP, ROOT_PANEL_BOT, ROOT_BORDER_MUTED,
                                       ROOT_SUBTEXT, &lv_font_montserrat_12,
                                       cb_winner_back, NULL, NULL);
    lv_obj_align(back_btn, LV_ALIGN_BOTTOM_MID, 0, -20);
}

static void build_stats_screen(void)
{
    root_scr_stats = lv_obj_create(NULL);
    style_woodland_scr(root_scr_stats);

    lv_obj_t *hdr = lv_label_create(root_scr_stats);
    lv_label_set_text(hdr, "ROOT STATS");
    lv_obj_set_style_text_font(hdr, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(hdr, lv_color_hex(ROOT_GOLD), 0);
    lv_obj_align(hdr, LV_ALIGN_TOP_MID, 0, 20);

    stats_banner = lv_label_create(root_scr_stats);
    lv_label_set_text(stats_banner, "");
    lv_obj_set_style_text_font(stats_banner, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(stats_banner, lv_color_hex(ROOT_MOSS), 0);
    lv_obj_align(stats_banner, LV_ALIGN_TOP_MID, 0, 40);

    stats_list = lv_obj_create(root_scr_stats);
    lv_obj_remove_style_all(stats_list);
    lv_obj_set_size(stats_list, 276, 232);
    lv_obj_set_pos(stats_list, 42, 58);
    lv_obj_set_flex_flow(stats_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(stats_list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(stats_list, 6, 0);
    lv_obj_set_style_pad_bottom(stats_list, 14, 0);
    lv_obj_set_scroll_dir(stats_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(stats_list, LV_SCROLLBAR_MODE_OFF);

    lv_obj_t *back_btn = make_pill_btn(root_scr_stats, LV_SYMBOL_LEFT " Back", 104, 28,
                                       ROOT_PANEL_TOP, ROOT_PANEL_BOT, ROOT_BORDER_MUTED,
                                       ROOT_SUBTEXT, &lv_font_montserrat_12,
                                       cb_stats_back, NULL, NULL);
    lv_obj_align(back_btn, LV_ALIGN_BOTTOM_MID, 0, -20);
}

void root_ui_ensure_built(void)
{
    if (root_ui_built) return;
    root_ui_built = true;

    build_hub_screen();
    build_players_screen();
    build_kb_screen();
    build_adset_map_screen();
    build_adset_deck_screen();
    build_adset_seats_screen();
    build_adset_draft_screen();
    build_ready_screen();
    build_play_screen();
    build_menu_screen();
    build_winner_screen();
    build_stats_screen();

    root_play_timer = lv_timer_create(root_play_timer_cb, 1000, NULL);
    lv_timer_pause(root_play_timer);
}

/* ---------- Screen Refresh & Openers ---------- */

static void refresh_hub(void)
{
    if (hub_resume_btn != NULL) {
        if (root_match.active) lv_obj_clear_flag(hub_resume_btn, LV_OBJ_FLAG_HIDDEN);
        else                   lv_obj_add_flag(hub_resume_btn, LV_OBJ_FLAG_HIDDEN);
    }
    if (hub_players_lbl != NULL) {
        char buf[32];
        snprintf(buf, sizeof(buf), "Saved Players (%u)", (unsigned)root_db.saved_count);
        lv_label_set_text(hub_players_lbl, buf);
    }
    if (hub_stats_lbl != NULL) {
        char buf[32];
        snprintf(buf, sizeof(buf), "Stats & Wins (%lu)", (unsigned long)root_db.total_matches);
        lv_label_set_text(hub_stats_lbl, buf);
    }
}

void root_ui_open_hub(void)
{
    root_ui_ensure_built();
    root_ui_pause_timers();
    refresh_hub();
    lv_scr_load(root_scr_hub);
}

static void refresh_players_list(void)
{
    if (players_list == NULL) return;
    lv_obj_clean(players_list);

    if (players_manage_mode) {
        lv_label_set_text(players_hdr_lbl, "SAVED PLAYERS");
        char sub[40];
        snprintf(sub, sizeof(sub), "%u / %u saved  •  Tap X to remove",
                 (unsigned)root_db.saved_count, (unsigned)ROOT_MAX_SAVED_PLAYERS);
        lv_label_set_text(players_sub_lbl, sub);
        lv_obj_add_flag(players_go_btn, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_label_set_text(players_hdr_lbl, "SELECT PLAYERS");
        char sub[40];
        snprintf(sub, sizeof(sub), "In match: %d / %d  (need 2-6)",
                 root_match.roster_count, ROOT_MAX_PLAYERS);
        lv_label_set_text(players_sub_lbl, sub);
        lv_obj_clear_flag(players_go_btn, LV_OBJ_FLAG_HIDDEN);
        bool ready = (root_match.roster_count >= ROOT_MIN_PLAYERS);
        lv_obj_set_style_bg_color(players_go_btn, lv_color_hex(ready ? ROOT_MOSS_DARK : 0x1A241E), 0);
        lv_obj_set_style_bg_grad_color(players_go_btn, lv_color_hex(ready ? 0x134224 : 0x111713), 0);
        lv_obj_set_style_border_color(players_go_btn, lv_color_hex(ready ? ROOT_MOSS : ROOT_BORDER_MUTED), 0);
        lv_obj_set_style_text_color(players_go_lbl, lv_color_hex(ready ? ROOT_TEXT : 0x6F7E73), 0);
    }

    if (root_db.saved_count == 0) {
        lv_obj_t *empty = lv_label_create(players_list);
        lv_label_set_text(empty, "No saved players yet.\nTap + New Player below!");
        lv_obj_set_style_text_font(empty, &lv_font_montserrat_14, 0);
        lv_obj_set_style_text_color(empty, lv_color_hex(ROOT_SUBTEXT), 0);
        lv_obj_set_style_text_align(empty, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_pad_top(empty, 44, 0);
        return;
    }

    for (int i = 0; i < root_db.saved_count; i++) {
        bool selected = (!players_manage_mode && root_roster_find(root_db.players[i].name) >= 0);

        lv_obj_t *row = lv_btn_create(players_list);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, 250, 38);
        lv_obj_set_style_radius(row, 12, 0);
        lv_obj_set_style_bg_color(row, lv_color_hex(selected ? 0x204B30 : ROOT_PANEL_TOP), 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(row, selected ? 2 : 1, 0);
        lv_obj_set_style_border_color(row, lv_color_hex(selected ? ROOT_MOSS : ROOT_BORDER_MUTED), 0);
        lv_obj_add_event_cb(row, cb_player_row_click, LV_EVENT_CLICKED, (void *)(intptr_t)i);

        lv_obj_t *nlbl = lv_label_create(row);
        lv_label_set_text(nlbl, root_db.players[i].name);
        lv_obj_set_style_text_font(nlbl, &lv_font_montserrat_14, 0);
        lv_obj_set_style_text_color(nlbl, lv_color_hex(selected ? ROOT_TEXT : 0xDCE5DE), 0);
        lv_obj_align(nlbl, LV_ALIGN_LEFT_MID, 14, 0);

        if (players_manage_mode) {
            char rec[24];
            snprintf(rec, sizeof(rec), "%uW / %uG",
                     (unsigned)root_db.players[i].wins, (unsigned)root_db.players[i].games);
            lv_obj_t *rlbl = lv_label_create(row);
            lv_label_set_text(rlbl, rec);
            lv_obj_set_style_text_font(rlbl, &lv_font_montserrat_12, 0);
            lv_obj_set_style_text_color(rlbl, lv_color_hex(ROOT_SUBTEXT), 0);
            lv_obj_align(rlbl, LV_ALIGN_RIGHT_MID, -44, 0);

            lv_obj_t *del = lv_btn_create(row);
            lv_obj_remove_style_all(del);
            lv_obj_set_size(del, 28, 28);
            lv_obj_align(del, LV_ALIGN_RIGHT_MID, -6, 0);
            lv_obj_set_style_radius(del, 14, 0);
            lv_obj_set_style_bg_color(del, lv_color_hex(0x4D1E1D), 0);
            lv_obj_set_style_bg_opa(del, LV_OPA_COVER, 0);
            lv_obj_add_event_cb(del, cb_player_delete_click, LV_EVENT_CLICKED, (void *)(intptr_t)i);
            lv_obj_t *xl = lv_label_create(del);
            lv_label_set_text(xl, LV_SYMBOL_CLOSE);
            lv_obj_set_style_text_font(xl, &lv_font_montserrat_12, 0);
            lv_obj_set_style_text_color(xl, lv_color_hex(0xFF9F9A), 0);
            lv_obj_center(xl);
        } else {
            lv_obj_t *badge = lv_label_create(row);
            if (selected) {
                lv_label_set_text(badge, LV_SYMBOL_OK " IN");
                lv_obj_set_style_text_color(badge, lv_color_hex(ROOT_MOSS), 0);
            } else {
                char rec[20];
                snprintf(rec, sizeof(rec), "%uW", (unsigned)root_db.players[i].wins);
                lv_label_set_text(badge, rec);
                lv_obj_set_style_text_color(badge, lv_color_hex(ROOT_SUBTEXT), 0);
            }
            lv_obj_set_style_text_font(badge, &lv_font_montserrat_12, 0);
            lv_obj_align(badge, LV_ALIGN_RIGHT_MID, -14, 0);
        }
    }
}

static void open_players_screen(bool manage_only)
{
    players_manage_mode = manage_only;
    refresh_players_list();
    lv_scr_load(root_scr_players);
}

static void refresh_adset_map(void)
{
    const root_map_info_t *m = &root_maps[root_match.map_idx];
    lv_label_set_text(map_name_lbl, m->name);
    lv_label_set_text(map_sub_lbl, m->subtitle);
    lv_obj_set_style_bg_color(map_card, lv_color_hex(m->bg_hex), 0);
    lv_obj_set_style_border_color(map_card, lv_color_hex(m->accent_hex), 0);
    lv_obj_set_style_text_color(map_sub_lbl, lv_color_hex(m->accent_hex), 0);
}

static void open_adset_map(void)
{
    refresh_adset_map();
    lv_scr_load(root_scr_adset_map);
}

static void refresh_adset_deck(void)
{
    const root_deck_info_t *d = &root_decks[root_match.deck_idx];
    const root_map_info_t  *m = &root_maps[root_match.map_idx];
    char mbuf[32];
    snprintf(mbuf, sizeof(mbuf), "MAP: %s", m->short_name);
    lv_label_set_text(deck_map_lbl, mbuf);
    lv_label_set_text(deck_name_lbl, d->name);
    lv_label_set_text(deck_sub_lbl, d->subtitle);
    lv_obj_set_style_border_color(deck_card, lv_color_hex(d->accent_hex), 0);
    lv_obj_set_style_text_color(deck_sub_lbl, lv_color_hex(d->accent_hex), 0);
}

static void open_adset_deck(void)
{
    refresh_adset_deck();
    lv_scr_load(root_scr_adset_deck);
}

static void refresh_adset_seats(void)
{
    lv_obj_clean(seats_list);
    int n = root_match.player_count;
    char hbuf[48];
    snprintf(hbuf, sizeof(hbuf), "Clockwise  •  %s drafts 1st", root_match.seat_names[n - 1]);
    lv_label_set_text(seats_hint_lbl, hbuf);

    for (int i = 0; i < n; i++) {
        bool is_first = (i == 0);
        bool is_last  = (i == n - 1);
        lv_obj_t *row = lv_obj_create(seats_list);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, 250, (n <= 4) ? 38 : 30);
        lv_obj_set_style_radius(row, 10, 0);
        lv_obj_set_style_bg_color(row, lv_color_hex(is_first ? 0x352B14 : ROOT_PANEL_TOP), 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(row, is_first ? 2 : 1, 0);
        lv_obj_set_style_border_color(row, lv_color_hex(is_first ? ROOT_GOLD : ROOT_BORDER_MUTED), 0);

        lv_obj_t *ord = lv_label_create(row);
        lv_label_set_text(ord, root_ordinal(i + 1));
        lv_obj_set_style_text_font(ord, &lv_font_montserrat_14, 0);
        lv_obj_set_style_text_color(ord, lv_color_hex(is_first ? ROOT_GOLD : ROOT_MOSS), 0);
        lv_obj_align(ord, LV_ALIGN_LEFT_MID, 12, 0);

        lv_obj_t *name = lv_label_create(row);
        lv_label_set_text(name, root_match.seat_names[i]);
        lv_obj_set_style_text_font(name, &lv_font_montserrat_14, 0);
        lv_obj_set_style_text_color(name, lv_color_hex(ROOT_TEXT), 0);
        lv_obj_align(name, LV_ALIGN_LEFT_MID, 54, 0);

        if (is_first || is_last) {
            lv_obj_t *tag = lv_label_create(row);
            lv_label_set_text(tag, is_first ? "STARTS" : "DRAFTS 1st");
            lv_obj_set_style_text_font(tag, &lv_font_montserrat_12, 0);
            lv_obj_set_style_text_color(tag, lv_color_hex(is_first ? ROOT_GOLD : 0x7DC4FF), 0);
            lv_obj_align(tag, LV_ALIGN_RIGHT_MID, -10, 0);
        }
    }
}

static void open_adset_seats(void)
{
    refresh_adset_seats();
    lv_scr_load(root_scr_adset_seats);
}

static void refresh_adset_draft(void)
{
    int picker = root_adset_current_picker_seat();
    if (picker < 0) {
        open_ready_screen();
        return;
    }

    int cidx = root_match.draft_cursor;
    if (cidx < 0 || cidx >= root_match.pool_count) cidx = 0;
    int fidx = root_match.pool_factions[cidx];
    const root_faction_info_t *f = &root_factions[fidx];

    int cur_reach    = root_adset_current_reach();
    int target_reach = root_adset_target_reach();
    bool is_last_card = (cidx == root_match.pool_count - 1);

    if (draft_hdr_lbl != NULL) {
        char hbuf[48];
        if (is_last_card && !root_match.militant_drafted && !f->is_militant) {
            snprintf(hbuf, sizeof(hbuf), "REACH %d/%d+  •  LAST CARD", cur_reach, target_reach);
        } else {
            snprintf(hbuf, sizeof(hbuf), "REACH %d/%d+  •  CARD %d/%d",
                     cur_reach, target_reach, cidx + 1, root_match.pool_count);
        }
        lv_label_set_text(draft_hdr_lbl, hbuf);
    }

    char pbuf[48];
    snprintf(pbuf, sizeof(pbuf), "PICK %d/%d: %s (%s)",
             root_match.draft_pick_step + 1,
             root_match.player_count,
             root_match.seat_names[picker],
             root_ordinal(picker + 1));
    lv_label_set_text(draft_picker_lbl, pbuf);

    load_draft_art(fidx);
    lv_label_set_text(draft_name_lbl, f->name);

    char abuf[32];
    snprintf(abuf, sizeof(abuf), "%s  •  Reach %d",
             f->is_militant ? "Militant" : "Insurgent",
             root_adset_pool_card_reach(cidx));
    lv_label_set_text(draft_align_lbl, abuf);
    lv_obj_set_style_bg_color(draft_align_bar,
                              lv_color_hex(f->is_militant ? ROOT_MILITANT_HEX : ROOT_INSURGENT_HEX), 0);

    /* A.8.2 Rule III (distinct Vagabond characters) & Rule IV (Knaves 4 Captains) */
    if (draft_extra_pill != NULL && draft_extra_lbl != NULL) {
        int vb_ch = root_adset_vagabond_char(fidx);
        if (root_faction_is_vagabond(fidx) && vb_ch >= 0 && vb_ch < ROOT_VB_CHAR_COUNT) {
            char ebuf[40];
            snprintf(ebuf, sizeof(ebuf), "Character: %s", root_vb_chars[vb_ch]);
            lv_label_set_text(draft_extra_lbl, ebuf);
            lv_obj_clear_flag(draft_extra_pill, LV_OBJ_FLAG_HIDDEN);
        } else if (fidx == ROOT_FACTION_KNAVES && root_match.knaves_captains[0] >= 0) {
            char ebuf[96];
            snprintf(ebuf, sizeof(ebuf), "Captains (pick 3): %s, %s, %s, %s",
                     root_vb_chars[root_match.knaves_captains[0]],
                     root_vb_chars[root_match.knaves_captains[1]],
                     root_vb_chars[root_match.knaves_captains[2]],
                     root_vb_chars[root_match.knaves_captains[3]]);
            lv_label_set_text(draft_extra_lbl, ebuf);
            lv_obj_clear_flag(draft_extra_pill, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(draft_extra_pill, LV_OBJ_FLAG_HIDDEN);
        }
    }

    int taken_by = root_match.pool_picked_by[cidx];
    root_lock_reason_t lock_reason = root_adset_lock_reason(cidx);
    bool locked   = (lock_reason != ROOT_LOCK_NONE);
    bool can_pick = (taken_by < 0 && !locked);

    if (taken_by >= 0) {
        char obuf[40];
        snprintf(obuf, sizeof(obuf), LV_SYMBOL_OK " PICKED BY\n%s", root_match.seat_names[taken_by]);
        lv_label_set_text(draft_overlay_lbl, obuf);
        lv_obj_set_style_text_color(draft_overlay_lbl, lv_color_hex(ROOT_MOSS), 0);
        lv_obj_clear_flag(draft_overlay, LV_OBJ_FLAG_HIDDEN);
    } else if (lock_reason == ROOT_LOCK_LAST_INSURGENT) {
        lv_label_set_text(draft_overlay_lbl, "LOCKED (LAST CARD)\nDraft a Militant 1st");
        lv_obj_set_style_text_color(draft_overlay_lbl, lv_color_hex(ROOT_GOLD), 0);
        lv_obj_clear_flag(draft_overlay, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(draft_overlay, LV_OBJ_FLAG_HIDDEN);
    }

    /* Update Select button state */
    if (can_pick) {
        lv_label_set_text(draft_pick_lbl, "SELECT FACTION");
        lv_obj_set_style_bg_color(draft_pick_btn, lv_color_hex(ROOT_MOSS_DARK), 0);
        lv_obj_set_style_bg_grad_color(draft_pick_btn, lv_color_hex(0x134224), 0);
        lv_obj_set_style_border_color(draft_pick_btn, lv_color_hex(ROOT_MOSS), 0);
        lv_obj_set_style_text_color(draft_pick_lbl, lv_color_hex(ROOT_TEXT), 0);
    } else {
        lv_label_set_text(draft_pick_lbl, (taken_by >= 0) ? "ALREADY PICKED" : "LOCKED");
        lv_obj_set_style_bg_color(draft_pick_btn, lv_color_hex(0x222A25), 0);
        lv_obj_set_style_bg_grad_color(draft_pick_btn, lv_color_hex(0x151B17), 0);
        lv_obj_set_style_border_color(draft_pick_btn, lv_color_hex(ROOT_BORDER_MUTED), 0);
        lv_obj_set_style_text_color(draft_pick_lbl, lv_color_hex(0x8A988E), 0);
    }

    /* Show Re-deal button only before first pick */
    if (root_match.draft_pick_step == 0) {
        lv_obj_clear_flag(draft_redeal_btn, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_pos(draft_pick_btn, 78, 274);
    } else {
        lv_obj_add_flag(draft_redeal_btn, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_pos(draft_pick_btn, 98, 274);
    }

    /* Rebuild clickable pool dot strip */
    lv_obj_clean(draft_dots_row);
    for (int i = 0; i < root_match.pool_count; i++) {
        int pf = root_match.pool_factions[i];
        bool p_mil = root_factions[pf].is_militant;
        bool p_taken = (root_match.pool_picked_by[i] >= 0);
        bool p_lock  = root_adset_is_pool_locked(i);
        bool is_cur  = (i == cidx);

        lv_obj_t *dot = lv_btn_create(draft_dots_row);
        lv_obj_remove_style_all(dot);
        lv_coord_t sz = is_cur ? 18 : 14;
        lv_obj_set_size(dot, sz, sz);
        lv_obj_set_ext_click_area(dot, 4);
        lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
        uint32_t fill = p_taken ? 0x2F4435 : (p_mil ? 0xA82424 : 0x1F5CA8);
        lv_obj_set_style_bg_color(dot, lv_color_hex(fill), 0);
        lv_obj_set_style_bg_opa(dot, p_lock ? LV_OPA_50 : LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(dot, is_cur ? 2 : 1, 0);
        lv_obj_set_style_border_color(dot, lv_color_hex(is_cur ? ROOT_GOLD : 0x8BA090), 0);
        lv_obj_add_event_cb(dot, cb_draft_dot_click, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }
}

static void open_adset_draft(void)
{
    refresh_adset_draft();
    lv_scr_load(root_scr_adset_draft);
}

static void refresh_ready_screen(void)
{
    char mbuf[64];
    snprintf(mbuf, sizeof(mbuf), "%s • %s • Reach %d/%d+",
             root_maps[root_match.map_idx].name,
             root_decks[root_match.deck_idx].short_name,
             root_adset_current_reach(),
             root_adset_target_reach());
    lv_label_set_text(ready_meta_lbl, mbuf);

    lv_obj_clean(ready_list);
    int n = root_match.player_count;
    bool knaves_drafted = false;
    int  vb_seen = 0;
    for (int i = 0; i < n; i++) {
        int fidx = root_match.seat_factions[i];
        const root_faction_info_t *f = (fidx >= 0 && fidx < ROOT_FACTION_COUNT)
                                       ? &root_factions[fidx] : &root_factions[0];
        if (fidx == ROOT_FACTION_KNAVES) knaves_drafted = true;

        lv_obj_t *row = lv_obj_create(ready_list);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, 258, (n <= 4) ? 34 : 28);
        lv_obj_set_style_radius(row, 10, 0);
        lv_obj_set_style_bg_color(row, lv_color_hex(ROOT_PANEL_TOP), 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(row, 1, 0);
        lv_obj_set_style_border_color(row, lv_color_hex(f->accent_hex), 0);

        lv_obj_t *left = lv_label_create(row);
        char lbuf[32];
        snprintf(lbuf, sizeof(lbuf), "%s  %s", root_ordinal(i + 1), root_match.seat_names[i]);
        lv_label_set_text(left, lbuf);
        lv_obj_set_style_text_font(left, &lv_font_montserrat_12, 0);
        lv_obj_set_style_text_color(left, lv_color_hex(ROOT_TEXT), 0);
        lv_obj_align(left, LV_ALIGN_LEFT_MID, 10, 0);

        lv_obj_t *right = lv_label_create(row);
        char rbuf[36];
        int vb_ch = root_adset_vagabond_char(fidx);
        if (root_faction_is_vagabond(fidx)) {
            vb_seen++;
            int vb_r = (vb_seen == 1) ? 5 : 2;
            if (vb_ch >= 0 && vb_ch < ROOT_VB_CHAR_COUNT) {
                snprintf(rbuf, sizeof(rbuf), "VB: %s (%d)", root_vb_chars[vb_ch], vb_r);
            } else {
                snprintf(rbuf, sizeof(rbuf), "Vagabond (%d)", vb_r);
            }
        } else {
            snprintf(rbuf, sizeof(rbuf), "%s (%u)", f->short_name, (unsigned)f->reach);
        }
        lv_label_set_text(right, rbuf);
        lv_obj_set_style_text_font(right, &lv_font_montserrat_12, 0);
        lv_obj_set_style_text_color(right, lv_color_hex(f->accent_hex), 0);
        lv_obj_align(right, LV_ALIGN_RIGHT_MID, -10, 0);
    }

    if (knaves_drafted && root_match.knaves_captains[0] >= 0) {
        lv_obj_t *cap = lv_label_create(ready_list);
        char cbuf[96];
        snprintf(cbuf, sizeof(cbuf), "Knaves Captains (pick 3): %s, %s, %s, %s",
                 root_vb_chars[root_match.knaves_captains[0]],
                 root_vb_chars[root_match.knaves_captains[1]],
                 root_vb_chars[root_match.knaves_captains[2]],
                 root_vb_chars[root_match.knaves_captains[3]]);
        lv_label_set_text(cap, cbuf);
        lv_obj_set_style_text_font(cap, &lv_font_montserrat_12, 0);
        lv_obj_set_style_text_color(cap, lv_color_hex(ROOT_GOLD), 0);
        lv_obj_set_style_text_align(cap, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_width(cap, 254);
        lv_label_set_long_mode(cap, LV_LABEL_LONG_WRAP);
    }
}

static void open_ready_screen(void)
{
    refresh_ready_screen();
    lv_scr_load(root_scr_ready);
}

static void refresh_play_screen(bool reload_art)
{
    int seat = root_match.active_seat;
    if (seat < 0 || seat >= root_match.player_count) seat = 0;
    int fidx = root_match.seat_factions[seat];
    if (fidx < 0 || fidx >= ROOT_FACTION_COUNT) fidx = 0;
    const root_faction_info_t *f = &root_factions[fidx];
    bool overtime = root_match_is_turn_overtime();

    if (reload_art) {
        load_play_art(fidx);
    }

    /* 3-minute overtime alert: bold red screen ring + all-13 red device LEDs */
    if (overtime) {
        uint32_t ring_red = ((root_match.turn_elapsed_sec & 1U) == 0U) ? 0xFF241A : 0xD41410;
        lv_obj_set_style_border_width(play_ring, 11, 0);
        lv_obj_set_style_border_color(play_ring, lv_color_hex(ring_red), 0);
        if (play_top_hud != NULL) {
            lv_obj_set_style_border_color(play_top_hud, lv_color_hex(0xFF3B30), 0);
        }
        lv_obj_set_style_text_color(play_timer_lbl, lv_color_hex(0xFF453A), 0);
        knobby_leds_set_all_rgb(0xFF, 0x1A, 0x14);
    } else {
        lv_obj_set_style_border_width(play_ring, 7, 0);
        lv_obj_set_style_border_color(play_ring, lv_color_hex(f->accent_hex), 0);
        if (play_top_hud != NULL) {
            lv_obj_set_style_border_color(play_top_hud, lv_color_hex(ROOT_GOLD), 0);
        }
        lv_obj_set_style_text_color(play_timer_lbl, lv_color_hex(ROOT_GOLD), 0);
        knobby_leds_update_match(seat, -1, root_match.player_count, false, false, false, true);
    }

    char t_match[16], t_turn[16], tbuf[48];
    format_mmss(root_match.match_elapsed_sec, t_match, sizeof(t_match));
    format_mmss(root_match.turn_elapsed_sec,  t_turn,  sizeof(t_turn));
    if (root_match.paused) {
        snprintf(tbuf, sizeof(tbuf), "RD %d  •  %s  PAUSED", root_match.round_number, t_match);
    } else if (overtime) {
        snprintf(tbuf, sizeof(tbuf), "OVERTIME %s  •  %s", t_turn, t_match);
    } else {
        snprintf(tbuf, sizeof(tbuf), "RD %d  •  %s  (%s)", root_match.round_number, t_match, t_turn);
    }
    lv_label_set_text(play_timer_lbl, tbuf);

    char pbuf[32];
    snprintf(pbuf, sizeof(pbuf), "%s (%s)", root_match.seat_names[seat], root_ordinal(seat + 1));
    lv_label_set_text(play_player_lbl, pbuf);

    int vb_ch = root_adset_vagabond_char(fidx);
    if (root_faction_is_vagabond(fidx) && vb_ch >= 0 && vb_ch < ROOT_VB_CHAR_COUNT) {
        char fbuf[40];
        snprintf(fbuf, sizeof(fbuf), "Vagabond (%s)", root_vb_chars[vb_ch]);
        lv_label_set_text(play_faction_lbl, fbuf);
    } else {
        lv_label_set_text(play_faction_lbl, f->name);
    }
}

static void open_play_screen(void)
{
    refresh_play_screen(true);
    lv_scr_load(root_scr_play);
    sync_play_timer_state();
}

static void open_menu_screen(void)
{
    root_ui_pause_timers();
    char ibuf[64];
    snprintf(ibuf, sizeof(ibuf), "%s  •  %s  •  Rd %d",
             root_maps[root_match.map_idx].name,
             root_decks[root_match.deck_idx].short_name,
             root_match.round_number);
    lv_label_set_text(menu_info_lbl, ibuf);
    lv_label_set_text(menu_pause_lbl, root_match.paused
                      ? (LV_SYMBOL_PLAY " Resume Timer")
                      : (LV_SYMBOL_PAUSE " Pause Timer"));
    lv_scr_load(root_scr_menu);
}

static void open_winner_screen(void)
{
    lv_obj_clean(winner_list);
    int n = root_match.player_count;
    for (int i = 0; i < n; i++) {
        int fidx = root_match.seat_factions[i];
        const root_faction_info_t *f = (fidx >= 0 && fidx < ROOT_FACTION_COUNT)
                                       ? &root_factions[fidx] : &root_factions[0];

        lv_obj_t *btn = lv_btn_create(winner_list);
        lv_obj_remove_style_all(btn);
        lv_obj_set_size(btn, 256, (n <= 4) ? 42 : 32);
        lv_obj_set_style_radius(btn, 12, 0);
        lv_obj_set_style_bg_color(btn, lv_color_hex(ROOT_PANEL_TOP), 0);
        lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(btn, 2, 0);
        lv_obj_set_style_border_color(btn, lv_color_hex(f->accent_hex), 0);
        lv_obj_add_event_cb(btn, cb_winner_pick, LV_EVENT_CLICKED, (void *)(intptr_t)i);

        lv_obj_t *left = lv_label_create(btn);
        char lbuf[32];
        snprintf(lbuf, sizeof(lbuf), "%s  %s", root_ordinal(i + 1), root_match.seat_names[i]);
        lv_label_set_text(left, lbuf);
        lv_obj_set_style_text_font(left, &lv_font_montserrat_14, 0);
        lv_obj_set_style_text_color(left, lv_color_hex(ROOT_TEXT), 0);
        lv_obj_align(left, LV_ALIGN_LEFT_MID, 12, 0);

        lv_obj_t *right = lv_label_create(btn);
        lv_label_set_text(right, f->short_name);
        lv_obj_set_style_text_font(right, &lv_font_montserrat_12, 0);
        lv_obj_set_style_text_color(right, lv_color_hex(f->accent_hex), 0);
        lv_obj_align(right, LV_ALIGN_RIGHT_MID, -12, 0);
    }
    lv_scr_load(root_scr_winner);
}

static void add_stats_section_hdr(const char *title)
{
    lv_obj_t *lbl = lv_label_create(stats_list);
    lv_label_set_text(lbl, title);
    lv_obj_set_style_text_font(lbl, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(lbl, lv_color_hex(ROOT_GOLD), 0);
    lv_obj_set_style_pad_top(lbl, 6, 0);
}

static void add_stats_row(const char *left, const char *right, uint32_t right_hex)
{
    lv_obj_t *row = lv_obj_create(stats_list);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, 256, 28);
    lv_obj_set_style_radius(row, 8, 0);
    lv_obj_set_style_bg_color(row, lv_color_hex(ROOT_PANEL_TOP), 0);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(row, 1, 0);
    lv_obj_set_style_border_color(row, lv_color_hex(ROOT_BORDER_MUTED), 0);

    lv_obj_t *ll = lv_label_create(row);
    lv_label_set_text(ll, left);
    lv_obj_set_style_text_font(ll, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(ll, lv_color_hex(ROOT_TEXT), 0);
    lv_obj_align(ll, LV_ALIGN_LEFT_MID, 10, 0);

    lv_obj_t *rl = lv_label_create(row);
    lv_label_set_text(rl, right);
    lv_obj_set_style_text_font(rl, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(rl, lv_color_hex(right_hex), 0);
    lv_obj_align(rl, LV_ALIGN_RIGHT_MID, -10, 0);
}

static void open_stats_screen(const char *banner_text)
{
    if (banner_text && banner_text[0]) {
        snprintf(stats_banner_msg, sizeof(stats_banner_msg), "%s", banner_text);
    } else {
        snprintf(stats_banner_msg, sizeof(stats_banner_msg), "Total Matches: %lu  •  Turn dial to scroll",
                 (unsigned long)root_db.total_matches);
    }
    lv_label_set_text(stats_banner, stats_banner_msg);

    lv_obj_clean(stats_list);

    /* 1. Win Rate by Turn Order */
    add_stats_section_hdr("WINS BY TURN ORDER");
    for (int s = 0; s < ROOT_MAX_PLAYERS; s++) {
        uint16_t g = root_db.turn_order_games[s];
        uint16_t w = root_db.turn_order_wins[s];
        if (s >= 4 && g == 0) continue;
        char lbuf[24], rbuf[32];
        snprintf(lbuf, sizeof(lbuf), "%s Turn", root_ordinal(s + 1));
        if (g > 0) {
            unsigned pct = (unsigned)((w * 100U + g / 2U) / g);
            snprintf(rbuf, sizeof(rbuf), "%uW / %uG (%u%%)", (unsigned)w, (unsigned)g, pct);
        } else {
            snprintf(rbuf, sizeof(rbuf), "0W / 0G");
        }
        add_stats_row(lbuf, rbuf, (w > 0) ? ROOT_MOSS : ROOT_SUBTEXT);
    }

    /* 2. Player Win Leaderboard */
    add_stats_section_hdr("PLAYER WINS");
    if (root_db.saved_count == 0) {
        add_stats_row("No players recorded", "-", ROOT_SUBTEXT);
    } else {
        int order[ROOT_MAX_SAVED_PLAYERS];
        int cnt = root_db.saved_count;
        for (int i = 0; i < cnt; i++) order[i] = i;
        for (int i = 0; i < cnt - 1; i++) {
            for (int j = i + 1; j < cnt; j++) {
                const root_saved_player_t *a = &root_db.players[order[i]];
                const root_saved_player_t *b = &root_db.players[order[j]];
                if (b->wins > a->wins || (b->wins == a->wins && b->games > a->games)) {
                    int tmp = order[i]; order[i] = order[j]; order[j] = tmp;
                }
            }
        }
        for (int i = 0; i < cnt; i++) {
            const root_saved_player_t *p = &root_db.players[order[i]];
            char rbuf[32];
            if (p->games > 0) {
                unsigned pct = (unsigned)((p->wins * 100U + p->games / 2U) / p->games);
                snprintf(rbuf, sizeof(rbuf), "%uW / %uG (%u%%)", (unsigned)p->wins, (unsigned)p->games, pct);
            } else {
                snprintf(rbuf, sizeof(rbuf), "0W / 0G");
            }
            add_stats_row(p->name, rbuf, (p->wins > 0) ? ROOT_GOLD : ROOT_SUBTEXT);
        }
    }

    /* 3. Recent Matches */
    if (root_db.history_count > 0) {
        add_stats_section_hdr("RECENT MATCHES");
        for (int i = 0; i < root_db.history_count; i++) {
            const root_match_record_t *rec = &root_db.history[i];
            int wf = (rec->winner_faction < ROOT_FACTION_COUNT) ? rec->winner_faction : 0;
            int mi = (rec->map_idx < ROOT_MAP_COUNT) ? rec->map_idx : 0;
            char lbuf[40], rbuf[32];
            snprintf(lbuf, sizeof(lbuf), "%s (%s)",
                     rec->names[rec->winner_seat],
                     root_ordinal(rec->winner_seat + 1));
            snprintf(rbuf, sizeof(rbuf), "%s • %s",
                     root_factions[wf].short_name,
                     root_maps[mi].name);
            add_stats_row(lbuf, rbuf, root_factions[wf].accent_hex);
        }
    }

    lv_obj_scroll_to_y(stats_list, 0, LV_ANIM_OFF);
    lv_scr_load(root_scr_stats);
}

/* ---------- Mod Interface Hooks ---------- */

void root_ui_on_gameplay_wake(void)
{
    if (lv_scr_act() == root_scr_play && root_match.active) {
        refresh_play_screen(false);
    }
}

bool root_ui_owns_screen(lv_obj_t *scr)
{
    if (scr == NULL) return false;
    return scr == root_scr_hub ||
           scr == root_scr_players ||
           scr == root_scr_kb ||
           scr == root_scr_adset_map ||
           scr == root_scr_adset_deck ||
           scr == root_scr_adset_seats ||
           scr == root_scr_adset_draft ||
           scr == root_scr_ready ||
           scr == root_scr_play ||
           scr == root_scr_menu ||
           scr == root_scr_winner ||
           scr == root_scr_stats;
}

bool root_ui_is_gameplay_screen(lv_obj_t *scr)
{
    return (scr != NULL && scr == root_scr_play);
}

bool root_ui_on_knob(lv_obj_t *scr, knob_event_t k, int dir, int step)
{
    (void)k;
    (void)step;
    if (dir == 0) return true;

    if (scr == root_scr_adset_map) {
        root_adset_step_map(dir);
        knobby_haptics_play(HAPTIC_TICK);
        knobby_audio_play(SFX_MENU_NAV);
        refresh_adset_map();
        return true;
    }
    if (scr == root_scr_adset_deck) {
        root_adset_step_deck(dir);
        knobby_haptics_play(HAPTIC_TICK);
        knobby_audio_play(SFX_MENU_NAV);
        refresh_adset_deck();
        return true;
    }
    if (scr == root_scr_adset_draft) {
        root_adset_step_cursor(dir);
        knobby_haptics_play(HAPTIC_TICK);
        knobby_audio_play(SFX_MENU_NAV);
        refresh_adset_draft();
        return true;
    }
    if (scr == root_scr_players) {
        scroll_list_by_knob(players_list, dir);
        knobby_audio_play(SFX_MENU_NAV);
        return true;
    }
    if (scr == root_scr_adset_seats) {
        scroll_list_by_knob(seats_list, dir);
        knobby_audio_play(SFX_MENU_NAV);
        return true;
    }
    if (scr == root_scr_ready) {
        scroll_list_by_knob(ready_list, dir);
        knobby_audio_play(SFX_MENU_NAV);
        return true;
    }
    if (scr == root_scr_winner) {
        scroll_list_by_knob(winner_list, dir);
        knobby_audio_play(SFX_MENU_NAV);
        return true;
    }
    if (scr == root_scr_stats) {
        scroll_list_by_knob(stats_list, dir);
        knobby_audio_play(SFX_MENU_NAV);
        return true;
    }
    return false;
}

bool root_ui_on_back(lv_obj_t *scr)
{
    if (scr == root_scr_hub) {
        root_ui_pause_timers();
        knobby_leds_off();
        open_welcome_game_screen();
        return true;
    }
    if (scr == root_scr_players || scr == root_scr_stats) {
        root_ui_open_hub();
        return true;
    }
    if (scr == root_scr_kb) {
        open_players_screen(players_manage_mode);
        return true;
    }
    if (scr == root_scr_adset_map) {
        open_players_screen(false);
        return true;
    }
    if (scr == root_scr_adset_deck) {
        open_adset_map();
        return true;
    }
    if (scr == root_scr_adset_seats) {
        open_adset_deck();
        return true;
    }
    if (scr == root_scr_adset_draft) {
        open_adset_seats();
        return true;
    }
    if (scr == root_scr_ready) {
        open_adset_draft();
        return true;
    }
    if (scr == root_scr_menu) {
        open_play_screen();
        return true;
    }
    if (scr == root_scr_winner) {
        open_menu_screen();
        return true;
    }
    return false;
}

bool root_ui_on_swipe(lv_obj_t *scr, knob_swipe_direction_t dir)
{
    if (scr == root_scr_play) {
        open_menu_screen();
        return true;
    }
    if (scr == root_scr_adset_draft) {
        if (dir == KNOB_SWIPE_LEFT) {
            root_adset_step_cursor(+1);
            knobby_haptics_play(HAPTIC_TICK);
            refresh_adset_draft();
            return true;
        }
        if (dir == KNOB_SWIPE_RIGHT) {
            root_adset_step_cursor(-1);
            knobby_haptics_play(HAPTIC_TICK);
            refresh_adset_draft();
            return true;
        }
        if (dir == KNOB_SWIPE_DOWN) {
            return root_ui_on_back(scr);
        }
        return false;
    }
    if (dir == KNOB_SWIPE_LEFT || dir == KNOB_SWIPE_DOWN) {
        return root_ui_on_back(scr);
    }
    return false;
}

#ifdef SIMULATOR
void root_ui_sim_open(int demo_screen)
{
    root_ui_ensure_built();
    root_roster_clear();
    root_roster_add("Alex");
    root_roster_add("Sara");
    root_roster_add("Omar");
    root_roster_add("Maya");

    if (demo_screen == 0) {
        root_ui_open_hub();
        return;
    }
    if (demo_screen == 1) {
        open_players_screen(false);
        return;
    }
    root_adset_begin();
    if (demo_screen == 2) { open_adset_map(); return; }
    if (demo_screen == 3) { open_adset_deck(); return; }
    if (demo_screen == 4) { open_adset_seats(); return; }
    if (demo_screen == 5) {
        /* Available Militant faction in ADSET Draft */
        open_adset_draft();
        return;
    }
    if (demo_screen == 6) {
        /* Re-deal until last card is a locked Insurgent (A.8.2 Rule II) */
        for (int tries = 0; tries < 40; tries++) {
            int last = root_match.pool_count - 1;
            if (root_adset_lock_reason(last) == ROOT_LOCK_LAST_INSURGENT) {
                root_match.draft_cursor = last;
                break;
            }
            root_adset_deal_factions();
        }
        open_adset_draft();
        return;
    }
    if (demo_screen == 11) {
        /* Showcase A.8.2 Rule IV (Knaves of the Deepwood + 4 Captain cards) */
        for (int tries = 0; tries < 80; tries++) {
            int found = -1;
            for (int i = 0; i < root_match.pool_count; i++) {
                if (root_match.pool_factions[i] == ROOT_FACTION_KNAVES && root_adset_can_pick(i)) {
                    found = i;
                    break;
                }
            }
            if (found >= 0) {
                root_match.draft_cursor = found;
                break;
            }
            root_adset_deal_factions();
        }
        open_adset_draft();
        return;
    }
    if (demo_screen == 12) {
        /* Showcase character-specific Vagabond portrait on ADSET draft card (Scoundrel) */
        root_match.pool_factions[0] = ROOT_FACTION_VAGABOND;
        root_match.vagabond_char_idx = 5; /* Scoundrel */
        root_match.draft_cursor = 0;
        open_adset_draft();
        return;
    }
    /* Complete draft cleanly for Ready / Play / Overtime / Stats previews */
    while (!root_adset_draft_complete()) {
        for (int i = 0; i < root_match.pool_count; i++) {
            if (root_adset_can_pick(i)) {
                root_adset_pick_faction(i);
                break;
            }
        }
    }
    if (demo_screen == 7) { open_ready_screen(); return; }
    root_match_start();
    if (demo_screen == 13) {
        root_match.seat_factions[0]  = ROOT_FACTION_VAGABOND;
        root_match.vagabond_char_idx = 8; /* Harrier */
    }
    root_match.match_elapsed_sec = 765;
    root_match.turn_elapsed_sec  = (demo_screen == 10) ? 195U : 42U;
    if (demo_screen == 8 || demo_screen == 10 || demo_screen == 13) { open_play_screen(); return; }
    char sbanner[48];
    snprintf(sbanner, sizeof(sbanner), LV_SYMBOL_OK " %s (3rd) Won!", root_match.seat_names[2]);
    root_db_record_match(2);
    root_match_end();
    open_stats_screen(sbanner);
}
#endif

