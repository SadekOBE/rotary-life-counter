#ifndef _PROFILES_H
#define _PROFILES_H

#include "../../core/types.h"

#define MAX_SAVED_PROFILES      12
#define MAX_PROFILE_COMMANDERS  15
#define MAX_MATCH_HISTORY       40
#define MATCH_ID_LEN            24
#define MAX_SYNCED_TALLIES      24
#define COMMANDER_NAME_LEN      28
#define SCRYFALL_URL_LEN       128
#define MAX_SCRYFALL_RESULTS     6

typedef struct {
    char name[COMMANDER_NAME_LEN];
    char art_crop_url[SCRYFALL_URL_LEN];
    uint8_t color_index;
} saved_commander_t;

typedef struct {
    bool in_use;
    char name[16];
    char commander[COMMANDER_NAME_LEN];
    char art_crop_url[SCRYFALL_URL_LEN];
    uint8_t color_index;
    uint8_t commander_count;
    saved_commander_t commanders[MAX_PROFILE_COMMANDERS];
    uint16_t games_played;
    uint16_t wins;
} saved_profile_t;

typedef struct {
    uint32_t duration_sec;
    uint16_t final_turn;
    uint8_t player_count;
    uint8_t winner_index;
    char winner_name[16];
    char winner_commander[COMMANDER_NAME_LEN];
    char players[MAX_DISPLAY_PLAYERS][16];
    char commanders[MAX_DISPLAY_PLAYERS][COMMANDER_NAME_LEN];
} match_record_t;

typedef struct {
    char name[COMMANDER_NAME_LEN];
    uint16_t games;
    uint16_t wins;
} synced_tally_t;

// ---------- screens ----------
extern lv_obj_t *screen_profiles_menu;
extern lv_obj_t *screen_profile_decks;
extern lv_obj_t *screen_commander_picker;
extern lv_obj_t *screen_commander_custom;
extern lv_obj_t *screen_stats;
extern lv_obj_t *screen_stats_overall;
extern lv_obj_t *screen_stats_winner;
extern lv_obj_t *screen_match_detail;
extern lv_obj_t *screen_match_setup;
extern lv_obj_t *screen_table_setup;
extern lv_obj_t *screen_seat_editor;
extern lv_obj_t *screen_wifi_setup;
extern bool match_setup_pending;

// ---------- active game commander & Scryfall art state ----------
extern char player_commanders[MAX_DISPLAY_PLAYERS][COMMANDER_NAME_LEN];
extern char player_commander_art_urls[MAX_DISPLAY_PLAYERS][SCRYFALL_URL_LEN];
extern uint8_t player_commander_color[MAX_DISPLAY_PLAYERS];
extern bool player_has_commander_bg[MAX_DISPLAY_PLAYERS];
extern lv_img_dsc_t player_art_img_dsc[MAX_DISPLAY_PLAYERS];
extern bool player_art_img_ready[MAX_DISPLAY_PLAYERS];
extern uint32_t player_art_gen[MAX_DISPLAY_PLAYERS];

// ---------- lifecycle & persistence ----------
void profiles_init(void);
void profiles_save_storage(void);
void build_profiles_screens(void);
void build_stats_screen(void);
void build_match_setup_screen(void);
void build_wifi_setup_screen(void);

// ---------- navigation ----------
void open_profiles_menu(void);
void profiles_precache_all_art(void);
void open_profile_decks_screen(int profile_idx);
void open_commander_picker(void);
void open_commander_custom(void);
void open_stats_screen(void);
void open_overall_stats_screen(void);
void stats_toggle_screen(void);
void stats_knob_scroll(int delta);
void profiles_knob_scroll(int delta);
void open_stats_winner_screen(void);
void open_match_setup_screen(void);
void profiles_set_host_setup_pending(bool pending);
void open_table_setup_screen(void);
void open_phone_join_screen(lv_obj_t *return_scr);
void open_seat_editor(int seat);
void open_wifi_setup_screen(void);
bool wifi_is_enabled(void);
void wifi_set_enabled(bool enabled);

extern lv_obj_t *screen_phone_join;

// ---------- boot auto-connect, stats sync & art cache ----------
typedef enum {
    BOOT_SYNC_NONE = 0,
    BOOT_SYNC_WIFI_SCAN,
    BOOT_SYNC_WIFI_CONNECT,
    BOOT_SYNC_SHEETS,
    BOOT_SYNC_ART,
    BOOT_SYNC_OTA,
    BOOT_SYNC_DONE,
    BOOT_SYNC_OFFLINE,
    BOOT_SYNC_UPDATE_REQUIRED,
} boot_sync_stage_t;

void profiles_start_boot_sync(void);
void profiles_cancel_boot_sync(void);
void profiles_boot_sync_tick(void);
boot_sync_stage_t profiles_get_boot_sync_progress(char *label_out, size_t label_sz, int *pct_out);
#if defined(SIMULATOR) || defined(__EMSCRIPTEN__)
void profiles_sim_set_boot_sync(boot_sync_stage_t stage, int art_done, int art_total);
#endif

void match_setup_knob_players(int delta);
bool profiles_handle_back(lv_obj_t *screen);
void scryfall_fetch_for_seat(int seat, const char *card_name, const char *explicit_url);
void scryfall_search_cards(int seat, const char *query);

// ---------- profile & commander operations ----------
void save_current_seat_profile(int seat);
void load_profile_into_seat(int profile_idx, int seat);
void set_seat_commander(int seat, const char *cmdr_name, uint8_t color_idx, bool save_to_profile);
void set_seat_commander_with_url(int seat, const char *cmdr_name, const char *art_url, uint8_t color_idx, bool save_to_profile);
void clear_seat_commander(int seat);

// ---------- match stat tracking ----------
void stats_match_started(void);
void stats_match_ended(void);
void stats_match_resumed(void);
uint32_t stats_get_match_elapsed_sec(void);
void stats_record_match_win(int winner_seat);
void stats_undo_current_match_win(void);
void stats_clear_history(void);

#endif // _PROFILES_H
