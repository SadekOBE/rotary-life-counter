#include "profiles.h"
#include "../../core/ff6_theme.h"
#include "game.h"
#include "../../core/settings.h"
#include "../../core/net_sync.h"
#include "timer.h"
#include "game_mode.h"
#include "../../core/storage.h"
#include "ui_1p.h"
#include "ui_mp.h"
#include "ui_player_menu.h"
#include "../../core/knobby_kb.h"
#include "../../core/welcome.h"
#include "../../../knobby_ota.h"
#include "../../../knobby_web_bridge.h"
#include "extra/libs/qrcode/qrcodegen.h"
#include "esp_random.h"
#include <stdlib.h>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#elif !defined(SIMULATOR)
#include "nvs_flash.h"
#include "nvs.h"
#include "../../../knobby_scryfall.h"
#include <esp_heap_caps.h>
#endif

// ---------- iOS System Dark Mode Palette ----------
#define IOS_BG          FF6_BG_TOP
#define IOS_CARD        FF6_WIN_TOP
#define IOS_CARD_ELEV   FF6_WIN_ELEV_TOP
#define IOS_BORDER      FF6_BORDER_SILVER
#define IOS_PRESSED     FF6_WIN_PRESS_TOP
#define IOS_GREEN       FF6_GREEN
#define IOS_BLUE        FF6_CYAN
#define IOS_PURPLE      0xB678FF
#define IOS_ORANGE      0xFFAA33
#define IOS_RED         FF6_RED
#define IOS_GOLD        FF6_GOLD
#define IOS_SUBTEXT     FF6_SUBTEXT
#define IOS_HINT        FF6_HINT

// ---------- screens ----------
lv_obj_t *screen_profiles_menu = NULL;
lv_obj_t *screen_profile_decks = NULL;
lv_obj_t *screen_commander_picker = NULL;
lv_obj_t *screen_commander_custom = NULL;
lv_obj_t *screen_stats = NULL;
lv_obj_t *screen_stats_overall = NULL;
lv_obj_t *screen_stats_winner = NULL;
lv_obj_t *screen_match_detail = NULL;
lv_obj_t *screen_match_setup = NULL;
lv_obj_t *screen_table_setup = NULL;
lv_obj_t *screen_phone_join = NULL;
lv_obj_t *screen_seat_editor = NULL;
lv_obj_t *screen_wifi_setup = NULL;
bool match_setup_pending = true;
static bool host_setup_pending = false;
static lv_obj_t *lbl_setup_players_cta = NULL;

void profiles_set_host_setup_pending(bool pending)
{
    host_setup_pending = pending;
}

// ---------- active seat commander & Scryfall art state ----------
char player_commanders[MAX_DISPLAY_PLAYERS][COMMANDER_NAME_LEN] = {{0}};
char player_commander_art_urls[MAX_DISPLAY_PLAYERS][SCRYFALL_URL_LEN] = {{0}};
uint8_t player_commander_color[MAX_DISPLAY_PLAYERS] = {0};
bool player_has_commander_bg[MAX_DISPLAY_PLAYERS] = {false};
static bool player_cmdr_borrowed[MAX_DISPLAY_PLAYERS] = {false};
lv_img_dsc_t player_art_img_dsc[MAX_DISPLAY_PLAYERS];
bool player_art_img_ready[MAX_DISPLAY_PLAYERS] = {false};
uint32_t player_art_gen[MAX_DISPLAY_PLAYERS] = {0};

#define ARTCROP_W 180
#define ARTCROP_H 132
static uint8_t *player_art_buf[MAX_DISPLAY_PLAYERS] = {NULL};

// ---------- Scryfall multi-result search cache ----------
typedef struct {
    char name[COMMANDER_NAME_LEN];
    char identity[8];
    char art_crop_url[SCRYFALL_URL_LEN];
    uint8_t color_index;
} scryfall_result_t;

static scryfall_result_t sf_results[MAX_SCRYFALL_RESULTS];
static int sf_result_count = 0;

// ---------- persisted storage struct ----------
typedef struct {
    bool in_use;
    char name[16];
    char commander[COMMANDER_NAME_LEN];
    char art_crop_url[SCRYFALL_URL_LEN];
    uint8_t color_index;
    uint8_t commander_count;
    saved_commander_t commanders[5];
    uint16_t games_played;
    uint16_t wins;
} saved_profile_v8_t;

typedef struct {
    uint32_t magic;
    uint8_t defaults_v3_applied;
    char wifi_ssid[33];
    char wifi_pass[65];
    saved_profile_v8_t profiles[MAX_SAVED_PROFILES];
    uint16_t match_count;
    uint16_t total_matches_played;
    match_record_t matches[20];
} profiles_db_v6_t;

typedef struct {
    uint32_t magic;
    uint8_t defaults_v3_applied;
    char wifi_ssid[33];
    char wifi_pass[65];
    saved_profile_v8_t profiles[MAX_SAVED_PROFILES];
    uint16_t match_count;
    uint16_t total_matches_played;
    match_record_t matches[MAX_MATCH_HISTORY];
    uint8_t synced_player_count;
    uint8_t synced_cmdr_count;
    synced_tally_t synced_players[MAX_SYNCED_TALLIES];
    synced_tally_t synced_cmdrs[MAX_SYNCED_TALLIES];
} profiles_db_v7_t;

typedef struct {
    uint32_t magic;
    uint8_t defaults_v3_applied;
    char wifi_ssid[33];
    char wifi_pass[65];
    saved_profile_v8_t profiles[MAX_SAVED_PROFILES];
    uint16_t match_count;
    uint16_t total_matches_played;
    match_record_t matches[MAX_MATCH_HISTORY];
    uint8_t synced_player_count;
    uint8_t synced_cmdr_count;
    synced_tally_t synced_players[MAX_SYNCED_TALLIES];
    synced_tally_t synced_cmdrs[MAX_SYNCED_TALLIES];
    uint8_t match_place_turn_order[MAX_MATCH_HISTORY][4];
} profiles_db_v8_t;

typedef struct {
    uint32_t magic;
    uint8_t defaults_v3_applied;
    char wifi_ssid[33];
    char wifi_pass[65];
    saved_profile_t profiles[MAX_SAVED_PROFILES];
    uint16_t match_count;
    uint16_t total_matches_played;
    match_record_t matches[MAX_MATCH_HISTORY];
    uint8_t synced_player_count;
    uint8_t synced_cmdr_count;
    synced_tally_t synced_players[MAX_SYNCED_TALLIES];
    synced_tally_t synced_cmdrs[MAX_SYNCED_TALLIES];
    uint8_t match_place_turn_order[MAX_MATCH_HISTORY][4];
} profiles_db_v9_t;

typedef struct {
    uint32_t magic;
    uint8_t defaults_v3_applied;
    char wifi_ssid[33];
    char wifi_pass[65];
    saved_profile_t profiles[MAX_SAVED_PROFILES];
    uint16_t match_count;
    uint16_t total_matches_played;
    match_record_t matches[MAX_MATCH_HISTORY];
    uint8_t synced_player_count;
    uint8_t synced_cmdr_count;
    synced_tally_t synced_players[MAX_SYNCED_TALLIES];
    synced_tally_t synced_cmdrs[MAX_SYNCED_TALLIES];
    uint8_t match_place_turn_order[MAX_MATCH_HISTORY][4];
    char match_ids[MAX_MATCH_HISTORY][MATCH_ID_LEN];
} profiles_db_t;

#define PROFILES_DB_MAGIC_V6 0x4B4E4236u /* "KNB6" */
#define PROFILES_DB_MAGIC_V7 0x4B4E4237u /* "KNB7" */
#define PROFILES_DB_MAGIC_V8 0x4B4E4238u /* "KNB8" */
#define PROFILES_DB_MAGIC_V9 0x4B4E4239u /* "KNB9" */
#define PROFILES_DB_MAGIC    0x4B4E4241u /* "KNBA" */
static profiles_db_t *db_ptr = NULL;
#define db (*db_ptr)

static void profiles_ensure_db_alloc(void)
{
    if (db_ptr != NULL) return;
#if !defined(SIMULATOR) && !defined(__EMSCRIPTEN__)
    db_ptr = (profiles_db_t *)heap_caps_calloc(1, sizeof(profiles_db_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (db_ptr == NULL) {
        db_ptr = (profiles_db_t *)calloc(1, sizeof(profiles_db_t));
    }
#else
    db_ptr = (profiles_db_t *)calloc(1, sizeof(profiles_db_t));
#endif
}

static void migrate_profiles_from_v8(const saved_profile_v8_t *src)
{
    for (int i = 0; i < MAX_SAVED_PROFILES; i++) {
        memset(&db.profiles[i], 0, sizeof(db.profiles[i]));
        db.profiles[i].in_use = src[i].in_use;
        memcpy(db.profiles[i].name, src[i].name, sizeof(db.profiles[i].name));
        memcpy(db.profiles[i].commander, src[i].commander, sizeof(db.profiles[i].commander));
        memcpy(db.profiles[i].art_crop_url, src[i].art_crop_url, sizeof(db.profiles[i].art_crop_url));
        db.profiles[i].color_index = src[i].color_index;
        db.profiles[i].commander_count = (src[i].commander_count <= 5) ? src[i].commander_count : 5;
        memcpy(db.profiles[i].commanders, src[i].commanders, sizeof(src[i].commanders));
        db.profiles[i].games_played = src[i].games_played;
        db.profiles[i].wins = src[i].wins;
    }
}

// ---------- match timing state ----------
static uint32_t match_start_tick = 0;
static bool match_timer_frozen = false;
static uint32_t match_frozen_sec = 0;
static bool match_recorded_this_game = false;
static bool profiles_opened_from_setup = false;
static bool stats_opened_from_home = false;
static bool sheets_sync_in_flight = false;
static boot_sync_stage_t boot_sync_stage = BOOT_SYNC_NONE;
static bool boot_sync_launched = false;
static uint32_t boot_sync_stage_tick = 0;
#if defined(SIMULATOR) || defined(__EMSCRIPTEN__)
static boot_sync_stage_t sim_boot_sync_stage = BOOT_SYNC_NONE;
static int sim_boot_art_done = 0;
static int sim_boot_art_total = 0;
#endif
static int selected_profile_idx = -1;

// ---------- built-in Commander catalog ----------
typedef struct {
    const char *name;
    const char *identity;
    uint8_t color_idx;
} cmdr_preset_t;

static const cmdr_preset_t cmdr_presets[] = {
    {"Atraxa, Praetors' Voice",   "WUBG",  1},
    {"The Ur-Dragon",             "WUBRG", 4},
    {"Edgar Markov",              "WBR",  10},
    {"Yuriko, Tiger's Shadow",    "UB",    9},
    {"Krenko, Mob Boss",          "R",     4},
    {"Muldrotha, Gravetide",      "UBG",  12},
    {"Korvold, Fae-Cursed King",  "BRG",   5},
    {"Isshin, Two Heavens as One","WBR",  13},
    {"Miirym, Sentinel Wyrm",     "URG",   6},
    {"Sauron, the Dark Lord",     "UBR",   1},
    {"Osgir, Reconstructor",      "WR",    5},
    {"Queen Marchesa",            "WBR",  10},
    {"Omnath, Locus of Creation", "WURG",  0},
    {"Lathril, Blade of the Elves","BG",   8},
    {"Kaalia of the Vast",        "WBR",   4},
    {"Meren of Clan Nel Toth",    "BG",   16},
    {"Niv-Mizzet, Parun",         "UR",    2},
    {"Gishath, Sun's Avatar",     "WRG",  13},
    {"Zhulodok, Void Gorger",     "C",    15},
    {"Teysa Karlov",              "WB",   11},
};
#define CMDR_PRESET_COUNT ((int)(sizeof(cmdr_presets) / sizeof(cmdr_presets[0])))

// ---------- forward declarations ----------
static void refresh_table_setup_ui(void);
static void refresh_seat_editor_status(const char *msg, uint32_t color_hex);
static void refresh_seat_editor_fields(void);
static void editor_set_keyboard_visible(bool show);
static void refresh_editor_results_list(void);
static void custom_set_keyboard_visible(bool show);
static void refresh_custom_results_list(void);

// ---------- UI widget references ----------
static lv_obj_t *lbl_prof_header = NULL;
static lv_obj_t *lbl_prof_current = NULL;
static lv_obj_t *prof_list_box = NULL;
static lv_obj_t *prof_del_modal = NULL;
static lv_obj_t *lbl_prof_del_msg = NULL;
static int pending_delete_profile_idx = -1;

static lv_obj_t *lbl_decks_header = NULL;
static lv_obj_t *decks_list_box = NULL;

static lv_obj_t *lbl_cmdr_header = NULL;
static lv_obj_t *cmdr_list_box = NULL;

static lv_obj_t *lbl_cmdr_custom_title = NULL;
static lv_obj_t *lbl_cmdr_custom_text = NULL;
static lv_obj_t *lbl_cmdr_custom_status = NULL;
static lv_obj_t *btn_custom_kb_toggle = NULL;
static lv_obj_t *lbl_custom_kb_toggle = NULL;
static knobby_kb_t *custom_kb = NULL;
static lv_obj_t *custom_kbd_box = NULL;
static lv_obj_t *custom_results_box = NULL;
static bool custom_kb_visible = true;
static char custom_cmdr_buf[COMMANDER_NAME_LEN] = {0};

static lv_obj_t *lbl_stats_live = NULL;
static lv_obj_t *lbl_stats_summary = NULL;
static lv_obj_t *stats_list_box = NULL;
static lv_obj_t *overall_stats_box = NULL;
static lv_timer_t *stats_live_timer = NULL;
static int detail_match_idx = -1;

static lv_obj_t *winner_btns[MAX_DISPLAY_PLAYERS] = {NULL};
static lv_obj_t *winner_lbls[MAX_DISPLAY_PLAYERS] = {NULL};

static lv_obj_t *lbl_detail_header = NULL;
static lv_obj_t *lbl_detail_meta = NULL;
static lv_obj_t *detail_list_box = NULL;

static lv_obj_t *sync_warn_overlay = NULL;
static lv_obj_t *lbl_sync_warn_msg = NULL;
static int sync_warn_first_bad_idx = -1;

static lv_obj_t *detail_fix_overlay = NULL;
static lv_obj_t *detail_fix_list = NULL;
static lv_obj_t *lbl_detail_fix_title = NULL;
static int detail_fix_seat = -1;

// ---------- Pre-Match Home & Table Setup state ----------
static int setup_player_count = 4;
static int setup_timer_mode = CHESS_TIMER_OFF;
static lv_obj_t *setup_p_btns[MAX_DISPLAY_PLAYERS] = {NULL};
static lv_obj_t *setup_p_lbls[MAX_DISPLAY_PLAYERS] = {NULL};
static lv_obj_t *setup_t_btns[5] = {NULL};

static lv_obj_t *table_setup_container = NULL;

static int editor_seat = 0;
static int editor_field = 0; /* 0 = Player Name, 1 = Commander */
static bool editor_kb_visible = true;
static char editor_name_buf[16] = {0};
static char editor_cmdr_buf[COMMANDER_NAME_LEN] = {0};
static lv_obj_t *lbl_editor_title = NULL;
static lv_obj_t *btn_editor_name = NULL;
static lv_obj_t *lbl_editor_name = NULL;
static lv_obj_t *btn_editor_cmdr = NULL;
static lv_obj_t *lbl_editor_cmdr = NULL;
static lv_obj_t *lbl_editor_status = NULL;
static lv_obj_t *btn_editor_kb_toggle = NULL;
static lv_obj_t *lbl_editor_kb_toggle = NULL;
static knobby_kb_t *editor_kb = NULL;
static lv_obj_t *editor_kbd_box = NULL;
static lv_obj_t *editor_results_box = NULL;

// ---------- Scryfall Art-Crop Lookup & Multi-Result Search ----------
static void apply_art_pixels_to_seat(int seat, const uint8_t *rgba, int w, int h,
                                     const char *resolved_name, const char *art_url,
                                     uint8_t color_idx)
{
    size_t byte_len;
    if (seat < 0 || seat >= MAX_DISPLAY_PLAYERS || rgba == NULL) return;
    byte_len = (size_t)w * (size_t)h * (LV_COLOR_SIZE / 8);

    if (player_art_buf[seat] == NULL) {
        #if !defined(SIMULATOR) && !defined(__EMSCRIPTEN__)
        player_art_buf[seat] = (uint8_t *)heap_caps_malloc((size_t)ARTCROP_W * (size_t)ARTCROP_H * (LV_COLOR_SIZE / 8), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
        player_art_buf[seat] = (uint8_t *)malloc((size_t)ARTCROP_W * (size_t)ARTCROP_H * (LV_COLOR_SIZE / 8));
#endif
    }
    if (player_art_buf[seat] == NULL) return;

    /* Convert RGBA8888 to native LVGL color format with readability scrim (~64% lum) */
    for (int i = 0; i < w * h && i < ARTCROP_W * ARTCROP_H; i++) {
        uint8_t r = rgba[i * 4 + 0];
        uint8_t g = rgba[i * 4 + 1];
        uint8_t b = rgba[i * 4 + 2];
        lv_color_t c = lv_color_make((uint8_t)((r * 164) >> 8),
                                     (uint8_t)((g * 164) >> 8),
                                     (uint8_t)((b * 164) >> 8));
#if LV_COLOR_DEPTH == 32
        ((uint32_t *)player_art_buf[seat])[i] = c.full;
#elif LV_COLOR_DEPTH == 16
        ((uint16_t *)player_art_buf[seat])[i] = c.full;
#else
        player_art_buf[seat][i] = c.full;
#endif
    }

    memset(&player_art_img_dsc[seat], 0, sizeof(lv_img_dsc_t));
    player_art_img_dsc[seat].header.cf = LV_IMG_CF_TRUE_COLOR;
    player_art_img_dsc[seat].header.always_zero = 0;
    player_art_img_dsc[seat].header.w = (uint32_t)w;
    player_art_img_dsc[seat].header.h = (uint32_t)h;
    player_art_img_dsc[seat].data_size = (uint32_t)byte_len;
    player_art_img_dsc[seat].data = player_art_buf[seat];
    player_art_img_ready[seat] = true;
    player_art_gen[seat]++;
    lv_img_cache_invalidate_src(&player_art_img_dsc[seat]);

    if (resolved_name != NULL && resolved_name[0] != '\0') {
        snprintf(player_commanders[seat], COMMANDER_NAME_LEN, "%s", resolved_name);
    }
    if (art_url != NULL && art_url[0] != '\0') {
        snprintf(player_commander_art_urls[seat], SCRYFALL_URL_LEN, "%s", art_url);
    }
    player_commander_color[seat] = color_idx % CUSTOM_COLOR_COUNT;
    player_has_commander_bg[seat] = true;
    player_has_override[seat] = true;
    player_life_color[seat] = false;
    player_color_index[seat] = color_idx % CUSTOM_COLOR_COUNT;

    if (!player_cmdr_borrowed[seat]) {
        save_current_seat_profile(seat);
    }

    if (seat == editor_seat && lv_scr_act() == screen_seat_editor) {
        char ok_msg[48];
        snprintf(editor_cmdr_buf, sizeof(editor_cmdr_buf), "%s", player_commanders[seat]);
        snprintf(ok_msg, sizeof(ok_msg), LV_SYMBOL_OK " %s", player_commanders[seat]);
        refresh_seat_editor_fields();
        refresh_seat_editor_status(ok_msg, IOS_GREEN);
    }
    if (lv_scr_act() == screen_table_setup) {
        refresh_table_setup_ui();
    }
    refresh_player_ui();
}

/* Fast RGB565 entry point used by native ESP32 TJpg_Decoder worker. */
void knobby_on_scryfall_art_rgb565(int seat, const char *name_ptr,
                                   const char *url_ptr, int color_idx,
                                   const uint16_t *rgb565_ptr, int w, int h)
{
    size_t byte_len;
    if (seat < 0 || seat >= MAX_DISPLAY_PLAYERS || rgb565_ptr == NULL) return;
    byte_len = (size_t)w * (size_t)h * sizeof(uint16_t);

    if (player_art_buf[seat] == NULL) {
        #if !defined(SIMULATOR) && !defined(__EMSCRIPTEN__)
        player_art_buf[seat] = (uint8_t *)heap_caps_malloc((size_t)ARTCROP_W * (size_t)ARTCROP_H * sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
        player_art_buf[seat] = (uint8_t *)malloc((size_t)ARTCROP_W * (size_t)ARTCROP_H * sizeof(uint16_t));
#endif
    }
    if (player_art_buf[seat] == NULL) return;
    if (byte_len > (size_t)ARTCROP_W * (size_t)ARTCROP_H * sizeof(uint16_t)) {
        byte_len = (size_t)ARTCROP_W * (size_t)ARTCROP_H * sizeof(uint16_t);
    }
    memcpy(player_art_buf[seat], rgb565_ptr, byte_len);

    memset(&player_art_img_dsc[seat], 0, sizeof(lv_img_dsc_t));
    player_art_img_dsc[seat].header.cf = LV_IMG_CF_TRUE_COLOR;
    player_art_img_dsc[seat].header.always_zero = 0;
    player_art_img_dsc[seat].header.w = (uint32_t)w;
    player_art_img_dsc[seat].header.h = (uint32_t)h;
    player_art_img_dsc[seat].data_size = (uint32_t)byte_len;
    player_art_img_dsc[seat].data = player_art_buf[seat];
    player_art_img_ready[seat] = true;
    player_art_gen[seat]++;
    lv_img_cache_invalidate_src(&player_art_img_dsc[seat]);

    if (name_ptr != NULL && name_ptr[0] != '\0') {
        snprintf(player_commanders[seat], COMMANDER_NAME_LEN, "%s", name_ptr);
    }
    if (url_ptr != NULL && url_ptr[0] != '\0') {
        snprintf(player_commander_art_urls[seat], SCRYFALL_URL_LEN, "%s", url_ptr);
    }
    player_commander_color[seat] = (uint8_t)(color_idx % CUSTOM_COLOR_COUNT);
    player_has_commander_bg[seat] = true;
    player_has_override[seat] = true;
    player_life_color[seat] = false;
    player_color_index[seat] = (uint8_t)(color_idx % CUSTOM_COLOR_COUNT);

    if (!player_cmdr_borrowed[seat]) {
        save_current_seat_profile(seat);
    }

    if (seat == editor_seat && lv_scr_act() == screen_seat_editor) {
        char ok_msg[48];
        snprintf(editor_cmdr_buf, sizeof(editor_cmdr_buf), "%s", player_commanders[seat]);
        snprintf(ok_msg, sizeof(ok_msg), LV_SYMBOL_OK " %s", player_commanders[seat]);
        refresh_seat_editor_fields();
        refresh_seat_editor_status(ok_msg, IOS_GREEN);
    }
    if (lv_scr_act() == screen_table_setup) {
        refresh_table_setup_ui();
    }
    refresh_player_ui();
}

#ifndef __EMSCRIPTEN__
#define KNOBBY_CB_EXPORT
#else
#define KNOBBY_CB_EXPORT EMSCRIPTEN_KEEPALIVE
#endif

KNOBBY_CB_EXPORT void knobby_on_scryfall_error(int seat)
{
    if (seat == editor_seat && lv_scr_act() == screen_seat_editor) {
        refresh_seat_editor_status("Not found on Scryfall", IOS_RED);
    }
    if (lv_scr_act() == screen_commander_custom && lbl_cmdr_custom_status != NULL) {
        lv_label_set_text(lbl_cmdr_custom_status, "Not found on Scryfall");
        lv_obj_set_style_text_color(lbl_cmdr_custom_status, lv_color_hex(IOS_RED), 0);
    }
}

KNOBBY_CB_EXPORT void knobby_on_scryfall_results_begin(int seat)
{
    (void)seat;
    sf_result_count = 0;
}

KNOBBY_CB_EXPORT void knobby_on_scryfall_result_item(int seat, const char *name_ptr,
                                                     const char *id_ptr, const char *url_ptr,
                                                     int color_idx)
{
    (void)seat;
    if (sf_result_count >= MAX_SCRYFALL_RESULTS) return;
    scryfall_result_t *r = &sf_results[sf_result_count];
    memset(r, 0, sizeof(*r));
    snprintf(r->name, sizeof(r->name), "%s", name_ptr ? name_ptr : "");
    snprintf(r->identity, sizeof(r->identity), "%s", id_ptr ? id_ptr : "");
    snprintf(r->art_crop_url, sizeof(r->art_crop_url), "%s", url_ptr ? url_ptr : "");
    r->color_index = (uint8_t)(color_idx % CUSTOM_COLOR_COUNT);
    sf_result_count++;
}

KNOBBY_CB_EXPORT void knobby_on_scryfall_results_done(int seat, int total_found)
{
    char msg[48];
    if (sf_result_count == 0) {
        knobby_on_scryfall_error(seat);
        return;
    }

    if (sf_result_count == 1) {
        set_seat_commander_with_url(seat, sf_results[0].name,
                                    sf_results[0].art_crop_url,
                                    sf_results[0].color_index, true);
        snprintf(msg, sizeof(msg), "Loading: %s", sf_results[0].name);
    } else {
        (void)total_found;
        snprintf(msg, sizeof(msg), "%d matches - tap one", sf_result_count);
    }

    if (lv_scr_act() == screen_seat_editor) {
        refresh_seat_editor_status(msg, IOS_GREEN);
        refresh_editor_results_list();
        if (sf_result_count >= 1) {
            editor_set_keyboard_visible(false);
        }
    } else if (lv_scr_act() == screen_commander_custom) {
        if (lbl_cmdr_custom_status != NULL) {
            lv_label_set_text(lbl_cmdr_custom_status, msg);
            lv_obj_set_style_text_color(lbl_cmdr_custom_status, lv_color_hex(IOS_GREEN), 0);
        }
        refresh_custom_results_list();
        if (sf_result_count >= 1) {
            custom_set_keyboard_visible(false);
        }
    }
}

#ifdef __EMSCRIPTEN__
EMSCRIPTEN_KEEPALIVE void *knobby_alloc(size_t n)
{
    return malloc(n);
}

EMSCRIPTEN_KEEPALIVE void knobby_free(void *p)
{
    free(p);
}

EMSCRIPTEN_KEEPALIVE void knobby_on_scryfall_art(int seat, const char *name_ptr,
                                                  const char *url_ptr, int color_idx,
                                                  const uint8_t *rgba_ptr, int w, int h)
{
    apply_art_pixels_to_seat(seat, rgba_ptr, w, h, name_ptr, url_ptr, (uint8_t)color_idx);
}

EM_JS(void, js_fetch_scryfall_art_crop, (int seat, const char *card_name_c, const char *explicit_url_c, int w, int h), {
    var cardName = UTF8ToString(card_name_c);
    var explicitUrl = UTF8ToString(explicit_url_c);
    var cacheKey = "knobby_art_cache_" + cardName.toLowerCase().trim();

    function pushImageToC(imgSrc, resolvedName, artUrl, colorIdx) {
        var img = new Image();
        img.crossOrigin = "anonymous";
        img.onload = function() {
            try {
                var canvas = document.createElement("canvas");
                canvas.width = w;
                canvas.height = h;
                var ctx = canvas.getContext("2d");
                var scale = Math.max(w / img.width, h / img.height);
                var dw = img.width * scale;
                var dh = img.height * scale;
                ctx.drawImage(img, (w - dw) / 2, (h - dh) / 2, dw, dh);
                var dataUrl = canvas.toDataURL("image/jpeg", 0.82);
                try {
                    localStorage.setItem(cacheKey, JSON.stringify({
                        name: resolvedName,
                        url: artUrl,
                        color: colorIdx,
                        dataUrl: dataUrl
                    }));
                } catch (e) {}

                var rgba = ctx.getImageData(0, 0, w, h).data;
                var ptr = _knobby_alloc(rgba.length);
                HEAPU8.set(rgba, ptr);
                var nLen = lengthBytesUTF8(resolvedName) + 1;
                var nPtr = _knobby_alloc(nLen);
                stringToUTF8(resolvedName, nPtr, nLen);
                var uLen = lengthBytesUTF8(artUrl) + 1;
                var uPtr = _knobby_alloc(uLen);
                stringToUTF8(artUrl, uPtr, uLen);

                _knobby_on_scryfall_art(seat, nPtr, uPtr, colorIdx, ptr, w, h);

                _knobby_free(ptr);
                _knobby_free(nPtr);
                _knobby_free(uPtr);
            } catch (err) {
                console.warn("Scryfall canvas decode error:", err);
                _knobby_on_scryfall_error(seat);
            }
        };
        img.onerror = function() {
            _knobby_on_scryfall_error(seat);
        };
        img.src = imgSrc;
    }

    function mapColorIdentity(ci) {
        if (!ci || ci.length === 0) return 15;
        if (ci.length >= 3) return 1;
        var c = ci[0];
        if (c === "W") return 11;
        if (c === "U") return 2;
        if (c === "B") return 1;
        if (c === "R") return 4;
        if (c === "G") return 0;
        return 13;
    }

    try {
        var cachedRaw = localStorage.getItem(cacheKey);
        if (cachedRaw) {
            var cached = JSON.parse(cachedRaw);
            if (cached && cached.dataUrl) {
                pushImageToC(cached.dataUrl, cached.name || cardName, cached.url || explicitUrl, cached.color || 1);
                return;
            }
        }
    } catch (e) {}

    if (explicitUrl && explicitUrl.indexOf("http") === 0) {
        pushImageToC(explicitUrl, cardName, explicitUrl, 1);
        return;
    }

    function fetchFromScryfall() {
        var apiUrl = "https://api.scryfall.com/cards/named?fuzzy=" + encodeURIComponent(cardName);
        fetch(apiUrl, { headers: { "Accept": "application/json" } })
            .then(function(r) { return r.json(); })
            .then(function(data) {
                if (!data || data.object === "error") {
                    _knobby_on_scryfall_error(seat);
                    return;
                }
                var resolved = data.name || cardName;
                var cropUrl = "";
                if (data.image_uris && data.image_uris.art_crop) {
                    cropUrl = data.image_uris.art_crop;
                } else if (data.card_faces && data.card_faces[0] && data.card_faces[0].image_uris) {
                    cropUrl = data.card_faces[0].image_uris.art_crop || "";
                }
                var cIdx = mapColorIdentity(data.color_identity);
                if (cropUrl) {
                    pushImageToC(cropUrl, resolved, cropUrl, cIdx);
                } else {
                    _knobby_on_scryfall_error(seat);
                }
            })
            .catch(function(err) {
                console.warn("Scryfall API fetch failed:", err);
                _knobby_on_scryfall_error(seat);
            });
    }

    if (typeof window !== "undefined" && window.__knobbyBridgeActive) {
        var localArtUrl = "/api/art?name=" + encodeURIComponent(cardName);
        fetch(localArtUrl)
            .then(function(r) {
                if (!r.ok) throw new Error("miss");
                return r.blob();
            })
            .then(function(blob) {
                var objUrl = URL.createObjectURL(blob);
                pushImageToC(objUrl, cardName, "", 1);
                setTimeout(function() { URL.revokeObjectURL(objUrl); }, 10000);
            })
            .catch(function() {
                fetchFromScryfall();
            });
        return;
    }

    fetchFromScryfall();
});

EM_JS(void, js_search_scryfall_cards, (int seat, const char *query_c, int max_res), {
    var q = UTF8ToString(query_c).trim();
    if (!q) {
        _knobby_on_scryfall_error(seat);
        return;
    }

    function mapColorIdentity(ci) {
        if (!ci || ci.length === 0) return 15;
        if (ci.length >= 3) return 1;
        var c = ci[0];
        if (c === "W") return 11;
        if (c === "U") return 2;
        if (c === "B") return 1;
        if (c === "R") return 4;
        if (c === "G") return 0;
        return 13;
    }

    function emitCards(cards) {
        _knobby_on_scryfall_results_begin(seat);
        var count = 0;
        for (var i = 0; i < cards.length && count < max_res; i++) {
            var card = cards[i];
            if (!card || !card.name) continue;
            var cropUrl = "";
            if (card.image_uris && card.image_uris.art_crop) {
                cropUrl = card.image_uris.art_crop;
            } else if (card.card_faces && card.card_faces[0] && card.card_faces[0].image_uris) {
                cropUrl = card.card_faces[0].image_uris.art_crop || "";
            }
            var idStr = (card.color_identity && card.color_identity.length > 0)
                        ? card.color_identity.join("")
                        : "C";
            var cIdx = mapColorIdentity(card.color_identity);

            var nLen = lengthBytesUTF8(card.name) + 1;
            var nPtr = _knobby_alloc(nLen);
            stringToUTF8(card.name, nPtr, nLen);

            var iLen = lengthBytesUTF8(idStr) + 1;
            var iPtr = _knobby_alloc(iLen);
            stringToUTF8(idStr, iPtr, iLen);

            var uLen = lengthBytesUTF8(cropUrl) + 1;
            var uPtr = _knobby_alloc(uLen);
            stringToUTF8(cropUrl, uPtr, uLen);

            _knobby_on_scryfall_result_item(seat, nPtr, iPtr, uPtr, cIdx);

            _knobby_free(nPtr);
            _knobby_free(iPtr);
            _knobby_free(uPtr);
            count++;
        }
        _knobby_on_scryfall_results_done(seat, count);
    }

    var cmdrUrl = "https://api.scryfall.com/cards/search?q=" + encodeURIComponent(q + " is:commander") + "&order=edhrec";
    var anyUrl  = "https://api.scryfall.com/cards/search?q=" + encodeURIComponent(q) + "&order=edhrec";

    fetch(cmdrUrl, { headers: { "Accept": "application/json" } })
        .then(function(r) { return r.json(); })
        .then(function(data) {
            if (data && data.object === "list" && data.data && data.data.length > 0) {
                emitCards(data.data);
                return;
            }
            return fetch(anyUrl, { headers: { "Accept": "application/json" } })
                .then(function(r2) { return r2.json(); })
                .then(function(data2) {
                    if (data2 && data2.object === "list" && data2.data && data2.data.length > 0) {
                        emitCards(data2.data);
                    } else {
                        _knobby_on_scryfall_error(seat);
                    }
                });
        })
        .catch(function(err) {
            console.warn("Scryfall search failed:", err);
            _knobby_on_scryfall_error(seat);
        });
});
#endif

void scryfall_fetch_for_seat(int seat, const char *card_name, const char *explicit_url)
{
    if (seat < 0 || seat >= MAX_DISPLAY_PLAYERS) return;
    if ((card_name == NULL || card_name[0] == '\0') &&
        (explicit_url == NULL || explicit_url[0] == '\0')) {
        return;
    }
#ifdef __EMSCRIPTEN__
    js_fetch_scryfall_art_crop(seat,
                               card_name ? card_name : "",
                               explicit_url ? explicit_url : "",
                               ARTCROP_W, ARTCROP_H);
#elif !defined(SIMULATOR)
    /* 1. Instant offline SPIFFS cache load (never wakes Wi-Fi!) */
    if (card_name != NULL && card_name[0] != '\0' && knobby_art_is_cached(card_name)) {
        knobby_scryfall_fetch_art_esp(seat, card_name, explicit_url ? explicit_url : "");
        return;
    }
    /* 2. In ESP-NOW Table Sync: request missing art from peers, AND if Wi-Fi is connected,
          also fetch directly from Scryfall so it caches to SPIFFS for future offline play. */
    if (net_sync_status() != NET_SYNC_OFF) {
        if (card_name != NULL && card_name[0] != '\0') {
            net_sync_request_art(seat, card_name);
        }
        if (!knobby_wifi_is_connected_esp()) {
            return;
        }
    }
    /* 3. Standalone mode with uncached commander: fetch from Scryfall over Wi-Fi */
    if (!wifi_is_enabled() && db.wifi_ssid[0] != '\0') {
        wifi_set_enabled(true);
    }
    knobby_scryfall_fetch_art_esp(seat,
                                  card_name ? card_name : "",
                                  explicit_url ? explicit_url : "");
#else
    (void)card_name;
    (void)explicit_url;
#endif
}

void scryfall_search_cards(int seat, const char *query)
{
    if (seat < 0 || seat >= MAX_DISPLAY_PLAYERS) return;
    if (query == NULL || query[0] == '\0') return;
#ifdef __EMSCRIPTEN__
    js_search_scryfall_cards(seat, query, MAX_SCRYFALL_RESULTS);
#elif !defined(SIMULATOR)
    if (wifi_is_enabled() || db.wifi_ssid[0] != '\0') {
        if (!wifi_is_enabled()) {
            wifi_set_enabled(true);
        }
        knobby_scryfall_search_esp(seat, query, MAX_SCRYFALL_RESULTS);
        return;
    }
    /* Offline fallback when Wi-Fi is not configured: filter built-in presets */
    (void)seat;
    sf_result_count = 0;
    for (int i = 0; i < CMDR_PRESET_COUNT && sf_result_count < MAX_SCRYFALL_RESULTS; i++) {
        const char *h = cmdr_presets[i].name;
        const char *n = query;
        bool match = false;
        for (; *h != '\0' && !match; h++) {
            const char *a = h;
            const char *b = n;
            while (*a && *b) {
                char ca = (*a >= 'A' && *a <= 'Z') ? (char)(*a + 32) : *a;
                char cb = (*b >= 'A' && *b <= 'Z') ? (char)(*b + 32) : *b;
                if (ca != cb) break;
                a++; b++;
            }
            if (*b == '\0') match = true;
        }
        if (match) {
            scryfall_result_t *r = &sf_results[sf_result_count++];
            memset(r, 0, sizeof(*r));
            snprintf(r->name, sizeof(r->name), "%s", cmdr_presets[i].name);
            snprintf(r->identity, sizeof(r->identity), "%s", cmdr_presets[i].identity);
            r->color_index = cmdr_presets[i].color_idx;
        }
    }
    if (lv_scr_act() == screen_seat_editor) {
        refresh_editor_results_list();
        editor_set_keyboard_visible(false);
    } else if (lv_scr_act() == screen_commander_custom) {
        refresh_custom_results_list();
        custom_set_keyboard_visible(false);
    }
#endif
}

// ---------- persistence (NVS on ESP32, localStorage on Web, file on Desktop) ----------
#ifdef __EMSCRIPTEN__
EM_JS(void, js_save_profiles_hex, (const char *hex_str), {
    try {
        localStorage.setItem("knobby_profiles_v3", UTF8ToString(hex_str));
    } catch (e) {}
});

EM_JS(int, js_load_profiles_hex, (char *out_buf, int max_len), {
    try {
        var s = localStorage.getItem("knobby_profiles_v3");
        if (!s) return 0;
        stringToUTF8(s, out_buf, max_len);
        return s.length;
    } catch (e) {
        return 0;
    }
});
#endif

void profiles_save_storage(void)
{
    profiles_ensure_db_alloc();
    if (db_ptr == NULL) return;
    db.magic = PROFILES_DB_MAGIC;
#ifdef __EMSCRIPTEN__
    size_t sz = sizeof(db);
    char *hex = (char *)malloc(sz * 2 + 1);
    if (hex != NULL) {
        const uint8_t *raw = (const uint8_t *)&db;
        for (size_t i = 0; i < sz; i++) {
            snprintf(hex + i * 2, 3, "%02X", raw[i]);
        }
        js_save_profiles_hex(hex);
        free(hex);
    }
#elif !defined(SIMULATOR)
    knobby_spiffs_save_db(&db, sizeof(db));
#else
    FILE *f = fopen("knobby_profiles.dat", "wb");
    if (f != NULL) {
        fwrite(&db, 1, sizeof(db), f);
        fclose(f);
    }
#endif
}

static void profiles_load_storage(void)
{
    profiles_ensure_db_alloc();
    if (db_ptr == NULL) return;
    memset(&db, 0, sizeof(db));
    db.magic = PROFILES_DB_MAGIC;

#ifdef __EMSCRIPTEN__
    size_t sz = sizeof(db);
    char *hex = (char *)malloc(sz * 2 + 4);
    if (hex != NULL) {
        int len = js_load_profiles_hex(hex, (int)(sz * 2 + 4));
        if (len == (int)(sz * 2)) {
            uint8_t *raw = (uint8_t *)&db;
            for (size_t i = 0; i < sz; i++) {
                char byte_str[3] = {hex[i * 2], hex[i * 2 + 1], '\0'};
                raw[i] = (uint8_t)strtoul(byte_str, NULL, 16);
            }
        }
        free(hex);
    }
#elif !defined(SIMULATOR)
    if (!knobby_spiffs_load_db(&db, sizeof(db)) || db.magic != PROFILES_DB_MAGIC) {
        /* Try seamless migration from previous KNB9 format (adds per-match random MatchIDs) */
        profiles_db_v9_t *v9 = (profiles_db_v9_t *)heap_caps_malloc(sizeof(profiles_db_v9_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (v9 != NULL) {
            if (knobby_spiffs_load_db(v9, sizeof(profiles_db_v9_t)) && v9->magic == PROFILES_DB_MAGIC_V9) {
                memset(&db, 0, sizeof(db));
                memcpy(&db, v9, sizeof(profiles_db_v9_t));
                db.magic = PROFILES_DB_MAGIC;
                knobby_spiffs_save_db(&db, sizeof(db));
            }
            heap_caps_free(v9);
        }
    }
    if (db.magic != PROFILES_DB_MAGIC) {
        /* Try seamless migration from previous KNB8 format (5 commanders/profile -> 15) */
        profiles_db_v8_t *v8 = (profiles_db_v8_t *)heap_caps_malloc(sizeof(profiles_db_v8_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (v8 != NULL) {
            if (knobby_spiffs_load_db(v8, sizeof(profiles_db_v8_t)) && v8->magic == PROFILES_DB_MAGIC_V8) {
                memset(&db, 0, sizeof(db));
                db.magic = PROFILES_DB_MAGIC;
                db.defaults_v3_applied = v8->defaults_v3_applied;
                memcpy(db.wifi_ssid, v8->wifi_ssid, sizeof(db.wifi_ssid));
                memcpy(db.wifi_pass, v8->wifi_pass, sizeof(db.wifi_pass));
                migrate_profiles_from_v8(v8->profiles);
                db.match_count = (v8->match_count <= MAX_MATCH_HISTORY) ? v8->match_count : MAX_MATCH_HISTORY;
                db.total_matches_played = v8->total_matches_played;
                memcpy(db.matches, v8->matches, sizeof(db.matches));
                db.synced_player_count = v8->synced_player_count;
                db.synced_cmdr_count = v8->synced_cmdr_count;
                memcpy(db.synced_players, v8->synced_players, sizeof(db.synced_players));
                memcpy(db.synced_cmdrs, v8->synced_cmdrs, sizeof(db.synced_cmdrs));
                memcpy(db.match_place_turn_order, v8->match_place_turn_order, sizeof(db.match_place_turn_order));
                knobby_spiffs_save_db(&db, sizeof(db));
            }
            heap_caps_free(v8);
        }
    }
    if (db.magic != PROFILES_DB_MAGIC) {
        /* Try seamless migration from previous KNB7 format */
        profiles_db_v7_t *v7 = (profiles_db_v7_t *)heap_caps_malloc(sizeof(profiles_db_v7_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (v7 != NULL) {
            if (knobby_spiffs_load_db(v7, sizeof(profiles_db_v7_t)) && v7->magic == PROFILES_DB_MAGIC_V7) {
                memset(&db, 0, sizeof(db));
                db.magic = PROFILES_DB_MAGIC;
                db.defaults_v3_applied = v7->defaults_v3_applied;
                memcpy(db.wifi_ssid, v7->wifi_ssid, sizeof(db.wifi_ssid));
                memcpy(db.wifi_pass, v7->wifi_pass, sizeof(db.wifi_pass));
                migrate_profiles_from_v8(v7->profiles);
                db.match_count = (v7->match_count <= MAX_MATCH_HISTORY) ? v7->match_count : MAX_MATCH_HISTORY;
                db.total_matches_played = v7->total_matches_played;
                memcpy(db.matches, v7->matches, sizeof(db.matches));
                db.synced_player_count = v7->synced_player_count;
                db.synced_cmdr_count = v7->synced_cmdr_count;
                memcpy(db.synced_players, v7->synced_players, sizeof(db.synced_players));
                memcpy(db.synced_cmdrs, v7->synced_cmdrs, sizeof(db.synced_cmdrs));
                knobby_spiffs_save_db(&db, sizeof(db));
            }
            heap_caps_free(v7);
        }
    }
    if (db.magic != PROFILES_DB_MAGIC) {
        /* Try seamless migration from previous KNB6 format (20 matches) */
        profiles_db_v6_t *v6 = (profiles_db_v6_t *)heap_caps_malloc(sizeof(profiles_db_v6_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (v6 != NULL) {
            if (knobby_spiffs_load_db(v6, sizeof(profiles_db_v6_t)) && v6->magic == PROFILES_DB_MAGIC_V6) {
                memset(&db, 0, sizeof(db));
                db.magic = PROFILES_DB_MAGIC;
                db.defaults_v3_applied = v6->defaults_v3_applied;
                memcpy(db.wifi_ssid, v6->wifi_ssid, sizeof(db.wifi_ssid));
                memcpy(db.wifi_pass, v6->wifi_pass, sizeof(db.wifi_pass));
                migrate_profiles_from_v8(v6->profiles);
                db.match_count = (v6->match_count <= 20) ? v6->match_count : 20;
                db.total_matches_played = v6->total_matches_played;
                memcpy(db.matches, v6->matches, sizeof(v6->matches));
                knobby_spiffs_save_db(&db, sizeof(db));
            }
            heap_caps_free(v6);
        }
        if (db.magic != PROFILES_DB_MAGIC) {
            nvs_handle_t h;
            if (nvs_open("knobby_prof", NVS_READONLY, &h) == ESP_OK) {
                size_t sz = sizeof(db);
                nvs_get_blob(h, "db", &db, &sz);
                nvs_close(h);
            }
        }
    }
#else
    FILE *f = fopen("knobby_profiles.dat", "rb");
    if (f != NULL) {
        fread(&db, 1, sizeof(db), f);
        fclose(f);
    }
#endif

    if (db.magic != PROFILES_DB_MAGIC) {
        memset(&db, 0, sizeof(db));
        db.magic = PROFILES_DB_MAGIC;
    }
    if (db.match_count > MAX_MATCH_HISTORY) {
        db.match_count = MAX_MATCH_HISTORY;
    }
}

static void seed_add_cmdr(saved_profile_t *p, const char *name, uint8_t color_idx)
{
    if (p == NULL || name == NULL || name[0] == '\0') return;
    for (int i = 0; i < p->commander_count && i < MAX_PROFILE_COMMANDERS; i++) {
        if (strcasecmp(p->commanders[i].name, name) == 0) return;
    }
    if (p->commander_count >= MAX_PROFILE_COMMANDERS) return;
    saved_commander_t *c = &p->commanders[p->commander_count++];
    memset(c, 0, sizeof(*c));
    snprintf(c->name, sizeof(c->name), "%s", name);
    c->color_index = color_idx % CUSTOM_COLOR_COUNT;
    if (p->commander[0] == '\0') {
        snprintf(p->commander, sizeof(p->commander), "%s", name);
        p->color_index = c->color_index;
    }
}


// ---------- Multi-Network Saved Wi-Fi Credentials (up to 8 networks) ----------
#define MAX_SAVED_WIFIS 8
#define WIFI_CREDS_MAGIC 0x57464331u /* "WFC1" */

typedef struct {
    char ssid[33];
    char pass[65];
} saved_wifi_entry_t;

typedef struct {
    uint32_t magic;
    uint8_t count;
    saved_wifi_entry_t entries[MAX_SAVED_WIFIS];
} saved_wifi_db_t;

static saved_wifi_db_t wifi_saved_db;

static void wifi_creds_save(void)
{
    wifi_saved_db.magic = WIFI_CREDS_MAGIC;
#if !defined(SIMULATOR) && !defined(__EMSCRIPTEN__)
    knobby_spiffs_save_wifi(&wifi_saved_db, sizeof(wifi_saved_db));
#endif
}

static void wifi_creds_load(void)
{
    memset(&wifi_saved_db, 0, sizeof(wifi_saved_db));
#if !defined(SIMULATOR) && !defined(__EMSCRIPTEN__)
    if (!knobby_spiffs_load_wifi(&wifi_saved_db, sizeof(wifi_saved_db)) ||
        wifi_saved_db.magic != WIFI_CREDS_MAGIC) {
        memset(&wifi_saved_db, 0, sizeof(wifi_saved_db));
        wifi_saved_db.magic = WIFI_CREDS_MAGIC;
    }
#else
    wifi_saved_db.magic = WIFI_CREDS_MAGIC;
#endif
    if (wifi_saved_db.count > MAX_SAVED_WIFIS) wifi_saved_db.count = MAX_SAVED_WIFIS;
    /* Seed from legacy db.wifi_ssid if not already present */
    if (db.wifi_ssid[0] != '\0') {
        bool found = false;
        for (int i = 0; i < wifi_saved_db.count; i++) {
            if (strcmp(wifi_saved_db.entries[i].ssid, db.wifi_ssid) == 0) { found = true; break; }
        }
        if (!found && wifi_saved_db.count < MAX_SAVED_WIFIS) {
            snprintf(wifi_saved_db.entries[wifi_saved_db.count].ssid, 33, "%s", db.wifi_ssid);
            snprintf(wifi_saved_db.entries[wifi_saved_db.count].pass, 65, "%s", db.wifi_pass);
            wifi_saved_db.count++;
            wifi_creds_save();
        }
    }
}

static const char *wifi_creds_find_pass(const char *ssid)
{
    if (ssid == NULL || ssid[0] == '\0') return NULL;
    for (int i = 0; i < wifi_saved_db.count && i < MAX_SAVED_WIFIS; i++) {
        if (strcmp(wifi_saved_db.entries[i].ssid, ssid) == 0) {
            return wifi_saved_db.entries[i].pass;
        }
    }
    if (strcmp(db.wifi_ssid, ssid) == 0) {
        return db.wifi_pass;
    }
    return NULL;
}

static void wifi_creds_remember(const char *ssid, const char *pass)
{
    if (ssid == NULL || ssid[0] == '\0') return;
    for (int i = 0; i < wifi_saved_db.count && i < MAX_SAVED_WIFIS; i++) {
        if (strcmp(wifi_saved_db.entries[i].ssid, ssid) == 0) {
            snprintf(wifi_saved_db.entries[i].pass, 65, "%s", pass ? pass : "");
            wifi_creds_save();
            return;
        }
    }
    int slot = (wifi_saved_db.count < MAX_SAVED_WIFIS) ? wifi_saved_db.count++ : (MAX_SAVED_WIFIS - 1);
    snprintf(wifi_saved_db.entries[slot].ssid, 33, "%s", ssid);
    snprintf(wifi_saved_db.entries[slot].pass, 65, "%s", pass ? pass : "");
    wifi_creds_save();
}

static void profiles_restore_pod_defaults(void)
{
    int used = 0;
    for (int i = 0; i < MAX_SAVED_PROFILES; i++) {
        if (db.profiles[i].in_use) used++;
    }
    if (used > 0) return;

    struct {
        const char *name;
        uint8_t color;
        uint16_t games;
        uint16_t wins;
        const char *cmdrs[5];
    } seeds[5] = {
        {"Sadek", 0, 19, 9, {"Cloud, Ex-SOLDIER", "The Wandering Minstrel", "Henzie \"Toolbox\" Torre", "Dina, Essence Brewer", NULL}},
        {"Walid", 3, 20, 5, {"Oskar, Rubbish Reclaimer", "Caesar, Legion's Emperor", "Teysa Karlov", "Gonti, Canny Acquisitor", "Kuja, Genome Sorcerer"}},
        {"Saleh", 5, 16, 3, {"Kykar, Wind's Fury", "Cloud, Ex-SOLDIER", "Caesar, Legion's Emperor", NULL, NULL}},
        {"Reef",  2, 13, 1, {"Sab-Sunen, Luxa Embodied", "Valgavoth, Harrower of Souls", "Henzie \"Toolbox\" Torre", "Giada, Font of Hope", NULL}},
        {"Raed",  4, 10, 2, {"Edgar Markov", NULL, NULL, NULL, NULL}},
    };

    for (int i = 0; i < 5 && i < MAX_SAVED_PROFILES; i++) {
        saved_profile_t *p = &db.profiles[i];
        memset(p, 0, sizeof(*p));
        p->in_use = true;
        snprintf(p->name, sizeof(p->name), "%s", seeds[i].name);
        p->color_index = seeds[i].color;
        p->games_played = seeds[i].games;
        p->wins = seeds[i].wins;
        for (int k = 0; k < 5; k++) {
            if (seeds[i].cmdrs[k] != NULL) {
                seed_add_cmdr(p, seeds[i].cmdrs[k], seeds[i].color);
            }
        }
    }
    profiles_save_storage();
}

void profiles_init(void)
{
    profiles_ensure_db_alloc();
    profiles_load_storage();
    profiles_restore_pod_defaults();
    wifi_creds_load();
    if (db.defaults_v3_applied < 3) {
        if (db.defaults_v3_applied < 1) {
            nvs_set_orientation(ORIENTATION_MODE_TABLETOP);
            nvs_set_menu_facing(1);
            nvs_set_auto_eliminate(1);
            nvs_set_color_mode(COLOR_MODE_PLAYER);
        }
        if (db.defaults_v3_applied < 2) {
            nvs_set_deselect_timeout(DESELECT_5S);
        }
        nvs_set_auto_dim(AUTO_DIM_15S);
        settings_save();
        db.defaults_v3_applied = 3;
        profiles_save_storage();
    }
    match_start_tick = lv_tick_get();
    match_timer_frozen = false;
    match_frozen_sec = 0;
    match_recorded_this_game = false;
}

// ---------- profile & multi-commander history operations ----------
static int find_profile_by_name(const char *name)
{
    if (name == NULL || name[0] == '\0') return -1;
    for (int i = 0; i < MAX_SAVED_PROFILES; i++) {
        if (db.profiles[i].in_use && strcmp(db.profiles[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

static void profile_record_commander_history(saved_profile_t *p, const char *cmdr_name,
                                             const char *art_url, uint8_t color_idx)
{
    int existing = -1;
    if (p == NULL || cmdr_name == NULL || cmdr_name[0] == '\0') return;
    if (p->commander_count > MAX_PROFILE_COMMANDERS) p->commander_count = MAX_PROFILE_COMMANDERS;

    for (int i = 0; i < p->commander_count; i++) {
        if (strcmp(p->commanders[i].name, cmdr_name) == 0) {
            existing = i;
            break;
        }
    }

    if (existing >= 0) {
        /* Move to top (index 0) and update cached URL/color */
        saved_commander_t tmp = p->commanders[existing];
        if (art_url != NULL && art_url[0] != '\0') {
            snprintf(tmp.art_crop_url, sizeof(tmp.art_crop_url), "%s", art_url);
        }
        tmp.color_index = color_idx;
        for (int i = existing; i > 0; i--) {
            p->commanders[i] = p->commanders[i - 1];
        }
        p->commanders[0] = tmp;
    } else {
        int limit = (p->commander_count < MAX_PROFILE_COMMANDERS)
                        ? p->commander_count
                        : (MAX_PROFILE_COMMANDERS - 1);
        for (int i = limit; i > 0; i--) {
            p->commanders[i] = p->commanders[i - 1];
        }
        memset(&p->commanders[0], 0, sizeof(p->commanders[0]));
        snprintf(p->commanders[0].name, sizeof(p->commanders[0].name), "%s", cmdr_name);
        if (art_url != NULL && art_url[0] != '\0') {
            snprintf(p->commanders[0].art_crop_url, sizeof(p->commanders[0].art_crop_url), "%s", art_url);
        }
        p->commanders[0].color_index = color_idx;
        if (p->commander_count < MAX_PROFILE_COMMANDERS) {
            p->commander_count++;
        }
    }
}

static bool is_default_player_name(const char *name)
{
    if (name == NULL) return true;
    while (*name == ' ' || *name == '\t') name++;
    if (*name == '\0') return true;

    size_t len = strlen(name);
    while (len > 0 && (name[len - 1] == ' ' || name[len - 1] == '\t')) len--;
    if (len == 0) return true;

    /* Match "P1".."P99" (case-insensitive) */
    if ((name[0] == 'P' || name[0] == 'p') && len >= 2) {
        bool all_digits = true;
        for (size_t i = 1; i < len; i++) {
            if (name[i] < '0' || name[i] > '9') { all_digits = false; break; }
        }
        if (all_digits) return true;
    }

    /* Match "Player 1".."Player 99" or "Player1".."Player99" (case-insensitive) */
    if (len >= 7 && strncasecmp(name, "player", 6) == 0) {
        size_t idx = 6;
        while (idx < len && name[idx] == ' ') idx++;
        if (idx < len) {
            bool all_digits = true;
            for (size_t i = idx; i < len; i++) {
                if (name[i] < '0' || name[i] > '9') { all_digits = false; break; }
            }
            if (all_digits) return true;
        }
    }
    return false;
}

static bool match_has_missing_player(const match_record_t *m)
{
    if (m == NULL) return true;
    if (is_default_player_name(m->winner_name)) return true;
    int cnt = (m->player_count <= MAX_DISPLAY_PLAYERS) ? m->player_count : MAX_DISPLAY_PLAYERS;
    if (cnt <= 0) return true;
    for (int p = 0; p < cnt; p++) {
        if (is_default_player_name(m->players[p])) return true;
    }
    return false;
}

static void match_format_missing_names(const match_record_t *m, char *out, size_t out_sz)
{
    if (out == NULL || out_sz == 0) return;
    out[0] = '\0';
    if (m == NULL) return;
    size_t pos = 0;
    int cnt = (m->player_count <= MAX_DISPLAY_PLAYERS) ? m->player_count : MAX_DISPLAY_PLAYERS;
    for (int p = 0; p < cnt; p++) {
        if (!is_default_player_name(m->players[p])) continue;
        if (pos > 0 && pos + 3 < out_sz) {
            pos += (size_t)snprintf(out + pos, out_sz - pos, ", ");
        }
        if (m->players[p][0] != '\0') {
            pos += (size_t)snprintf(out + pos, out_sz - pos, "%s", m->players[p]);
        } else {
            pos += (size_t)snprintf(out + pos, out_sz - pos, "Seat %d", p + 1);
        }
    }
    if (pos == 0 && is_default_player_name(m->winner_name)) {
        snprintf(out, out_sz, "%s", m->winner_name[0] ? m->winner_name : "Winner");
    }
}

void save_current_seat_profile(int seat)
{
    int slot;
    uint8_t cidx;
    if (seat < 0 || seat >= MAX_DISPLAY_PLAYERS) return;
    if (is_default_player_name(player_names[seat])) return;

    slot = find_profile_by_name(player_names[seat]);
    if (slot < 0) {
        for (int i = 0; i < MAX_SAVED_PROFILES; i++) {
            if (!db.profiles[i].in_use) {
                slot = i;
                break;
            }
        }
    }
    if (slot < 0) {
        slot = MAX_SAVED_PROFILES - 1;
    }

    cidx = player_has_commander_bg[seat]
               ? player_commander_color[seat]
               : (uint8_t)player_color_index[seat];

    db.profiles[slot].in_use = true;
    snprintf(db.profiles[slot].name, sizeof(db.profiles[slot].name), "%s", player_names[seat]);
    snprintf(db.profiles[slot].commander, sizeof(db.profiles[slot].commander), "%s", player_commanders[seat]);
    snprintf(db.profiles[slot].art_crop_url, sizeof(db.profiles[slot].art_crop_url), "%s", player_commander_art_urls[seat]);
    db.profiles[slot].color_index = cidx;
    if (player_commanders[seat][0] != '\0') {
        bool already_owned = false;
        int ccnt = (db.profiles[slot].commander_count <= MAX_PROFILE_COMMANDERS)
                       ? db.profiles[slot].commander_count
                       : MAX_PROFILE_COMMANDERS;
        for (int ci = 0; ci < ccnt; ci++) {
            if (strcasecmp(db.profiles[slot].commanders[ci].name, player_commanders[seat]) == 0) {
                already_owned = true;
                break;
            }
        }
        profile_record_commander_history(&db.profiles[slot],
                                         player_commanders[seat],
                                         player_commander_art_urls[seat],
                                         cidx);
        if (!already_owned && !is_default_player_name(player_names[seat]) &&
            db.defaults_v3_applied >= 4) {
            db.defaults_v3_applied = 5; /* new owned deck pending push to Sheets */
        }
    }
    profiles_save_storage();
}

void set_seat_commander_with_url(int seat, const char *cmdr_name, const char *art_url,
                                 uint8_t color_idx, bool save_to_profile)
{
    if (seat < 0 || seat >= MAX_DISPLAY_PLAYERS) return;

    if (cmdr_name != NULL && cmdr_name[0] != '\0') {
        bool changed = (strcmp(player_commanders[seat], cmdr_name) != 0);
        if (changed) {
            player_art_img_ready[seat] = false;
        }
        snprintf(player_commanders[seat], COMMANDER_NAME_LEN, "%s", cmdr_name);
        if (art_url != NULL && art_url[0] != '\0') {
            snprintf(player_commander_art_urls[seat], SCRYFALL_URL_LEN, "%s", art_url);
        } else if (changed) {
            player_commander_art_urls[seat][0] = '\0';
        }
        player_commander_color[seat] = color_idx % CUSTOM_COLOR_COUNT;
        player_has_commander_bg[seat] = true;
        player_has_override[seat] = true;
        player_life_color[seat] = false;
        player_color_index[seat] = color_idx % CUSTOM_COLOR_COUNT;
        scryfall_fetch_for_seat(seat, cmdr_name, player_commander_art_urls[seat]);
    } else {
        player_commanders[seat][0] = '\0';
        player_commander_art_urls[seat][0] = '\0';
        player_has_commander_bg[seat] = false;
        player_art_img_ready[seat] = false;
    }

    if (save_to_profile) {
        player_cmdr_borrowed[seat] = false;
        save_current_seat_profile(seat);
    }
    net_sync_commit_commanders();

    refresh_player_ui();
}

void set_seat_commander(int seat, const char *cmdr_name, uint8_t color_idx, bool save_to_profile)
{
    set_seat_commander_with_url(seat, cmdr_name, NULL, color_idx, save_to_profile);
}

void clear_seat_commander(int seat)
{
    set_seat_commander_with_url(seat, "", "", 0, true);
}

void load_profile_into_seat(int profile_idx, int seat)
{
    const saved_profile_t *p;
    if (profile_idx < 0 || profile_idx >= MAX_SAVED_PROFILES) return;
    if (seat < 0 || seat >= MAX_DISPLAY_PLAYERS) return;
    if (!db.profiles[profile_idx].in_use) return;

    p = &db.profiles[profile_idx];
    snprintf(player_names[seat], sizeof(player_names[seat]), "%s", p->name);
    net_sync_commit_names();

    if (p->commander[0] != '\0') {
        set_seat_commander_with_url(seat, p->commander, p->art_crop_url, p->color_index, false);
    } else {
        player_commanders[seat][0] = '\0';
        player_commander_art_urls[seat][0] = '\0';
        player_has_commander_bg[seat] = false;
        player_art_img_ready[seat] = false;
        player_has_override[seat] = true;
        player_life_color[seat] = false;
        player_color_index[seat] = p->color_index % CUSTOM_COLOR_COUNT;
        refresh_player_ui();
    }
    refresh_select_ui();
    refresh_damage_ui();
}

// ---------- match stat tracking (with freeze & undo rollback) ----------
void stats_match_started(void)
{
    match_start_tick = lv_tick_get();
    match_timer_frozen = false;
    match_frozen_sec = 0;
    match_recorded_this_game = false;
}

void stats_match_ended(void)
{
    if (!match_timer_frozen) {
        match_frozen_sec = lv_tick_elaps(match_start_tick) / 1000;
        match_timer_frozen = true;
    }
}

void stats_match_resumed(void)
{
    match_timer_frozen = false;
}

uint32_t stats_get_match_elapsed_sec(void)
{
    if (match_timer_frozen) return match_frozen_sec;
    return lv_tick_elaps(match_start_tick) / 1000;
}

static uint16_t synced_to_games[4] = {0, 0, 0, 0};
static uint16_t synced_to_wins[4]  = {0, 0, 0, 0};
static bool has_synced_to = false;

/* Generates a 60-bit random Crockford Base32 MatchID ("M-XXXX-XXXX-XXXX",
   32^12 = 1.15 quintillion variations) using ESP32-S3 hardware TRNG esp_random(). */
static void generate_random_match_id(char *out, size_t out_sz)
{
    static const char k_b32[33] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";
    if (out == NULL || out_sz < 17) return;
    for (int attempt = 0; attempt < 8; attempt++) {
        uint32_t r0 = esp_random();
        uint32_t r1 = esp_random();
        char c[12];
        for (int i = 0; i < 6; i++) c[i]     = k_b32[(r0 >> (i * 5)) & 31U];
        for (int i = 0; i < 6; i++) c[6 + i] = k_b32[(r1 >> (i * 5)) & 31U];
        snprintf(out, out_sz, "M-%c%c%c%c-%c%c%c%c-%c%c%c%c",
                 c[0], c[1], c[2], c[3],
                 c[4], c[5], c[6], c[7],
                 c[8], c[9], c[10], c[11]);
        bool dup = false;
        if (db_ptr != NULL) {
            for (int i = 0; i < (int)db.match_count && i < MAX_MATCH_HISTORY; i++) {
                if (strcmp(db.match_ids[i], out) == 0) { dup = true; break; }
            }
        }
        if (!dup) return;
    }
}

void stats_record_match_win(int winner_seat)
{
    int track = nvs_get_players_to_track();
    match_record_t rec;

    if (match_recorded_this_game) return;
    if (winner_seat < 0 || winner_seat >= MAX_DISPLAY_PLAYERS) return;

    match_recorded_this_game = true;
    /* In multi-knob ESP-NOW games, only the Host logs to Google Sheets to prevent duplicates */
    if (net_sync_status() != NET_SYNC_OFF && !net_sync_is_host()) return;
    memset(&rec, 0, sizeof(rec));
    rec.duration_sec = stats_get_match_elapsed_sec();
    rec.final_turn = (uint16_t)((game_turn_number > 0) ? game_turn_number : 1);
    rec.player_count = (uint8_t)track;
    rec.winner_index = (uint8_t)winner_seat;
    snprintf(rec.winner_name, sizeof(rec.winner_name), "%s", player_names[winner_seat]);
    snprintf(rec.winner_commander, sizeof(rec.winner_commander), "%s", player_commanders[winner_seat]);

    for (int i = 0; i < track && i < MAX_DISPLAY_PLAYERS; i++) {
        snprintf(rec.players[i], sizeof(rec.players[i]), "%s", player_names[i]);
        snprintf(rec.commanders[i], sizeof(rec.commanders[i]), "%s", player_commanders[i]);

        if (!player_cmdr_borrowed[i] &&
            player_commanders[i][0] != '\0' &&
            !is_default_player_name(player_names[i])) {
            save_current_seat_profile(i);
        }

        int pslot = find_profile_by_name(player_names[i]);
        if (pslot >= 0) {
            db.profiles[pslot].games_played++;
            if (i == winner_seat) {
                db.profiles[pslot].wins++;
            }
        }
    }

    uint8_t finish_to[4] = {0, 0, 0, 0};
    game_get_finish_turn_orders(winner_seat, track, finish_to);

    char new_mid[MATCH_ID_LEN] = {0};
    generate_random_match_id(new_mid, sizeof(new_mid));

    int keep = (db.match_count < MAX_MATCH_HISTORY) ? db.match_count : (MAX_MATCH_HISTORY - 1);
    for (int i = keep; i > 0; i--) {
        db.matches[i] = db.matches[i - 1];
        memcpy(db.match_place_turn_order[i], db.match_place_turn_order[i - 1], 4);
        memcpy(db.match_ids[i], db.match_ids[i - 1], MATCH_ID_LEN);
    }
    db.matches[0] = rec;
    memcpy(db.match_place_turn_order[0], finish_to, 4);
    snprintf(db.match_ids[0], MATCH_ID_LEN, "%s", new_mid);
    if (db.match_count < MAX_MATCH_HISTORY) {
        db.match_count++;
    }
    db.total_matches_played++;
    if (has_synced_to && finish_to[0] >= 1 && finish_to[0] <= 4) {
        synced_to_wins[finish_to[0] - 1]++;
        int pc_n = (track > 4) ? 4 : track;
        if (pc_n < (int)finish_to[0]) pc_n = (int)finish_to[0];
        for (int s = 0; s < pc_n; s++) synced_to_games[s]++;
    }
    profiles_save_storage();
}

void stats_undo_current_match_win(void)
{
    if (!match_recorded_this_game) return;
    match_recorded_this_game = false;

    if (db.match_count > 0) {
        const match_record_t *m = &db.matches[0];
        for (int i = 0; i < m->player_count && i < MAX_DISPLAY_PLAYERS; i++) {
            int pslot = find_profile_by_name(m->players[i]);
            if (pslot >= 0) {
                if (db.profiles[pslot].games_played > 0) db.profiles[pslot].games_played--;
                if (i == m->winner_index && db.profiles[pslot].wins > 0) db.profiles[pslot].wins--;
            }
        }
        for (int i = 0; i + 1 < db.match_count; i++) {
            db.matches[i] = db.matches[i + 1];
            memcpy(db.match_place_turn_order[i], db.match_place_turn_order[i + 1], 4);
            memcpy(db.match_ids[i], db.match_ids[i + 1], MATCH_ID_LEN);
        }
        db.match_count--;
        memset(&db.matches[db.match_count], 0, sizeof(db.matches[0]));
        memset(db.match_place_turn_order[db.match_count], 0, 4);
        memset(db.match_ids[db.match_count], 0, MATCH_ID_LEN);
        if (db.total_matches_played > 0) db.total_matches_played--;
        profiles_save_storage();
    }
}

void stats_clear_history(void)
{
    db.match_count = 0;
    db.total_matches_played = 0;
    memset(db.matches, 0, sizeof(db.matches));
    memset(db.match_place_turn_order, 0, sizeof(db.match_place_turn_order));
    memset(db.match_ids, 0, sizeof(db.match_ids));
    for (int i = 0; i < MAX_SAVED_PROFILES; i++) {
        db.profiles[i].games_played = 0;
        db.profiles[i].wins = 0;
    }
    profiles_save_storage();
}

// ---------- Premium iOS UI helpers ----------
static lv_obj_t *make_card_row(lv_obj_t *parent, lv_coord_t w, lv_coord_t h,
                               lv_coord_t x, lv_coord_t y, uint32_t accent_hex,
                               lv_event_cb_t cb, void *user_data)
{
    lv_obj_t *btn = lv_btn_create(parent);
    lv_obj_remove_style_all(btn);
    lv_obj_clear_flag(btn, LV_OBJ_FLAG_PRESS_LOCK);
    lv_obj_set_size(btn, w, h);
    lv_obj_set_pos(btn, x, y);
    ff6_style_btn(btn, 8);
    if (cb != NULL) {
        lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, user_data);
    }

    if (accent_hex != 0) {
        lv_obj_t *bar = make_plain_box(btn, 4, h - 18);
        lv_obj_set_style_radius(bar, 2, 0);
        lv_obj_set_style_bg_color(bar, lv_color_hex(accent_hex), 0);
        lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
        lv_obj_align(bar, LV_ALIGN_LEFT_MID, 8, 0);
    }

    return btn;
}

// ---------- Profiles & Player Previously-Used Commanders Screen ----------
static void event_save_seat_profile(lv_event_t *e)
{
    (void)e;
    save_current_seat_profile(menu_player);
    open_profiles_menu();
}

static void event_open_cmdr_from_profiles(lv_event_t *e)
{
    (void)e;
    open_commander_picker();
}

static void event_cancel_delete_profile(lv_event_t *e)
{
    (void)e;
    pending_delete_profile_idx = -1;
    if (prof_del_modal != NULL) lv_obj_add_flag(prof_del_modal, LV_OBJ_FLAG_HIDDEN);
}

static void event_confirm_delete_profile(lv_event_t *e)
{
    (void)e;
    int idx = pending_delete_profile_idx;
    pending_delete_profile_idx = -1;
    if (prof_del_modal != NULL) lv_obj_add_flag(prof_del_modal, LV_OBJ_FLAG_HIDDEN);
    if (idx >= 0 && idx < MAX_SAVED_PROFILES && db.profiles[idx].in_use) {
        memset(&db.profiles[idx], 0, sizeof(db.profiles[idx]));
        profiles_save_storage();
        open_profiles_menu();
    }
}

static void event_request_delete_profile(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (idx < 0 || idx >= MAX_SAVED_PROFILES || !db.profiles[idx].in_use) return;
    pending_delete_profile_idx = idx;
    if (lbl_prof_del_msg != NULL) {
        char msg[48];
        snprintf(msg, sizeof(msg), "Delete \"%s\"?", db.profiles[idx].name);
        lv_label_set_text(lbl_prof_del_msg, msg);
    }
    if (prof_del_modal != NULL) {
        lv_obj_clear_flag(prof_del_modal, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(prof_del_modal);
    }
}

static void event_load_saved_profile(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (idx < 0 || idx >= MAX_SAVED_PROFILES || !db.profiles[idx].in_use) return;

    /* Immediately load player name & color */
    snprintf(player_names[menu_player], sizeof(player_names[menu_player]), "%s", db.profiles[idx].name);
    net_sync_commit_names();
    player_has_override[menu_player] = true;
    player_life_color[menu_player] = false;
    player_color_index[menu_player] = db.profiles[idx].color_index % CUSTOM_COLOR_COUNT;
    refresh_select_ui();
    refresh_damage_ui();

    /* Always open deck picker so the player can pick their own deck, search a new one, or borrow a friend's deck */
    open_profile_decks_screen(idx);
    return;

    if (profiles_opened_from_setup) {
        profiles_opened_from_setup = false;
        open_table_setup_screen();
    } else {
        back_to_main();
    }
}

static void open_borrow_commander_screen(int borrower_profile_idx);

static void event_pick_borrowed_deck(lv_event_t *e)
{
    int packed = (int)(intptr_t)lv_event_get_user_data(e);
    if (packed == -1) {
        if (selected_profile_idx >= 0 && selected_profile_idx < MAX_SAVED_PROFILES) {
            open_profile_decks_screen(selected_profile_idx);
        } else {
            open_commander_picker();
        }
        return;
    }
    int owner_idx = (packed >> 8) & 0xFF;
    int deck_idx  = packed & 0xFF;
    if (owner_idx < 0 || owner_idx >= MAX_SAVED_PROFILES) return;
    const saved_profile_t *owner = &db.profiles[owner_idx];
    if (!owner->in_use || deck_idx < 0 || deck_idx >= owner->commander_count) return;
    const saved_commander_t *c = &owner->commanders[deck_idx];

    /* Mark borrowed so art callback never writes this deck into the borrower's commander slots */
    player_cmdr_borrowed[menu_player] = true;
    set_seat_commander_with_url(menu_player, c->name, c->art_crop_url, c->color_index, false);

    if (profiles_opened_from_setup) {
        profiles_opened_from_setup = false;
        open_table_setup_screen();
    } else {
        back_to_main();
    }
}

static void open_borrow_commander_screen(int borrower_profile_idx)
{
    char buf[52];
    int y = 0;
    int shown = 0;
    const char *borrower_name = (borrower_profile_idx >= 0 && borrower_profile_idx < MAX_SAVED_PROFILES &&
                                 db.profiles[borrower_profile_idx].in_use)
                                    ? db.profiles[borrower_profile_idx].name
                                    : player_names[menu_player];

    if (lbl_decks_header != NULL) {
        snprintf(buf, sizeof(buf), "Borrow (%s)", borrower_name);
        lv_label_set_text(lbl_decks_header, buf);
    }
    if (decks_list_box == NULL) return;
    lv_obj_clean(decks_list_box);

    /* Back row */
    {
        lv_obj_t *row = make_card_row(decks_list_box, 234, 36, 0, (lv_coord_t)y,
                                      IOS_BORDER, event_pick_borrowed_deck, (void *)(intptr_t)-1);
        lv_obj_t *nl = lv_label_create(row);
        lv_label_set_text(nl, LV_SYMBOL_LEFT " Back to Decks");
        lv_obj_set_style_text_color(nl, lv_color_hex(IOS_SUBTEXT), 0);
        lv_obj_set_style_text_font(nl, &lv_font_montserrat_14, 0);
        lv_obj_align(nl, LV_ALIGN_LEFT_MID, 14, 0);
        y += 42;
    }

    for (int pi = 0; pi < MAX_SAVED_PROFILES; pi++) {
        if (!db.profiles[pi].in_use) continue;
        if (pi == borrower_profile_idx) continue;
        if (strcmp(db.profiles[pi].name, borrower_name) == 0) continue;
        const saved_profile_t *owner = &db.profiles[pi];
        int cnt = (owner->commander_count <= MAX_PROFILE_COMMANDERS)
                      ? owner->commander_count
                      : MAX_PROFILE_COMMANDERS;
        for (int ci = 0; ci < cnt; ci++) {
            const saved_commander_t *c = &owner->commanders[ci];
            if (c->name[0] == '\0') continue;
            lv_color_t sw = get_custom_color_vib(c->color_index, LIFE_VIB_MID);
            int packed = ((pi & 0xFF) << 8) | (ci & 0xFF);

            lv_obj_t *row = make_card_row(decks_list_box, 234, 48, 0, (lv_coord_t)y,
                                          0, event_pick_borrowed_deck, (void *)(intptr_t)packed);

            lv_obj_t *bar = make_plain_box(row, 4, 30);
            lv_obj_set_style_radius(bar, 2, 0);
            lv_obj_set_style_bg_color(bar, sw, 0);
            lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
            lv_obj_align(bar, LV_ALIGN_LEFT_MID, 8, 0);

            lv_obj_t *nl = lv_label_create(row);
            lv_label_set_text(nl, c->name);
            lv_label_set_long_mode(nl, LV_LABEL_LONG_CLIP);
            lv_obj_set_width(nl, 204);
            lv_obj_set_style_text_color(nl, lv_color_white(), 0);
            lv_obj_set_style_text_font(nl, &lv_font_montserrat_14, 0);
            lv_obj_align(nl, LV_ALIGN_LEFT_MID, 18, -8);

            lv_obj_t *ol = lv_label_create(row);
            snprintf(buf, sizeof(buf), "from %s", owner->name);
            lv_label_set_text(ol, buf);
            lv_label_set_long_mode(ol, LV_LABEL_LONG_CLIP);
            lv_obj_set_width(ol, 204);
            lv_obj_set_style_text_color(ol, lv_color_hex(IOS_GOLD), 0);
            lv_obj_set_style_text_font(ol, &lv_font_montserrat_12, 0);
            lv_obj_align(ol, LV_ALIGN_LEFT_MID, 18, 10);

            y += 54;
            shown++;
        }
    }

    if (shown == 0) {
        lv_obj_t *empty = lv_label_create(decks_list_box);
        lv_label_set_text(empty, "No other players have\nsaved decks yet.");
        lv_obj_set_style_text_color(empty, lv_color_hex(IOS_SUBTEXT), 0);
        lv_obj_set_style_text_font(empty, &lv_font_montserrat_14, 0);
        lv_obj_set_style_text_align(empty, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(empty, LV_ALIGN_TOP_MID, 0, y + 12);
    }

    load_screen_if_needed(screen_profile_decks);
}

static void event_pick_profile_deck(lv_event_t *e)
{
    int deck_idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (selected_profile_idx < 0 || selected_profile_idx >= MAX_SAVED_PROFILES) return;
    const saved_profile_t *p = &db.profiles[selected_profile_idx];

    if (deck_idx >= 0 && deck_idx < p->commander_count) {
        const saved_commander_t *c = &p->commanders[deck_idx];
        set_seat_commander_with_url(menu_player, c->name, c->art_crop_url, c->color_index, true);
    } else if (deck_idx == -1) {
        /* No commander */
        clear_seat_commander(menu_player);
    } else if (deck_idx == -2) {
        /* Search new commander */
        if (profiles_opened_from_setup) {
            profiles_opened_from_setup = false;
            open_seat_editor(menu_player);
            editor_field = 1;
            refresh_seat_editor_fields();
            editor_set_keyboard_visible(false);
            return;
        } else {
            open_commander_custom();
            return;
        }
    } else if (deck_idx == -3) {
        open_borrow_commander_screen(selected_profile_idx);
        return;
    }

    if (profiles_opened_from_setup) {
        profiles_opened_from_setup = false;
        open_table_setup_screen();
    } else {
        back_to_main();
    }
}

static void event_delete_profile_deck(lv_event_t *e)
{
    int deck_idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (selected_profile_idx < 0 || selected_profile_idx >= MAX_SAVED_PROFILES) return;
    saved_profile_t *p = &db.profiles[selected_profile_idx];
    if (deck_idx < 0 || deck_idx >= p->commander_count) return;

    char removed_name[COMMANDER_NAME_LEN];
    snprintf(removed_name, sizeof(removed_name), "%s", p->commanders[deck_idx].name);

    for (int i = deck_idx; i + 1 < p->commander_count && i + 1 < MAX_PROFILE_COMMANDERS; i++) {
        p->commanders[i] = p->commanders[i + 1];
    }
    if (p->commander_count > 0) {
        p->commander_count--;
        memset(&p->commanders[p->commander_count], 0, sizeof(p->commanders[0]));
    }

    if (strcmp(p->commander, removed_name) == 0) {
        if (p->commander_count > 0) {
            snprintf(p->commander, sizeof(p->commander), "%s", p->commanders[0].name);
            snprintf(p->art_crop_url, sizeof(p->art_crop_url), "%s", p->commanders[0].art_crop_url);
            p->color_index = p->commanders[0].color_index;
        } else {
            p->commander[0] = '\0';
            p->art_crop_url[0] = '\0';
        }
    }

    profiles_save_storage();
    open_profile_decks_screen(selected_profile_idx);
}

void open_profile_decks_screen(int profile_idx)
{
    char buf[48];
    int y = 0;

    if (profile_idx < 0 || profile_idx >= MAX_SAVED_PROFILES) return;
    selected_profile_idx = profile_idx;
    const saved_profile_t *p = &db.profiles[profile_idx];

    if (lbl_decks_header != NULL) {
        snprintf(buf, sizeof(buf), "%s's Decks", p->name);
        lv_label_set_text(lbl_decks_header, buf);
    }

    if (decks_list_box != NULL) {
        lv_obj_clean(decks_list_box);

        int cnt = (p->commander_count <= MAX_PROFILE_COMMANDERS)
                      ? p->commander_count
                      : MAX_PROFILE_COMMANDERS;

        for (int i = 0; i < cnt; i++) {
            const saved_commander_t *c = &p->commanders[i];
            if (c->name[0] == '\0') continue;
            lv_color_t sw = get_custom_color_vib(c->color_index, LIFE_VIB_MID);

            lv_obj_t *row = make_card_row(decks_list_box, 192, 44, 0, (lv_coord_t)y,
                                          0, event_pick_profile_deck, (void *)(intptr_t)i);

            lv_obj_t *bar = make_plain_box(row, 4, 26);
            lv_obj_set_style_radius(bar, 2, 0);
            lv_obj_set_style_bg_color(bar, sw, 0);
            lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
            lv_obj_align(bar, LV_ALIGN_LEFT_MID, 8, 0);

            lv_obj_t *nl = lv_label_create(row);
            lv_label_set_text(nl, c->name);
            lv_label_set_long_mode(nl, LV_LABEL_LONG_CLIP);
            lv_obj_set_width(nl, 162);
            lv_obj_set_style_text_color(nl, lv_color_white(), 0);
            lv_obj_set_style_text_font(nl, &lv_font_montserrat_14, 0);
            lv_obj_align(nl, LV_ALIGN_LEFT_MID, 18, 0);

            /* Red trash button to remove this commander from the player's profile */
            lv_obj_t *del = lv_btn_create(decks_list_box);
            lv_obj_remove_style_all(del);
            lv_obj_clear_flag(del, LV_OBJ_FLAG_PRESS_LOCK);
            lv_obj_set_size(del, 36, 44);
            lv_obj_set_pos(del, 198, (lv_coord_t)y);
            lv_obj_set_style_radius(del, 12, 0);
            lv_obj_set_style_bg_color(del, lv_color_hex(0x3A1616), 0);
            lv_obj_set_style_bg_opa(del, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(del, 1, 0);
            lv_obj_set_style_border_color(del, lv_color_hex(IOS_RED), 0);
            lv_obj_add_event_cb(del, event_delete_profile_deck, LV_EVENT_CLICKED, (void *)(intptr_t)i);
            lv_obj_t *dl = lv_label_create(del);
            lv_label_set_text(dl, LV_SYMBOL_TRASH);
            lv_obj_set_style_text_color(dl, lv_color_hex(IOS_RED), 0);
            lv_obj_set_style_text_font(dl, &lv_font_montserrat_14, 0);
            lv_obj_center(dl);

            y += 50;
        }

        /* Action: Search a new commander for this player */
        {
            lv_obj_t *row = make_card_row(decks_list_box, 234, 40, 0, (lv_coord_t)y,
                                          IOS_BLUE, event_pick_profile_deck, (void *)(intptr_t)-2);
            lv_obj_t *nl = lv_label_create(row);
            lv_label_set_text(nl, LV_SYMBOL_PLUS " Search New Commander");
            lv_obj_set_style_text_color(nl, lv_color_hex(IOS_BLUE), 0);
            lv_obj_set_style_text_font(nl, &lv_font_montserrat_14, 0);
            lv_obj_align(nl, LV_ALIGN_LEFT_MID, 18, 0);
            y += 46;
        }

        /* Action: Borrow another player's commander (does not consume a deck slot) */
        {
            lv_obj_t *row = make_card_row(decks_list_box, 234, 40, 0, (lv_coord_t)y,
                                          IOS_GOLD, event_pick_profile_deck, (void *)(intptr_t)-3);
            lv_obj_t *nl = lv_label_create(row);
            lv_label_set_text(nl, LV_SYMBOL_SHUFFLE " Borrow Commander");
            lv_obj_set_style_text_color(nl, lv_color_hex(IOS_GOLD), 0);
            lv_obj_set_style_text_font(nl, &lv_font_montserrat_14, 0);
            lv_obj_align(nl, LV_ALIGN_LEFT_MID, 18, 0);
            y += 46;
        }

        /* Action: Load name only (no commander) */
        {
            lv_obj_t *row = make_card_row(decks_list_box, 234, 38, 0, (lv_coord_t)y,
                                          IOS_BORDER, event_pick_profile_deck, (void *)(intptr_t)-1);
            lv_obj_t *nl = lv_label_create(row);
            lv_label_set_text(nl, "No Commander (Name Only)");
            lv_obj_set_style_text_color(nl, lv_color_hex(IOS_SUBTEXT), 0);
            lv_obj_set_style_text_font(nl, &lv_font_montserrat_14, 0);
            lv_obj_align(nl, LV_ALIGN_LEFT_MID, 18, 0);
        }
    }

    load_screen_if_needed(screen_profile_decks);
}

static void refresh_profiles_menu_ui(void)
{
    char buf[64];
    int y = 0;
    int saved_count = 0;

    if (lbl_prof_header != NULL) {
        snprintf(buf, sizeof(buf), "Load Profile");
        lv_label_set_text(lbl_prof_header, buf);
    }

    if (lbl_prof_current != NULL) {
        if (player_commanders[menu_player][0] != '\0') {
            snprintf(buf, sizeof(buf), "%s - %s", player_names[menu_player], player_commanders[menu_player]);
        } else {
            snprintf(buf, sizeof(buf), "Seat %d (%s)", menu_player + 1, player_names[menu_player]);
        }
        lv_label_set_text(lbl_prof_current, buf);
    }

    if (prof_list_box == NULL) return;
    lv_obj_clean(prof_list_box);

    for (int i = 0; i < MAX_SAVED_PROFILES; i++) {
        if (!db.profiles[i].in_use) continue;
        saved_count++;
        const saved_profile_t *p = &db.profiles[i];
        lv_color_t swatch = get_custom_color_vib(p->color_index, LIFE_VIB_MID);

        lv_obj_t *row = make_card_row(prof_list_box, 192, 48, 0, (lv_coord_t)y,
                                      0, event_load_saved_profile, (void *)(intptr_t)i);

        lv_obj_t *del = lv_btn_create(prof_list_box);
        lv_obj_remove_style_all(del);
        lv_obj_clear_flag(del, LV_OBJ_FLAG_PRESS_LOCK);
        lv_obj_set_size(del, 36, 48);
        lv_obj_set_pos(del, 198, (lv_coord_t)y);
        ff6_style_danger_btn(del, 4);
        lv_obj_add_event_cb(del, event_request_delete_profile, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_t *dl = lv_label_create(del);
        lv_label_set_text(dl, LV_SYMBOL_TRASH);
        lv_obj_set_style_text_color(dl, lv_color_hex(FF6_TEXT), 0);
        lv_obj_set_style_text_font(dl, &lv_font_montserrat_14, 0);
        lv_obj_center(dl);

        lv_obj_t *dot = make_plain_box(row, 10, 10);
        lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(dot, swatch, 0);
        lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
        lv_obj_align(dot, LV_ALIGN_LEFT_MID, 12, 0);

        lv_obj_t *nlbl = lv_label_create(row);
        lv_label_set_text(nlbl, p->name);
        lv_obj_set_style_text_color(nlbl, lv_color_white(), 0);
        lv_obj_set_style_text_font(nlbl, &lv_font_montserrat_16, 0);
        lv_obj_align(nlbl, LV_ALIGN_LEFT_MID, 30, -8);

        lv_obj_t *clbl = lv_label_create(row);
        if (p->commander_count > 1) {
            snprintf(buf, sizeof(buf), "%u decks (%s)", (unsigned)p->commander_count, p->commander);
            lv_label_set_text(clbl, buf);
        } else {
            lv_label_set_text(clbl, p->commander[0] ? p->commander : "No saved decks");
        }
        lv_label_set_long_mode(clbl, LV_LABEL_LONG_CLIP);
        lv_obj_set_width(clbl, 140);
        lv_obj_set_style_text_color(clbl, lv_color_hex(IOS_SUBTEXT), 0);
        lv_obj_set_style_text_font(clbl, &lv_font_montserrat_12, 0);
        lv_obj_align(clbl, LV_ALIGN_LEFT_MID, 30, 10);

        lv_obj_t *wlbl = lv_label_create(row);
        snprintf(buf, sizeof(buf), "%uW/%uG", (unsigned)p->wins, (unsigned)p->games_played);
        lv_label_set_text(wlbl, buf);
        lv_obj_set_style_text_color(wlbl, lv_color_hex(IOS_GREEN), 0);
        lv_obj_set_style_text_font(wlbl, &lv_font_montserrat_12, 0);
        lv_obj_align(wlbl, LV_ALIGN_RIGHT_MID, -10, 0);

        y += 54;
    }

    if (saved_count == 0) {
        lv_obj_t *empty = lv_label_create(prof_list_box);
        lv_label_set_text(empty, "No saved profiles yet.\nSet a player name & commander\nto save automatically.");
        lv_obj_set_style_text_color(empty, lv_color_hex(IOS_SUBTEXT), 0);
        lv_obj_set_style_text_font(empty, &lv_font_montserrat_14, 0);
        lv_obj_set_style_text_align(empty, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(empty, LV_ALIGN_TOP_MID, 0, 18);
    }
}

void open_profiles_menu(void)
{
    refresh_profiles_menu_ui();
    load_screen_if_needed(screen_profiles_menu);
}

// ---------- Commander Picker Screen ----------
static void event_pick_preset_cmdr(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (idx < 0 || idx >= CMDR_PRESET_COUNT) return;
    set_seat_commander(menu_player, cmdr_presets[idx].name, cmdr_presets[idx].color_idx, true);
    if (profiles_opened_from_setup) {
        profiles_opened_from_setup = false;
        open_table_setup_screen();
    } else {
        back_to_main();
    }
}

static void event_clear_seat_cmdr(lv_event_t *e)
{
    (void)e;
    clear_seat_commander(menu_player);
    if (profiles_opened_from_setup) {
        profiles_opened_from_setup = false;
        open_table_setup_screen();
    } else {
        back_to_main();
    }
}

static void event_open_custom_cmdr(lv_event_t *e)
{
    (void)e;
    open_commander_custom();
}

static void event_open_borrow_from_picker(lv_event_t *e)
{
    (void)e;
    selected_profile_idx = find_profile_by_name(player_names[menu_player]);
    open_borrow_commander_screen(selected_profile_idx);
}

static void refresh_commander_picker_ui(void)
{
    char buf[40];
    int y = 0;

    if (lbl_cmdr_header != NULL) {
        snprintf(buf, sizeof(buf), "%s Cmdr", player_names[menu_player]);
        lv_label_set_text(lbl_cmdr_header, buf);
    }

    if (cmdr_list_box == NULL) return;
    lv_obj_clean(cmdr_list_box);

    {
        lv_obj_t *row = make_card_row(cmdr_list_box, 234, 42, 0, (lv_coord_t)y,
                                      IOS_BLUE, event_open_custom_cmdr, NULL);
        lv_obj_t *lbl = lv_label_create(row);
        lv_label_set_text(lbl, LV_SYMBOL_EDIT " Search Scryfall...");
        lv_obj_set_style_text_color(lbl, lv_color_hex(IOS_BLUE), 0);
        lv_obj_set_style_text_font(lbl, &lv_font_montserrat_14, 0);
        lv_obj_align(lbl, LV_ALIGN_LEFT_MID, 18, 0);
        y += 48;
    }

    {
        lv_obj_t *row = make_card_row(cmdr_list_box, 234, 42, 0, (lv_coord_t)y,
                                      IOS_GOLD, event_open_borrow_from_picker, NULL);
        lv_obj_t *lbl = lv_label_create(row);
        lv_label_set_text(lbl, LV_SYMBOL_SHUFFLE " Borrow Commander");
        lv_obj_set_style_text_color(lbl, lv_color_hex(IOS_GOLD), 0);
        lv_obj_set_style_text_font(lbl, &lv_font_montserrat_14, 0);
        lv_obj_align(lbl, LV_ALIGN_LEFT_MID, 18, 0);
        y += 48;
    }

    if (player_commanders[menu_player][0] != '\0') {
        lv_obj_t *row = make_card_row(cmdr_list_box, 234, 40, 0, (lv_coord_t)y,
                                      IOS_RED, event_clear_seat_cmdr, NULL);
        lv_obj_t *lbl = lv_label_create(row);
        lv_label_set_text(lbl, LV_SYMBOL_CLOSE " Clear Commander");
        lv_obj_set_style_text_color(lbl, lv_color_hex(IOS_RED), 0);
        lv_obj_set_style_text_font(lbl, &lv_font_montserrat_14, 0);
        lv_obj_align(lbl, LV_ALIGN_LEFT_MID, 18, 0);
        y += 46;
    }

    for (int i = 0; i < CMDR_PRESET_COUNT; i++) {
        lv_color_t c = get_custom_color_vib(cmdr_presets[i].color_idx, LIFE_VIB_MID);
        lv_obj_t *row = make_card_row(cmdr_list_box, 234, 44, 0, (lv_coord_t)y,
                                      0, event_pick_preset_cmdr, (void *)(intptr_t)i);

        lv_obj_t *bar = make_plain_box(row, 4, 26);
        lv_obj_set_style_radius(bar, 2, 0);
        lv_obj_set_style_bg_color(bar, c, 0);
        lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
        lv_obj_align(bar, LV_ALIGN_LEFT_MID, 8, 0);

        lv_obj_t *nlbl = lv_label_create(row);
        lv_label_set_text(nlbl, cmdr_presets[i].name);
        lv_label_set_long_mode(nlbl, LV_LABEL_LONG_CLIP);
        lv_obj_set_width(nlbl, 164);
        lv_obj_set_style_text_color(nlbl, lv_color_white(), 0);
        lv_obj_set_style_text_font(nlbl, &lv_font_montserrat_14, 0);
        lv_obj_align(nlbl, LV_ALIGN_LEFT_MID, 18, 0);

        lv_obj_t *idlbl = lv_label_create(row);
        lv_label_set_text(idlbl, cmdr_presets[i].identity);
        lv_obj_set_style_text_color(idlbl, lv_color_hex(IOS_SUBTEXT), 0);
        lv_obj_set_style_text_font(idlbl, &lv_font_montserrat_12, 0);
        lv_obj_align(idlbl, LV_ALIGN_RIGHT_MID, -8, 0);

        y += 50;
    }
}

void open_commander_picker(void)
{
    refresh_commander_picker_ui();
    load_screen_if_needed(screen_commander_picker);
}

// ---------- Custom Commander Scryfall Search Screen (with Hide/Show Keyboard + Multi-Results) ----------
static void refresh_custom_cmdr_label(void)
{
    knobby_kb_set_text(custom_kb, custom_cmdr_buf);
    if (lbl_cmdr_custom_text == NULL) return;
    if (custom_cmdr_buf[0] == '\0') {
        lv_label_set_text(lbl_cmdr_custom_text, "Type card name...");
        lv_obj_set_style_text_color(lbl_cmdr_custom_text, lv_color_hex(IOS_HINT), 0);
    } else {
        lv_label_set_text(lbl_cmdr_custom_text, custom_cmdr_buf);
        lv_obj_set_style_text_color(lbl_cmdr_custom_text, lv_color_white(), 0);
    }
}

static void custom_set_keyboard_visible(bool show)
{
    custom_kb_visible = show;
    knobby_kb_set_visible(custom_kb, show);
    if (show) knobby_kb_set_text(custom_kb, custom_cmdr_buf);
    if (custom_results_box != NULL) {
        if (show) lv_obj_add_flag(custom_results_box, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_clear_flag(custom_results_box, LV_OBJ_FLAG_HIDDEN);
    }
    if (lbl_custom_kb_toggle != NULL) {
        lv_label_set_text(lbl_custom_kb_toggle, show ? "Hide KB" : "Show KB");
    }
}

static void event_custom_kb_toggle(lv_event_t *e)
{
    (void)e;
    if (custom_kb_visible) {
        refresh_custom_results_list();
    }
    custom_set_keyboard_visible(!custom_kb_visible);
}

static void event_custom_pick_result(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (idx < 0 || idx >= sf_result_count) return;
    const scryfall_result_t *r = &sf_results[idx];
    set_seat_commander_with_url(menu_player, r->name, r->art_crop_url, r->color_index, true);
    if (profiles_opened_from_setup) {
        profiles_opened_from_setup = false;
        open_table_setup_screen();
    } else {
        back_to_main();
    }
}

static void refresh_custom_results_list(void)
{
    int y = 0;
    if (custom_results_box == NULL) return;
    lv_obj_clean(custom_results_box);

    if (sf_result_count == 0) {
        lv_obj_t *empty = lv_label_create(custom_results_box);
        lv_label_set_text(empty, "Type a name & tap Search\nto see Scryfall commanders.");
        lv_obj_set_style_text_color(empty, lv_color_hex(IOS_SUBTEXT), 0);
        lv_obj_set_style_text_font(empty, &lv_font_montserrat_14, 0);
        lv_obj_set_style_text_align(empty, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(empty, LV_ALIGN_TOP_MID, 0, 24);
        return;
    }

    for (int i = 0; i < sf_result_count; i++) {
        const scryfall_result_t *r = &sf_results[i];
        lv_color_t c = get_custom_color_vib(r->color_index, LIFE_VIB_MID);
        lv_obj_t *row = make_card_row(custom_results_box, 232, 42, 0, (lv_coord_t)y,
                                      0, event_custom_pick_result, (void *)(intptr_t)i);

        lv_obj_t *bar = make_plain_box(row, 4, 24);
        lv_obj_set_style_radius(bar, 2, 0);
        lv_obj_set_style_bg_color(bar, c, 0);
        lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
        lv_obj_align(bar, LV_ALIGN_LEFT_MID, 8, 0);

        lv_obj_t *nl = lv_label_create(row);
        lv_label_set_text(nl, r->name);
        lv_label_set_long_mode(nl, LV_LABEL_LONG_CLIP);
        lv_obj_set_width(nl, 168);
        lv_obj_set_style_text_color(nl, lv_color_white(), 0);
        lv_obj_set_style_text_font(nl, &lv_font_montserrat_14, 0);
        lv_obj_align(nl, LV_ALIGN_LEFT_MID, 18, 0);

        lv_obj_t *id = lv_label_create(row);
        lv_label_set_text(id, r->identity);
        lv_obj_set_style_text_color(id, lv_color_hex(IOS_SUBTEXT), 0);
        lv_obj_set_style_text_font(id, &lv_font_montserrat_12, 0);
        lv_obj_align(id, LV_ALIGN_RIGHT_MID, -8, 0);

        y += 48;
    }
}

static void event_cmdr_key_tap(lv_event_t *e)
{
    char ch = (char)(intptr_t)lv_event_get_user_data(e);
    size_t len = strlen(custom_cmdr_buf);
    if (len + 1 < COMMANDER_NAME_LEN) {
        if (len == 0 && ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
        custom_cmdr_buf[len] = ch;
        custom_cmdr_buf[len + 1] = '\0';
        refresh_custom_cmdr_label();
    }
}

static void event_cmdr_key_bksp(lv_event_t *e)
{
    (void)e;
    size_t len = strlen(custom_cmdr_buf);
    if (len > 0) {
        custom_cmdr_buf[len - 1] = '\0';
        refresh_custom_cmdr_label();
    }
}

static void event_cmdr_key_space(lv_event_t *e)
{
    (void)e;
    size_t len = strlen(custom_cmdr_buf);
    if (len > 0 && len + 1 < COMMANDER_NAME_LEN) {
        custom_cmdr_buf[len] = ' ';
        custom_cmdr_buf[len + 1] = '\0';
        refresh_custom_cmdr_label();
    }
}

static void event_cmdr_custom_search(lv_event_t *e)
{
    (void)e;
    if (custom_cmdr_buf[0] == '\0') return;
    custom_set_keyboard_visible(false);
    if (lbl_cmdr_custom_status != NULL) {
        lv_label_set_text(lbl_cmdr_custom_status, "Searching Scryfall...");
        lv_obj_set_style_text_color(lbl_cmdr_custom_status, lv_color_hex(IOS_BLUE), 0);
    }
    scryfall_search_cards(menu_player, custom_cmdr_buf);
}

static void event_custom_focus_input(lv_event_t *e)
{
    (void)e;
    custom_set_keyboard_visible(true);
}

void open_commander_custom(void)
{
    snprintf(custom_cmdr_buf, sizeof(custom_cmdr_buf), "%s", player_commanders[menu_player]);
    sf_result_count = 0;
    if (lbl_cmdr_custom_title != NULL) {
        char tbuf[40];
        snprintf(tbuf, sizeof(tbuf), "%s Cmdr", player_names[menu_player]);
        lv_label_set_text(lbl_cmdr_custom_title, tbuf);
    }
    if (lbl_cmdr_custom_status != NULL) {
        lv_label_set_text(lbl_cmdr_custom_status, "Search Scryfall commanders");
        lv_obj_set_style_text_color(lbl_cmdr_custom_status, lv_color_hex(IOS_SUBTEXT), 0);
    }
    refresh_custom_cmdr_label();
    refresh_custom_results_list();
    custom_set_keyboard_visible(false);
    load_screen_if_needed(screen_commander_custom);
}

// ---------- Stats, Match History & Match Detail Screen ----------
static void format_duration_buf(uint32_t sec, char *buf, size_t sz)
{
    uint32_t h = sec / 3600;
    uint32_t m = (sec % 3600) / 60;
    uint32_t s = sec % 60;
    if (h > 0) {
        snprintf(buf, sz, "%lu:%02lu:%02lu", (unsigned long)h, (unsigned long)m, (unsigned long)s);
    } else {
        snprintf(buf, sz, "%lu:%02lu", (unsigned long)m, (unsigned long)s);
    }
}

static void refresh_stats_live_header(void)
{
    if (lbl_stats_live != NULL) {
        char dbuf[20];
        char lbuf[64];
        format_duration_buf(stats_get_match_elapsed_sec(), dbuf, sizeof(dbuf));
        snprintf(lbuf, sizeof(lbuf), "%s: %s  |  Turn %d",
                 match_timer_frozen ? "Final" : "Live", dbuf, game_turn_number);
        lv_label_set_text(lbl_stats_live, lbuf);
    }
}

static void stats_timer_cb(lv_timer_t *t)
{
    if (lv_scr_act() != screen_stats) {
        lv_timer_pause(t);
        return;
    }
    refresh_stats_live_header();
}

static void open_match_detail_by_idx(int idx);
static void refresh_stats_ui(void);

static void event_detail_fix_cancel(lv_event_t *e)
{
    (void)e;
    detail_fix_seat = -1;
    if (detail_fix_overlay != NULL) {
        lv_obj_add_flag(detail_fix_overlay, LV_OBJ_FLAG_HIDDEN);
    }
}

static void event_detail_fix_pick_profile(lv_event_t *e)
{
    int pslot = (int)(intptr_t)lv_event_get_user_data(e);
    if (detail_match_idx < 0 || detail_match_idx >= db.match_count) return;
    if (pslot < 0 || pslot >= MAX_SAVED_PROFILES || !db.profiles[pslot].in_use) return;

    match_record_t *m = &db.matches[detail_match_idx];
    if (detail_fix_seat < 0 || detail_fix_seat >= m->player_count || detail_fix_seat >= MAX_DISPLAY_PLAYERS) {
        event_detail_fix_cancel(NULL);
        return;
    }

    const char *old_name = m->players[detail_fix_seat];
    char picked_name[24];
    snprintf(picked_name, sizeof(picked_name), "%s", db.profiles[pslot].name);
    bool is_win = (detail_fix_seat == m->winner_index);

    if (strcasecmp(old_name, picked_name) != 0) {
        int old_slot = find_profile_by_name(old_name);
        if (old_slot >= 0 && old_slot < MAX_SAVED_PROFILES) {
            if (db.profiles[old_slot].games_played > 0) db.profiles[old_slot].games_played--;
            if (is_win && db.profiles[old_slot].wins > 0) db.profiles[old_slot].wins--;
        }
        db.profiles[pslot].games_played++;
        if (is_win) db.profiles[pslot].wins++;

        snprintf(m->players[detail_fix_seat], sizeof(m->players[detail_fix_seat]), "%s", picked_name);
        if (is_win) {
            snprintf(m->winner_name, sizeof(m->winner_name), "%s", picked_name);
        }
        profiles_save_storage();
    }

    detail_fix_seat = -1;
    if (detail_fix_overlay != NULL) {
        lv_obj_add_flag(detail_fix_overlay, LV_OBJ_FLAG_HIDDEN);
    }
    refresh_stats_ui();
    open_match_detail_by_idx(detail_match_idx);
}

static void event_detail_tap_seat(lv_event_t *e)
{
    int seat = (int)(intptr_t)lv_event_get_user_data(e);
    if (detail_match_idx < 0 || detail_match_idx >= db.match_count) return;
    if (detail_fix_overlay == NULL || detail_fix_list == NULL) return;

    const match_record_t *m = &db.matches[detail_match_idx];
    if (seat < 0 || seat >= m->player_count || seat >= MAX_DISPLAY_PLAYERS) return;

    detail_fix_seat = seat;
    if (lbl_detail_fix_title != NULL) {
        char tbuf[40];
        snprintf(tbuf, sizeof(tbuf), "Seat %d (%s)", seat + 1,
                 m->players[seat][0] ? m->players[seat] : "Empty");
        lv_label_set_text(lbl_detail_fix_title, tbuf);
    }

    lv_obj_clean(detail_fix_list);
    int y = 0;
    int added = 0;
    for (int i = 0; i < MAX_SAVED_PROFILES; i++) {
        if (!db.profiles[i].in_use) continue;
        if (is_default_player_name(db.profiles[i].name)) continue;

        /* Skip profiles already seated in a different seat of this match */
        bool in_other_seat = false;
        for (int s = 0; s < m->player_count && s < MAX_DISPLAY_PLAYERS; s++) {
            if (s != seat && strcasecmp(m->players[s], db.profiles[i].name) == 0) {
                in_other_seat = true;
                break;
            }
        }
        if (in_other_seat) continue;

        lv_obj_t *row = make_card_row(detail_fix_list, 208, 34, 0, (lv_coord_t)y,
                                      0, event_detail_fix_pick_profile, (void *)(intptr_t)i);
        lv_obj_t *nl = lv_label_create(row);
        lv_label_set_text(nl, db.profiles[i].name);
        lv_label_set_long_mode(nl, LV_LABEL_LONG_CLIP);
        lv_obj_set_width(nl, 184);
        lv_obj_set_style_text_color(nl, lv_color_white(), 0);
        lv_obj_set_style_text_font(nl, &lv_font_montserrat_14, 0);
        lv_obj_align(nl, LV_ALIGN_LEFT_MID, 14, 0);
        y += 38;
        added++;
    }

    if (added == 0) {
        lv_obj_t *empty = lv_label_create(detail_fix_list);
        lv_label_set_text(empty, "No saved profiles yet.\nAdd profiles from Setup.");
        lv_obj_set_style_text_color(empty, lv_color_hex(IOS_SUBTEXT), 0);
        lv_obj_set_style_text_font(empty, &lv_font_montserrat_12, 0);
        lv_obj_set_style_text_align(empty, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(empty, LV_ALIGN_TOP_MID, 0, 20);
    }

    lv_obj_scroll_to_y(detail_fix_list, 0, LV_ANIM_OFF);
    lv_obj_clear_flag(detail_fix_overlay, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(detail_fix_overlay);
}

static void open_match_detail_by_idx(int idx)
{
    const match_record_t *m;
    char dbuf[20];
    char meta[64];
    int y = 0;

    if (idx < 0 || idx >= db.match_count || screen_match_detail == NULL) return;
    detail_match_idx = idx;
    detail_fix_seat = -1;
    if (detail_fix_overlay != NULL) {
        lv_obj_add_flag(detail_fix_overlay, LV_OBJ_FLAG_HIDDEN);
    }
    m = &db.matches[idx];
    format_duration_buf(m->duration_sec, dbuf, sizeof(dbuf));

    if (lbl_detail_header != NULL) {
        char hbuf[40];
        snprintf(hbuf, sizeof(hbuf), "Winner: %s", m->winner_name);
        lv_label_set_text(lbl_detail_header, hbuf);
    }
    if (lbl_detail_meta != NULL) {
        snprintf(meta, sizeof(meta), "Turn %u  |  Length %s  |  %uP",
                 (unsigned)(m->final_turn ? m->final_turn : 1),
                 dbuf, (unsigned)m->player_count);
        lv_label_set_text(lbl_detail_meta, meta);
    }

    if (detail_list_box != NULL) {
        lv_obj_clean(detail_list_box);
        for (int p = 0; p < m->player_count && p < MAX_DISPLAY_PLAYERS; p++) {
            bool is_win = (p == m->winner_index);
            bool is_bad = is_default_player_name(m->players[p]);
            uint32_t accent = is_bad ? IOS_ORANGE : (is_win ? IOS_GOLD : IOS_BORDER);
            lv_obj_t *row = make_card_row(detail_list_box, 232, 42, 0, (lv_coord_t)y,
                                          accent, event_detail_tap_seat, (void *)(intptr_t)p);
            lv_obj_t *nl = lv_label_create(row);
            if (is_bad) {
                char bbuf[36];
                snprintf(bbuf, sizeof(bbuf), LV_SYMBOL_WARNING " %s",
                         m->players[p][0] ? m->players[p] : "Missing");
                lv_label_set_text(nl, bbuf);
                lv_obj_set_style_text_color(nl, lv_color_hex(IOS_ORANGE), 0);
            } else if (is_win) {
                char wbuf[28];
                snprintf(wbuf, sizeof(wbuf), LV_SYMBOL_OK " %s", m->players[p]);
                lv_label_set_text(nl, wbuf);
                lv_obj_set_style_text_color(nl, lv_color_hex(IOS_GOLD), 0);
            } else {
                lv_label_set_text(nl, m->players[p]);
                lv_obj_set_style_text_color(nl, lv_color_white(), 0);
            }
            lv_obj_set_style_text_font(nl, &lv_font_montserrat_14, 0);
            lv_obj_align(nl, LV_ALIGN_LEFT_MID, 16, -8);

            lv_obj_t *fixl = lv_label_create(row);
            lv_label_set_text(fixl, is_bad ? "Tap to fix" : "Edit");
            lv_obj_set_style_text_color(fixl, lv_color_hex(is_bad ? IOS_ORANGE : IOS_SUBTEXT), 0);
            lv_obj_set_style_text_font(fixl, &lv_font_montserrat_12, 0);
            lv_obj_align(fixl, LV_ALIGN_RIGHT_MID, -8, -8);

            lv_obj_t *cl = lv_label_create(row);
            lv_label_set_text(cl, m->commanders[p][0] ? m->commanders[p] : "No commander");
            lv_label_set_long_mode(cl, LV_LABEL_LONG_CLIP);
            lv_obj_set_width(cl, 200);
            lv_obj_set_style_text_color(cl, lv_color_hex(IOS_SUBTEXT), 0);
            lv_obj_set_style_text_font(cl, &lv_font_montserrat_12, 0);
            lv_obj_align(cl, LV_ALIGN_LEFT_MID, 16, 9);

            y += 46;
        }
    }

    load_screen_if_needed(screen_match_detail);
}

static void event_open_match_detail(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    open_match_detail_by_idx(idx);
}

static void refresh_stats_ui(void)
{
    char buf[96];
    int y = 0;

    refresh_stats_live_header();

    if (lbl_stats_summary != NULL) {
        uint32_t avg_sec = 0;
        if (db.match_count > 0) {
            uint64_t sum = 0;
            for (int i = 0; i < db.match_count; i++) sum += db.matches[i].duration_sec;
            avg_sec = (uint32_t)(sum / db.match_count);
        }
        char abuf[20];
        format_duration_buf(avg_sec, abuf, sizeof(abuf));
        snprintf(buf, sizeof(buf), "Matches: %u   Avg: %s",
                 (unsigned)db.total_matches_played, abuf);
        lv_label_set_text(lbl_stats_summary, buf);
        lv_obj_set_style_text_color(lbl_stats_summary, lv_color_hex(IOS_SUBTEXT), 0);
    }

    if (stats_list_box == NULL) return;
    lv_obj_clean(stats_list_box);

    if (db.match_count == 0) {
        lv_obj_t *empty = lv_label_create(stats_list_box);
        lv_label_set_text(empty, "No completed matches yet.\nWinners are saved automatically.");
        lv_obj_set_style_text_color(empty, lv_color_hex(IOS_SUBTEXT), 0);
        lv_obj_set_style_text_font(empty, &lv_font_montserrat_14, 0);
        lv_obj_set_style_text_align(empty, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(empty, LV_ALIGN_TOP_MID, 0, 22);
        return;
    }

    for (int i = 0; i < db.match_count; i++) {
        const match_record_t *m = &db.matches[i];
        char dbuf[20];
        char meta_buf[32];
        char line1[64];
        char line2[128];
        bool needs_fix = match_has_missing_player(m);

        format_duration_buf(m->duration_sec, dbuf, sizeof(dbuf));
        snprintf(meta_buf, sizeof(meta_buf), "T%u %s",
                 (unsigned)(m->final_turn ? m->final_turn : 1), dbuf);

        lv_obj_t *card = make_card_row(stats_list_box, 234, 58, 0, (lv_coord_t)y,
                                       needs_fix ? IOS_ORANGE : IOS_GOLD,
                                       event_open_match_detail, (void *)(intptr_t)i);

        if (needs_fix) {
            snprintf(line1, sizeof(line1), LV_SYMBOL_WARNING " %s Won", m->winner_name);
        } else if (m->winner_commander[0] != '\0') {
            snprintf(line1, sizeof(line1), "%s (%s)", m->winner_name, m->winner_commander);
        } else {
            snprintf(line1, sizeof(line1), "%s Won", m->winner_name);
        }

        lv_obj_t *l1 = lv_label_create(card);
        lv_label_set_text(l1, line1);
        lv_label_set_long_mode(l1, LV_LABEL_LONG_CLIP);
        lv_obj_set_width(l1, 146);
        lv_obj_set_style_text_color(l1, needs_fix ? lv_color_hex(IOS_ORANGE) : lv_color_white(), 0);
        lv_obj_set_style_text_font(l1, &lv_font_montserrat_14, 0);
        lv_obj_align(l1, LV_ALIGN_TOP_LEFT, 16, 8);

        lv_obj_t *tlbl = lv_label_create(card);
        lv_label_set_text(tlbl, meta_buf);
        lv_obj_set_style_text_color(tlbl, lv_color_hex(IOS_GREEN), 0);
        lv_obj_set_style_text_font(tlbl, &lv_font_montserrat_12, 0);
        lv_obj_align(tlbl, LV_ALIGN_TOP_RIGHT, -8, 9);

        line2[0] = '\0';
        size_t pos = 0;
        for (int p = 0; p < m->player_count && p < MAX_DISPLAY_PLAYERS; p++) {
            const char *entry = (m->commanders[p][0] != '\0') ? m->commanders[p] : m->players[p];
            if (p > 0 && pos + 4 < sizeof(line2)) {
                pos += (size_t)snprintf(line2 + pos, sizeof(line2) - pos, " / ");
            }
            if (pos + 2 < sizeof(line2)) {
                pos += (size_t)snprintf(line2 + pos, sizeof(line2) - pos, "%s", entry);
            }
        }

        lv_obj_t *l2 = lv_label_create(card);
        lv_label_set_text(l2, line2);
        lv_label_set_long_mode(l2, LV_LABEL_LONG_CLIP);
        lv_obj_set_width(l2, 208);
        lv_obj_set_style_text_color(l2, lv_color_hex(IOS_SUBTEXT), 0);
        lv_obj_set_style_text_font(l2, &lv_font_montserrat_12, 0);
        lv_obj_align(l2, LV_ALIGN_BOTTOM_LEFT, 16, -9);

        y += 64;
    }
}

typedef struct {
    char label[COMMANDER_NAME_LEN];
    uint16_t games;
    uint16_t wins;
    uint8_t color_index;
} stat_tally_t;

static int calc_win_pct(uint16_t wins, uint16_t games)
{
    if (games == 0) return -1;
    return (int)(((uint32_t)wins * 100u + (uint32_t)(games / 2u)) / (uint32_t)games);
}

static bool tally_is_better(uint16_t w_a, uint16_t g_a, uint16_t w_b, uint16_t g_b)
{
    if (g_a == 0) return false;
    if (g_b == 0) return true;
    uint32_t lhs = (uint32_t)w_a * (uint32_t)g_b;
    uint32_t rhs = (uint32_t)w_b * (uint32_t)g_a;
    if (lhs != rhs) return lhs > rhs;
    if (w_a != w_b) return w_a > w_b;
    return g_a > g_b;
}

static void tally_add(stat_tally_t *arr, int *count, int cap, const char *name, bool won)
{
    if (name == NULL || name[0] == '\0') return;
    for (int i = 0; i < *count; i++) {
        if (strcmp(arr[i].label, name) == 0) {
            arr[i].games++;
            if (won) arr[i].wins++;
            return;
        }
    }
    if (*count < cap) {
        stat_tally_t *t = &arr[*count];
        memset(t, 0, sizeof(*t));
        snprintf(t->label, sizeof(t->label), "%s", name);
        t->games = 1;
        t->wins = won ? 1 : 0;
        (*count)++;
    }
}

static void refresh_overall_stats_ui(void)
{
    static stat_tally_t *player_tallies = NULL;
    static stat_tally_t *cmdr_tallies = NULL;
    static stat_tally_t *prof_tallies = NULL;
    if (player_tallies == NULL) {
#if !defined(SIMULATOR) && !defined(__EMSCRIPTEN__)
        player_tallies = (stat_tally_t *)heap_caps_calloc(32, sizeof(stat_tally_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        cmdr_tallies   = (stat_tally_t *)heap_caps_calloc(32, sizeof(stat_tally_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        prof_tallies   = (stat_tally_t *)heap_caps_calloc(MAX_SAVED_PROFILES, sizeof(stat_tally_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
        player_tallies = (stat_tally_t *)calloc(32, sizeof(stat_tally_t));
        cmdr_tallies   = (stat_tally_t *)calloc(32, sizeof(stat_tally_t));
        prof_tallies   = (stat_tally_t *)calloc(MAX_SAVED_PROFILES, sizeof(stat_tally_t));
#endif
    }
    if (!player_tallies || !cmdr_tallies || !prof_tallies) return;
    int p_cnt = 0;
    int c_cnt = 0;
    int pr_cnt = 0;
    int best_p = -1;
    int best_c = -1;
    int y = 0;
    char buf[64];

    if (overall_stats_box == NULL) return;
    lv_obj_clean(overall_stats_box);

    /* 0. Win Rate by Starting Turn Order (1st..4th) */
    {
        int to_games[4] = {0, 0, 0, 0};
        int to_wins[4]  = {0, 0, 0, 0};
        int tracked = 0;
        if (has_synced_to) {
            for (int t = 0; t < 4; t++) {
                to_games[t] = (int)synced_to_games[t];
                to_wins[t]  = (int)synced_to_wins[t];
                tracked += to_wins[t];
            }
        } else {
            for (int m_idx = 0; m_idx < db.match_count; m_idx++) {
                uint8_t wto = db.match_place_turn_order[m_idx][0];
                if (wto >= 1 && wto <= 4) {
                    tracked++;
                    to_wins[wto - 1]++;
                    int pc_n = db.matches[m_idx].player_count;
                    if (pc_n > 4) pc_n = 4;
                    if (pc_n < (int)wto) pc_n = (int)wto;
                    for (int s = 0; s < pc_n; s++) to_games[s]++;
                }
            }
        }
        if (tracked > 0) {
            lv_obj_t *hdr = lv_label_create(overall_stats_box);
            lv_label_set_text(hdr, "WIN RATE BY TURN ORDER");
            lv_obj_set_style_text_color(hdr, lv_color_hex(FF6_GOLD), 0);
            lv_obj_set_style_text_font(hdr, &lv_font_montserrat_12, 0);
            lv_obj_set_pos(hdr, 6, (lv_coord_t)y);
            y += 18;
            static const char *to_labels[4] = {"1st Turn", "2nd Turn", "3rd Turn", "4th Turn"};
            for (int t = 0; t < 4; t++) {
                if (to_games[t] <= 0) continue;
                int pct = (to_wins[t] * 100 + to_games[t] / 2) / to_games[t];
                lv_obj_t *card = make_card_row(overall_stats_box, 232, 30, 0, (lv_coord_t)y, 0, NULL, NULL);
                lv_obj_t *lt = lv_label_create(card);
                lv_label_set_text(lt, to_labels[t]);
                lv_obj_set_style_text_color(lt, lv_color_hex(FF6_TEXT), 0);
                lv_obj_set_style_text_font(lt, &lv_font_montserrat_14, 0);
                lv_obj_align(lt, LV_ALIGN_LEFT_MID, 10, 0);

                lv_obj_t *lv = lv_label_create(card);
                snprintf(buf, sizeof(buf), "%d/%d (%d%%)", to_wins[t], to_games[t], pct);
                lv_label_set_text(lv, buf);
                lv_obj_set_style_text_color(lv, lv_color_hex(FF6_CYAN), 0);
                lv_obj_set_style_text_font(lv, &lv_font_montserrat_14, 0);
                lv_obj_align(lv, LV_ALIGN_RIGHT_MID, -10, 0);
                y += 34;
            }
            y += 6;
        }
    }

    /* 1. Aggregate player names & commanders from recorded matches */
    for (int m_idx = 0; m_idx < db.match_count; m_idx++) {
        const match_record_t *m = &db.matches[m_idx];
        for (int s = 0; s < m->player_count && s < MAX_DISPLAY_PLAYERS; s++) {
            const char *pname = m->players[s];
            if (pname[0] != '\0') {
                /* Avoid double-counting duplicate identical names within one match */
                bool dup_in_match = false;
                for (int prev = 0; prev < s; prev++) {
                    if (strcmp(m->players[prev], pname) == 0) {
                        dup_in_match = true;
                        break;
                    }
                }
                if (!dup_in_match) {
                    bool won = (strcmp(m->winner_name, pname) == 0);
                    tally_add(player_tallies, &p_cnt, 32, pname, won);
                }
            }
            if (m->commanders[s][0] != '\0') {
                bool won = (s == m->winner_index);
                tally_add(cmdr_tallies, &c_cnt, 32, m->commanders[s], won);
            }
        }
    }

    /* Fold in saved profiles (also handles history beyond MAX_MATCH_HISTORY) */
    for (int i = 0; i < MAX_SAVED_PROFILES; i++) {
        if (!db.profiles[i].in_use) continue;
        const saved_profile_t *sp = &db.profiles[i];
        uint16_t scanned_g = 0;
        uint16_t scanned_w = 0;
        int found_idx = -1;

        for (int j = 0; j < p_cnt; j++) {
            if (strcmp(player_tallies[j].label, sp->name) == 0) {
                found_idx = j;
                scanned_g = player_tallies[j].games;
                scanned_w = player_tallies[j].wins;
                break;
            }
        }

        uint16_t final_g = (sp->games_played > scanned_g) ? sp->games_played : scanned_g;
        uint16_t final_w = (sp->games_played > scanned_g) ? sp->wins : scanned_w;

        if (final_g > 0) {
            if (found_idx >= 0) {
                player_tallies[found_idx].games = final_g;
                player_tallies[found_idx].wins = final_w;
            } else if (p_cnt < 32) {
                memset(&player_tallies[p_cnt], 0, sizeof(player_tallies[p_cnt]));
                snprintf(player_tallies[p_cnt].label, sizeof(player_tallies[p_cnt].label), "%s", sp->name);
                player_tallies[p_cnt].games = final_g;
                player_tallies[p_cnt].wins = final_w;
                p_cnt++;
            }
        }

        memset(&prof_tallies[pr_cnt], 0, sizeof(prof_tallies[pr_cnt]));
        snprintf(prof_tallies[pr_cnt].label, sizeof(prof_tallies[pr_cnt].label), "%s", sp->name);
        prof_tallies[pr_cnt].games = final_g;
        prof_tallies[pr_cnt].wins = final_w;
        prof_tallies[pr_cnt].color_index = sp->color_index;
        pr_cnt++;
    }

    /* Fold in all-time Google Sheets synced tallies (covers history beyond on-device 40 matches) */
    for (int i = 0; i < db.synced_player_count && i < MAX_SYNCED_TALLIES; i++) {
        const synced_tally_t *st = &db.synced_players[i];
        if (st->name[0] == '\0' || st->games == 0) continue;
        int found = -1;
        for (int j = 0; j < p_cnt; j++) {
            if (strcmp(player_tallies[j].label, st->name) == 0) { found = j; break; }
        }
        if (found >= 0) {
            if (st->games > player_tallies[found].games) {
                player_tallies[found].games = st->games;
                player_tallies[found].wins = st->wins;
            }
        } else if (p_cnt < 32) {
            memset(&player_tallies[p_cnt], 0, sizeof(player_tallies[p_cnt]));
            snprintf(player_tallies[p_cnt].label, sizeof(player_tallies[p_cnt].label), "%s", st->name);
            player_tallies[p_cnt].games = st->games;
            player_tallies[p_cnt].wins = st->wins;
            p_cnt++;
        }
    }
    for (int i = 0; i < db.synced_cmdr_count && i < MAX_SYNCED_TALLIES; i++) {
        const synced_tally_t *st = &db.synced_cmdrs[i];
        if (st->name[0] == '\0' || st->games == 0) continue;
        int found = -1;
        for (int j = 0; j < c_cnt; j++) {
            if (strcmp(cmdr_tallies[j].label, st->name) == 0) { found = j; break; }
        }
        if (found >= 0) {
            if (st->games > cmdr_tallies[found].games) {
                cmdr_tallies[found].games = st->games;
                cmdr_tallies[found].wins = st->wins;
            }
        } else if (c_cnt < 32) {
            memset(&cmdr_tallies[c_cnt], 0, sizeof(cmdr_tallies[c_cnt]));
            snprintf(cmdr_tallies[c_cnt].label, sizeof(cmdr_tallies[c_cnt].label), "%s", st->name);
            cmdr_tallies[c_cnt].games = st->games;
            cmdr_tallies[c_cnt].wins = st->wins;
            c_cnt++;
        }
    }

    /* Best player & commander: require >= 3 games when available, ranked by
       Bayesian-weighted win rate (25% Commander pod prior: (w + 0.75) / (g + 3))
       so 1-0 decks don't skew the crown over proven multi-game decks. */
    const uint16_t min_q = 3;
    bool has_qual_p = false, has_qual_c = false;
    for (int i = 0; i < p_cnt; i++) {
        if (player_tallies[i].games >= min_q) { has_qual_p = true; break; }
    }
    for (int i = 0; i < c_cnt; i++) {
        if (cmdr_tallies[i].games >= min_q) { has_qual_c = true; break; }
    }

    for (int i = 0; i < p_cnt; i++) {
        if (has_qual_p && player_tallies[i].games < min_q) continue;
        if (best_p < 0) {
            best_p = i;
        } else {
            uint32_t lhs = (4u * (uint32_t)player_tallies[i].wins + 3u) * ((uint32_t)player_tallies[best_p].games + 3u);
            uint32_t rhs = (4u * (uint32_t)player_tallies[best_p].wins + 3u) * ((uint32_t)player_tallies[i].games + 3u);
            if (lhs > rhs || (lhs == rhs && player_tallies[i].wins > player_tallies[best_p].wins)) {
                best_p = i;
            }
        }
    }

    /* Sort all commanders descending: qualified (3+ games) first, then Bayesian 25% pod prior */
    for (int i = 0; i < c_cnt; i++) {
        for (int j = i + 1; j < c_cnt; j++) {
            bool qa = (cmdr_tallies[i].games >= min_q);
            bool qb = (cmdr_tallies[j].games >= min_q);
            bool swap = false;
            if (qb && !qa) {
                swap = true;
            } else if (qa == qb) {
                uint32_t lhs = (4u * (uint32_t)cmdr_tallies[j].wins + 3u) * ((uint32_t)cmdr_tallies[i].games + 3u);
                uint32_t rhs = (4u * (uint32_t)cmdr_tallies[i].wins + 3u) * ((uint32_t)cmdr_tallies[j].games + 3u);
                if (lhs > rhs || (lhs == rhs && cmdr_tallies[j].wins > cmdr_tallies[i].wins)) {
                    swap = true;
                }
            }
            if (swap) {
                stat_tally_t tmp = cmdr_tallies[i];
                cmdr_tallies[i] = cmdr_tallies[j];
                cmdr_tallies[j] = tmp;
            }
        }
    }
    best_c = (c_cnt > 0) ? 0 : -1;

    /* Sort saved profiles descending by win rate % */
    for (int i = 0; i < pr_cnt; i++) {
        for (int j = i + 1; j < pr_cnt; j++) {
            if (tally_is_better(prof_tallies[j].wins, prof_tallies[j].games,
                                prof_tallies[i].wins, prof_tallies[i].games)) {
                stat_tally_t tmp = prof_tallies[i];
                prof_tallies[i] = prof_tallies[j];
                prof_tallies[j] = tmp;
            }
        }
    }

    /* Card 1: Highest Win Rate by Player Name (%) */
    {
        lv_obj_t *card = make_card_row(overall_stats_box, 232, 52, 0, (lv_coord_t)y,
                                       IOS_GOLD, NULL, NULL);
        lv_obj_clear_flag(card, LV_OBJ_FLAG_CLICKABLE);

        lv_obj_t *k = lv_label_create(card);
        lv_label_set_text(k, "TOP PLAYER");
        lv_obj_set_style_text_color(k, lv_color_hex(IOS_GOLD), 0);
        lv_obj_set_style_text_font(k, &lv_font_montserrat_12, 0);
        lv_obj_align(k, LV_ALIGN_TOP_LEFT, 16, 7);

        lv_obj_t *v = lv_label_create(card);
        lv_label_set_long_mode(v, LV_LABEL_LONG_CLIP);
        lv_obj_set_width(v, 152);
        lv_obj_set_style_text_color(v, lv_color_white(), 0);
        lv_obj_set_style_text_font(v, &lv_font_montserrat_14, 0);
        lv_obj_align(v, LV_ALIGN_BOTTOM_LEFT, 16, -8);

        lv_obj_t *pct_lbl = lv_label_create(card);
        lv_obj_set_style_text_color(pct_lbl, lv_color_hex(IOS_GREEN), 0);
        lv_obj_set_style_text_font(pct_lbl, &lv_font_montserrat_16, 0);
        lv_obj_align(pct_lbl, LV_ALIGN_RIGHT_MID, -10, -6);

        lv_obj_t *rec_lbl = lv_label_create(card);
        lv_obj_set_style_text_color(rec_lbl, lv_color_hex(IOS_SUBTEXT), 0);
        lv_obj_set_style_text_font(rec_lbl, &lv_font_montserrat_12, 0);
        lv_obj_align(rec_lbl, LV_ALIGN_RIGHT_MID, -10, 11);

        if (best_p >= 0) {
            int pct = calc_win_pct(player_tallies[best_p].wins, player_tallies[best_p].games);
            lv_label_set_text(v, player_tallies[best_p].label);
            snprintf(buf, sizeof(buf), "%d%%", pct);
            lv_label_set_text(pct_lbl, buf);
            snprintf(buf, sizeof(buf), "%uW/%uG",
                     (unsigned)player_tallies[best_p].wins,
                     (unsigned)player_tallies[best_p].games);
            lv_label_set_text(rec_lbl, buf);
        } else {
            lv_label_set_text(v, "No matches yet");
            lv_label_set_text(pct_lbl, "--%");
            lv_label_set_text(rec_lbl, "");
        }
        y += 58;
    }

    /* Section: Top 3 Commanders (Bayesian 25% prior, 3+ game qualification) */
    {
        lv_obj_t *sh = lv_label_create(overall_stats_box);
        lv_label_set_text(sh, has_qual_c ? "TOP 3 COMMANDERS (3+G)" : "TOP 3 COMMANDERS");
        lv_obj_set_style_text_color(sh, lv_color_hex(IOS_PURPLE), 0);
        lv_obj_set_style_text_font(sh, &lv_font_montserrat_12, 0);
        lv_obj_set_pos(sh, 6, (lv_coord_t)y);
        y += 18;

        int top_n = 0;
        for (int i = 0; i < c_cnt && top_n < 3; i++) {
            if (has_qual_c && cmdr_tallies[i].games < min_q) continue;
            uint32_t accent = (top_n == 0) ? IOS_GOLD : ((top_n == 1) ? IOS_BLUE : IOS_PURPLE);
            int pct = calc_win_pct(cmdr_tallies[i].wins, cmdr_tallies[i].games);
            char rbuf[44];

            lv_obj_t *card = make_card_row(overall_stats_box, 232, 42, 0, (lv_coord_t)y,
                                           accent, NULL, NULL);
            lv_obj_clear_flag(card, LV_OBJ_FLAG_CLICKABLE);

            lv_obj_t *v = lv_label_create(card);
            snprintf(rbuf, sizeof(rbuf), "#%d %s", top_n + 1, cmdr_tallies[i].label);
            lv_label_set_text(v, rbuf);
            lv_label_set_long_mode(v, LV_LABEL_LONG_CLIP);
            lv_obj_set_width(v, 152);
            lv_obj_set_style_text_color(v, lv_color_white(), 0);
            lv_obj_set_style_text_font(v, &lv_font_montserrat_14, 0);
            lv_obj_align(v, LV_ALIGN_LEFT_MID, 14, 0);

            lv_obj_t *pct_lbl = lv_label_create(card);
            snprintf(buf, sizeof(buf), "%d%%", pct);
            lv_label_set_text(pct_lbl, buf);
            lv_obj_set_style_text_color(pct_lbl, lv_color_hex(IOS_GREEN), 0);
            lv_obj_set_style_text_font(pct_lbl, &lv_font_montserrat_14, 0);
            lv_obj_align(pct_lbl, LV_ALIGN_RIGHT_MID, -10, -7);

            lv_obj_t *rec_lbl = lv_label_create(card);
            snprintf(buf, sizeof(buf), "%uW/%uG",
                     (unsigned)cmdr_tallies[i].wins,
                     (unsigned)cmdr_tallies[i].games);
            lv_label_set_text(rec_lbl, buf);
            lv_obj_set_style_text_color(rec_lbl, lv_color_hex(IOS_SUBTEXT), 0);
            lv_obj_set_style_text_font(rec_lbl, &lv_font_montserrat_12, 0);
            lv_obj_align(rec_lbl, LV_ALIGN_RIGHT_MID, -10, 9);

            y += 46;
            top_n++;
        }

        if (top_n == 0) {
            lv_obj_t *empty = lv_label_create(overall_stats_box);
            lv_label_set_text(empty, "No commander data yet.");
            lv_obj_set_style_text_color(empty, lv_color_hex(IOS_SUBTEXT), 0);
            lv_obj_set_style_text_font(empty, &lv_font_montserrat_14, 0);
            lv_obj_set_pos(empty, 6, (lv_coord_t)y);
            y += 24;
        }
        y += 6;
    }

    /* Section Header: Saved Profiles Overall Win Rates */
    {
        lv_obj_t *sh = lv_label_create(overall_stats_box);
        lv_label_set_text(sh, "SAVED PROFILES");
        lv_obj_set_style_text_color(sh, lv_color_hex(IOS_SUBTEXT), 0);
        lv_obj_set_style_text_font(sh, &lv_font_montserrat_12, 0);
        lv_obj_set_pos(sh, 6, (lv_coord_t)y);
        y += 18;
    }

    if (pr_cnt == 0) {
        lv_obj_t *empty = lv_label_create(overall_stats_box);
        lv_label_set_text(empty, "No saved profiles yet.");
        lv_obj_set_style_text_color(empty, lv_color_hex(IOS_SUBTEXT), 0);
        lv_obj_set_style_text_font(empty, &lv_font_montserrat_14, 0);
        lv_obj_set_pos(empty, 6, (lv_coord_t)y);
    } else {
        for (int i = 0; i < pr_cnt; i++) {
            const stat_tally_t *pt = &prof_tallies[i];
            int pct = calc_win_pct(pt->wins, pt->games);
            lv_color_t swatch = get_custom_color_vib(pt->color_index, LIFE_VIB_MID);

            lv_obj_t *row = make_card_row(overall_stats_box, 232, 42, 0, (lv_coord_t)y,
                                          0, NULL, NULL);
            lv_obj_clear_flag(row, LV_OBJ_FLAG_CLICKABLE);

            lv_obj_t *dot = make_plain_box(row, 10, 10);
            lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
            lv_obj_set_style_bg_color(dot, swatch, 0);
            lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
            lv_obj_align(dot, LV_ALIGN_LEFT_MID, 12, 0);

            lv_obj_t *nl = lv_label_create(row);
            lv_label_set_text(nl, pt->label);
            lv_label_set_long_mode(nl, LV_LABEL_LONG_CLIP);
            lv_obj_set_width(nl, 114);
            lv_obj_set_style_text_color(nl, lv_color_white(), 0);
            lv_obj_set_style_text_font(nl, &lv_font_montserrat_14, 0);
            lv_obj_align(nl, LV_ALIGN_LEFT_MID, 28, -7);

            lv_obj_t *gl = lv_label_create(row);
            snprintf(buf, sizeof(buf), "%uW / %uG", (unsigned)pt->wins, (unsigned)pt->games);
            lv_label_set_text(gl, buf);
            lv_obj_set_style_text_color(gl, lv_color_hex(IOS_SUBTEXT), 0);
            lv_obj_set_style_text_font(gl, &lv_font_montserrat_12, 0);
            lv_obj_align(gl, LV_ALIGN_LEFT_MID, 28, 9);

            lv_obj_t *pl = lv_label_create(row);
            if (pct >= 0) {
                snprintf(buf, sizeof(buf), "%d%%", pct);
                lv_obj_set_style_text_color(pl,
                    (pct >= 50) ? lv_color_hex(IOS_GREEN) : lv_color_white(), 0);
            } else {
                snprintf(buf, sizeof(buf), "--%%");
                lv_obj_set_style_text_color(pl, lv_color_hex(IOS_SUBTEXT), 0);
            }
            lv_label_set_text(pl, buf);
            lv_obj_set_style_text_font(pl, &lv_font_montserrat_16, 0);
            lv_obj_align(pl, LV_ALIGN_RIGHT_MID, -10, 0);

            y += 48;
        }
    }
}

void open_stats_screen(void)
{
    refresh_stats_ui();
    if (stats_live_timer != NULL) {
        lv_timer_resume(stats_live_timer);
    }
    load_screen_if_needed(screen_stats);
}

void open_overall_stats_screen(void)
{
    refresh_overall_stats_ui();
    load_screen_if_needed(screen_stats_overall);
}

void stats_toggle_screen(void)
{
    if (lv_scr_act() == screen_stats) {
        open_overall_stats_screen();
    } else if (lv_scr_act() == screen_stats_overall) {
        open_stats_screen();
    }
}

void stats_knob_scroll(int delta)
{
    lv_obj_t *box = NULL;
    lv_obj_t *scr = lv_scr_act();
    if (scr == screen_stats) {
        if (sync_warn_overlay == NULL || lv_obj_has_flag(sync_warn_overlay, LV_OBJ_FLAG_HIDDEN)) {
            box = stats_list_box;
        }
    } else if (scr == screen_stats_overall) {
        box = overall_stats_box;
    } else if (scr == screen_match_detail) {
        if (detail_fix_overlay != NULL && !lv_obj_has_flag(detail_fix_overlay, LV_OBJ_FLAG_HIDDEN)) {
            box = detail_fix_list;
        } else {
            box = detail_list_box;
        }
    }
    if (box != NULL) {
        lv_obj_scroll_by_bounded(box, 0, (lv_coord_t)(-delta * 54), LV_ANIM_ON);
    }
}

static lv_obj_t *get_wifi_scroll_box(void);

void profiles_knob_scroll(int delta)
{
    lv_obj_t *box = NULL;
    lv_obj_t *scr = lv_scr_act();
    if (scr == screen_profiles_menu) {
        box = prof_list_box;
    } else if (scr == screen_profile_decks) {
        box = decks_list_box;
    } else if (scr == screen_commander_picker) {
        box = cmdr_list_box;
    } else if (scr == screen_seat_editor && !editor_kb_visible) {
        box = editor_results_box;
    } else if (scr == screen_commander_custom && !custom_kb_visible) {
        box = custom_results_box;
    } else if (scr == screen_wifi_setup) {
        box = get_wifi_scroll_box();
    } else if (scr == screen_match_detail) {
        if (detail_fix_overlay != NULL && !lv_obj_has_flag(detail_fix_overlay, LV_OBJ_FLAG_HIDDEN)) {
            box = detail_fix_list;
        } else {
            box = detail_list_box;
        }
    }
    if (box != NULL) {
        lv_obj_scroll_by_bounded(box, 0, (lv_coord_t)(-delta * 54), LV_ANIM_ON);
    }
}

static void event_open_matches_tab(lv_event_t *e)
{
    (void)e;
    open_stats_screen();
}

static void event_open_overall_tab(lv_event_t *e)
{
    (void)e;
    open_overall_stats_screen();
}

static void event_open_record_winner(lv_event_t *e)
{
    (void)e;
    open_stats_winner_screen();
}

static void event_pick_match_winner(lv_event_t *e)
{
    int seat = (int)(intptr_t)lv_event_get_user_data(e);
    match_winner_player = seat;
    timers_stop_for_win();
    stats_record_match_win(seat);
    if (nvs_get_players_to_track() > 1) {
        back_to_main();
        ui_mp_start_win_celebration(seat);
        refresh_player_ui();
    } else {
        open_stats_screen();
    }
}

void open_stats_winner_screen(void)
{
    int track = nvs_get_players_to_track();
    for (int i = 0; i < MAX_DISPLAY_PLAYERS; i++) {
        if (winner_btns[i] == NULL) continue;
        if (i < track) {
            char buf[48];
            if (player_commanders[i][0] != '\0') {
                snprintf(buf, sizeof(buf), "%s (%s)", player_names[i], player_commanders[i]);
            } else {
                snprintf(buf, sizeof(buf), "%s", player_names[i]);
            }
            lv_label_set_text(winner_lbls[i], buf);
            lv_obj_set_style_bg_color(winner_btns[i], get_player_base_color(i), 0);
            lv_obj_set_style_text_color(winner_lbls[i], get_player_text_color(i), 0);
            lv_obj_clear_flag(winner_btns[i], LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(winner_btns[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
    load_screen_if_needed(screen_stats_winner);
}

static void kb_custom_char_cb(char ch, void *ud)
{
    (void)ud;
    if (knobby_kb_insert_char(custom_kb, custom_cmdr_buf, sizeof(custom_cmdr_buf), ch)) {
        refresh_custom_cmdr_label();
    }
}

static void kb_custom_bksp_cb(void *ud)
{
    (void)ud;
    if (knobby_kb_backspace(custom_kb, custom_cmdr_buf)) {
        refresh_custom_cmdr_label();
    }
}

static void kb_custom_clear_cb(void *ud)
{
    (void)ud;
    custom_cmdr_buf[0] = '\0';
    refresh_custom_cmdr_label();
}

static void kb_custom_min_cb(void *ud)
{
    (void)ud;
    custom_set_keyboard_visible(false);
}

static void event_editor_search_scryfall(lv_event_t *e);

static void kb_custom_search_cb(void *ud)
{
    (void)ud;
    event_cmdr_custom_search(NULL);
}

static void kb_editor_char_cb(char ch, void *ud)
{
    (void)ud;
    char *dst = (editor_field == 0) ? editor_name_buf : editor_cmdr_buf;
    size_t max_len = (editor_field == 0) ? sizeof(editor_name_buf) : sizeof(editor_cmdr_buf);
    if (knobby_kb_insert_char(editor_kb, dst, max_len, ch)) {
        refresh_seat_editor_fields();
    }
}

static void kb_editor_bksp_cb(void *ud)
{
    (void)ud;
    char *dst = (editor_field == 0) ? editor_name_buf : editor_cmdr_buf;
    if (knobby_kb_backspace(editor_kb, dst)) {
        refresh_seat_editor_fields();
    }
}

static void kb_editor_clear_cb(void *ud)
{
    (void)ud;
    char *dst = (editor_field == 0) ? editor_name_buf : editor_cmdr_buf;
    dst[0] = '\0';
    refresh_seat_editor_fields();
}

static void kb_editor_min_cb(void *ud)
{
    (void)ud;
    editor_set_keyboard_visible(false);
}

static void event_editor_save_new_profile(void);

static void kb_editor_action_cb(void *ud)
{
    (void)ud;
    if (editor_field == 1) {
        event_editor_search_scryfall(NULL);
    } else {
        event_editor_save_new_profile();
    }
}

void build_profiles_screens(void)
{
    /* 1. Profiles List Screen */
    screen_profiles_menu = lv_obj_create(NULL);
    lv_obj_set_size(screen_profiles_menu, 360, 360);
    ff6_style_screen(screen_profiles_menu);
    lv_obj_set_style_border_width(screen_profiles_menu, 0, 0);
    lv_obj_set_scrollbar_mode(screen_profiles_menu, LV_SCROLLBAR_MODE_OFF);

    lbl_prof_header = lv_label_create(screen_profiles_menu);
    lv_label_set_text(lbl_prof_header, "Load Profile");
    lv_obj_set_style_text_color(lbl_prof_header, lv_color_white(), 0);
    lv_obj_set_style_text_font(lbl_prof_header, &lv_font_montserrat_22, 0);
    lv_obj_align(lbl_prof_header, LV_ALIGN_TOP_MID, 16, 24);

    lbl_prof_current = lv_label_create(screen_profiles_menu);
    lv_label_set_text(lbl_prof_current, "Seat 1");
    lv_obj_set_style_text_color(lbl_prof_current, lv_color_hex(IOS_SUBTEXT), 0);
    lv_obj_set_style_text_font(lbl_prof_current, &lv_font_montserrat_12, 0);
    lv_obj_align(lbl_prof_current, LV_ALIGN_TOP_MID, 0, 50);

    lv_obj_t *btn_save = make_card_row(screen_profiles_menu, 114, 32, 62, 68,
                                       0, event_save_seat_profile, NULL);
    lv_obj_set_style_bg_color(btn_save, lv_color_hex(0x133820), 0);
    lv_obj_set_style_border_color(btn_save, lv_color_hex(IOS_GREEN), 0);
    lv_obj_t *lbl_sv = lv_label_create(btn_save);
    lv_label_set_text(lbl_sv, LV_SYMBOL_SAVE " Save");
    lv_obj_set_style_text_color(lbl_sv, lv_color_hex(IOS_GREEN), 0);
    lv_obj_set_style_text_font(lbl_sv, &lv_font_montserrat_14, 0);
    lv_obj_center(lbl_sv);

    lv_obj_t *btn_cmdr = make_card_row(screen_profiles_menu, 114, 32, 184, 68,
                                       0, event_open_cmdr_from_profiles, NULL);
    lv_obj_set_style_bg_color(btn_cmdr, lv_color_hex(0x281B47), 0);
    lv_obj_set_style_border_color(btn_cmdr, lv_color_hex(IOS_PURPLE), 0);
    lv_obj_t *lbl_cm = lv_label_create(btn_cmdr);
    lv_label_set_text(lbl_cm, LV_SYMBOL_IMAGE " Cmdr");
    lv_obj_set_style_text_color(lbl_cm, lv_color_white(), 0);
    lv_obj_set_style_text_font(lbl_cm, &lv_font_montserrat_14, 0);
    lv_obj_center(lbl_cm);

    prof_list_box = lv_obj_create(screen_profiles_menu);
    lv_obj_set_size(prof_list_box, 238, 198);
    lv_obj_align(prof_list_box, LV_ALIGN_CENTER, 0, 32);
    lv_obj_set_style_bg_opa(prof_list_box, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(prof_list_box, 0, 0);
    lv_obj_set_style_pad_all(prof_list_box, 0, 0);
    lv_obj_set_scrollbar_mode(prof_list_box, LV_SCROLLBAR_MODE_AUTO);

    make_top_back_btn(screen_profiles_menu);

    /* Delete Profile Confirmation Modal */
    prof_del_modal = lv_obj_create(screen_profiles_menu);
    lv_obj_remove_style_all(prof_del_modal);
    lv_obj_set_size(prof_del_modal, 250, 134);
    lv_obj_align(prof_del_modal, LV_ALIGN_CENTER, 0, 0);
    ff6_style_window(prof_del_modal, 6);
    lv_obj_set_style_border_color(prof_del_modal, lv_color_hex(FF6_CYAN), 0);
    lv_obj_add_flag(prof_del_modal, LV_OBJ_FLAG_HIDDEN);
    {
        lv_obj_t *ht = lv_label_create(prof_del_modal);
        lv_label_set_text(ht, "CONFIRM DELETE");
        lv_obj_set_style_text_color(ht, lv_color_hex(FF6_GOLD), 0);
        lv_obj_set_style_text_font(ht, &lv_font_montserrat_14, 0);
        lv_obj_align(ht, LV_ALIGN_TOP_MID, 0, 14);

        lbl_prof_del_msg = lv_label_create(prof_del_modal);
        lv_label_set_text(lbl_prof_del_msg, "Delete profile?");
        lv_obj_set_style_text_color(lbl_prof_del_msg, lv_color_hex(FF6_TEXT), 0);
        lv_obj_set_style_text_font(lbl_prof_del_msg, &lv_font_montserrat_16, 0);
        lv_obj_align(lbl_prof_del_msg, LV_ALIGN_TOP_MID, 0, 42);

        lv_obj_t *bc = make_card_row(prof_del_modal, 102, 36, 16, 82, 0, event_cancel_delete_profile, NULL);
        lv_obj_t *lc = lv_label_create(bc);
        lv_label_set_text(lc, "Cancel");
        lv_obj_set_style_text_color(lc, lv_color_hex(FF6_TEXT), 0);
        lv_obj_set_style_text_font(lc, &lv_font_montserrat_14, 0);
        lv_obj_center(lc);

        lv_obj_t *bd = lv_btn_create(prof_del_modal);
        lv_obj_remove_style_all(bd);
        lv_obj_set_size(bd, 102, 36);
        lv_obj_set_pos(bd, 132, 82);
        ff6_style_danger_btn(bd, 4);
        lv_obj_add_event_cb(bd, event_confirm_delete_profile, LV_EVENT_CLICKED, NULL);
        lv_obj_t *ld = lv_label_create(bd);
        lv_label_set_text(ld, "Delete");
        lv_obj_set_style_text_color(ld, lv_color_hex(FF6_TEXT), 0);
        lv_obj_set_style_text_font(ld, &lv_font_montserrat_14, 0);
        lv_obj_center(ld);
    }

    /* 1b. Profile Previously-Used Commanders Picker Screen */
    screen_profile_decks = lv_obj_create(NULL);
    lv_obj_set_size(screen_profile_decks, 360, 360);
    ff6_style_screen(screen_profile_decks);
    lv_obj_set_style_border_width(screen_profile_decks, 0, 0);
    lv_obj_set_scrollbar_mode(screen_profile_decks, LV_SCROLLBAR_MODE_OFF);

    lbl_decks_header = lv_label_create(screen_profile_decks);
    lv_label_set_text(lbl_decks_header, "Player's Decks");
    lv_obj_set_style_text_color(lbl_decks_header, lv_color_white(), 0);
    lv_obj_set_style_text_font(lbl_decks_header, &lv_font_montserrat_16, 0);
    lv_obj_align(lbl_decks_header, LV_ALIGN_TOP_MID, 14, 28);

    lv_obj_t *decks_sub = lv_label_create(screen_profile_decks);
    lv_label_set_text(decks_sub, "Select a previously played commander");
    lv_obj_set_style_text_color(decks_sub, lv_color_hex(IOS_SUBTEXT), 0);
    lv_obj_set_style_text_font(decks_sub, &lv_font_montserrat_12, 0);
    lv_obj_align(decks_sub, LV_ALIGN_TOP_MID, 0, 52);

    decks_list_box = lv_obj_create(screen_profile_decks);
    lv_obj_set_size(decks_list_box, 238, 232);
    lv_obj_align(decks_list_box, LV_ALIGN_CENTER, 0, 20);
    lv_obj_set_style_bg_opa(decks_list_box, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(decks_list_box, 0, 0);
    lv_obj_set_style_pad_all(decks_list_box, 0, 0);
    lv_obj_set_scrollbar_mode(decks_list_box, LV_SCROLLBAR_MODE_AUTO);

    make_top_back_btn(screen_profile_decks);

    /* 2. Commander Picker Screen */
    screen_commander_picker = lv_obj_create(NULL);
    lv_obj_set_size(screen_commander_picker, 360, 360);
    ff6_style_screen(screen_commander_picker);
    lv_obj_set_style_border_width(screen_commander_picker, 0, 0);
    lv_obj_set_scrollbar_mode(screen_commander_picker, LV_SCROLLBAR_MODE_OFF);

    lbl_cmdr_header = lv_label_create(screen_commander_picker);
    lv_label_set_text(lbl_cmdr_header, "Commander");
    lv_obj_set_style_text_color(lbl_cmdr_header, lv_color_white(), 0);
    lv_obj_set_style_text_font(lbl_cmdr_header, &lv_font_montserrat_22, 0);
    lv_obj_align(lbl_cmdr_header, LV_ALIGN_TOP_MID, 14, 24);

    cmdr_list_box = lv_obj_create(screen_commander_picker);
    lv_obj_set_size(cmdr_list_box, 238, 242);
    lv_obj_align(cmdr_list_box, LV_ALIGN_CENTER, 0, 16);
    lv_obj_set_style_bg_opa(cmdr_list_box, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(cmdr_list_box, 0, 0);
    lv_obj_set_style_pad_all(cmdr_list_box, 0, 0);
    lv_obj_set_scrollbar_mode(cmdr_list_box, LV_SCROLLBAR_MODE_AUTO);

    make_top_back_btn(screen_commander_picker);

    /* 3. Custom Commander Scryfall Search Screen (with Hide/Show Keyboard + Multi-Results) */
    screen_commander_custom = lv_obj_create(NULL);
    lv_obj_set_size(screen_commander_custom, 360, 360);
    ff6_style_screen(screen_commander_custom);
    lv_obj_set_style_border_width(screen_commander_custom, 0, 0);
    lv_obj_set_scrollbar_mode(screen_commander_custom, LV_SCROLLBAR_MODE_OFF);

    lbl_cmdr_custom_title = lv_label_create(screen_commander_custom);
    lv_label_set_text(lbl_cmdr_custom_title, "Search Cmdr");
    lv_obj_set_style_text_color(lbl_cmdr_custom_title, lv_color_white(), 0);
    lv_obj_set_style_text_font(lbl_cmdr_custom_title, &lv_font_montserrat_16, 0);
    lv_obj_align(lbl_cmdr_custom_title, LV_ALIGN_TOP_MID, 14, 28);

    lv_obj_t *input_box = make_card_row(screen_commander_custom, 174, 34, 54, 60,
                                        0, event_custom_focus_input, NULL);
    lv_obj_set_style_radius(input_box, 10, 0);
    lv_obj_set_style_border_color(input_box, lv_color_hex(IOS_BLUE), 0);

    lbl_cmdr_custom_text = lv_label_create(input_box);
    lv_label_set_text(lbl_cmdr_custom_text, "");
    lv_label_set_long_mode(lbl_cmdr_custom_text, LV_LABEL_LONG_CLIP);
    lv_obj_set_width(lbl_cmdr_custom_text, 158);
    lv_obj_set_style_text_color(lbl_cmdr_custom_text, lv_color_white(), 0);
    lv_obj_set_style_text_font(lbl_cmdr_custom_text, &lv_font_montserrat_14, 0);
    lv_obj_align(lbl_cmdr_custom_text, LV_ALIGN_LEFT_MID, 8, 0);

    lv_obj_t *btn_csrc = make_card_row(screen_commander_custom, 72, 34, 232, 60,
                                       0, event_cmdr_custom_search, NULL);
    lv_obj_set_style_radius(btn_csrc, 10, 0);
    lv_obj_set_style_bg_color(btn_csrc, lv_color_hex(IOS_BLUE), 0);
    lv_obj_set_style_border_width(btn_csrc, 0, 0);
    lv_obj_t *lcsrc = lv_label_create(btn_csrc);
    lv_label_set_text(lcsrc, "Search");
    lv_obj_set_style_text_color(lcsrc, lv_color_white(), 0);
    lv_obj_set_style_text_font(lcsrc, &lv_font_montserrat_14, 0);
    lv_obj_center(lcsrc);

    /* Status + Hide/Show KB toggle row */
    lbl_cmdr_custom_status = lv_label_create(screen_commander_custom);
    lv_label_set_text(lbl_cmdr_custom_status, "Search Scryfall commanders");
    lv_label_set_long_mode(lbl_cmdr_custom_status, LV_LABEL_LONG_CLIP);
    lv_obj_set_width(lbl_cmdr_custom_status, 178);
    lv_obj_set_style_text_color(lbl_cmdr_custom_status, lv_color_hex(IOS_SUBTEXT), 0);
    lv_obj_set_style_text_font(lbl_cmdr_custom_status, &lv_font_montserrat_12, 0);
    lv_obj_set_pos(lbl_cmdr_custom_status, 54, 104);

    btn_custom_kb_toggle = make_card_row(screen_commander_custom, 66, 24, 238, 100,
                                         0, event_custom_kb_toggle, NULL);
    lv_obj_set_style_radius(btn_custom_kb_toggle, 12, 0);
    lv_obj_set_style_bg_color(btn_custom_kb_toggle, lv_color_hex(IOS_CARD_ELEV), 0);
    lbl_custom_kb_toggle = lv_label_create(btn_custom_kb_toggle);
    lv_label_set_text(lbl_custom_kb_toggle, "Hide KB");
    lv_obj_set_style_text_color(lbl_custom_kb_toggle, lv_color_hex(IOS_BLUE), 0);
    lv_obj_set_style_text_font(lbl_custom_kb_toggle, &lv_font_montserrat_12, 0);
    lv_obj_center(lbl_custom_kb_toggle);

    /* Large unified 6-column keyboard (toggleable) */
    custom_kb = knobby_kb_create(screen_commander_custom, 0, "Search",
                                 kb_custom_char_cb, kb_custom_bksp_cb, kb_custom_search_cb, NULL);
    knobby_kb_set_callbacks(custom_kb, kb_custom_clear_cb, kb_custom_min_cb);
    knobby_kb_set_placeholder(custom_kb, "Commander name...");
    knobby_kb_set_visible(custom_kb, false);
    custom_kbd_box = (custom_kb != NULL) ? custom_kb->root : NULL;

    /* Results list container (shown when keyboard hidden) */
    custom_results_box = lv_obj_create(screen_commander_custom);
    lv_obj_set_size(custom_results_box, 236, 174);
    lv_obj_set_pos(custom_results_box, 62, 130);
    lv_obj_set_style_bg_opa(custom_results_box, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(custom_results_box, 0, 0);
    lv_obj_set_style_pad_all(custom_results_box, 0, 0);
    lv_obj_set_scrollbar_mode(custom_results_box, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_add_flag(custom_results_box, LV_OBJ_FLAG_HIDDEN);

    make_top_back_btn(screen_commander_custom);
}

static void event_delete_match(lv_event_t *e)
{
    (void)e;
    if (detail_match_idx < 0 || detail_match_idx >= db.match_count) {
        open_stats_screen();
        return;
    }

    const match_record_t *m = &db.matches[detail_match_idx];

    /* Roll back saved profile win/game totals for participants of this match */
    for (int s = 0; s < m->player_count && s < MAX_DISPLAY_PLAYERS; s++) {
        const char *pname = m->players[s];
        if (pname[0] == '\0') continue;
        bool dup = false;
        for (int prev = 0; prev < s; prev++) {
            if (strcmp(m->players[prev], pname) == 0) { dup = true; break; }
        }
        if (dup) continue;
        for (int i = 0; i < MAX_SAVED_PROFILES; i++) {
            if (!db.profiles[i].in_use) continue;
            if (strcmp(db.profiles[i].name, pname) == 0) {
                if (db.profiles[i].games_played > 0) db.profiles[i].games_played--;
                if (strcmp(m->winner_name, pname) == 0 && db.profiles[i].wins > 0) {
                    db.profiles[i].wins--;
                }
                break;
            }
        }
    }

    for (int i = detail_match_idx; i + 1 < db.match_count; i++) {
        db.matches[i] = db.matches[i + 1];
        memcpy(db.match_place_turn_order[i], db.match_place_turn_order[i + 1], 4);
        memcpy(db.match_ids[i], db.match_ids[i + 1], MATCH_ID_LEN);
    }
    if (db.match_count > 0) {
        db.match_count--;
        memset(&db.matches[db.match_count], 0, sizeof(db.matches[0]));
        memset(db.match_place_turn_order[db.match_count], 0, 4);
        memset(db.match_ids[db.match_count], 0, MATCH_ID_LEN);
    }
    if (db.total_matches_played > 0) {
        db.total_matches_played--;
    }

    detail_match_idx = -1;
    profiles_save_storage();
    refresh_overall_stats_ui();
    open_stats_screen();
}

static void json_append_escaped(char *dst, size_t cap, size_t *pos, const char *src)
{
    if (*pos + 2 >= cap) return;
    dst[(*pos)++] = '"';
    while (src && *src && *pos + 3 < cap) {
        char c = *src++;
        if (c == '"' || c == '\\') {
            dst[(*pos)++] = '\\';
            dst[(*pos)++] = c;
        } else if ((unsigned char)c >= 0x20) {
            dst[(*pos)++] = c;
        }
    }
    if (*pos + 1 < cap) dst[(*pos)++] = '"';
    dst[*pos] = '\0';
}

static bool profiles_start_sheets_sync(bool silent)
{
    if (knobby_ota_update_available()) {
        if (!silent && lbl_stats_summary != NULL) {
            lv_label_set_text(lbl_stats_summary, "Update firmware to sync");
            lv_obj_set_style_text_color(lbl_stats_summary, lv_color_hex(IOS_ORANGE), 0);
        }
        return false;
    }
#if !defined(SIMULATOR) && !defined(__EMSCRIPTEN__)
    if (sheets_sync_in_flight) {
        if (!silent && lbl_stats_summary != NULL) {
            lv_label_set_text(lbl_stats_summary, "Sync already in progress...");
            lv_obj_set_style_text_color(lbl_stats_summary, lv_color_hex(IOS_BLUE), 0);
        }
        return false;
    }
    if (!knobby_sheets_has_url()) {
        if (!silent && lbl_stats_summary != NULL) {
            lv_label_set_text(lbl_stats_summary, "Set URL in sheets_config.h");
            lv_obj_set_style_text_color(lbl_stats_summary, lv_color_hex(IOS_ORANGE), 0);
        }
        return false;
    }
    if (!knobby_wifi_is_connected_esp()) {
        if (!silent && db.wifi_ssid[0] != '\0') {
            wifi_set_enabled(true);
        } else {
            if (!silent && lbl_stats_summary != NULL) {
                lv_label_set_text(lbl_stats_summary, "Connect Wi-Fi in Settings");
                lv_obj_set_style_text_color(lbl_stats_summary, lv_color_hex(IOS_RED), 0);
            }
            return false;
        }
    }

    size_t cap = 32768U;
    char *json = (char *)heap_caps_malloc(cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!json) return false;
    size_t pos = 0;
    pos += (size_t)snprintf(json + pos, cap - pos, "{\"matches\":[");

    bool first_match = true;
    for (int i = 0; i < db.match_count && pos + 512 < cap; i++) {
        const match_record_t *m = &db.matches[i];
        if (match_has_missing_player(m)) continue;
        if (!first_match) json[pos++] = ',';
        first_match = false;
        pos += (size_t)snprintf(json + pos, cap - pos, "{");
        if (db.match_ids[i][0] != '\0') {
            pos += (size_t)snprintf(json + pos, cap - pos, "\"id\":");
            json_append_escaped(json, cap, &pos, db.match_ids[i]);
            if (pos + 1 < cap) json[pos++] = ',';
        }
        pos += (size_t)snprintf(json + pos, cap - pos, "\"dur\":%lu,\"turns\":%u,\"winner\":",
                                (unsigned long)m->duration_sec,
                                (unsigned)(m->final_turn ? m->final_turn : 1));
        json_append_escaped(json, cap, &pos, m->winner_name);
        pos += (size_t)snprintf(json + pos, cap - pos, ",\"wcmdr\":");
        json_append_escaped(json, cap, &pos, m->winner_commander);
        pos += (size_t)snprintf(json + pos, cap - pos, ",\"players\":[");
        for (int p = 0; p < m->player_count && p < MAX_DISPLAY_PLAYERS; p++) {
            if (p > 0 && pos + 1 < cap) json[pos++] = ',';
            json_append_escaped(json, cap, &pos, m->players[p]);
        }
        pos += (size_t)snprintf(json + pos, cap - pos, "],\"cmdrs\":[");
        for (int p = 0; p < m->player_count && p < MAX_DISPLAY_PLAYERS; p++) {
            if (p > 0 && pos + 1 < cap) json[pos++] = ',';
            json_append_escaped(json, cap, &pos, m->commanders[p]);
        }
        pos += (size_t)snprintf(json + pos, cap - pos, "],\"to\":[%u,%u,%u,%u]}",
                                (unsigned)db.match_place_turn_order[i][0],
                                (unsigned)db.match_place_turn_order[i][1],
                                (unsigned)db.match_place_turn_order[i][2],
                                (unsigned)db.match_place_turn_order[i][3]);
    }
    pos += (size_t)snprintf(json + pos, cap - pos, "],\"decks\":[");
    bool first_deck = true;
    /* Only upload local decks after this knob has pulled a clean Decks tab (4)
       AND subsequently added at least one new owned commander locally (5).
       Prevents legacy pre-v42 borrowed decks from polluting the Sheet. */
    if (db.defaults_v3_applied >= 5)
    for (int i = 0; i < MAX_SAVED_PROFILES && pos + 128 < cap; i++) {
        const saved_profile_t *prof = &db.profiles[i];
        if (!prof->in_use || is_default_player_name(prof->name)) continue;
        int ccnt = (prof->commander_count <= MAX_PROFILE_COMMANDERS)
                       ? prof->commander_count
                       : MAX_PROFILE_COMMANDERS;
        for (int c = 0; c < ccnt && pos + 128 < cap; c++) {
            const char *cn = prof->commanders[c].name;
            if (cn[0] == '\0') continue;
            if (!first_deck && pos + 1 < cap) json[pos++] = ',';
            first_deck = false;
            pos += (size_t)snprintf(json + pos, cap - pos, "{\"p\":");
            json_append_escaped(json, cap, &pos, prof->name);
            pos += (size_t)snprintf(json + pos, cap - pos, ",\"c\":");
            json_append_escaped(json, cap, &pos, cn);
            if (pos + 1 < cap) json[pos++] = '}';
        }
    }
    pos += (size_t)snprintf(json + pos, cap - pos, "]}");

    bool started = knobby_sheets_sync_esp(json);
    if (started) {
        sheets_sync_in_flight = true;
        if (!silent && lbl_stats_summary != NULL) {
            lv_label_set_text(lbl_stats_summary, "Syncing Google Sheets...");
            lv_obj_set_style_text_color(lbl_stats_summary, lv_color_hex(IOS_BLUE), 0);
        }
    } else if (!silent && lbl_stats_summary != NULL) {
        char err_buf[48] = {0};
        knobby_sheets_last_error(err_buf, sizeof(err_buf));
        lv_label_set_text(lbl_stats_summary, err_buf[0] ? err_buf : "Sync busy - try again");
        lv_obj_set_style_text_color(lbl_stats_summary, lv_color_hex(IOS_ORANGE), 0);
    }
    heap_caps_free(json);
    return started;
#else
    (void)silent;
    return false;
#endif
}

static void event_sync_warn_cancel(lv_event_t *e)
{
    (void)e;
    if (sync_warn_overlay != NULL) {
        lv_obj_add_flag(sync_warn_overlay, LV_OBJ_FLAG_HIDDEN);
    }
}

static void event_sync_warn_fix(lv_event_t *e)
{
    (void)e;
    if (sync_warn_overlay != NULL) {
        lv_obj_add_flag(sync_warn_overlay, LV_OBJ_FLAG_HIDDEN);
    }
    if (sync_warn_first_bad_idx >= 0 && sync_warn_first_bad_idx < db.match_count) {
        open_match_detail_by_idx(sync_warn_first_bad_idx);
    }
}

static void event_sync_warn_skip(lv_event_t *e)
{
    (void)e;
    if (sync_warn_overlay != NULL) {
        lv_obj_add_flag(sync_warn_overlay, LV_OBJ_FLAG_HIDDEN);
    }
    profiles_start_sheets_sync(false);
}

static void event_sync_sheets(lv_event_t *e)
{
    (void)e;
    if (knobby_ota_update_available()) {
        if (lbl_stats_summary != NULL) {
            lv_label_set_text(lbl_stats_summary, "Update firmware to sync");
            lv_obj_set_style_text_color(lbl_stats_summary, lv_color_hex(IOS_ORANGE), 0);
        }
        return;
    }
    int bad_count = 0;
    int first_bad = -1;
    for (int i = 0; i < db.match_count; i++) {
        if (match_has_missing_player(&db.matches[i])) {
            if (first_bad < 0) first_bad = i;
            bad_count++;
        }
    }

    if (bad_count > 0 && sync_warn_overlay != NULL) {
        sync_warn_first_bad_idx = first_bad;
        if (lbl_sync_warn_msg != NULL) {
            const match_record_t *bm = &db.matches[first_bad];
            char names_buf[48];
            char dbuf[20];
            char msg[160];
            match_format_missing_names(bm, names_buf, sizeof(names_buf));
            format_duration_buf(bm->duration_sec, dbuf, sizeof(dbuf));
            snprintf(msg, sizeof(msg),
                     "%d match%s missing player\nname%s (T%u %s: %s).\nFix player info before\nsyncing to Sheets.",
                     bad_count, (bad_count == 1) ? " is" : "es are",
                     (strchr(names_buf, ',') != NULL) ? "s" : "",
                     (unsigned)(bm->final_turn ? bm->final_turn : 1),
                     dbuf, names_buf);
            lv_label_set_text(lbl_sync_warn_msg, msg);
        }
        lv_obj_clear_flag(sync_warn_overlay, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(sync_warn_overlay);
        return;
    }

    profiles_start_sheets_sync(false);
}

static char *next_pipe_field(char **cursor)
{
    if (!cursor || !*cursor) return (char *)"";
    char *start = *cursor;
    char *sep = strchr(start, '|');
    if (sep) {
        *sep = '\0';
        *cursor = sep + 1;
    } else {
        *cursor = start + strlen(start);
    }
    return start;
}

static bool profile_already_owns_cmdr(const saved_profile_t *p, const char *cmdr)
{
    if (!p || !p->in_use || !cmdr || !cmdr[0]) return false;
    int cnt = (p->commander_count <= MAX_PROFILE_COMMANDERS)
                  ? p->commander_count
                  : MAX_PROFILE_COMMANDERS;
    for (int i = 0; i < cnt; i++) {
        if (strcasecmp(p->commanders[i].name, cmdr) == 0) return true;
    }
    return false;
}

static void sync_assign_commanders_two_pass(void)
{
    for (int i = 0; i < (int)db.match_count; i++) {
        const match_record_t *mi = &db.matches[i];
        for (int p = 0; p < (int)mi->player_count && p < MAX_DISPLAY_PLAYERS; p++) {
            const char *cmdr = mi->commanders[p];
            if (cmdr[0] == '\0') continue;

            /* Skip if this commander was already attributed in an earlier match/seat */
            bool seen = false;
            for (int i2 = 0; i2 <= i && !seen; i2++) {
                const match_record_t *m2 = &db.matches[i2];
                int p_lim = (i2 == i) ? p : (int)m2->player_count;
                if (p_lim > MAX_DISPLAY_PLAYERS) p_lim = MAX_DISPLAY_PLAYERS;
                for (int p2 = 0; p2 < p_lim; p2++) {
                    if (strcasecmp(m2->commanders[p2], cmdr) == 0) {
                        seen = true;
                        break;
                    }
                }
            }
            if (seen) continue;

            /* Count plays of this commander per saved profile across all synced matches */
            uint16_t counts[MAX_SAVED_PROFILES];
            memset(counts, 0, sizeof(counts));
            for (int m_idx = 0; m_idx < (int)db.match_count; m_idx++) {
                const match_record_t *mm = &db.matches[m_idx];
                for (int k = 0; k < (int)mm->player_count && k < MAX_DISPLAY_PLAYERS; k++) {
                    if (mm->players[k][0] == '\0' || mm->commanders[k][0] == '\0') continue;
                    if (strcasecmp(mm->commanders[k], cmdr) != 0) continue;
                    int slot = find_profile_by_name(mm->players[k]);
                    if (slot >= 0 && slot < MAX_SAVED_PROFILES) {
                        counts[slot]++;
                    }
                }
            }

            /* Pick primary owner: highest play count (ties broken by existing ownership) */
            int best_slot = -1;
            uint16_t best_cnt = 0;
            bool best_owned = false;
            for (int s = 0; s < MAX_SAVED_PROFILES; s++) {
                if (counts[s] == 0) continue;
                bool owned = profile_already_owns_cmdr(&db.profiles[s], cmdr);
                if (best_slot < 0 ||
                    counts[s] > best_cnt ||
                    (counts[s] == best_cnt && owned && !best_owned)) {
                    best_slot = s;
                    best_cnt = counts[s];
                    best_owned = owned;
                }
            }
            if (best_slot >= 0) {
                seed_add_cmdr(&db.profiles[best_slot], cmdr, db.profiles[best_slot].color_index);
            }
        }
    }
}

static lv_timer_t *stats_precache_timer = NULL;
static void stats_precache_poll_cb(lv_timer_t *t)
{
    (void)t;
    int done = 0, total = 0;
    bool active = false;
#if !defined(SIMULATOR) && !defined(__EMSCRIPTEN__)
    knobby_scryfall_get_precache_progress(&done, &total, &active);
#endif
    if (lbl_stats_summary != NULL &&
        (lv_scr_act() == screen_stats || lv_scr_act() == screen_stats_overall)) {
        char msg[48];
        if (active && total > 0) {
            snprintf(msg, sizeof(msg), "Caching art %d/%d...", done, total);
            lv_label_set_text(lbl_stats_summary, msg);
            lv_obj_set_style_text_color(lbl_stats_summary, lv_color_hex(IOS_BLUE), 0);
        } else if (total > 0) {
            snprintf(msg, sizeof(msg), LV_SYMBOL_OK " Synced + %d art cached", done);
            lv_label_set_text(lbl_stats_summary, msg);
            lv_obj_set_style_text_color(lbl_stats_summary, lv_color_hex(IOS_GREEN), 0);
        }
    }
    if (!active && stats_precache_timer != NULL) {
        lv_timer_pause(stats_precache_timer);
    }
}

void knobby_on_sheets_sync_done(bool ok, const char *response_text)
{
    sheets_sync_in_flight = false;
    if (db_ptr == NULL) return;
    if (!ok || response_text == NULL || strncmp(response_text, "OK|", 3) != 0) {
        if (lbl_stats_summary != NULL) {
            char err_buf[48] = {0};
#if !defined(SIMULATOR) && !defined(__EMSCRIPTEN__)
            knobby_sheets_last_error(err_buf, sizeof(err_buf));
#endif
            lv_label_set_text(lbl_stats_summary, err_buf[0] ? err_buf : "Sheets sync failed");
            lv_obj_set_style_text_color(lbl_stats_summary, lv_color_hex(IOS_RED), 0);
        }
        if (boot_sync_stage == BOOT_SYNC_SHEETS) {
            /* Even if Sheets sync failed, still cache any uncached local commanders */
            profiles_precache_all_art();
            int done = 0, total = 0;
            bool active = false;
#if !defined(SIMULATOR) && !defined(__EMSCRIPTEN__)
            knobby_scryfall_get_precache_progress(&done, &total, &active);
#endif
            if (active && total > 0) {
                boot_sync_stage = BOOT_SYNC_ART;
            } else {
                boot_sync_stage = BOOT_SYNC_DONE;
            }
            boot_sync_stage_tick = lv_tick_get();
        }
        return;
    }

    size_t len = strlen(response_text);
#if !defined(SIMULATOR) && !defined(__EMSCRIPTEN__)
    char *buf = (char *)heap_caps_malloc(len + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    char *buf = (char *)malloc(len + 1);
#endif
    if (!buf) return;
    memcpy(buf, response_text, len + 1);

    /* Preserve local matches with missing/generic player names that were skipped
       during upload so they stay in History until the user fixes or deletes them. */
    typedef struct {
        match_record_t rec;
        uint8_t to[4];
        char id[MATCH_ID_LEN];
    } unfixed_match_bak_t;
    int unfixed_cnt = 0;
#if !defined(SIMULATOR) && !defined(__EMSCRIPTEN__)
    unfixed_match_bak_t *unfixed_bak = (unfixed_match_bak_t *)heap_caps_malloc(
        4 * sizeof(unfixed_match_bak_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    unfixed_match_bak_t *unfixed_bak = (unfixed_match_bak_t *)malloc(4 * sizeof(unfixed_match_bak_t));
#endif
    if (unfixed_bak != NULL) {
        for (int i = 0; i < (int)db.match_count && unfixed_cnt < 4; i++) {
            if (match_has_missing_player(&db.matches[i])) {
                unfixed_bak[unfixed_cnt].rec = db.matches[i];
                memcpy(unfixed_bak[unfixed_cnt].to, db.match_place_turn_order[i], 4);
                memcpy(unfixed_bak[unfixed_cnt].id, db.match_ids[i], MATCH_ID_LEN);
                unfixed_cnt++;
            }
        }
    }

    uint16_t new_total = 0;
    uint16_t new_match_count = 0;
    uint8_t new_p_count = 0;
    uint8_t new_c_count = 0;
    uint16_t new_to_games[4] = {0, 0, 0, 0};
    uint16_t new_to_wins[4] = {0, 0, 0, 0};
    bool saw_to_rows = false;
    bool has_decks_tab = false;
    bool profile_cleared_for_decks[MAX_SAVED_PROFILES];
    memset(profile_cleared_for_decks, 0, sizeof(profile_cleared_for_decks));

    char *line = buf;
    while (line && *line) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = '\0';
        size_t llen = strlen(line);
        if (llen > 0 && line[llen - 1] == '\r') line[llen - 1] = '\0';

        char *cur = line;
        char *tag = next_pipe_field(&cur);

        if (strcmp(tag, "OK") == 0) {
            new_total = (uint16_t)strtoul(next_pipe_field(&cur), NULL, 10);
        } else if (strcmp(tag, "M") == 0 && new_match_count < MAX_MATCH_HISTORY) {
            match_record_t *m = &db.matches[new_match_count];
            memset(m, 0, sizeof(*m));
            db.match_ids[new_match_count][0] = '\0';
            m->duration_sec = (uint32_t)strtoul(next_pipe_field(&cur), NULL, 10);
            m->final_turn = (uint16_t)strtoul(next_pipe_field(&cur), NULL, 10);
            if (m->final_turn == 0) m->final_turn = 1;
            m->winner_index = (uint8_t)strtoul(next_pipe_field(&cur), NULL, 10);
            uint8_t pc = (uint8_t)strtoul(next_pipe_field(&cur), NULL, 10);
            if (pc > MAX_DISPLAY_PLAYERS) pc = MAX_DISPLAY_PLAYERS;
            m->player_count = pc;
            snprintf(m->winner_name, sizeof(m->winner_name), "%s", next_pipe_field(&cur));
            snprintf(m->winner_commander, sizeof(m->winner_commander), "%s", next_pipe_field(&cur));
            for (int p = 0; p < pc; p++) {
                snprintf(m->players[p], sizeof(m->players[p]), "%s", next_pipe_field(&cur));
                snprintf(m->commanders[p], sizeof(m->commanders[p]), "%s", next_pipe_field(&cur));
                if (m->players[p][0] != '\0' && !is_default_player_name(m->players[p])) {
                    int pslot = find_profile_by_name(m->players[p]);
                    if (pslot < 0) {
                        for (int s = 0; s < MAX_SAVED_PROFILES; s++) {
                            if (!db.profiles[s].in_use) {
                                memset(&db.profiles[s], 0, sizeof(db.profiles[s]));
                                db.profiles[s].in_use = true;
                                snprintf(db.profiles[s].name, sizeof(db.profiles[s].name), "%s", m->players[p]);
                                db.profiles[s].color_index = (uint8_t)((s * 3) % CUSTOM_COLOR_COUNT);
                                pslot = s;
                                break;
                            }
                        }
                    }
                    /* Deck ownership attribution deferred to Pass 2 so borrowed decks
                       are not copied into the borrower's saved commander slots. */
                }
            }
            for (int k = 0; k < 4; k++) {
                const char *tf = next_pipe_field(&cur);
                db.match_place_turn_order[new_match_count][k] = (tf && tf[0]) ? (uint8_t)strtoul(tf, NULL, 10) : 0;
            }
            /* Optional trailing MatchID field (v0.64+ Sheets response) */
            const char *mid_f = next_pipe_field(&cur);
            if (mid_f && mid_f[0] != '\0' && strlen(mid_f) < MATCH_ID_LEN) {
                snprintf(db.match_ids[new_match_count], MATCH_ID_LEN, "%s", mid_f);
            }
            new_match_count++;
        } else if (strcmp(tag, "P") == 0 && new_p_count < MAX_SYNCED_TALLIES) {
            synced_tally_t *st = &db.synced_players[new_p_count];
            memset(st, 0, sizeof(*st));
            snprintf(st->name, sizeof(st->name), "%s", next_pipe_field(&cur));
            st->games = (uint16_t)strtoul(next_pipe_field(&cur), NULL, 10);
            st->wins = (uint16_t)strtoul(next_pipe_field(&cur), NULL, 10);
            for (int i = 0; i < MAX_SAVED_PROFILES; i++) {
                if (db.profiles[i].in_use && strcmp(db.profiles[i].name, st->name) == 0) {
                    db.profiles[i].games_played = st->games;
                    db.profiles[i].wins = st->wins;
                    break;
                }
            }
            new_p_count++;
        } else if (strcmp(tag, "C") == 0 && new_c_count < MAX_SYNCED_TALLIES) {
            synced_tally_t *st = &db.synced_cmdrs[new_c_count];
            memset(st, 0, sizeof(*st));
            snprintf(st->name, sizeof(st->name), "%s", next_pipe_field(&cur));
            st->games = (uint16_t)strtoul(next_pipe_field(&cur), NULL, 10);
            st->wins = (uint16_t)strtoul(next_pipe_field(&cur), NULL, 10);
            new_c_count++;
        } else if (strcmp(tag, "T") == 0) {
            int tpos = (int)strtoul(next_pipe_field(&cur), NULL, 10);
            uint16_t tg = (uint16_t)strtoul(next_pipe_field(&cur), NULL, 10);
            uint16_t tw = (uint16_t)strtoul(next_pipe_field(&cur), NULL, 10);
            if (tpos >= 1 && tpos <= 4) {
                new_to_games[tpos - 1] = tg;
                new_to_wins[tpos - 1]  = tw;
                if (tg > 0) saw_to_rows = true;
            }
        } else if (strcmp(tag, "D") == 0) {
            const char *dp = next_pipe_field(&cur);
            const char *dc = next_pipe_field(&cur);
            if (dp && dp[0] != '\0' && !is_default_player_name(dp) && dc && dc[0] != '\0') {
                has_decks_tab = true;
                int pslot = find_profile_by_name(dp);
                if (pslot < 0) {
                    for (int s = 0; s < MAX_SAVED_PROFILES; s++) {
                        if (!db.profiles[s].in_use) {
                            memset(&db.profiles[s], 0, sizeof(db.profiles[s]));
                            db.profiles[s].in_use = true;
                            snprintf(db.profiles[s].name, sizeof(db.profiles[s].name), "%s", dp);
                            db.profiles[s].color_index = (uint8_t)((s * 3) % CUSTOM_COLOR_COUNT);
                            pslot = s;
                            break;
                        }
                    }
                }
                if (pslot >= 0 && pslot < MAX_SAVED_PROFILES) {
                    if (!profile_cleared_for_decks[pslot]) {
                        db.profiles[pslot].commander_count = 0;
                        memset(db.profiles[pslot].commanders, 0, sizeof(db.profiles[pslot].commanders));
                        db.profiles[pslot].commander[0] = '\0';
                        db.profiles[pslot].art_crop_url[0] = '\0';
                        profile_cleared_for_decks[pslot] = true;
                    }
                    seed_add_cmdr(&db.profiles[pslot], dc, db.profiles[pslot].color_index);
                }
            }
        }

        line = nl ? (nl + 1) : NULL;
    }

#if !defined(SIMULATOR) && !defined(__EMSCRIPTEN__)
    heap_caps_free(buf);
#else
    free(buf);
#endif

    /* Re-prepend any unfixed local matches not already present in the Sheet
       (by exact MatchID when available) so the user can still fix them. */
    if (unfixed_bak != NULL) {
        for (int u = unfixed_cnt - 1; u >= 0; u--) {
            bool already_in_sheet = false;
            if (unfixed_bak[u].id[0] != '\0') {
                for (int j = 0; j < (int)new_match_count; j++) {
                    if (db.match_ids[j][0] != '\0' &&
                        strcmp(db.match_ids[j], unfixed_bak[u].id) == 0) {
                        already_in_sheet = true;
                        break;
                    }
                }
            }
            if (!already_in_sheet) {
                int keep = (new_match_count < MAX_MATCH_HISTORY) ? new_match_count : (MAX_MATCH_HISTORY - 1);
                for (int j = keep; j > 0; j--) {
                    db.matches[j] = db.matches[j - 1];
                    memcpy(db.match_place_turn_order[j], db.match_place_turn_order[j - 1], 4);
                    memcpy(db.match_ids[j], db.match_ids[j - 1], MATCH_ID_LEN);
                }
                db.matches[0] = unfixed_bak[u].rec;
                memcpy(db.match_place_turn_order[0], unfixed_bak[u].to, 4);
                memcpy(db.match_ids[0], unfixed_bak[u].id, MATCH_ID_LEN);
                if (new_match_count < MAX_MATCH_HISTORY) new_match_count++;
            }
        }
#if !defined(SIMULATOR) && !defined(__EMSCRIPTEN__)
        heap_caps_free(unfixed_bak);
#else
        free(unfixed_bak);
#endif
    }

    db.match_count = new_match_count;
    db.total_matches_played = (new_total > new_match_count) ? new_total : new_match_count;
    db.synced_player_count = new_p_count;
    db.synced_cmdr_count = new_c_count;
    memcpy(synced_to_games, new_to_games, sizeof(synced_to_games));
    memcpy(synced_to_wins, new_to_wins, sizeof(synced_to_wins));
    has_synced_to = saw_to_rows;
    if (has_decks_tab) {
        db.defaults_v3_applied = 4; /* synced clean with authoritative Decks tab */
    } else {
        sync_assign_commanders_two_pass();
    }
    profiles_save_storage();

    /* Only rebuild the currently visible stats tab; switching tabs refreshes the other lazily. */
    if (lv_scr_act() == screen_stats_overall) {
        refresh_overall_stats_ui();
    } else {
        refresh_stats_ui();
    }
    if (lbl_stats_summary != NULL) {
        char msg[48];
        snprintf(msg, sizeof(msg), LV_SYMBOL_OK " Synced (%u matches)", (unsigned)db.total_matches_played);
        lv_label_set_text(lbl_stats_summary, msg);
        lv_obj_set_style_text_color(lbl_stats_summary, lv_color_hex(IOS_GREEN), 0);
    }
    /* Auto pre-cache any newly synced commanders' art into SPIFFS while Wi-Fi is up */
    profiles_precache_all_art();
    {
        int done = 0, total = 0;
        bool active = false;
#if !defined(SIMULATOR) && !defined(__EMSCRIPTEN__)
        knobby_scryfall_get_precache_progress(&done, &total, &active);
#endif
        if (active && total > 0) {
            if (stats_precache_timer == NULL) {
                stats_precache_timer = lv_timer_create(stats_precache_poll_cb, 800, NULL);
            } else {
                lv_timer_resume(stats_precache_timer);
            }
            stats_precache_poll_cb(stats_precache_timer);
        }
        if (boot_sync_stage == BOOT_SYNC_SHEETS) {
            boot_sync_stage = (active && total > 0) ? BOOT_SYNC_ART : BOOT_SYNC_DONE;
            boot_sync_stage_tick = lv_tick_get();
        }
    }
}

void profiles_precache_all_art(void)
{
#if !defined(SIMULATOR) && !defined(__EMSCRIPTEN__)
    if (db_ptr == NULL) return;
    if (!wifi_is_enabled() && db.wifi_ssid[0] != '\0') {
        wifi_set_enabled(true);
    }
    for (int i = 0; i < MAX_SAVED_PROFILES; i++) {
        if (!db.profiles[i].in_use) continue;
        const saved_profile_t *p = &db.profiles[i];
        int cnt = (p->commander_count <= MAX_PROFILE_COMMANDERS)
                      ? p->commander_count
                      : MAX_PROFILE_COMMANDERS;
        for (int c = 0; c < cnt; c++) {
            if (p->commanders[c].name[0] != '\0' && !knobby_art_is_cached(p->commanders[c].name)) {
                knobby_scryfall_precache_art_esp(p->commanders[c].name, p->commanders[c].art_crop_url);
            }
        }
        if (p->commander[0] != '\0' && !knobby_art_is_cached(p->commander)) {
            knobby_scryfall_precache_art_esp(p->commander, p->art_crop_url);
        }
    }
#endif
}


static void build_stats_tab_bar(lv_obj_t *parent, bool overall_active)
{
    lv_obj_t *t_match = make_card_row(parent, 104, 26, 74, 58,
                                      0, event_open_matches_tab, NULL);
    lv_obj_set_style_radius(t_match, 13, 0);
    lv_obj_set_style_bg_color(t_match,
        lv_color_hex(overall_active ? IOS_CARD : IOS_BLUE), 0);
    lv_obj_set_style_border_width(t_match, overall_active ? 1 : 0, 0);
    lv_obj_t *lm = lv_label_create(t_match);
    lv_label_set_text(lm, "Matches");
    lv_obj_set_style_text_color(lm, lv_color_white(), 0);
    lv_obj_set_style_text_font(lm, &lv_font_montserrat_12, 0);
    lv_obj_center(lm);

    lv_obj_t *t_over = make_card_row(parent, 104, 26, 182, 58,
                                     0, event_open_overall_tab, NULL);
    lv_obj_set_style_radius(t_over, 13, 0);
    lv_obj_set_style_bg_color(t_over,
        lv_color_hex(overall_active ? IOS_PURPLE : IOS_CARD), 0);
    lv_obj_set_style_border_width(t_over, overall_active ? 0 : 1, 0);
    lv_obj_t *lo = lv_label_create(t_over);
    lv_label_set_text(lo, "Overall");
    lv_obj_set_style_text_color(lo, lv_color_white(), 0);
    lv_obj_set_style_text_font(lo, &lv_font_montserrat_12, 0);
    lv_obj_center(lo);
}

void build_stats_screen(void)
{
    /* Screen 1: Match Stats & History */
    screen_stats = lv_obj_create(NULL);
    lv_obj_set_size(screen_stats, 360, 360);
    ff6_style_screen(screen_stats);
    lv_obj_set_style_border_width(screen_stats, 0, 0);
    lv_obj_set_scrollbar_mode(screen_stats, LV_SCROLLBAR_MODE_OFF);

    lv_obj_t *title = lv_label_create(screen_stats);
    lv_label_set_text(title, "Statistics");
    lv_obj_set_style_text_color(title, lv_color_white(), 0);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_22, 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 16, 24);

    build_stats_tab_bar(screen_stats, false);

    lbl_stats_live = lv_label_create(screen_stats);
    lv_label_set_text(lbl_stats_live, "Live: 0:00  |  Turn 1");
    lv_obj_set_style_text_color(lbl_stats_live, lv_color_hex(IOS_GREEN), 0);
    lv_obj_set_style_text_font(lbl_stats_live, &lv_font_montserrat_12, 0);
    lv_obj_align(lbl_stats_live, LV_ALIGN_TOP_MID, 0, 88);

    lbl_stats_summary = lv_label_create(screen_stats);
    lv_label_set_text(lbl_stats_summary, "Matches: 0   Avg: 0:00");
    lv_obj_set_style_text_color(lbl_stats_summary, lv_color_hex(IOS_SUBTEXT), 0);
    lv_obj_set_style_text_font(lbl_stats_summary, &lv_font_montserrat_12, 0);
    lv_obj_align(lbl_stats_summary, LV_ALIGN_TOP_MID, 0, 104);

    stats_list_box = lv_obj_create(screen_stats);
    lv_obj_set_size(stats_list_box, 238, 160);
    lv_obj_align(stats_list_box, LV_ALIGN_CENTER, 0, 22);
    lv_obj_set_style_bg_opa(stats_list_box, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(stats_list_box, 0, 0);
    lv_obj_set_style_pad_all(stats_list_box, 0, 0);
    lv_obj_set_scrollbar_mode(stats_list_box, LV_SCROLLBAR_MODE_AUTO);

    lv_obj_t *btn_win = make_card_row(screen_stats, 118, 34, 58, 290,
                                      0, event_open_record_winner, NULL);
    lv_obj_set_style_radius(btn_win, 17, 0);
    lv_obj_set_style_bg_color(btn_win, lv_color_hex(0x3A2E0A), 0);
    lv_obj_set_style_border_color(btn_win, lv_color_hex(IOS_GOLD), 0);
    lv_obj_t *lwin = lv_label_create(btn_win);
    lv_label_set_text(lwin, LV_SYMBOL_OK " Record");
    lv_obj_set_style_text_color(lwin, lv_color_hex(IOS_GOLD), 0);
    lv_obj_set_style_text_font(lwin, &lv_font_montserrat_14, 0);
    lv_obj_center(lwin);

    lv_obj_t *btn_sync = make_card_row(screen_stats, 118, 34, 184, 290,
                                       0, event_sync_sheets, NULL);
    lv_obj_set_style_radius(btn_sync, 17, 0);
    lv_obj_set_style_bg_color(btn_sync, lv_color_hex(0x0D2B4C), 0);
    lv_obj_set_style_border_color(btn_sync, lv_color_hex(IOS_BLUE), 0);
    lv_obj_t *lsync = lv_label_create(btn_sync);
    lv_label_set_text(lsync, LV_SYMBOL_REFRESH " Sync");
    lv_obj_set_style_text_color(lsync, lv_color_hex(IOS_BLUE), 0);
    lv_obj_set_style_text_font(lsync, &lv_font_montserrat_14, 0);
    lv_obj_center(lsync);

    make_top_back_btn(screen_stats);

    /* Pre-sync warning overlay when any stored match has missing/generic player names */
    sync_warn_overlay = lv_obj_create(screen_stats);
    lv_obj_remove_style_all(sync_warn_overlay);
    lv_obj_set_size(sync_warn_overlay, 360, 360);
    lv_obj_set_pos(sync_warn_overlay, 0, 0);
    lv_obj_set_style_bg_color(sync_warn_overlay, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(sync_warn_overlay, LV_OPA_80, 0);
    lv_obj_add_flag(sync_warn_overlay, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(sync_warn_overlay, LV_OBJ_FLAG_HIDDEN);
    {
        lv_obj_t *card = lv_obj_create(sync_warn_overlay);
        lv_obj_remove_style_all(card);
        lv_obj_set_size(card, 246, 222);
        lv_obj_center(card);
        ff6_style_window(card, 8);
        lv_obj_set_style_border_color(card, lv_color_hex(IOS_ORANGE), 0);
        lv_obj_set_style_border_width(card, 2, 0);
        lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);

        lv_obj_t *wt = lv_label_create(card);
        lv_label_set_text(wt, LV_SYMBOL_WARNING " Unset Player");
        lv_obj_set_style_text_color(wt, lv_color_hex(IOS_ORANGE), 0);
        lv_obj_set_style_text_font(wt, &lv_font_montserrat_16, 0);
        lv_obj_align(wt, LV_ALIGN_TOP_MID, 0, 12);

        lbl_sync_warn_msg = lv_label_create(card);
        lv_label_set_text(lbl_sync_warn_msg, "Fix missing player names\nbefore syncing.");
        lv_obj_set_width(lbl_sync_warn_msg, 222);
        lv_obj_set_style_text_align(lbl_sync_warn_msg, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_color(lbl_sync_warn_msg, lv_color_hex(FF6_TEXT), 0);
        lv_obj_set_style_text_font(lbl_sync_warn_msg, &lv_font_montserrat_12, 0);
        lv_obj_align(lbl_sync_warn_msg, LV_ALIGN_TOP_MID, 0, 38);

        lv_obj_t *bfix = make_card_row(card, 206, 32, 20, 108,
                                       IOS_GOLD, event_sync_warn_fix, NULL);
        lv_obj_set_style_radius(bfix, 8, 0);
        lv_obj_set_style_bg_color(bfix, lv_color_hex(0x3A2E0A), 0);
        lv_obj_t *lfix = lv_label_create(bfix);
        lv_label_set_text(lfix, LV_SYMBOL_EDIT " Fix Match Info");
        lv_obj_set_style_text_color(lfix, lv_color_hex(IOS_GOLD), 0);
        lv_obj_set_style_text_font(lfix, &lv_font_montserrat_14, 0);
        lv_obj_center(lfix);

        lv_obj_t *bskip = make_card_row(card, 206, 30, 20, 146,
                                        IOS_BLUE, event_sync_warn_skip, NULL);
        lv_obj_set_style_radius(bskip, 8, 0);
        lv_obj_set_style_bg_color(bskip, lv_color_hex(0x0D2B4C), 0);
        lv_obj_t *lskip = lv_label_create(bskip);
        lv_label_set_text(lskip, LV_SYMBOL_REFRESH " Sync Valid Only");
        lv_obj_set_style_text_color(lskip, lv_color_hex(IOS_BLUE), 0);
        lv_obj_set_style_text_font(lskip, &lv_font_montserrat_12, 0);
        lv_obj_center(lskip);

        lv_obj_t *bcan = make_card_row(card, 130, 28, 58, 182,
                                       0, event_sync_warn_cancel, NULL);
        lv_obj_set_style_radius(bcan, 8, 0);
        lv_obj_t *lcan = lv_label_create(bcan);
        lv_label_set_text(lcan, "Cancel");
        lv_obj_set_style_text_color(lcan, lv_color_hex(IOS_SUBTEXT), 0);
        lv_obj_set_style_text_font(lcan, &lv_font_montserrat_12, 0);
        lv_obj_center(lcan);
    }

    stats_live_timer = lv_timer_create(stats_timer_cb, 1000, NULL);
    lv_timer_pause(stats_live_timer);

    /* Screen 2: Overall Stats (Top Player %, Top Commander %, Saved Profile Win Rates %) */
    screen_stats_overall = lv_obj_create(NULL);
    lv_obj_set_size(screen_stats_overall, 360, 360);
    ff6_style_screen(screen_stats_overall);
    lv_obj_set_style_border_width(screen_stats_overall, 0, 0);
    lv_obj_set_scrollbar_mode(screen_stats_overall, LV_SCROLLBAR_MODE_OFF);

    lv_obj_t *otitle = lv_label_create(screen_stats_overall);
    lv_label_set_text(otitle, "Overall Stats");
    lv_obj_set_style_text_color(otitle, lv_color_white(), 0);
    lv_obj_set_style_text_font(otitle, &lv_font_montserrat_16, 0);
    lv_obj_align(otitle, LV_ALIGN_TOP_MID, 18, 28);

    build_stats_tab_bar(screen_stats_overall, true);

    overall_stats_box = lv_obj_create(screen_stats_overall);
    lv_obj_set_size(overall_stats_box, 238, 224);
    lv_obj_align(overall_stats_box, LV_ALIGN_CENTER, 0, 22);
    lv_obj_set_style_bg_opa(overall_stats_box, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(overall_stats_box, 0, 0);
    lv_obj_set_style_pad_all(overall_stats_box, 0, 0);
    lv_obj_set_scrollbar_mode(overall_stats_box, LV_SCROLLBAR_MODE_AUTO);

    make_top_back_btn(screen_stats_overall);

    screen_stats_winner = lv_obj_create(NULL);
    lv_obj_set_size(screen_stats_winner, 360, 360);
    ff6_style_screen(screen_stats_winner);
    lv_obj_set_style_border_width(screen_stats_winner, 0, 0);
    lv_obj_set_scrollbar_mode(screen_stats_winner, LV_SCROLLBAR_MODE_OFF);

    lv_obj_t *wtitle = lv_label_create(screen_stats_winner);
    lv_label_set_text(wtitle, "Who Won?");
    lv_obj_set_style_text_color(wtitle, lv_color_white(), 0);
    lv_obj_set_style_text_font(wtitle, &lv_font_montserrat_22, 0);
    lv_obj_align(wtitle, LV_ALIGN_TOP_MID, 14, 24);

    lv_obj_t *wlist = lv_obj_create(screen_stats_winner);
    lv_obj_set_size(wlist, 236, 246);
    lv_obj_align(wlist, LV_ALIGN_CENTER, 0, 18);
    lv_obj_set_style_bg_opa(wlist, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(wlist, 0, 0);
    lv_obj_set_style_pad_all(wlist, 0, 0);
    lv_obj_set_scrollbar_mode(wlist, LV_SCROLLBAR_MODE_AUTO);

    for (int i = 0; i < MAX_DISPLAY_PLAYERS; i++) {
        lv_obj_t *wb = make_card_row(wlist, 232, 38, 2, (lv_coord_t)(i * 42),
                                     0, event_pick_match_winner, (void *)(intptr_t)i);
        lv_obj_t *wl = lv_label_create(wb);
        lv_label_set_text(wl, player_names[i]);
        lv_label_set_long_mode(wl, LV_LABEL_LONG_CLIP);
        lv_obj_set_width(wl, 212);
        lv_obj_set_style_text_align(wl, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_font(wl, &lv_font_montserrat_14, 0);
        lv_obj_center(wl);

        winner_btns[i] = wb;
        winner_lbls[i] = wl;
    }

    make_top_back_btn(screen_stats_winner);

    screen_match_detail = lv_obj_create(NULL);
    lv_obj_set_size(screen_match_detail, 360, 360);
    ff6_style_screen(screen_match_detail);
    lv_obj_set_style_border_width(screen_match_detail, 0, 0);
    lv_obj_set_scrollbar_mode(screen_match_detail, LV_SCROLLBAR_MODE_OFF);

    lbl_detail_header = lv_label_create(screen_match_detail);
    lv_label_set_text(lbl_detail_header, "Match Summary");
    lv_obj_set_style_text_color(lbl_detail_header, lv_color_white(), 0);
    lv_obj_set_style_text_font(lbl_detail_header, &lv_font_montserrat_16, 0);
    lv_obj_align(lbl_detail_header, LV_ALIGN_TOP_MID, 14, 28);

    lbl_detail_meta = lv_label_create(screen_match_detail);
    lv_label_set_text(lbl_detail_meta, "Turn 1  |  0:00");
    lv_obj_set_style_text_color(lbl_detail_meta, lv_color_hex(IOS_GREEN), 0);
    lv_obj_set_style_text_font(lbl_detail_meta, &lv_font_montserrat_14, 0);
    lv_obj_align(lbl_detail_meta, LV_ALIGN_TOP_MID, 0, 56);

    detail_list_box = lv_obj_create(screen_match_detail);
    lv_obj_set_size(detail_list_box, 236, 180);
    lv_obj_align(detail_list_box, LV_ALIGN_CENTER, 0, 4);
    lv_obj_set_style_bg_opa(detail_list_box, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(detail_list_box, 0, 0);
    lv_obj_set_style_pad_all(detail_list_box, 0, 0);
    lv_obj_set_scrollbar_mode(detail_list_box, LV_SCROLLBAR_MODE_AUTO);

    lv_obj_t *btn_del_match = make_card_row(screen_match_detail, 152, 34, 104, 286,
                                            IOS_RED, event_delete_match, NULL);
    lv_obj_set_style_bg_color(btn_del_match, lv_color_hex(0x3A1616), 0);
    lv_obj_t *ldm = lv_label_create(btn_del_match);
    lv_label_set_text(ldm, LV_SYMBOL_TRASH " Delete Match");
    lv_obj_set_style_text_color(ldm, lv_color_hex(IOS_RED), 0);
    lv_obj_set_style_text_font(ldm, &lv_font_montserrat_14, 0);
    lv_obj_center(ldm);

    make_top_back_btn(screen_match_detail);

    /* Profile picker overlay for fixing a match seat's player name in place */
    detail_fix_overlay = lv_obj_create(screen_match_detail);
    lv_obj_remove_style_all(detail_fix_overlay);
    lv_obj_set_size(detail_fix_overlay, 360, 360);
    lv_obj_set_pos(detail_fix_overlay, 0, 0);
    lv_obj_set_style_bg_color(detail_fix_overlay, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(detail_fix_overlay, LV_OPA_80, 0);
    lv_obj_add_flag(detail_fix_overlay, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(detail_fix_overlay, LV_OBJ_FLAG_HIDDEN);
    {
        lv_obj_t *card = lv_obj_create(detail_fix_overlay);
        lv_obj_remove_style_all(card);
        lv_obj_set_size(card, 236, 236);
        lv_obj_center(card);
        ff6_style_window(card, 8);
        lv_obj_set_style_border_color(card, lv_color_hex(FF6_CYAN), 0);
        lv_obj_set_style_border_width(card, 2, 0);
        lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);

        lbl_detail_fix_title = lv_label_create(card);
        lv_label_set_text(lbl_detail_fix_title, "Assign Player");
        lv_obj_set_style_text_color(lbl_detail_fix_title, lv_color_hex(FF6_GOLD), 0);
        lv_obj_set_style_text_font(lbl_detail_fix_title, &lv_font_montserrat_14, 0);
        lv_obj_align(lbl_detail_fix_title, LV_ALIGN_TOP_MID, 0, 10);

        detail_fix_list = lv_obj_create(card);
        lv_obj_set_size(detail_fix_list, 212, 152);
        lv_obj_align(detail_fix_list, LV_ALIGN_TOP_MID, 0, 34);
        lv_obj_set_style_bg_opa(detail_fix_list, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(detail_fix_list, 0, 0);
        lv_obj_set_style_pad_all(detail_fix_list, 0, 0);
        lv_obj_set_scrollbar_mode(detail_fix_list, LV_SCROLLBAR_MODE_AUTO);

        lv_obj_t *bcan = make_card_row(card, 130, 30, 53, 194,
                                       0, event_detail_fix_cancel, NULL);
        lv_obj_set_style_radius(bcan, 8, 0);
        lv_obj_t *lcan = lv_label_create(bcan);
        lv_label_set_text(lcan, "Cancel");
        lv_obj_set_style_text_color(lcan, lv_color_hex(IOS_SUBTEXT), 0);
        lv_obj_set_style_text_font(lcan, &lv_font_montserrat_12, 0);
        lv_obj_center(lcan);
    }
}

// =========================================================================
// HOME SCREEN (New Match) -> SPATIAL PLAYER TABLE SETUP -> SEAT EDITOR
// =========================================================================
static lv_timer_t *deferred_wifi_off_timer = NULL;
static int deferred_wifi_ticks = 0;

static void deferred_wifi_off_cb(lv_timer_t *t)
{
    (void)t;
    deferred_wifi_ticks++;
    bool pending_art = false;
    int cnt = nvs_get_players_to_track();
    for (int i = 0; i < cnt && i < MAX_DISPLAY_PLAYERS; i++) {
        if (player_commanders[i][0] != '\0' && !player_art_img_ready[i]) {
            pending_art = true;
            break;
        }
    }
#if !defined(SIMULATOR) && !defined(__EMSCRIPTEN__)
    if (knobby_scryfall_busy()) pending_art = true;
#endif
    if (!pending_art || deferred_wifi_ticks >= 15) {
        if (net_sync_status() == NET_SYNC_OFF) {
            wifi_set_enabled(false);
        }
        if (deferred_wifi_off_timer != NULL) {
            lv_timer_del(deferred_wifi_off_timer);
            deferred_wifi_off_timer = NULL;
        }
    }
}

static void launch_configured_match(void)
{
    match_setup_pending = false;
    profiles_opened_from_setup = false;
    stats_opened_from_home = false;
    nvs_set_num_players(setup_player_count);
    nvs_set_players_to_track(setup_player_count);
    settings_save();

    knob_life_reset();
    turn_timer_reset();

    if (host_setup_pending) {
        host_setup_pending = false;
        net_sync_start_game();
        if (net_sync_get_local_seat() < 0) {
            net_sync_set_local_seat(0);
        }
    }
    rebuild_multiplayer_layout(setup_player_count);
    if (net_sync_status() != NET_SYNC_OFF && net_sync_is_host()) {
        net_sync_begin_game();
        net_sync_send_state();
        net_sync_send_names();
        net_sync_send_commanders();
    }

    /* Ensure any pre-selected commanders fetch/render art before Wi-Fi sleeps */
    bool needs_art = false;
    for (int i = 0; i < setup_player_count && i < MAX_DISPLAY_PLAYERS; i++) {
        if (player_commanders[i][0] != '\0' && !player_art_img_ready[i]) {
            needs_art = true;
            if (db.wifi_ssid[0] != '\0' && !wifi_is_enabled()) {
                wifi_set_enabled(true);
            }
            scryfall_fetch_for_seat(i, player_commanders[i], player_commander_art_urls[i]);
        }
    }

    if (setup_timer_mode == CHESS_TIMER_OFF) {
        chess_set_mode(CHESS_TIMER_OFF, 0);
    } else if (setup_player_count <= 1 && setup_timer_mode == CHESS_TIMER_STOPWATCH) {
        turn_timer_start_fresh();
    } else {
        chess_set_mode(setup_timer_mode, 0);
    }

    /* Defer auto-disabling Wi-Fi until pre-match commander art finishes loading */
    if (net_sync_status() == NET_SYNC_OFF) {
        if (needs_art) {
            deferred_wifi_ticks = 0;
            if (deferred_wifi_off_timer == NULL) {
                deferred_wifi_off_timer = lv_timer_create(deferred_wifi_off_cb, 2000, NULL);
            }
        } else {
            wifi_set_enabled(false);
        }
    }

    back_to_main();
    refresh_player_ui();
    start_player_selection_animation();
}

static void refresh_match_setup_ui(void)
{
    const int modes[5] = {
        CHESS_TIMER_OFF,
        CHESS_TIMER_STOPWATCH,
        CHESS_TIMER_20M,
        CHESS_TIMER_30M,
        CHESS_TIMER_40M
    };

    for (int i = 0; i < MAX_DISPLAY_PLAYERS; i++) {
        if (setup_p_btns[i] == NULL) continue;
        bool sel = ((i + 1) == setup_player_count);
        if (sel) {
            lv_obj_set_style_bg_color(setup_p_btns[i], get_player_base_color(i), 0);
            lv_obj_set_style_border_width(setup_p_btns[i], 2, 0);
            lv_obj_set_style_border_color(setup_p_btns[i], lv_color_white(), 0);
            if (setup_p_lbls[i] != NULL) {
                lv_obj_set_style_text_color(setup_p_lbls[i], get_player_text_color(i), 0);
            }
        } else {
            lv_obj_set_style_bg_color(setup_p_btns[i], lv_color_hex(IOS_CARD), 0);
            lv_obj_set_style_border_width(setup_p_btns[i], 1, 0);
            lv_obj_set_style_border_color(setup_p_btns[i], lv_color_hex(IOS_BORDER), 0);
            if (setup_p_lbls[i] != NULL) {
                lv_obj_set_style_text_color(setup_p_lbls[i], lv_color_white(), 0);
            }
        }
    }

    for (int i = 0; i < 5; i++) {
        if (setup_t_btns[i] == NULL) continue;
        bool sel = (modes[i] == setup_timer_mode);
        if (sel) {
            lv_obj_set_style_bg_color(setup_t_btns[i], lv_color_hex(0x162C46), 0);
            lv_obj_set_style_border_width(setup_t_btns[i], 2, 0);
            lv_obj_set_style_border_color(setup_t_btns[i], lv_color_hex(IOS_BLUE), 0);
        } else {
            lv_obj_set_style_bg_color(setup_t_btns[i], lv_color_hex(IOS_CARD), 0);
            lv_obj_set_style_border_width(setup_t_btns[i], 1, 0);
            lv_obj_set_style_border_color(setup_t_btns[i], lv_color_hex(IOS_BORDER), 0);
        }
    }
    if (lbl_setup_players_cta != NULL) {
        lv_label_set_text(lbl_setup_players_cta, host_setup_pending ? "Open Room" : "Set Players");
    }
}

void match_setup_knob_players(int delta)
{
    setup_player_count += delta;
    if (setup_player_count < 1) setup_player_count = MAX_DISPLAY_PLAYERS;
    if (setup_player_count > MAX_DISPLAY_PLAYERS) setup_player_count = 1;
    refresh_match_setup_ui();
}

static void event_setup_pick_players(lv_event_t *e)
{
    int count = (int)(intptr_t)lv_event_get_user_data(e);
    if (count >= 1 && count <= MAX_DISPLAY_PLAYERS) {
        setup_player_count = count;
        refresh_match_setup_ui();
    }
}

static void event_setup_pick_timer(lv_event_t *e)
{
    setup_timer_mode = (int)(intptr_t)lv_event_get_user_data(e);
    refresh_match_setup_ui();
}

static void event_setup_open_players(lv_event_t *e)
{
    (void)e;
    if (host_setup_pending) {
        if (setup_player_count < 2) setup_player_count = 4;
        nvs_set_num_players(setup_player_count);
        nvs_set_players_to_track(setup_player_count);
        settings_save();
        /* Reset seats cleanly so joiners see fresh slots for this room, not last match */
        for (int s = 0; s < MAX_DISPLAY_PLAYERS; s++) {
            snprintf(player_names[s], sizeof(player_names[s]), "Player %d", s + 1);
            player_commanders[s][0] = '\0';
            player_commander_art_urls[s][0] = '\0';
            player_has_commander_bg[s] = false;
            player_art_img_ready[s] = false;
            player_cmdr_borrowed[s] = false;
        }
        knob_life_reset();
        turn_timer_reset();
        if (setup_timer_mode == CHESS_TIMER_OFF) {
            chess_set_mode(CHESS_TIMER_OFF, 0);
        } else {
            chess_set_mode(setup_timer_mode, 0);
        }
        host_setup_pending = false;
        match_setup_pending = true;
        net_sync_start_game();
        net_sync_set_local_seat(0);
        net_sync_commit_names();
        net_sync_commit_commanders();
    }
    open_table_setup_screen();
}

static void event_setup_start_match(lv_event_t *e)
{
    (void)e;
    if (net_sync_status() != NET_SYNC_OFF && !net_sync_is_host()) return;
    launch_configured_match();
}

void open_match_setup_screen(void)
{
    if (lv_scr_act() == screen_match_setup) return;
    int cur = nvs_get_players_to_track();
    if (cur >= 1 && cur <= MAX_DISPLAY_PLAYERS) {
        setup_player_count = cur;
    }
    if (host_setup_pending && setup_player_count < 2) {
        setup_player_count = 4;
    }
    refresh_match_setup_ui();
    load_screen_if_needed(screen_match_setup);
}

// ---------- Spatial Player Table Setup (Step 2 before match starts) ----------
static void event_table_seat_tap(lv_event_t *e)
{
    int seat = (int)(intptr_t)lv_event_get_user_data(e);
    open_seat_editor(seat);
}

static void event_table_back_to_home(lv_event_t *e)
{
    (void)e;
    if (net_sync_status() != NET_SYNC_OFF && !net_sync_is_host()) {
        open_welcome_join_screen();
        return;
    }
    if (net_sync_status() != NET_SYNC_OFF && net_sync_is_host()) {
        net_sync_leave_game();
        host_setup_pending = true;
    }
    open_match_setup_screen();
}

static void create_table_seat_card(lv_obj_t *parent, int seat,
                                   lv_coord_t x, lv_coord_t y,
                                   lv_coord_t w, lv_coord_t h, lv_coord_t rad,
                                   bool compact)
{
    lv_obj_t *card = lv_btn_create(parent);
    lv_obj_remove_style_all(card);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_PRESS_LOCK);
    lv_obj_set_size(card, w, h);
    lv_obj_set_pos(card, x, y);
    lv_obj_set_style_radius(card, rad, 0);
    lv_obj_set_style_clip_corner(card, true, 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_border_color(card, lv_color_hex(0x48484A), 0);
    lv_obj_add_event_cb(card, event_table_seat_tap, LV_EVENT_CLICKED, (void *)(intptr_t)seat);

    lv_color_t bg = get_effective_player_color(seat, seat, LIFE_VIB_DIM);
    lv_obj_set_style_bg_color(card, bg, 0);

    if (player_art_img_ready[seat]) {
        lv_obj_t *art = lv_img_create(card);
        lv_img_set_src(art, &player_art_img_dsc[seat]);
        lv_obj_clear_flag(art, LV_OBJ_FLAG_CLICKABLE);
        uint16_t zx = (uint16_t)(((uint32_t)w * 256) / ARTCROP_W);
        uint16_t zy = (uint16_t)(((uint32_t)h * 256) / ARTCROP_H);
        uint16_t z = (zx > zy) ? zx : zy;
        if (z < 180) z = 180;
        lv_img_set_zoom(art, z);
        lv_obj_center(art);
    } else {
        lv_obj_t *bar = make_plain_box(card, w, 4);
        lv_obj_set_style_bg_color(bar, get_effective_player_color(seat, seat, LIFE_VIB_MID), 0);
        lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
        lv_obj_align(bar, LV_ALIGN_TOP_MID, 0, 0);
    }

    lv_obj_t *nlbl = lv_label_create(card);
    lv_label_set_text(nlbl, player_names[seat]);
    lv_label_set_long_mode(nlbl, LV_LABEL_LONG_CLIP);
    lv_obj_set_width(nlbl, w - 12);
    lv_obj_set_style_text_align(nlbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(nlbl, lv_color_white(), 0);
    lv_obj_set_style_text_font(nlbl, compact ? &lv_font_montserrat_12 : &lv_font_montserrat_14, 0);
    lv_obj_align(nlbl, LV_ALIGN_CENTER, 0, compact ? -8 : -9);

    lv_obj_t *clbl = lv_label_create(card);
    lv_label_set_text(clbl, player_commanders[seat][0] ? player_commanders[seat] : "Tap to setup");
    lv_label_set_long_mode(clbl, LV_LABEL_LONG_CLIP);
    lv_obj_set_width(clbl, w - 12);
    lv_obj_set_style_text_align(clbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(clbl,
        player_commanders[seat][0] ? lv_color_hex(0xE5E5EA) : lv_color_hex(0xAEAEB2), 0);
    lv_obj_set_style_text_font(clbl, &lv_font_montserrat_12, 0);
    lv_obj_align(clbl, LV_ALIGN_CENTER, 0, compact ? 9 : 11);
}

static void event_open_phone_join_from_table(lv_event_t *e)
{
    (void)e;
    open_phone_join_screen(screen_table_setup);
}

static void add_table_setup_phones_btn(void)
{
    if (!net_sync_is_host()) return;
    bool active = knobby_web_bridge_is_active();
    int cnt = active ? knobby_web_bridge_client_count() : 0;

    lv_obj_t *pb = lv_btn_create(table_setup_container);
    lv_obj_remove_style_all(pb);
    lv_obj_set_size(pb, 134, 24);
    lv_obj_set_pos(pb, 113, 319);
    lv_obj_set_style_radius(pb, 12, 0);
    lv_obj_set_style_bg_color(pb, lv_color_hex(active ? 0x134B32 : IOS_CARD_ELEV), 0);
    lv_obj_set_style_bg_opa(pb, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(pb, 1, 0);
    lv_obj_set_style_border_color(pb, lv_color_hex(active ? 0x64FF96 : FF6_CYAN), 0);
    lv_obj_add_event_cb(pb, event_open_phone_join_from_table, LV_EVENT_CLICKED, NULL);

    lv_obj_t *pl = lv_label_create(pb);
    char pbuf[28];
    if (active) {
        snprintf(pbuf, sizeof(pbuf), LV_SYMBOL_WIFI " Phones: %d", cnt);
    } else {
        snprintf(pbuf, sizeof(pbuf), LV_SYMBOL_WIFI " + Phones");
    }
    lv_label_set_text(pl, pbuf);
    lv_obj_set_style_text_color(pl, lv_color_hex(active ? 0x64FF96 : FF6_CYAN), 0);
    lv_obj_set_style_text_font(pl, &lv_font_montserrat_12, 0);
    lv_obj_center(pl);
}

static void refresh_table_setup_ui(void)
{
    int n = setup_player_count;
    if (table_setup_container == NULL) return;
    lv_obj_clean(table_setup_container);

    {
        lv_obj_t *bk = lv_btn_create(table_setup_container);
        lv_obj_remove_style_all(bk);
        lv_obj_set_size(bk, 66, 24);
        lv_obj_set_pos(bk, 147, 12);
        lv_obj_set_style_radius(bk, 12, 0);
        lv_obj_set_style_bg_color(bk, lv_color_hex(IOS_CARD), 0);
        lv_obj_set_style_bg_opa(bk, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(bk, 1, 0);
        lv_obj_set_style_border_color(bk, lv_color_hex(IOS_BORDER), 0);
        lv_obj_add_event_cb(bk, event_table_back_to_home, LV_EVENT_CLICKED, NULL);

        lv_obj_t *bl = lv_label_create(bk);
        lv_label_set_text(bl, LV_SYMBOL_LEFT " Back");
        lv_obj_set_style_text_color(bl, lv_color_white(), 0);
        lv_obj_set_style_text_font(bl, &lv_font_montserrat_12, 0);
        lv_obj_center(bl);
    }

    bool can_start = (net_sync_status() == NET_SYNC_OFF || net_sync_is_host());

    if (n == 1) {
        create_table_seat_card(table_setup_container, 0, 70, 82, 220, 144, 22, false);
        lv_obj_t *st = make_card_row(table_setup_container, 170, 44, 95, 248, 0,
                                     can_start ? event_setup_start_match : NULL, NULL);
        lv_obj_set_style_radius(st, 22, 0);
        if (can_start) {
            lv_obj_set_style_bg_color(st, lv_color_hex(IOS_GREEN), 0);
            lv_obj_set_style_border_width(st, 0, 0);
        } else {
            lv_obj_clear_flag(st, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_style_bg_color(st, lv_color_hex(0x1C2433), 0);
            lv_obj_set_style_border_width(st, 2, 0);
            lv_obj_set_style_border_color(st, lv_color_hex(0x38BDF8), 0);
        }
        lv_obj_t *sl = lv_label_create(st);
        lv_label_set_text(sl, can_start ? (LV_SYMBOL_PLAY " Start Match") : "Waiting for Host");
        lv_obj_set_style_text_color(sl, can_start ? lv_color_black() : lv_color_hex(0x9DF6FF), 0);
        lv_obj_set_style_text_font(sl, can_start ? &lv_font_montserrat_16 : &lv_font_montserrat_14, 0);
        lv_obj_center(sl);
        return;
    }

    if (n == 2) {
        create_table_seat_card(table_setup_container, 1, 66, 56, 228, 94, 20, false);
        create_table_seat_card(table_setup_container, 0, 66, 210, 228, 94, 20, false);
        lv_obj_t *st = make_card_row(table_setup_container, 160, 40, 100, 160, 0,
                                     can_start ? event_setup_start_match : NULL, NULL);
        lv_obj_set_style_radius(st, 20, 0);
        if (can_start) {
            lv_obj_set_style_bg_color(st, lv_color_hex(IOS_GREEN), 0);
            lv_obj_set_style_border_width(st, 0, 0);
        } else {
            lv_obj_clear_flag(st, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_style_bg_color(st, lv_color_hex(0x1C2433), 0);
            lv_obj_set_style_border_width(st, 2, 0);
            lv_obj_set_style_border_color(st, lv_color_hex(0x38BDF8), 0);
        }
        lv_obj_t *sl = lv_label_create(st);
        lv_label_set_text(sl, can_start ? (LV_SYMBOL_PLAY " Start Match") : "Waiting for Host");
        lv_obj_set_style_text_color(sl, can_start ? lv_color_black() : lv_color_hex(0x9DF6FF), 0);
        lv_obj_set_style_text_font(sl, can_start ? &lv_font_montserrat_16 : &lv_font_montserrat_14, 0);
        lv_obj_center(sl);
        add_table_setup_phones_btn();
        return;
    }

    if (n == 3) {
        create_table_seat_card(table_setup_container, 1, 50, 64, 124, 86, 18, false);
        create_table_seat_card(table_setup_container, 2, 186, 64, 124, 86, 18, false);
        create_table_seat_card(table_setup_container, 0, 98, 224, 164, 86, 18, false);
    } else if (n == 4) {
        create_table_seat_card(table_setup_container, 1, 52, 56, 122, 114, 22, false);
        create_table_seat_card(table_setup_container, 2, 186, 56, 122, 114, 22, false);
        create_table_seat_card(table_setup_container, 0, 52, 186, 122, 114, 22, false);
        create_table_seat_card(table_setup_container, 3, 186, 186, 122, 114, 22, false);
    } else if (n == 5) {
        static const lv_coord_t p5x[5] = {132,  33,  71, 193, 231};
        static const lv_coord_t p5y[5] = {254, 182,  66,  66, 182};
        for (int s = 0; s < 5; s++) {
            create_table_seat_card(table_setup_container, s, p5x[s], p5y[s], 96, 60, 14, true);
        }
    } else {
        static const lv_coord_t p6x[6] = {136,  42,  42, 136, 230, 230};
        static const lv_coord_t p6y[6] = {260, 206,  98,  44,  98, 206};
        for (int s = 0; s < 6; s++) {
            create_table_seat_card(table_setup_container, s, p6x[s], p6y[s], 88, 56, 14, true);
        }
    }

    {
        lv_obj_t *hub = lv_btn_create(table_setup_container);
        lv_obj_remove_style_all(hub);
        lv_obj_set_size(hub, 72, 72);
        lv_obj_set_style_radius(hub, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(hub, LV_OPA_COVER, 0);
        lv_obj_align(hub, LV_ALIGN_CENTER, 0, 0);
        if (can_start) {
            lv_obj_set_style_bg_color(hub, lv_color_hex(IOS_GREEN), 0);
            lv_obj_set_style_border_width(hub, 3, 0);
            lv_obj_set_style_border_color(hub, lv_color_hex(IOS_BG), 0);
            lv_obj_add_event_cb(hub, event_setup_start_match, LV_EVENT_CLICKED, NULL);
        } else {
            lv_obj_clear_flag(hub, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_style_bg_color(hub, lv_color_hex(0x1C2433), 0);
            lv_obj_set_style_border_width(hub, 2, 0);
            lv_obj_set_style_border_color(hub, lv_color_hex(0x38BDF8), 0);
        }
        lv_obj_move_foreground(hub);

        lv_obj_t *sl = lv_label_create(hub);
        lv_label_set_text(sl, can_start ? (LV_SYMBOL_PLAY "\nStart") : "Wait\nHost");
        lv_obj_set_style_text_color(sl, can_start ? lv_color_black() : lv_color_hex(0x9DF6FF), 0);
        lv_obj_set_style_text_font(sl, can_start ? &lv_font_montserrat_14 : &lv_font_montserrat_12, 0);
        lv_obj_set_style_text_align(sl, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_center(sl);
    }

    add_table_setup_phones_btn();
}

void open_table_setup_screen(void)
{
    refresh_table_setup_ui();
    load_screen_if_needed(screen_table_setup);
}

// ---------- Host Phone Join QR Screen ----------
#define PHONE_QR_PX     124
#define PHONE_QR_STRIDE ((PHONE_QR_PX + 7) / 8)
#define PHONE_QR_BUF_SZ (8 + PHONE_QR_STRIDE * PHONE_QR_PX)
static uint8_t      phone_qr_buf[PHONE_QR_BUF_SZ];
static lv_img_dsc_t phone_qr_dsc;
static lv_obj_t    *phone_join_return_scr = NULL;
static lv_obj_t    *phone_join_sub_lbl    = NULL;
static lv_obj_t    *phone_join_off_box    = NULL;
static lv_obj_t    *phone_join_on_box     = NULL;
static lv_obj_t    *phone_join_qr_img     = NULL;
static lv_obj_t    *phone_join_qr_toggle  = NULL;
static lv_obj_t    *phone_join_qr_tog_lbl = NULL;
static lv_obj_t    *phone_join_url_lbl    = NULL;
static lv_timer_t  *phone_join_timer      = NULL;
static bool         phone_qr_wifi_mode    = true;
static char         phone_qr_last_text[96] = "";

static void render_phone_qr(const char *text)
{
    if (phone_join_qr_img == NULL || text == NULL || text[0] == '\0') return;
    if (strcmp(phone_qr_last_text, text) == 0) return;

    uint8_t temp_buf[qrcodegen_BUFFER_LEN_FOR_VERSION(6)];
    uint8_t qr_buf[qrcodegen_BUFFER_LEN_FOR_VERSION(6)];
    if (!qrcodegen_encodeText(text, temp_buf, qr_buf,
                              qrcodegen_Ecc_LOW, 1, 6,
                              qrcodegen_Mask_AUTO, true)) {
        return;
    }

    int qr_sz = qrcodegen_getSize(qr_buf);
    int scale = (PHONE_QR_PX - 12) / qr_sz; /* >= 6px white quiet zone on each side */
    if (scale < 1) scale = 1;
    int draw_px = qr_sz * scale;
    int off = (PHONE_QR_PX - draw_px) / 2;

    memset(phone_qr_buf + 8, 0, PHONE_QR_STRIDE * PHONE_QR_PX);
    lv_img_buf_set_palette(&phone_qr_dsc, 0, lv_color_white());
    lv_img_buf_set_palette(&phone_qr_dsc, 1, lv_color_black());

    lv_color_t c_black;
    c_black.full = 1;
    for (int y = 0; y < qr_sz; y++) {
        for (int x = 0; x < qr_sz; x++) {
            if (!qrcodegen_getModule(qr_buf, x, y)) continue;
            int px0 = off + x * scale;
            int py0 = off + y * scale;
            for (int dy = 0; dy < scale; dy++) {
                for (int dx = 0; dx < scale; dx++) {
                    lv_img_buf_set_px_color(&phone_qr_dsc, px0 + dx, py0 + dy, c_black);
                }
            }
        }
    }
    lv_img_set_src(phone_join_qr_img, &phone_qr_dsc);
    lv_obj_invalidate(phone_join_qr_img);
    snprintf(phone_qr_last_text, sizeof(phone_qr_last_text), "%s", text);
}

static void refresh_phone_join_ui(void)
{
    if (screen_phone_join == NULL) return;
    bool active = knobby_web_bridge_is_active();
    int mode = knobby_web_bridge_mode();
    int clients = knobby_web_bridge_client_count();

    if (!active) {
        if (phone_join_sub_lbl) {
            lv_label_set_text(phone_join_sub_lbl, "Join table in phone browser");
            lv_obj_set_style_text_color(phone_join_sub_lbl, lv_color_hex(IOS_SUBTEXT), 0);
        }
        if (phone_join_off_box) lv_obj_clear_flag(phone_join_off_box, LV_OBJ_FLAG_HIDDEN);
        if (phone_join_on_box)  lv_obj_add_flag(phone_join_on_box, LV_OBJ_FLAG_HIDDEN);
        phone_qr_last_text[0] = '\0';
        return;
    }

    char ssid[36] = "";
    char url[48]  = "";
    knobby_web_bridge_get_ssid(ssid, sizeof(ssid));
    knobby_web_bridge_get_url(url, sizeof(url));

    if (phone_join_off_box) lv_obj_add_flag(phone_join_off_box, LV_OBJ_FLAG_HIDDEN);
    if (phone_join_on_box)  lv_obj_clear_flag(phone_join_on_box, LV_OBJ_FLAG_HIDDEN);

    if (phone_join_sub_lbl) {
        char sub[64];
        if (mode == WEB_BRIDGE_HOTSPOT) {
            snprintf(sub, sizeof(sub), "Wi-Fi: %s  (%d online)", ssid, clients);
            lv_obj_set_style_text_color(phone_join_sub_lbl, lv_color_hex(FF6_GOLD), 0);
        } else {
            snprintf(sub, sizeof(sub), "Wi-Fi: %s  (%d online)", ssid[0] ? ssid : "Router", clients);
            lv_obj_set_style_text_color(phone_join_sub_lbl, lv_color_hex(0x64FF96), 0);
        }
        lv_label_set_text(phone_join_sub_lbl, sub);
    }

    if (phone_join_url_lbl) {
        lv_label_set_text(phone_join_url_lbl, url[0] ? url : "http://192.168.4.1");
    }

    if (mode == WEB_BRIDGE_HOTSPOT) {
        if (phone_join_qr_toggle) {
            lv_obj_add_flag(phone_join_qr_toggle, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_style_bg_opa(phone_join_qr_toggle, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(phone_join_qr_toggle, 1, 0);
        }
        if (phone_qr_wifi_mode) {
            char wifi_qr[80];
            snprintf(wifi_qr, sizeof(wifi_qr), "WIFI:T:nopass;S:%s;;", ssid);
            render_phone_qr(wifi_qr);
            if (phone_join_qr_tog_lbl) {
                lv_label_set_text(phone_join_qr_tog_lbl, "1. Wi-Fi QR  (Tap: URL)");
                lv_obj_set_style_text_color(phone_join_qr_tog_lbl, lv_color_hex(FF6_GOLD), 0);
            }
        } else {
            render_phone_qr(url[0] ? url : "http://192.168.4.1");
            if (phone_join_qr_tog_lbl) {
                lv_label_set_text(phone_join_qr_tog_lbl, "2. Game URL  (Tap: Wi-Fi)");
                lv_obj_set_style_text_color(phone_join_qr_tog_lbl, lv_color_hex(FF6_CYAN), 0);
            }
        }
    } else {
        if (phone_join_qr_toggle) {
            lv_obj_clear_flag(phone_join_qr_toggle, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_style_bg_opa(phone_join_qr_toggle, LV_OPA_TRANSP, 0);
            lv_obj_set_style_border_width(phone_join_qr_toggle, 0, 0);
        }
        render_phone_qr(url[0] ? url : "http://192.168.1.1");
        if (phone_join_qr_tog_lbl) {
            lv_label_set_text(phone_join_qr_tog_lbl, "Scan QR or open URL:");
            lv_obj_set_style_text_color(phone_join_qr_tog_lbl, lv_color_hex(IOS_SUBTEXT), 0);
        }
    }
}

static void phone_join_timer_cb(lv_timer_t *t)
{
    if (lv_scr_act() != screen_phone_join) {
        lv_timer_pause(t);
        return;
    }
    refresh_phone_join_ui();
}

static void event_phone_join_back(lv_event_t *e)
{
    (void)e;
    if (phone_join_timer) lv_timer_pause(phone_join_timer);
    if (phone_join_return_scr == screen_table_sync) {
        open_table_sync_screen();
    } else {
        open_table_setup_screen();
    }
}

static void event_phone_join_enable(lv_event_t *e)
{
    (void)e;
    phone_qr_wifi_mode = true;
    knobby_web_bridge_start();
    refresh_phone_join_ui();
}

static void event_phone_join_disable(lv_event_t *e)
{
    (void)e;
    knobby_web_bridge_stop();
    refresh_phone_join_ui();
}

static void event_phone_join_toggle_qr(lv_event_t *e)
{
    (void)e;
    if (knobby_web_bridge_mode() != WEB_BRIDGE_HOTSPOT) return;
    phone_qr_wifi_mode = !phone_qr_wifi_mode;
    refresh_phone_join_ui();
}

static void build_phone_join_screen(void)
{
    screen_phone_join = lv_obj_create(NULL);
    lv_obj_set_size(screen_phone_join, 360, 360);
    ff6_style_screen(screen_phone_join);
    lv_obj_set_style_border_width(screen_phone_join, 0, 0);
    lv_obj_set_scrollbar_mode(screen_phone_join, LV_SCROLLBAR_MODE_OFF);

    /* Top Back Pill */
    {
        lv_obj_t *bk = lv_btn_create(screen_phone_join);
        lv_obj_remove_style_all(bk);
        lv_obj_set_size(bk, 66, 24);
        lv_obj_set_pos(bk, 147, 14);
        lv_obj_set_style_radius(bk, 12, 0);
        lv_obj_set_style_bg_color(bk, lv_color_hex(IOS_CARD), 0);
        lv_obj_set_style_bg_opa(bk, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(bk, 1, 0);
        lv_obj_set_style_border_color(bk, lv_color_hex(IOS_BORDER), 0);
        lv_obj_add_event_cb(bk, event_phone_join_back, LV_EVENT_CLICKED, NULL);

        lv_obj_t *bl = lv_label_create(bk);
        lv_label_set_text(bl, LV_SYMBOL_LEFT " Back");
        lv_obj_set_style_text_color(bl, lv_color_white(), 0);
        lv_obj_set_style_text_font(bl, &lv_font_montserrat_12, 0);
        lv_obj_center(bl);
    }

    lv_obj_t *title = lv_label_create(screen_phone_join);
    lv_label_set_text(title, "Phone Join");
    lv_obj_set_style_text_color(title, lv_color_white(), 0);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_16, 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 42);

    phone_join_sub_lbl = lv_label_create(screen_phone_join);
    lv_label_set_text(phone_join_sub_lbl, "Join table in phone browser");
    lv_obj_set_width(phone_join_sub_lbl, 250);
    lv_label_set_long_mode(phone_join_sub_lbl, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_align(phone_join_sub_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(phone_join_sub_lbl, lv_color_hex(IOS_SUBTEXT), 0);
    lv_obj_set_style_text_font(phone_join_sub_lbl, &lv_font_montserrat_12, 0);
    lv_obj_align(phone_join_sub_lbl, LV_ALIGN_TOP_MID, 0, 63);

    /* OFF View */
    phone_join_off_box = make_plain_box(screen_phone_join, 360, 270);
    lv_obj_set_pos(phone_join_off_box, 0, 84);
    {
        lv_obj_t *en = make_card_row(phone_join_off_box, 208, 46, 76, 36, 0, event_phone_join_enable, NULL);
        lv_obj_set_style_radius(en, 23, 0);
        lv_obj_set_style_bg_color(en, lv_color_hex(IOS_GREEN), 0);
        lv_obj_set_style_border_width(en, 0, 0);
        lv_obj_t *el = lv_label_create(en);
        lv_label_set_text(el, LV_SYMBOL_WIFI " Enable Phone Join");
        lv_obj_set_style_text_color(el, lv_color_black(), 0);
        lv_obj_set_style_text_font(el, &lv_font_montserrat_14, 0);
        lv_obj_center(el);

        lv_obj_t *hint = lv_label_create(phone_join_off_box);
        lv_label_set_text(hint,
            "Uses your Wi-Fi router if connected,\n"
            "or opens an offline Knobby hotspot.\n\n"
            "Keep off when all players have knobs\n"
            "for maximum battery life.");
        lv_obj_set_width(hint, 256);
        lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_color(hint, lv_color_hex(IOS_SUBTEXT), 0);
        lv_obj_set_style_text_font(hint, &lv_font_montserrat_12, 0);
        lv_obj_align(hint, LV_ALIGN_TOP_MID, 0, 102);
    }

    /* ON View (QR Code + URL + Controls) */
    phone_join_on_box = make_plain_box(screen_phone_join, 360, 276);
    lv_obj_set_pos(phone_join_on_box, 0, 82);
    lv_obj_add_flag(phone_join_on_box, LV_OBJ_FLAG_HIDDEN);
    {
        lv_obj_t *qr_frame = make_plain_box(phone_join_on_box, PHONE_QR_PX + 4, PHONE_QR_PX + 4);
        lv_obj_set_pos(qr_frame, (360 - (PHONE_QR_PX + 4)) / 2, 2);
        lv_obj_set_style_bg_color(qr_frame, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(qr_frame, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(qr_frame, 6, 0);

        memset(&phone_qr_dsc, 0, sizeof(phone_qr_dsc));
        phone_qr_dsc.header.cf = LV_IMG_CF_INDEXED_1BIT;
        phone_qr_dsc.header.w  = PHONE_QR_PX;
        phone_qr_dsc.header.h  = PHONE_QR_PX;
        phone_qr_dsc.data_size = PHONE_QR_BUF_SZ;
        phone_qr_dsc.data      = phone_qr_buf;
        lv_img_buf_set_palette(&phone_qr_dsc, 0, lv_color_white());
        lv_img_buf_set_palette(&phone_qr_dsc, 1, lv_color_black());

        phone_join_qr_img = lv_img_create(qr_frame);
        lv_img_set_src(phone_join_qr_img, &phone_qr_dsc);
        lv_obj_center(phone_join_qr_img);

        phone_join_qr_toggle = lv_btn_create(phone_join_on_box);
        lv_obj_remove_style_all(phone_join_qr_toggle);
        lv_obj_set_size(phone_join_qr_toggle, 196, 22);
        lv_obj_set_pos(phone_join_qr_toggle, 82, 134);
        lv_obj_set_style_radius(phone_join_qr_toggle, 11, 0);
        lv_obj_set_style_bg_color(phone_join_qr_toggle, lv_color_hex(IOS_CARD_ELEV), 0);
        lv_obj_set_style_bg_opa(phone_join_qr_toggle, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(phone_join_qr_toggle, 1, 0);
        lv_obj_set_style_border_color(phone_join_qr_toggle, lv_color_hex(FF6_GOLD), 0);
        lv_obj_add_event_cb(phone_join_qr_toggle, event_phone_join_toggle_qr, LV_EVENT_CLICKED, NULL);

        phone_join_qr_tog_lbl = lv_label_create(phone_join_qr_toggle);
        lv_label_set_text(phone_join_qr_tog_lbl, "Scan QR or open URL:");
        lv_obj_set_style_text_font(phone_join_qr_tog_lbl, &lv_font_montserrat_12, 0);
        lv_obj_set_style_text_color(phone_join_qr_tog_lbl, lv_color_hex(IOS_SUBTEXT), 0);
        lv_obj_center(phone_join_qr_tog_lbl);

        phone_join_url_lbl = lv_label_create(phone_join_on_box);
        lv_label_set_text(phone_join_url_lbl, "http://192.168.4.1");
        lv_obj_set_style_text_color(phone_join_url_lbl, lv_color_hex(FF6_CYAN), 0);
        lv_obj_set_style_text_font(phone_join_url_lbl, &lv_font_montserrat_16, 0);
        lv_obj_align(phone_join_url_lbl, LV_ALIGN_TOP_MID, 0, 160);

        lv_obj_t *off_btn = make_card_row(phone_join_on_box, 102, 32, 73, 192, 0, event_phone_join_disable, NULL);
        lv_obj_set_style_radius(off_btn, 16, 0);
        lv_obj_set_style_border_color(off_btn, lv_color_hex(IOS_RED), 0);
        lv_obj_t *ol = lv_label_create(off_btn);
        lv_label_set_text(ol, "Turn Off");
        lv_obj_set_style_text_color(ol, lv_color_hex(IOS_RED), 0);
        lv_obj_set_style_text_font(ol, &lv_font_montserrat_12, 0);
        lv_obj_center(ol);

        lv_obj_t *done_btn = make_card_row(phone_join_on_box, 102, 32, 185, 192, 0, event_phone_join_back, NULL);
        lv_obj_set_style_radius(done_btn, 16, 0);
        lv_obj_set_style_bg_color(done_btn, lv_color_hex(0x134B32), 0);
        lv_obj_set_style_border_color(done_btn, lv_color_hex(0x64FF96), 0);
        lv_obj_t *dl = lv_label_create(done_btn);
        lv_label_set_text(dl, "Done");
        lv_obj_set_style_text_color(dl, lv_color_hex(0x64FF96), 0);
        lv_obj_set_style_text_font(dl, &lv_font_montserrat_12, 0);
        lv_obj_center(dl);
    }

    phone_join_timer = lv_timer_create(phone_join_timer_cb, 1000, NULL);
    lv_timer_pause(phone_join_timer);
}

void open_phone_join_screen(lv_obj_t *return_scr)
{
    phone_join_return_scr = (return_scr != NULL) ? return_scr : screen_table_setup;
    refresh_phone_join_ui();
    if (phone_join_timer) lv_timer_resume(phone_join_timer);
    load_screen_if_needed(screen_phone_join);
}

// ---------- Unified Seat Setup Editor (Name + Load Profile + Scryfall Multi-Result Search + Hide/Show KB) ----------
static void refresh_seat_editor_status(const char *msg, uint32_t color_hex)
{
    if (lbl_editor_status == NULL) return;
    lv_label_set_text(lbl_editor_status, msg);
    lv_obj_set_style_text_color(lbl_editor_status, lv_color_hex(color_hex), 0);
}

static void refresh_seat_editor_fields(void)
{
    knobby_kb_set_action_label(editor_kb, (editor_field == 0) ? "Save" : "Search");
    knobby_kb_set_placeholder(editor_kb, (editor_field == 0) ? "New player name..." : "Commander...");
    knobby_kb_set_text(editor_kb, (editor_field == 0) ? editor_name_buf : editor_cmdr_buf);
    if (lbl_editor_title != NULL) {
        char tbuf[32];
        if (!is_default_player_name(editor_name_buf)) {
            lv_label_set_text(lbl_editor_title, editor_name_buf);
            lv_obj_set_style_text_color(lbl_editor_title, lv_color_hex(FF6_CYAN), 0);
            lv_obj_set_style_text_font(lbl_editor_title, &lv_font_montserrat_14, 0);
        } else {
            snprintf(tbuf, sizeof(tbuf), "Seat %d", editor_seat + 1);
            lv_label_set_text(lbl_editor_title, tbuf);
            lv_obj_set_style_text_color(lbl_editor_title, lv_color_white(), 0);
            lv_obj_set_style_text_font(lbl_editor_title, &lv_font_montserrat_16, 0);
        }
    }
    if (lbl_editor_cmdr != NULL && btn_editor_cmdr != NULL) {
        char cbuf[44];
        snprintf(cbuf, sizeof(cbuf), "Cmdr: %s", editor_cmdr_buf[0] ? editor_cmdr_buf : "Search...");
        lv_label_set_text(lbl_editor_cmdr, cbuf);
        lv_obj_set_style_border_color(btn_editor_cmdr,
            lv_color_hex((editor_field == 1) ? IOS_PURPLE : IOS_BORDER), 0);
        lv_obj_set_style_border_width(btn_editor_cmdr, (editor_field == 1) ? 2 : 1, 0);
    }
}

static void editor_set_keyboard_visible(bool show)
{
    editor_kb_visible = show;
    knobby_kb_set_visible(editor_kb, show);
    if (show) {
        knobby_kb_set_action_label(editor_kb, (editor_field == 0) ? "Save" : "Search");
        knobby_kb_set_placeholder(editor_kb, (editor_field == 0) ? "New player name..." : "Commander...");
        knobby_kb_set_text(editor_kb, (editor_field == 0) ? editor_name_buf : editor_cmdr_buf);
    } else if (editor_field == 0) {
        /* If user dismissed New Profile keyboard without saving, restore current seat name */
        snprintf(editor_name_buf, sizeof(editor_name_buf), "%s", player_names[editor_seat]);
        editor_field = 1;
        refresh_seat_editor_fields();
    }
    if (editor_results_box != NULL) {
        if (show) lv_obj_add_flag(editor_results_box, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_clear_flag(editor_results_box, LV_OBJ_FLAG_HIDDEN);
    }
    if (lbl_editor_kb_toggle != NULL) {
        lv_label_set_text(lbl_editor_kb_toggle, show ? "Hide KB" : "Show KB");
    }
}

static void event_editor_pick_result(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (idx < 0 || idx >= sf_result_count) return;
    const scryfall_result_t *r = &sf_results[idx];

    if (!is_default_player_name(editor_name_buf)) {
        snprintf(player_names[editor_seat], sizeof(player_names[editor_seat]), "%s", editor_name_buf);
        net_sync_commit_names();
    }
    snprintf(editor_cmdr_buf, sizeof(editor_cmdr_buf), "%s", r->name);
    refresh_seat_editor_fields();
    refresh_seat_editor_status("Loading artwork...", IOS_BLUE);
    set_seat_commander_with_url(editor_seat, r->name, r->art_crop_url, r->color_index, true);
}

static void event_editor_pick_preset_fallback(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (idx < 0 || idx >= CMDR_PRESET_COUNT) return;
    if (!is_default_player_name(editor_name_buf)) {
        snprintf(player_names[editor_seat], sizeof(player_names[editor_seat]), "%s", editor_name_buf);
        net_sync_commit_names();
    }
    snprintf(editor_cmdr_buf, sizeof(editor_cmdr_buf), "%s", cmdr_presets[idx].name);
    refresh_seat_editor_fields();
    refresh_seat_editor_status("Loading artwork...", IOS_BLUE);
    set_seat_commander(editor_seat, cmdr_presets[idx].name, cmdr_presets[idx].color_idx, true);
}

static void refresh_editor_results_list(void)
{
    int y = 0;
    if (editor_results_box == NULL) return;
    lv_obj_clean(editor_results_box);

    if (sf_result_count > 0) {
        for (int i = 0; i < sf_result_count; i++) {
            const scryfall_result_t *r = &sf_results[i];
            lv_color_t c = get_custom_color_vib(r->color_index, LIFE_VIB_MID);
            lv_obj_t *row = make_card_row(editor_results_box, 232, 40, 0, (lv_coord_t)y,
                                          0, event_editor_pick_result, (void *)(intptr_t)i);

            lv_obj_t *bar = make_plain_box(row, 4, 24);
            lv_obj_set_style_radius(bar, 2, 0);
            lv_obj_set_style_bg_color(bar, c, 0);
            lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
            lv_obj_align(bar, LV_ALIGN_LEFT_MID, 8, 0);

            lv_obj_t *nl = lv_label_create(row);
            lv_label_set_text(nl, r->name);
            lv_label_set_long_mode(nl, LV_LABEL_LONG_CLIP);
            lv_obj_set_width(nl, 168);
            lv_obj_set_style_text_color(nl, lv_color_white(), 0);
            lv_obj_set_style_text_font(nl, &lv_font_montserrat_14, 0);
            lv_obj_align(nl, LV_ALIGN_LEFT_MID, 18, 0);

            lv_obj_t *id = lv_label_create(row);
            lv_label_set_text(id, r->identity);
            lv_obj_set_style_text_color(id, lv_color_hex(IOS_SUBTEXT), 0);
            lv_obj_set_style_text_font(id, &lv_font_montserrat_12, 0);
            lv_obj_align(id, LV_ALIGN_RIGHT_MID, -8, 0);

            y += 45;
        }
        return;
    }

    /* Clean prompt until the user searches Scryfall */
    lv_obj_t *empty = lv_label_create(editor_results_box);
    lv_label_set_text(empty, "Load or create a profile above,\nor tap Cmdr to search Scryfall.");
    lv_obj_set_style_text_color(empty, lv_color_hex(IOS_SUBTEXT), 0);
    lv_obj_set_style_text_font(empty, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_align(empty, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(empty, LV_ALIGN_TOP_MID, 0, 22);
}

static void event_editor_kb_toggle(lv_event_t *e)
{
    (void)e;
    if (editor_kb_visible) {
        refresh_editor_results_list();
        editor_set_keyboard_visible(false);
    } else {
        editor_field = 1;
        refresh_seat_editor_fields();
        editor_set_keyboard_visible(true);
    }
}

static void event_editor_focus_field(lv_event_t *e)
{
    editor_field = (int)(intptr_t)lv_event_get_user_data(e);
    refresh_seat_editor_fields();
    editor_set_keyboard_visible(true);
}

static void event_editor_create_profile(lv_event_t *e)
{
    (void)e;
    editor_field = 0;
    editor_name_buf[0] = '\0'; /* Always start empty so P1..P6 can never be saved by accident */
    refresh_seat_editor_fields();
    editor_set_keyboard_visible(true);
}

static void event_editor_save_new_profile(void)
{
    /* Trim leading/trailing spaces */
    char *s = editor_name_buf;
    while (*s == ' ' || *s == '\t') s++;
    if (s != editor_name_buf) memmove(editor_name_buf, s, strlen(s) + 1);
    size_t len = strlen(editor_name_buf);
    while (len > 0 && (editor_name_buf[len - 1] == ' ' || editor_name_buf[len - 1] == '\t')) {
        editor_name_buf[--len] = '\0';
    }

    if (is_default_player_name(editor_name_buf)) {
        snprintf(editor_name_buf, sizeof(editor_name_buf), "%s", player_names[editor_seat]);
        editor_field = 1;
        editor_set_keyboard_visible(false);
        refresh_seat_editor_fields();
        refresh_seat_editor_status("Enter a real player name", IOS_ORANGE);
        return;
    }

    snprintf(player_names[editor_seat], sizeof(player_names[editor_seat]), "%s", editor_name_buf);
    net_sync_commit_names();
    save_current_seat_profile(editor_seat);
    editor_field = 1;
    editor_set_keyboard_visible(false);
    refresh_seat_editor_fields();
    {
        char ok_msg[40];
        snprintf(ok_msg, sizeof(ok_msg), LV_SYMBOL_OK " Saved: %s", player_names[editor_seat]);
        refresh_seat_editor_status(ok_msg, IOS_GREEN);
    }
}

static void event_editor_key_tap(lv_event_t *e)
{
    char ch = (char)(intptr_t)lv_event_get_user_data(e);
    char *dst = (editor_field == 0) ? editor_name_buf : editor_cmdr_buf;
    size_t max_len = (editor_field == 0) ? sizeof(editor_name_buf) : sizeof(editor_cmdr_buf);
    size_t len = strlen(dst);
    if (len + 1 < max_len) {
        if (len == 0 && ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
        dst[len] = ch;
        dst[len + 1] = '\0';
        refresh_seat_editor_fields();
    }
}

static void event_editor_key_space(lv_event_t *e)
{
    (void)e;
    char *dst = (editor_field == 0) ? editor_name_buf : editor_cmdr_buf;
    size_t max_len = (editor_field == 0) ? sizeof(editor_name_buf) : sizeof(editor_cmdr_buf);
    size_t len = strlen(dst);
    if (len > 0 && len + 1 < max_len) {
        dst[len] = ' ';
        dst[len + 1] = '\0';
        refresh_seat_editor_fields();
    }
}

static void event_editor_key_bksp(lv_event_t *e)
{
    (void)e;
    char *dst = (editor_field == 0) ? editor_name_buf : editor_cmdr_buf;
    size_t len = strlen(dst);
    if (len > 0) {
        dst[len - 1] = '\0';
        refresh_seat_editor_fields();
    }
}

static void event_editor_clear_field(lv_event_t *e)
{
    (void)e;
    if (editor_field == 0) editor_name_buf[0] = '\0';
    else {
        editor_cmdr_buf[0] = '\0';
        sf_result_count = 0;
    }
    refresh_seat_editor_fields();
}

static void event_editor_open_profiles(lv_event_t *e)
{
    (void)e;
    menu_player = editor_seat;
    profiles_opened_from_setup = true;
    open_profiles_menu();
}

static void event_editor_search_scryfall(lv_event_t *e)
{
    (void)e;
    if (!is_default_player_name(editor_name_buf)) {
        snprintf(player_names[editor_seat], sizeof(player_names[editor_seat]), "%s", editor_name_buf);
    }
    if (editor_cmdr_buf[0] == '\0') {
        refresh_editor_results_list();
        editor_set_keyboard_visible(false);
        refresh_seat_editor_status("Browse or type a commander", IOS_SUBTEXT);
        return;
    }
    editor_set_keyboard_visible(false);
    refresh_seat_editor_status("Searching Scryfall...", IOS_BLUE);
    scryfall_search_cards(editor_seat, editor_cmdr_buf);
}

static void event_editor_done(lv_event_t *e)
{
    (void)e;
    if (!is_default_player_name(editor_name_buf)) {
        snprintf(player_names[editor_seat], sizeof(player_names[editor_seat]), "%s", editor_name_buf);
        net_sync_commit_names();
    }
    if (editor_cmdr_buf[0] != '\0' && strcmp(player_commanders[editor_seat], editor_cmdr_buf) != 0) {
        uint8_t cidx = (uint8_t)player_color_index[editor_seat];
        set_seat_commander(editor_seat, editor_cmdr_buf, cidx, true);
    } else if (editor_cmdr_buf[0] == '\0' && player_commanders[editor_seat][0] != '\0') {
        clear_seat_commander(editor_seat);
    } else if (!is_default_player_name(player_names[editor_seat])) {
        save_current_seat_profile(editor_seat);
    }
    open_table_setup_screen();
}

void open_seat_editor(int seat)
{
    if (seat < 0 || seat >= MAX_DISPLAY_PLAYERS) return;
    editor_seat = seat;
    menu_player = seat;
    editor_field = 1;
    sf_result_count = 0;
    snprintf(editor_name_buf, sizeof(editor_name_buf), "%s", player_names[seat]);
    snprintf(editor_cmdr_buf, sizeof(editor_cmdr_buf), "%s", player_commanders[seat]);
    refresh_seat_editor_fields();
    refresh_editor_results_list();
    editor_set_keyboard_visible(false);
    if (player_art_img_ready[seat] && player_commanders[seat][0] != '\0') {
        char ok_msg[48];
        snprintf(ok_msg, sizeof(ok_msg), LV_SYMBOL_OK " %s", player_commanders[seat]);
        refresh_seat_editor_status(ok_msg, IOS_GREEN);
    } else if (is_default_player_name(player_names[seat])) {
        refresh_seat_editor_status("Load or create a profile", IOS_SUBTEXT);
    } else {
        refresh_seat_editor_status("Search a commander or Done", IOS_SUBTEXT);
    }
    load_screen_if_needed(screen_seat_editor);
}

bool profiles_handle_back(lv_obj_t *screen)
{
    if (screen == screen_phone_join) {
        if (phone_join_timer) lv_timer_pause(phone_join_timer);
        if (phone_join_return_scr == screen_table_sync) {
            open_table_sync_screen();
        } else {
            open_table_setup_screen();
        }
        return true;
    }
    if (screen == screen_table_setup) {
        if (net_sync_status() != NET_SYNC_OFF && !net_sync_is_host()) {
            open_welcome_join_screen();
        } else {
            if (net_sync_status() != NET_SYNC_OFF && net_sync_is_host()) {
                net_sync_leave_game();
                host_setup_pending = true;
            }
            open_match_setup_screen();
        }
        return true;
    }
    if (screen == screen_seat_editor) {
        open_table_setup_screen();
        return true;
    }
    if (screen == screen_match_detail) {
        if (detail_fix_overlay != NULL && !lv_obj_has_flag(detail_fix_overlay, LV_OBJ_FLAG_HIDDEN)) {
            event_detail_fix_cancel(NULL);
            return true;
        }
        open_stats_screen();
        return true;
    }
    if (screen == screen_stats && sync_warn_overlay != NULL &&
        !lv_obj_has_flag(sync_warn_overlay, LV_OBJ_FLAG_HIDDEN)) {
        event_sync_warn_cancel(NULL);
        return true;
    }
    if (screen == screen_profile_decks) {
        open_profiles_menu();
        return true;
    }
    if (screen == screen_profiles_menu && profiles_opened_from_setup) {
        profiles_opened_from_setup = false;
        open_seat_editor(editor_seat);
        return true;
    }
    if ((screen == screen_stats || screen == screen_stats_overall) && stats_opened_from_home) {
        stats_opened_from_home = false;
        if (stats_live_timer != NULL) lv_timer_pause(stats_live_timer);
        open_match_setup_screen();
        return true;
    }
    return false;
}

static void event_setup_open_settings(lv_event_t *e)
{
    (void)e;
    if (settings_page_count > 0 && settings_pages[0] != NULL) {
        refresh_settings_pages_ui();
        lv_scr_load(settings_pages[0]);
    }
}

static void event_setup_open_stats(lv_event_t *e)
{
    (void)e;
    stats_opened_from_home = true;
    open_stats_screen();
}

void build_match_setup_screen(void)
{
    /* 1. Home / New Match Setup Screen */
    screen_match_setup = lv_obj_create(NULL);
    lv_obj_set_size(screen_match_setup, 360, 360);
    ff6_style_screen(screen_match_setup);
    lv_obj_set_style_border_width(screen_match_setup, 0, 0);
    lv_obj_set_scrollbar_mode(screen_match_setup, LV_SCROLLBAR_MODE_OFF);

    lv_obj_t *title = lv_label_create(screen_match_setup);
    lv_label_set_text(title, "New Match");
    lv_obj_set_style_text_color(title, lv_color_white(), 0);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_22, 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, -22, 24);

    {
        lv_obj_t *bset = make_card_row(screen_match_setup, 38, 30, 236, 22,
                                        0, event_setup_open_settings, NULL);
        lv_obj_set_style_radius(bset, 15, 0);
        lv_obj_t *lset = lv_label_create(bset);
        lv_label_set_text(lset, LV_SYMBOL_SETTINGS);
        lv_obj_set_style_text_color(lset, lv_color_white(), 0);
        lv_obj_set_style_text_font(lset, &lv_font_montserrat_16, 0);
        lv_obj_center(lset);
    }

    lv_obj_t *lbl_p = lv_label_create(screen_match_setup);
    lv_label_set_text(lbl_p, "PLAYERS");
    lv_obj_set_style_text_color(lbl_p, lv_color_hex(IOS_SUBTEXT), 0);
    lv_obj_set_style_text_font(lbl_p, &lv_font_montserrat_12, 0);
    lv_obj_align(lbl_p, LV_ALIGN_TOP_MID, 0, 56);

    for (int i = 0; i < MAX_DISPLAY_PLAYERS; i++) {
        char pbuf[4];
        snprintf(pbuf, sizeof(pbuf), "%d", i + 1);
        lv_obj_t *pb = make_card_row(screen_match_setup, 41, 40,
                                     (lv_coord_t)(42 + i * 47), 74,
                                     0, event_setup_pick_players, (void *)(intptr_t)(i + 1));
        lv_obj_set_style_radius(pb, 12, 0);
        lv_obj_t *pl = lv_label_create(pb);
        lv_label_set_text(pl, pbuf);
        lv_obj_set_style_text_color(pl, lv_color_white(), 0);
        lv_obj_set_style_text_font(pl, &lv_font_montserrat_16, 0);
        lv_obj_center(pl);
        setup_p_btns[i] = pb;
        setup_p_lbls[i] = pl;
    }

    lv_obj_t *lbl_t = lv_label_create(screen_match_setup);
    lv_label_set_text(lbl_t, "TIMER");
    lv_obj_set_style_text_color(lbl_t, lv_color_hex(IOS_SUBTEXT), 0);
    lv_obj_set_style_text_font(lbl_t, &lv_font_montserrat_12, 0);
    lv_obj_align(lbl_t, LV_ALIGN_TOP_MID, 0, 126);

    {
        const char *r1_txt[2] = {"No Timer", "Stopwatch"};
        const int r1_modes[2] = {CHESS_TIMER_OFF, CHESS_TIMER_STOPWATCH};
        for (int i = 0; i < 2; i++) {
            lv_obj_t *tb = make_card_row(screen_match_setup, 126, 38,
                                         (lv_coord_t)(50 + i * 134), 146,
                                         0, event_setup_pick_timer, (void *)(intptr_t)r1_modes[i]);
            lv_obj_t *tl = lv_label_create(tb);
            lv_label_set_text(tl, r1_txt[i]);
            lv_obj_set_style_text_color(tl, lv_color_white(), 0);
            lv_obj_set_style_text_font(tl, &lv_font_montserrat_14, 0);
            lv_obj_center(tl);
            setup_t_btns[i] = tb;
        }
    }

    {
        const char *r2_txt[3] = {"Blitz", "Chess 30m", "Chess 40m"};
        const int r2_modes[3] = {CHESS_TIMER_20M, CHESS_TIMER_30M, CHESS_TIMER_40M};
        for (int i = 0; i < 3; i++) {
            lv_obj_t *tb = make_card_row(screen_match_setup, 86, 38,
                                         (lv_coord_t)(44 + i * 93), 192,
                                         0, event_setup_pick_timer, (void *)(intptr_t)r2_modes[i]);
            lv_obj_t *tl = lv_label_create(tb);
            lv_label_set_text(tl, r2_txt[i]);
            lv_obj_set_style_text_color(tl, lv_color_white(), 0);
            lv_obj_set_style_text_font(tl, &lv_font_montserrat_12, 0);
            lv_obj_center(tl);
            setup_t_btns[2 + i] = tb;
        }
    }

    /* Two iOS Bottom CTAs: [Set Players] | [Start] */
    {
        lv_obj_t *btn_players = make_card_row(screen_match_setup, 122, 42, 54, 244,
                                              0, event_setup_open_players, NULL);
        lv_obj_set_style_radius(btn_players, 21, 0);
        lv_obj_set_style_bg_color(btn_players, lv_color_hex(IOS_CARD_ELEV), 0);
        lv_obj_set_style_border_color(btn_players, lv_color_hex(IOS_BLUE), 0);
        lbl_setup_players_cta = lv_label_create(btn_players);
        lv_label_set_text(lbl_setup_players_cta, "Set Players");
        lv_obj_set_style_text_color(lbl_setup_players_cta, lv_color_hex(IOS_BLUE), 0);
        lv_obj_set_style_text_font(lbl_setup_players_cta, &lv_font_montserrat_14, 0);
        lv_obj_center(lbl_setup_players_cta);

        lv_obj_t *start_btn = make_card_row(screen_match_setup, 122, 42, 184, 244,
                                            0, event_setup_start_match, NULL);
        lv_obj_set_style_radius(start_btn, 21, 0);
        lv_obj_set_style_bg_color(start_btn, lv_color_hex(IOS_GREEN), 0);
        lv_obj_set_style_border_width(start_btn, 0, 0);
        lv_obj_t *sl = lv_label_create(start_btn);
        lv_label_set_text(sl, LV_SYMBOL_PLAY " Start");
        lv_obj_set_style_text_color(sl, lv_color_black(), 0);
        lv_obj_set_style_text_font(sl, &lv_font_montserrat_16, 0);
        lv_obj_center(sl);

        /* Direct Stats access from Home Screen without starting a match */
        lv_obj_t *stats_btn = make_card_row(screen_match_setup, 126, 32, 117, 294,
                                            0, event_setup_open_stats, NULL);
        lv_obj_t *stl = lv_label_create(stats_btn);
        lv_label_set_text(stl, LV_SYMBOL_LIST " Stats");
        lv_obj_set_style_text_color(stl, lv_color_hex(FF6_GOLD), 0);
        lv_obj_set_style_text_font(stl, &lv_font_montserrat_14, 0);
        lv_obj_center(stl);
    }

    refresh_match_setup_ui();

    /* 2. Spatial Table Setup Screen */
    screen_table_setup = lv_obj_create(NULL);
    lv_obj_set_size(screen_table_setup, 360, 360);
    ff6_style_screen(screen_table_setup);
    lv_obj_set_style_border_width(screen_table_setup, 0, 0);
    lv_obj_set_scrollbar_mode(screen_table_setup, LV_SCROLLBAR_MODE_OFF);

    table_setup_container = make_plain_box(screen_table_setup, 360, 360);
    lv_obj_set_pos(table_setup_container, 0, 0);

    build_phone_join_screen();

    /* 3. Unified Seat Setup Editor Screen (Name + Load Profile + Scryfall Search + Hide/Show KB) */
    screen_seat_editor = lv_obj_create(NULL);
    lv_obj_set_size(screen_seat_editor, 360, 360);
    ff6_style_screen(screen_seat_editor);
    lv_obj_set_style_border_width(screen_seat_editor, 0, 0);
    lv_obj_set_scrollbar_mode(screen_seat_editor, LV_SCROLLBAR_MODE_OFF);

    make_top_back_btn(screen_seat_editor);

    lbl_editor_title = lv_label_create(screen_seat_editor);
    lv_label_set_text(lbl_editor_title, "Seat 1");
    lv_obj_set_style_text_color(lbl_editor_title, lv_color_white(), 0);
    lv_obj_set_style_text_font(lbl_editor_title, &lv_font_montserrat_16, 0);
    lv_obj_set_width(lbl_editor_title, 76);
    lv_label_set_long_mode(lbl_editor_title, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(lbl_editor_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(lbl_editor_title, 138, 32);

    {
        lv_obj_t *bdone = make_card_row(screen_seat_editor, 52, 30, 216, 26,
                                        0, event_editor_done, NULL);
        lv_obj_set_style_radius(bdone, 15, 0);
        lv_obj_set_style_bg_color(bdone, lv_color_hex(IOS_GREEN), 0);
        lv_obj_set_style_border_width(bdone, 0, 0);
        lv_obj_t *ld = lv_label_create(bdone);
        lv_label_set_text(ld, "Done");
        lv_obj_set_style_text_color(ld, lv_color_black(), 0);
        lv_obj_set_style_text_font(ld, &lv_font_montserrat_14, 0);
        lv_obj_center(ld);
    }

    /* Row 1: Large [Load Profile] | [+ New Profile] buttons */
    btn_editor_name = NULL;
    lbl_editor_name = NULL;
    {
        lv_obj_t *bload = make_card_row(screen_seat_editor, 126, 38, 50, 62,
                                        0, event_editor_open_profiles, NULL);
        lv_obj_set_style_radius(bload, 10, 0);
        lv_obj_set_style_bg_color(bload, lv_color_hex(0x0D2B4C), 0);
        lv_obj_set_style_border_color(bload, lv_color_hex(IOS_BLUE), 0);
        lv_obj_t *lp = lv_label_create(bload);
        lv_label_set_text(lp, "Load Profile");
        lv_obj_set_style_text_color(lp, lv_color_hex(IOS_BLUE), 0);
        lv_obj_set_style_text_font(lp, &lv_font_montserrat_14, 0);
        lv_obj_center(lp);

        lv_obj_t *bnew = make_card_row(screen_seat_editor, 126, 38, 184, 62,
                                       0, event_editor_create_profile, NULL);
        lv_obj_set_style_radius(bnew, 10, 0);
        lv_obj_set_style_bg_color(bnew, lv_color_hex(0x3A2E0A), 0);
        lv_obj_set_style_border_color(bnew, lv_color_hex(IOS_GOLD), 0);
        lv_obj_t *ln = lv_label_create(bnew);
        lv_label_set_text(ln, LV_SYMBOL_PLUS " New Profile");
        lv_obj_set_style_text_color(ln, lv_color_hex(IOS_GOLD), 0);
        lv_obj_set_style_text_font(ln, &lv_font_montserrat_14, 0);
        lv_obj_center(ln);
    }

    /* Row 2: [Commander Field] | [Search Scryfall] */
    btn_editor_cmdr = make_card_row(screen_seat_editor, 180, 30, 50, 106,
                                    0, event_editor_focus_field, (void *)(intptr_t)1);
    lv_obj_set_style_radius(btn_editor_cmdr, 10, 0);
    lbl_editor_cmdr = lv_label_create(btn_editor_cmdr);
    lv_label_set_text(lbl_editor_cmdr, "Cmdr: Search...");
    lv_label_set_long_mode(lbl_editor_cmdr, LV_LABEL_LONG_CLIP);
    lv_obj_set_width(lbl_editor_cmdr, 166);
    lv_obj_set_style_text_color(lbl_editor_cmdr, lv_color_white(), 0);
    lv_obj_set_style_text_font(lbl_editor_cmdr, &lv_font_montserrat_12, 0);
    lv_obj_align(lbl_editor_cmdr, LV_ALIGN_LEFT_MID, 8, 0);

    {
        lv_obj_t *bsrc = make_card_row(screen_seat_editor, 76, 30, 234, 106,
                                       0, event_editor_search_scryfall, NULL);
        lv_obj_set_style_radius(bsrc, 10, 0);
        lv_obj_set_style_bg_color(bsrc, lv_color_hex(0x281B47), 0);
        lv_obj_set_style_border_color(bsrc, lv_color_hex(IOS_PURPLE), 0);
        lv_obj_t *ls = lv_label_create(bsrc);
        lv_label_set_text(ls, "Search");
        lv_obj_set_style_text_color(ls, lv_color_white(), 0);
        lv_obj_set_style_text_font(ls, &lv_font_montserrat_12, 0);
        lv_obj_center(ls);
    }

    /* Row 3: [Live Status] | [Hide KB / Show KB] */
    lbl_editor_status = lv_label_create(screen_seat_editor);
    lv_label_set_text(lbl_editor_status, "Load or create a profile");
    lv_label_set_long_mode(lbl_editor_status, LV_LABEL_LONG_CLIP);
    lv_obj_set_width(lbl_editor_status, 182);
    lv_obj_set_style_text_color(lbl_editor_status, lv_color_hex(IOS_SUBTEXT), 0);
    lv_obj_set_style_text_font(lbl_editor_status, &lv_font_montserrat_12, 0);
    lv_obj_set_pos(lbl_editor_status, 52, 144);

    btn_editor_kb_toggle = make_card_row(screen_seat_editor, 66, 24, 240, 140,
                                         0, event_editor_kb_toggle, NULL);
    lv_obj_set_style_radius(btn_editor_kb_toggle, 12, 0);
    lv_obj_set_style_bg_color(btn_editor_kb_toggle, lv_color_hex(IOS_CARD_ELEV), 0);
    lbl_editor_kb_toggle = lv_label_create(btn_editor_kb_toggle);
    lv_label_set_text(lbl_editor_kb_toggle, "Hide KB");
    lv_obj_set_style_text_color(lbl_editor_kb_toggle, lv_color_hex(IOS_BLUE), 0);
    lv_obj_set_style_text_font(lbl_editor_kb_toggle, &lv_font_montserrat_12, 0);
    lv_obj_center(lbl_editor_kb_toggle);

    /* Large unified 6-column keyboard (toggleable) */
    editor_kb = knobby_kb_create(screen_seat_editor, 0, "Search",
                                 kb_editor_char_cb, kb_editor_bksp_cb, kb_editor_action_cb, NULL);
    knobby_kb_set_callbacks(editor_kb, kb_editor_clear_cb, kb_editor_min_cb);
    knobby_kb_set_placeholder(editor_kb, "Type here...");
    knobby_kb_set_visible(editor_kb, false);
    editor_kbd_box = (editor_kb != NULL) ? editor_kb->root : NULL;

    /* Scrollable Scryfall Multi-Result Commander List (shown when keyboard hidden) */
    editor_results_box = lv_obj_create(screen_seat_editor);
    lv_obj_set_size(editor_results_box, 236, 140);
    lv_obj_set_pos(editor_results_box, 62, 168);
    lv_obj_set_style_bg_opa(editor_results_box, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(editor_results_box, 0, 0);
    lv_obj_set_style_pad_all(editor_results_box, 0, 0);
    lv_obj_set_scrollbar_mode(editor_results_box, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_add_flag(editor_results_box, LV_OBJ_FLAG_HIDDEN);
}

// ---------- Wi-Fi Power Control, Network Scanner & Setup Screen ----------
#define MAX_WIFI_SCAN_APS 8

typedef struct {
    char ssid[33];
    int8_t rssi;
    bool open_net;
} wifi_scan_entry_t;

static wifi_scan_entry_t wifi_scan_list[MAX_WIFI_SCAN_APS];
static int wifi_scan_count = 0;

static bool wifi_radio_enabled = true; /* Enabled during pre-match setup, auto-off during match */
static bool wifi_connected_flag = false;
static bool wifi_show_scan_view = true;
static bool wifi_kb_shift = false;
static int wifi_active_field = 1; /* 0 = SSID, 1 = Password */
static char wifi_ssid_buf[33] = {0};
static char wifi_pass_buf[65] = {0};

static lv_obj_t *btn_wifi_power = NULL;
static lv_obj_t *lbl_wifi_power = NULL;
static lv_obj_t *lbl_wifi_status = NULL;
static lv_obj_t *btn_wifi_mode_toggle = NULL;
static lv_obj_t *lbl_wifi_mode_toggle = NULL;
static lv_obj_t *wifi_scan_box = NULL;
static lv_obj_t *get_wifi_scroll_box(void)
{
    return wifi_show_scan_view ? wifi_scan_box : NULL;
}
static lv_obj_t *wifi_manual_box = NULL;
static lv_obj_t *lbl_wifi_ssid = NULL;
static lv_obj_t *lbl_wifi_pass = NULL;
static knobby_kb_t *wifi_kb = NULL;

static void refresh_wifi_power_ui(void);
static void refresh_wifi_fields(void);
static void refresh_wifi_scan_list_ui(void);
static void wifi_set_view_mode(bool show_scan);
static void event_wifi_connect_click(lv_event_t *e);

bool wifi_is_enabled(void)
{
    return wifi_radio_enabled;
}

void wifi_set_enabled(bool enabled)
{
    wifi_radio_enabled = enabled;
    if (!enabled) {
        wifi_connected_flag = false;
#if !defined(SIMULATOR) && !defined(__EMSCRIPTEN__)
        knobby_wifi_set_enabled_esp(false, NULL, NULL);
#endif
    } else {
#if !defined(SIMULATOR) && !defined(__EMSCRIPTEN__)
        knobby_wifi_set_enabled_esp(true, db.wifi_ssid, db.wifi_pass);
        wifi_connected_flag = knobby_wifi_is_connected_esp();
#endif
    }
    refresh_wifi_power_ui();
}

static void esp32_wifi_connect_sta(const char *ssid, const char *pass)
{
    wifi_radio_enabled = true;
    snprintf(db.wifi_ssid, sizeof(db.wifi_ssid), "%s", ssid);
    snprintf(db.wifi_pass, sizeof(db.wifi_pass), "%s", pass);
    wifi_creds_remember(ssid, pass);
    profiles_save_storage();

#if !defined(SIMULATOR) && !defined(__EMSCRIPTEN__)
    knobby_wifi_connect_esp(ssid, pass);
    wifi_connected_flag = knobby_wifi_is_connected_esp();
#else
    wifi_connected_flag = (ssid[0] != '\0');
#endif
    refresh_wifi_power_ui();
}

static void wifi_run_network_scan(void)
{
    int scan_rc = 0;
    wifi_scan_count = 0;
    wifi_radio_enabled = true;

#if !defined(SIMULATOR) && !defined(__EMSCRIPTEN__)
    {
        knobby_wifi_ap_t aps[MAX_WIFI_SCAN_APS];
        scan_rc = knobby_wifi_scan_esp(aps, MAX_WIFI_SCAN_APS);
        for (int i = 0; i < scan_rc && wifi_scan_count < MAX_WIFI_SCAN_APS; i++) {
            wifi_scan_entry_t *e = &wifi_scan_list[wifi_scan_count++];
            snprintf(e->ssid, sizeof(e->ssid), "%s", aps[i].ssid);
            e->rssi = aps[i].rssi;
            e->open_net = aps[i].open_net;
        }
    }
#else
    /* Simulator preview list (browsers cannot access hardware Wi-Fi SSIDs) */
    static const wifi_scan_entry_t sim_aps[4] = {
        {"Home-WiFi-2.4G",  -48, false},
        {"iPhone Hotspot",  -54, false},
        {"LGS-Guest",       -62, true},
        {"CommandZone",     -74, false},
    };
    for (int i = 0; i < 4; i++) {
        wifi_scan_list[wifi_scan_count++] = sim_aps[i];
    }
#endif

    refresh_wifi_scan_list_ui();
    wifi_set_view_mode(true);
    if (lbl_wifi_status != NULL) {
        char sbuf[56];
        if (wifi_scan_count > 0) {
            snprintf(sbuf, sizeof(sbuf), "Found %d networks - tap one", wifi_scan_count);
            lv_obj_set_style_text_color(lbl_wifi_status, lv_color_hex(IOS_BLUE), 0);
        } else if (scan_rc < 0) {
            snprintf(sbuf, sizeof(sbuf), "Scan error (%d)", scan_rc);
            lv_obj_set_style_text_color(lbl_wifi_status, lv_color_hex(IOS_RED), 0);
        } else {
            snprintf(sbuf, sizeof(sbuf), "No 2.4GHz networks found");
            lv_obj_set_style_text_color(lbl_wifi_status, lv_color_hex(IOS_ORANGE), 0);
        }
        lv_label_set_text(lbl_wifi_status, sbuf);
    }
}

static void refresh_wifi_power_ui(void)
{
    if (btn_wifi_power != NULL && lbl_wifi_power != NULL) {
        if (wifi_radio_enabled) {
            lv_label_set_text(lbl_wifi_power, "ON");
            lv_obj_set_style_bg_color(btn_wifi_power, lv_color_hex(IOS_GREEN), 0);
            lv_obj_set_style_text_color(lbl_wifi_power, lv_color_black(), 0);
        } else {
            lv_label_set_text(lbl_wifi_power, "OFF");
            lv_obj_set_style_bg_color(btn_wifi_power, lv_color_hex(IOS_RED), 0);
            lv_obj_set_style_text_color(lbl_wifi_power, lv_color_white(), 0);
        }
    }
    if (lbl_wifi_status != NULL) {
        char sbuf[56];
#if !defined(SIMULATOR) && !defined(__EMSCRIPTEN__)
        wifi_connected_flag = knobby_wifi_is_connected_esp();
#endif
        if (!wifi_radio_enabled) {
            lv_label_set_text(lbl_wifi_status, "Wi-Fi OFF (Battery Saver)");
            lv_obj_set_style_text_color(lbl_wifi_status, lv_color_hex(IOS_ORANGE), 0);
        } else if (wifi_connected_flag && wifi_ssid_buf[0] != '\0') {
            snprintf(sbuf, sizeof(sbuf), "Connected: %s", wifi_ssid_buf);
            lv_label_set_text(lbl_wifi_status, sbuf);
            lv_obj_set_style_text_color(lbl_wifi_status, lv_color_hex(IOS_GREEN), 0);
        } else {
            lv_label_set_text(lbl_wifi_status, "Tap Scan or enter Wi-Fi");
            lv_obj_set_style_text_color(lbl_wifi_status, lv_color_hex(IOS_SUBTEXT), 0);
        }
    }
}

void profiles_start_boot_sync(void)
{
    if (boot_sync_launched) return;
    boot_sync_launched = true;
#if !defined(SIMULATOR) && !defined(__EMSCRIPTEN__)
    if (db_ptr == NULL) return;
    if (net_sync_status() != NET_SYNC_OFF) return;

    knobby_wifi_cred_t creds[MAX_SAVED_WIFIS];
    int count = 0;
    memset(creds, 0, sizeof(creds));

    /* Put the last-used SSID first as fallback priority, then all other saved networks */
    if (db.wifi_ssid[0] != '\0') {
        snprintf(creds[count].ssid, sizeof(creds[count].ssid), "%s", db.wifi_ssid);
        snprintf(creds[count].pass, sizeof(creds[count].pass), "%s", db.wifi_pass);
        count++;
    }
    for (int i = 0; i < wifi_saved_db.count && i < MAX_SAVED_WIFIS && count < MAX_SAVED_WIFIS; i++) {
        const char *s = wifi_saved_db.entries[i].ssid;
        if (s[0] == '\0') continue;
        bool dup = false;
        for (int j = 0; j < count; j++) {
            if (strcmp(creds[j].ssid, s) == 0) { dup = true; break; }
        }
        if (dup) continue;
        snprintf(creds[count].ssid, sizeof(creds[count].ssid), "%s", s);
        snprintf(creds[count].pass, sizeof(creds[count].pass), "%s", wifi_saved_db.entries[i].pass);
        count++;
    }

    if (count == 0) return;

    wifi_radio_enabled = true;
    boot_sync_stage = BOOT_SYNC_WIFI_SCAN;
    boot_sync_stage_tick = lv_tick_get();
    if (!knobby_wifi_boot_autoconnect_esp(creds, count)) {
        wifi_radio_enabled = false;
        boot_sync_stage = BOOT_SYNC_NONE;
    }
    refresh_wifi_power_ui();
#endif
}

void profiles_cancel_boot_sync(void)
{
    boot_sync_stage = BOOT_SYNC_NONE;
#if !defined(SIMULATOR) && !defined(__EMSCRIPTEN__)
    knobby_wifi_boot_cancel_esp();
#endif
    /* Do not leave wifi_radio_enabled latched true when entering ESP-NOW */
    if (!knobby_ota_is_active() && !knobby_web_bridge_is_active()) {
        wifi_radio_enabled = false;
        wifi_connected_flag = false;
    }
}

void profiles_boot_sync_tick(void)
{
    if (boot_sync_stage == BOOT_SYNC_NONE) return;
    static uint32_t last_tick = 0;
    if (lv_tick_elaps(last_tick) < 250U) return;
    last_tick = lv_tick_get();
    (void)profiles_get_boot_sync_progress(NULL, 0, NULL);
}

void knobby_on_boot_wifi_done(bool connected, const char *ssid, const char *pass)
{
    if (net_sync_status() != NET_SYNC_OFF) {
        boot_sync_stage = BOOT_SYNC_NONE;
        return;
    }
    if (!connected) {
        wifi_radio_enabled = false;
        wifi_connected_flag = false;
        refresh_wifi_power_ui();
        if (boot_sync_stage != BOOT_SYNC_NONE) {
            boot_sync_stage = BOOT_SYNC_OFFLINE;
            boot_sync_stage_tick = lv_tick_get();
        }
        return;
    }

    wifi_radio_enabled = true;
    wifi_connected_flag = true;
    if (ssid != NULL && ssid[0] != '\0') {
        snprintf(wifi_ssid_buf, sizeof(wifi_ssid_buf), "%s", ssid);
        snprintf(wifi_pass_buf, sizeof(wifi_pass_buf), "%s", pass ? pass : "");
        if (db_ptr != NULL &&
            (strcmp(db.wifi_ssid, ssid) != 0 || strcmp(db.wifi_pass, pass ? pass : "") != 0)) {
            snprintf(db.wifi_ssid, sizeof(db.wifi_ssid), "%s", ssid);
            snprintf(db.wifi_pass, sizeof(db.wifi_pass), "%s", pass ? pass : "");
            wifi_creds_remember(db.wifi_ssid, db.wifi_pass);
            profiles_save_storage();
        }
    }
    refresh_wifi_power_ui();

    if (boot_sync_stage == BOOT_SYNC_NONE) return;

    /* Check for firmware updates FIRST before syncing Sheets so outdated devices
       never upload stats until they are on the latest firmware. */
    boot_sync_stage = BOOT_SYNC_OTA;
    boot_sync_stage_tick = lv_tick_get();
#if !defined(SIMULATOR) && !defined(__EMSCRIPTEN__)
    knobby_ota_maybe_auto_check();
#endif
}

static void boot_sync_power_off_wifi_if_idle(void)
{
#if !defined(SIMULATOR) && !defined(__EMSCRIPTEN__)
    /* Power Wi-Fi back off once boot sequence settles so light sleep engages;
       OTA badge stays cached in RAM and open_ota_screen() reconnects on demand. */
    lv_obj_t *cur = lv_scr_act();
    if (!knobby_ota_is_active() &&
        !knobby_ota_is_checking() &&
        !knobby_web_bridge_is_active() &&
        !knobby_scryfall_busy() &&
        cur != screen_wifi_setup &&
        cur != screen_ota_update &&
        cur != screen_phone_join) {
        wifi_set_enabled(false);
    }
#endif
}

#if defined(SIMULATOR) || defined(__EMSCRIPTEN__)
void profiles_sim_set_boot_sync(boot_sync_stage_t stage, int art_done, int art_total)
{
    sim_boot_sync_stage = stage;
    sim_boot_art_done = art_done;
    sim_boot_art_total = art_total;
}
#endif

boot_sync_stage_t profiles_get_boot_sync_progress(char *label_out, size_t label_sz, int *pct_out)
{
    if (label_out && label_sz > 0) label_out[0] = '\0';
    if (pct_out) *pct_out = 0;

    if (net_sync_status() != NET_SYNC_OFF) {
        boot_sync_stage = BOOT_SYNC_NONE;
        return BOOT_SYNC_NONE;
    }

#if defined(SIMULATOR) || defined(__EMSCRIPTEN__)
    if (sim_boot_sync_stage != BOOT_SYNC_NONE) {
        int pct = 0;
        switch (sim_boot_sync_stage) {
        case BOOT_SYNC_WIFI_SCAN:
            pct = 15;
            if (label_out && label_sz) snprintf(label_out, label_sz, LV_SYMBOL_WIFI " Finding Wi-Fi...");
            break;
        case BOOT_SYNC_WIFI_CONNECT:
            pct = 25;
            if (label_out && label_sz) snprintf(label_out, label_sz, LV_SYMBOL_WIFI " Connecting...");
            break;
        case BOOT_SYNC_OTA:
            pct = 35;
            if (label_out && label_sz) snprintf(label_out, label_sz, LV_SYMBOL_DOWNLOAD " Checking updates...");
            break;
        case BOOT_SYNC_UPDATE_REQUIRED:
            pct = 100;
            if (label_out && label_sz) snprintf(label_out, label_sz, LV_SYMBOL_DOWNLOAD " Update to sync!");
            break;
        case BOOT_SYNC_SHEETS:
            pct = 50;
            if (label_out && label_sz) snprintf(label_out, label_sz, LV_SYMBOL_REFRESH " Syncing stats...");
            break;
        case BOOT_SYNC_ART: {
            int tot = (sim_boot_art_total > 0) ? sim_boot_art_total : 12;
            int dn = (sim_boot_art_done < 0) ? 0 : (sim_boot_art_done > tot ? tot : sim_boot_art_done);
            pct = 55 + (dn * 40) / tot;
            if (label_out && label_sz) snprintf(label_out, label_sz, LV_SYMBOL_IMAGE " Caching art %d/%d", dn, tot);
            break;
        }
        case BOOT_SYNC_DONE:
            pct = 100;
            if (label_out && label_sz) snprintf(label_out, label_sz, LV_SYMBOL_OK " Synced!");
            break;
        case BOOT_SYNC_OFFLINE:
            pct = 0;
            if (label_out && label_sz) snprintf(label_out, label_sz, LV_SYMBOL_WIFI " No known Wi-Fi");
            break;
        default:
            return BOOT_SYNC_NONE;
        }
        if (pct_out) *pct_out = pct;
        return sim_boot_sync_stage;
    }
    return BOOT_SYNC_NONE;
#else
    /* Live ESP32-S3 boot & background sync state progression:
       Wi-Fi Scan -> Wi-Fi Connect -> Check OTA Updates FIRST ->
       (if update available: hold sync -> Update Required;
        if up to date: Sync Sheets -> Precache Art -> Done) */
    if (boot_sync_stage == BOOT_SYNC_WIFI_SCAN || boot_sync_stage == BOOT_SYNC_WIFI_CONNECT) {
        int st = knobby_wifi_boot_stage_esp();
        if (st == 2) {
            boot_sync_stage = BOOT_SYNC_WIFI_CONNECT;
            if (label_out && label_sz) snprintf(label_out, label_sz, LV_SYMBOL_WIFI " Connecting...");
            if (pct_out) *pct_out = 25;
        } else {
            boot_sync_stage = BOOT_SYNC_WIFI_SCAN;
            if (label_out && label_sz) snprintf(label_out, label_sz, LV_SYMBOL_WIFI " Finding Wi-Fi...");
            if (pct_out) *pct_out = 12;
        }
        return boot_sync_stage;
    }

    if (boot_sync_stage == BOOT_SYNC_OTA) {
        knobby_ota_maybe_auto_check();
        if (knobby_ota_is_checking() || lv_tick_elaps(boot_sync_stage_tick) < 600U) {
            if (label_out && label_sz) snprintf(label_out, label_sz, LV_SYMBOL_DOWNLOAD " Checking updates...");
            if (pct_out) *pct_out = 35;
            return BOOT_SYNC_OTA;
        }
        if (knobby_ota_update_available()) {
            /* Do NOT sync Sheets until the device is on the latest firmware */
            boot_sync_stage = BOOT_SYNC_UPDATE_REQUIRED;
            boot_sync_stage_tick = lv_tick_get();
        } else if (profiles_start_sheets_sync(true)) {
            boot_sync_stage = BOOT_SYNC_SHEETS;
            boot_sync_stage_tick = lv_tick_get();
        } else {
            profiles_precache_all_art();
            int done = 0, total = 0;
            bool active = false;
            knobby_scryfall_get_precache_progress(&done, &total, &active);
            boot_sync_stage = (active && total > 0) ? BOOT_SYNC_ART : BOOT_SYNC_DONE;
            boot_sync_stage_tick = lv_tick_get();
        }
    }

    if (boot_sync_stage == BOOT_SYNC_UPDATE_REQUIRED) {
        if (lv_tick_elaps(boot_sync_stage_tick) < 6000U) {
            if (label_out && label_sz) snprintf(label_out, label_sz, LV_SYMBOL_DOWNLOAD " Update to sync!");
            if (pct_out) *pct_out = 100;
            return BOOT_SYNC_UPDATE_REQUIRED;
        }
        boot_sync_stage = BOOT_SYNC_NONE;
        boot_sync_power_off_wifi_if_idle();
        return BOOT_SYNC_NONE;
    }

    if (boot_sync_stage == BOOT_SYNC_SHEETS) {
        if (label_out && label_sz) snprintf(label_out, label_sz, LV_SYMBOL_REFRESH " Syncing stats...");
        if (pct_out) *pct_out = 50;
        return BOOT_SYNC_SHEETS;
    }

    if (boot_sync_stage == BOOT_SYNC_ART) {
        int done = 0, total = 0;
        bool active = false;
        knobby_scryfall_get_precache_progress(&done, &total, &active);
        if (active && total > 0) {
            if (label_out && label_sz) snprintf(label_out, label_sz, LV_SYMBOL_IMAGE " Caching art %d/%d", done, total);
            if (pct_out) *pct_out = 55 + (done * 40) / total;
            return BOOT_SYNC_ART;
        }
        boot_sync_stage = BOOT_SYNC_DONE;
        boot_sync_stage_tick = lv_tick_get();
    }

    if (boot_sync_stage == BOOT_SYNC_DONE) {
        if (lv_tick_elaps(boot_sync_stage_tick) < 4000U) {
            if (label_out && label_sz) snprintf(label_out, label_sz, LV_SYMBOL_OK " Synced!");
            if (pct_out) *pct_out = 100;
            return BOOT_SYNC_DONE;
        }
        boot_sync_stage = BOOT_SYNC_NONE;
        boot_sync_power_off_wifi_if_idle();
        return BOOT_SYNC_NONE;
    }

    if (boot_sync_stage == BOOT_SYNC_OFFLINE) {
        if (lv_tick_elaps(boot_sync_stage_tick) < 2500U) {
            if (label_out && label_sz) snprintf(label_out, label_sz, LV_SYMBOL_WIFI " No known Wi-Fi");
            if (pct_out) *pct_out = 0;
            return BOOT_SYNC_OFFLINE;
        }
        boot_sync_stage = BOOT_SYNC_NONE;
        return BOOT_SYNC_NONE;
    }

    /* Also reflect manually-triggered Sheets sync or Art precache if user returns to Game Select */
    if (sheets_sync_in_flight) {
        if (label_out && label_sz) snprintf(label_out, label_sz, LV_SYMBOL_REFRESH " Syncing stats...");
        if (pct_out) *pct_out = 50;
        return BOOT_SYNC_SHEETS;
    }
    {
        int done = 0, total = 0;
        bool active = false;
        knobby_scryfall_get_precache_progress(&done, &total, &active);
        if (active && total > 0) {
            if (label_out && label_sz) snprintf(label_out, label_sz, LV_SYMBOL_IMAGE " Caching art %d/%d", done, total);
            if (pct_out) *pct_out = (done * 100) / total;
            return BOOT_SYNC_ART;
        }
    }
    return BOOT_SYNC_NONE;
#endif
}

static void wifi_set_view_mode(bool show_scan)
{
    wifi_show_scan_view = show_scan;
    if (wifi_scan_box != NULL) {
        if (show_scan) lv_obj_clear_flag(wifi_scan_box, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(wifi_scan_box, LV_OBJ_FLAG_HIDDEN);
    }
    if (wifi_manual_box != NULL) {
        if (show_scan) lv_obj_add_flag(wifi_manual_box, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_clear_flag(wifi_manual_box, LV_OBJ_FLAG_HIDDEN);
    }
    if (lbl_wifi_mode_toggle != NULL) {
        lv_label_set_text(lbl_wifi_mode_toggle, show_scan ? "Manual" : "Networks");
    }
}

static void refresh_wifi_fields(void)
{
    knobby_kb_set_placeholder(wifi_kb, (wifi_active_field == 0) ? "Wi-Fi SSID..." : "Wi-Fi Password...");
    knobby_kb_set_text(wifi_kb, (wifi_active_field == 0) ? wifi_ssid_buf : wifi_pass_buf);
    if (lbl_wifi_ssid != NULL) {
        char buf[48];
        snprintf(buf, sizeof(buf), "SSID: %s", wifi_ssid_buf[0] ? wifi_ssid_buf : "(tap to edit)");
        lv_label_set_text(lbl_wifi_ssid, buf);
        lv_obj_set_style_text_color(lbl_wifi_ssid,
            (wifi_active_field == 0) ? lv_color_hex(IOS_BLUE) : lv_color_white(), 0);
    }
    if (lbl_wifi_pass != NULL) {
        char buf[48];
        snprintf(buf, sizeof(buf), "Pass: %s", wifi_pass_buf[0] ? wifi_pass_buf : "(none / open)");
        lv_label_set_text(lbl_wifi_pass, buf);
        lv_obj_set_style_text_color(lbl_wifi_pass,
            (wifi_active_field == 1) ? lv_color_hex(IOS_BLUE) : lv_color_white(), 0);
    }
}

static void event_wifi_pick_scanned(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (idx < 0 || idx >= wifi_scan_count) return;
    const wifi_scan_entry_t *ap = &wifi_scan_list[idx];

    snprintf(wifi_ssid_buf, sizeof(wifi_ssid_buf), "%s", ap->ssid);
    const char *saved_pw = wifi_creds_find_pass(ap->ssid);
    if (ap->open_net || saved_pw != NULL) {
        snprintf(wifi_pass_buf, sizeof(wifi_pass_buf), "%s", saved_pw ? saved_pw : "");
        refresh_wifi_fields();
        event_wifi_connect_click(NULL);
    } else {
        wifi_pass_buf[0] = '\0';
        wifi_active_field = 1; /* New network: ask for password */
        refresh_wifi_fields();
        wifi_set_view_mode(false);
        if (lbl_wifi_status != NULL) {
            char sbuf[56];
            snprintf(sbuf, sizeof(sbuf), "Enter password for %s", ap->ssid);
            lv_label_set_text(lbl_wifi_status, sbuf);
            lv_obj_set_style_text_color(lbl_wifi_status, lv_color_hex(IOS_BLUE), 0);
        }
    }
}

static void refresh_wifi_scan_list_ui(void)
{
    int y = 0;
    if (wifi_scan_box == NULL) return;
    lv_obj_clean(wifi_scan_box);

    if (!wifi_radio_enabled) {
        lv_obj_t *off_lbl = lv_label_create(wifi_scan_box);
        lv_label_set_text(off_lbl, "Wi-Fi is turned OFF to save\nbattery during matches.\n\nTap ON or Scan to enable.");
        lv_obj_set_style_text_color(off_lbl, lv_color_hex(IOS_SUBTEXT), 0);
        lv_obj_set_style_text_font(off_lbl, &lv_font_montserrat_12, 0);
        lv_obj_set_style_text_align(off_lbl, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(off_lbl, LV_ALIGN_TOP_MID, 0, 26);
        return;
    }

    if (wifi_scan_count == 0) {
        lv_obj_t *empty = lv_label_create(wifi_scan_box);
        lv_label_set_text(empty, "Tap Scan to search for\navailable Wi-Fi networks.");
        lv_obj_set_style_text_color(empty, lv_color_hex(IOS_SUBTEXT), 0);
        lv_obj_set_style_text_font(empty, &lv_font_montserrat_14, 0);
        lv_obj_set_style_text_align(empty, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(empty, LV_ALIGN_TOP_MID, 0, 32);
        return;
    }

    for (int i = 0; i < wifi_scan_count; i++) {
        const wifi_scan_entry_t *ap = &wifi_scan_list[i];
        bool is_cur = (wifi_connected_flag && strcmp(wifi_ssid_buf, ap->ssid) == 0);
        lv_obj_t *row = make_card_row(wifi_scan_box, 232, 40, 0, (lv_coord_t)y,
                                      is_cur ? IOS_GREEN : IOS_BLUE,
                                      event_wifi_pick_scanned, (void *)(intptr_t)i);

        lv_obj_t *nl = lv_label_create(row);
        lv_label_set_text(nl, ap->ssid);
        lv_label_set_long_mode(nl, LV_LABEL_LONG_CLIP);
        lv_obj_set_width(nl, 152);
        lv_obj_set_style_text_color(nl, lv_color_white(), 0);
        lv_obj_set_style_text_font(nl, &lv_font_montserrat_14, 0);
        lv_obj_align(nl, LV_ALIGN_LEFT_MID, 18, 0);

        lv_obj_t *meta = lv_label_create(row);
        lv_label_set_text(meta, is_cur ? LV_SYMBOL_OK : (ap->open_net ? "Open" : "Lock"));
        lv_obj_set_style_text_color(meta,
            lv_color_hex(is_cur ? IOS_GREEN : IOS_SUBTEXT), 0);
        lv_obj_set_style_text_font(meta, &lv_font_montserrat_12, 0);
        lv_obj_align(meta, LV_ALIGN_RIGHT_MID, -10, 0);

        y += 45;
    }
}

static void event_wifi_power_toggle(lv_event_t *e)
{
    (void)e;
    wifi_set_enabled(!wifi_radio_enabled);
    if (!wifi_radio_enabled) {
        wifi_scan_count = 0;
        wifi_set_view_mode(true);
    }
    refresh_wifi_scan_list_ui();
}

static void event_wifi_scan_click(lv_event_t *e)
{
    (void)e;
    if (lbl_wifi_status != NULL) {
        lv_label_set_text(lbl_wifi_status, "Scanning 2.4GHz Wi-Fi...");
        lv_obj_set_style_text_color(lbl_wifi_status, lv_color_hex(IOS_BLUE), 0);
        lv_refr_now(NULL);
    }
    wifi_run_network_scan();
}

static void event_wifi_mode_toggle(lv_event_t *e)
{
    (void)e;
    wifi_set_view_mode(!wifi_show_scan_view);
}

static void event_wifi_select_field(lv_event_t *e)
{
    wifi_active_field = (int)(intptr_t)lv_event_get_user_data(e);
    refresh_wifi_fields();
    knobby_kb_set_visible(wifi_kb, true);
}

static void kb_wifi_clear_cb(void *ud)
{
    (void)ud;
    char *dst = (wifi_active_field == 0) ? wifi_ssid_buf : wifi_pass_buf;
    dst[0] = '\0';
    refresh_wifi_fields();
}

static void kb_wifi_min_cb(void *ud)
{
    (void)ud;
    knobby_kb_set_visible(wifi_kb, false);
}

static void kb_wifi_char_cb(char ch, void *ud)
{
    (void)ud;
    char *dst = (wifi_active_field == 0) ? wifi_ssid_buf : wifi_pass_buf;
    size_t max_len = (wifi_active_field == 0) ? sizeof(wifi_ssid_buf) : sizeof(wifi_pass_buf);
    if (knobby_kb_insert_char(wifi_kb, dst, max_len, ch)) {
        refresh_wifi_fields();
    }
}

static void kb_wifi_bksp_cb(void *ud)
{
    (void)ud;
    char *dst = (wifi_active_field == 0) ? wifi_ssid_buf : wifi_pass_buf;
    if (knobby_kb_backspace(wifi_kb, dst)) {
        refresh_wifi_fields();
    }
}

static void kb_wifi_connect_cb(void *ud)
{
    (void)ud;
    knobby_kb_set_visible(wifi_kb, false);
    event_wifi_connect_click(NULL);
}

static lv_timer_t *wifi_conn_timer = NULL;
static uint32_t wifi_conn_start_ms = 0;

static void wifi_conn_poll_cb(lv_timer_t *t)
{
    (void)t;
#if !defined(SIMULATOR) && !defined(__EMSCRIPTEN__)
    int st = knobby_wifi_status_esp();
    if (st == 3 /* WL_CONNECTED */) {
        char ip[24] = {0};
        knobby_wifi_ip_esp(ip, sizeof(ip));
        wifi_connected_flag = true;
        if (lbl_wifi_status != NULL) {
            char sbuf[64];
            snprintf(sbuf, sizeof(sbuf), "Connected (%s)", ip[0] ? ip : wifi_ssid_buf);
            lv_label_set_text(lbl_wifi_status, sbuf);
            lv_obj_set_style_text_color(lbl_wifi_status, lv_color_hex(IOS_GREEN), 0);
        }
        refresh_wifi_power_ui();
        if (wifi_conn_timer != NULL) lv_timer_pause(wifi_conn_timer);
        return;
    }
    if (st == 1 /* WL_NO_SSID_AVAIL */ || st == 4 /* WL_CONNECT_FAILED */ ||
        (lv_tick_get() - wifi_conn_start_ms) > 12000UL) {
        wifi_connected_flag = false;
        if (lbl_wifi_status != NULL) {
            lv_label_set_text(lbl_wifi_status, (st == 1) ? "SSID not found (2.4GHz only)" : "Connection failed - check pass");
            lv_obj_set_style_text_color(lbl_wifi_status, lv_color_hex(IOS_RED), 0);
        }
        refresh_wifi_power_ui();
        if (wifi_conn_timer != NULL) lv_timer_pause(wifi_conn_timer);
        return;
    }
#else
    if (wifi_conn_timer != NULL) lv_timer_pause(wifi_conn_timer);
#endif
}

static void event_wifi_connect_click(lv_event_t *e)
{
    (void)e;
    if (wifi_ssid_buf[0] == '\0') {
        if (lbl_wifi_status != NULL) {
            lv_label_set_text(lbl_wifi_status, "Scan or enter Wi-Fi SSID");
            lv_obj_set_style_text_color(lbl_wifi_status, lv_color_hex(IOS_ORANGE), 0);
        }
        return;
    }
    wifi_connected_flag = false;
    esp32_wifi_connect_sta(wifi_ssid_buf, wifi_pass_buf);
#if !defined(SIMULATOR) && !defined(__EMSCRIPTEN__)
    if (lbl_wifi_status != NULL) {
        char sbuf[56];
        snprintf(sbuf, sizeof(sbuf), "Connecting to %s...", wifi_ssid_buf);
        lv_label_set_text(lbl_wifi_status, sbuf);
        lv_obj_set_style_text_color(lbl_wifi_status, lv_color_hex(IOS_BLUE), 0);
    }
    wifi_conn_start_ms = lv_tick_get();
    if (wifi_conn_timer == NULL) {
        wifi_conn_timer = lv_timer_create(wifi_conn_poll_cb, 300, NULL);
    } else {
        lv_timer_resume(wifi_conn_timer);
    }
#else
    if (lbl_wifi_status != NULL) {
        char sbuf[56];
        snprintf(sbuf, sizeof(sbuf), "Connected: %s", wifi_ssid_buf);
        lv_label_set_text(lbl_wifi_status, sbuf);
        lv_obj_set_style_text_color(lbl_wifi_status, lv_color_hex(IOS_GREEN), 0);
    }
#endif
}

void open_wifi_setup_screen(void)
{
    snprintf(wifi_ssid_buf, sizeof(wifi_ssid_buf), "%s", db.wifi_ssid);
    snprintf(wifi_pass_buf, sizeof(wifi_pass_buf), "%s", db.wifi_pass);
    wifi_active_field = (wifi_ssid_buf[0] != '\0') ? 1 : 0;
    refresh_wifi_fields();
    refresh_wifi_power_ui();
    refresh_wifi_scan_list_ui();
    wifi_set_view_mode(true);
    load_screen_if_needed(screen_wifi_setup);
}

void build_wifi_setup_screen(void)
{
    screen_wifi_setup = lv_obj_create(NULL);
    lv_obj_set_size(screen_wifi_setup, 360, 360);
    ff6_style_screen(screen_wifi_setup);
    lv_obj_set_style_border_width(screen_wifi_setup, 0, 0);
    lv_obj_set_scrollbar_mode(screen_wifi_setup, LV_SCROLLBAR_MODE_OFF);

    make_top_back_btn(screen_wifi_setup);

    lv_obj_t *title = lv_label_create(screen_wifi_setup);
    lv_label_set_text(title, "Wi-Fi");
    lv_obj_set_style_text_color(title, lv_color_white(), 0);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_16, 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, -8, 30);

    /* Top-right Wi-Fi ON/OFF power pill */
    btn_wifi_power = make_card_row(screen_wifi_setup, 54, 28, 204, 27,
                                   0, event_wifi_power_toggle, NULL);
    lv_obj_set_style_radius(btn_wifi_power, 14, 0);
    lv_obj_set_style_border_width(btn_wifi_power, 0, 0);
    lbl_wifi_power = lv_label_create(btn_wifi_power);
    lv_label_set_text(lbl_wifi_power, "ON");
    lv_obj_set_style_text_font(lbl_wifi_power, &lv_font_montserrat_12, 0);
    lv_obj_center(lbl_wifi_power);

    lbl_wifi_status = lv_label_create(screen_wifi_setup);
    lv_label_set_text(lbl_wifi_status, "Tap Scan or enter Wi-Fi");
    lv_label_set_long_mode(lbl_wifi_status, LV_LABEL_LONG_CLIP);
    lv_obj_set_width(lbl_wifi_status, 236);
    lv_obj_set_style_text_align(lbl_wifi_status, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(lbl_wifi_status, lv_color_hex(IOS_SUBTEXT), 0);
    lv_obj_set_style_text_font(lbl_wifi_status, &lv_font_montserrat_12, 0);
    lv_obj_align(lbl_wifi_status, LV_ALIGN_TOP_MID, 0, 62);

    /* Action Row: [Scan Networks] | [Manual / Networks] */
    {
        lv_obj_t *bscan = make_card_row(screen_wifi_setup, 134, 30, 62, 82,
                                        0, event_wifi_scan_click, NULL);
        lv_obj_set_style_radius(bscan, 15, 0);
        lv_obj_set_style_bg_color(bscan, lv_color_hex(IOS_BLUE), 0);
        lv_obj_set_style_border_width(bscan, 0, 0);
        lv_obj_t *ls = lv_label_create(bscan);
        lv_label_set_text(ls, LV_SYMBOL_WIFI " Scan Networks");
        lv_obj_set_style_text_color(ls, lv_color_white(), 0);
        lv_obj_set_style_text_font(ls, &lv_font_montserrat_12, 0);
        lv_obj_center(ls);

        btn_wifi_mode_toggle = make_card_row(screen_wifi_setup, 94, 30, 204, 82,
                                             0, event_wifi_mode_toggle, NULL);
        lv_obj_set_style_radius(btn_wifi_mode_toggle, 15, 0);
        lv_obj_set_style_bg_color(btn_wifi_mode_toggle, lv_color_hex(IOS_CARD_ELEV), 0);
        lbl_wifi_mode_toggle = lv_label_create(btn_wifi_mode_toggle);
        lv_label_set_text(lbl_wifi_mode_toggle, "Manual");
        lv_obj_set_style_text_color(lbl_wifi_mode_toggle, lv_color_hex(IOS_BLUE), 0);
        lv_obj_set_style_text_font(lbl_wifi_mode_toggle, &lv_font_montserrat_12, 0);
        lv_obj_center(lbl_wifi_mode_toggle);
    }

    /* View A: Scanned Networks List */
    wifi_scan_box = lv_obj_create(screen_wifi_setup);
    lv_obj_set_size(wifi_scan_box, 236, 186);
    lv_obj_set_pos(wifi_scan_box, 62, 120);
    lv_obj_set_style_bg_opa(wifi_scan_box, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(wifi_scan_box, 0, 0);
    lv_obj_set_style_pad_all(wifi_scan_box, 0, 0);
    lv_obj_set_scrollbar_mode(wifi_scan_box, LV_SCROLLBAR_MODE_AUTO);

    /* View B: Manual SSID / Password Entry + Large Unified Keyboard */
    wifi_manual_box = make_plain_box(screen_wifi_setup, 360, 240);
    lv_obj_set_pos(wifi_manual_box, 0, 114);
    lv_obj_add_flag(wifi_manual_box, LV_OBJ_FLAG_HIDDEN);

    {
        lv_obj_t *b_ssid = make_card_row(wifi_manual_box, 236, 28, 62, 0,
                                         0, event_wifi_select_field, (void *)(intptr_t)0);
        lv_obj_set_style_radius(b_ssid, 8, 0);
        lbl_wifi_ssid = lv_label_create(b_ssid);
        lv_label_set_text(lbl_wifi_ssid, "SSID:");
        lv_label_set_long_mode(lbl_wifi_ssid, LV_LABEL_LONG_CLIP);
        lv_obj_set_width(lbl_wifi_ssid, 216);
        lv_obj_set_style_text_font(lbl_wifi_ssid, &lv_font_montserrat_12, 0);
        lv_obj_align(lbl_wifi_ssid, LV_ALIGN_LEFT_MID, 10, 0);

        lv_obj_t *b_pass = make_card_row(wifi_manual_box, 236, 28, 62, 32,
                                         0, event_wifi_select_field, (void *)(intptr_t)1);
        lv_obj_set_style_radius(b_pass, 8, 0);
        lbl_wifi_pass = lv_label_create(b_pass);
        lv_label_set_text(lbl_wifi_pass, "Pass:");
        lv_label_set_long_mode(lbl_wifi_pass, LV_LABEL_LONG_CLIP);
        lv_obj_set_width(lbl_wifi_pass, 216);
        lv_obj_set_style_text_font(lbl_wifi_pass, &lv_font_montserrat_12, 0);
        lv_obj_align(lbl_wifi_pass, LV_ALIGN_LEFT_MID, 10, 0);

        wifi_kb = knobby_kb_create(screen_wifi_setup, 0, "Go",
                                   kb_wifi_char_cb, kb_wifi_bksp_cb, kb_wifi_connect_cb, NULL);
        knobby_kb_set_callbacks(wifi_kb, kb_wifi_clear_cb, kb_wifi_min_cb);
        knobby_kb_set_placeholder(wifi_kb, "Wi-Fi SSID...");
        knobby_kb_set_visible(wifi_kb, false);
    }

    refresh_wifi_power_ui();
}

/* ---------- Table Sync v2: Commander Roster & Art Sync ---------- */
static uint16_t commanders_version = 0;

void net_sync_commit_commanders(void)
{
    commanders_version++;
    if (net_sync_status() != NET_SYNC_OFF) {
        net_sync_send_commanders();
    }
}

void net_sync_fill_commanders(net_sync_commanders_t *out)
{
    if (out == NULL) return;
    memset(out, 0, sizeof(*out));
    out->version = commanders_version;
    uint8_t bmask = 0;
    for (int i = 0; i < MAX_DISPLAY_PLAYERS; i++) {
        out->colors[i] = player_commander_color[i];
        if (player_cmdr_borrowed[i]) {
            bmask |= (uint8_t)(1u << i);
        }
        snprintf(out->commanders[i], NET_SYNC_CMDR_LEN, "%s", player_commanders[i]);
    }
    out->borrowed_mask = bmask;
}

void net_sync_apply_commanders(const net_sync_commanders_t *in, int wins_ties)
{
    if (in == NULL) return;
    int16_t newer = (int16_t)(in->version - commanders_version);
    if (newer < 0) {
        net_sync_send_commanders();
        return;
    }
    if (newer == 0 && !wins_ties) return;
    commanders_version = in->version;

    bool any_changed = false;
    for (int i = 0; i < MAX_DISPLAY_PLAYERS; i++) {
        char safe_name[COMMANDER_NAME_LEN];
        bool is_borrowed = ((in->borrowed_mask & (uint8_t)(1u << i)) != 0);
        snprintf(safe_name, sizeof(safe_name), "%.*s", NET_SYNC_CMDR_LEN - 1, in->commanders[i]);
        player_cmdr_borrowed[i] = is_borrowed;
        if (strcmp(player_commanders[i], safe_name) != 0) {
            snprintf(player_commanders[i], COMMANDER_NAME_LEN, "%s", safe_name);
            player_commander_color[i] = in->colors[i] % CUSTOM_COLOR_COUNT;
            if (safe_name[0] != '\0') {
                player_has_commander_bg[i] = true;
                player_art_img_ready[i] = false;
                player_has_override[i] = true;
                player_life_color[i] = false;
                player_color_index[i] = player_commander_color[i];
                if (!is_borrowed && !is_default_player_name(player_names[i])) {
                    save_current_seat_profile(i);
                }
                scryfall_fetch_for_seat(i, safe_name, "");
            } else {
                player_has_commander_bg[i] = false;
                player_art_img_ready[i] = false;
            }
            any_changed = true;
        }
    }
    if (any_changed) {
        refresh_player_ui();
        if (lv_scr_act() == screen_table_setup) {
            refresh_table_setup_ui();
        }
    }
}
