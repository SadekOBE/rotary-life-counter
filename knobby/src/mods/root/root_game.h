#ifndef _ROOT_GAME_H
#define _ROOT_GAME_H

#include <stdbool.h>
#include <stdint.h>
#include "root_art.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ROOT_MIN_PLAYERS        2
#define ROOT_MAX_PLAYERS        6
#define ROOT_MAX_POOL           (ROOT_MAX_PLAYERS + 1)
#define ROOT_MAX_SAVED_PLAYERS  24
#define ROOT_MAX_HISTORY        24
#define ROOT_NAME_LEN           16
#define ROOT_MAP_COUNT          6
#define ROOT_DECK_COUNT         3
#define ROOT_FACTION_COUNT      ROOT_ART_COUNT /* 13 factions */

#define ROOT_DB_PATH            "/mod_root.dat"
#define ROOT_DB_MAGIC           0x524F4F54UL /* 'ROOT' */
#define ROOT_DB_VERSION         1U

typedef struct {
    const char *name;
    const char *short_name;
    const char *subtitle;
    uint32_t    accent_hex;
    uint32_t    bg_hex;
} root_map_info_t;

typedef struct {
    const char *name;
    const char *short_name;
    const char *subtitle;
    uint32_t    accent_hex;
} root_deck_info_t;

typedef struct {
    const char *name;
    const char *short_name;
    bool        is_militant;
    uint8_t     art_idx;
    uint32_t    accent_hex;
} root_faction_info_t;

typedef struct {
    char     name[ROOT_NAME_LEN];
    uint16_t games;
    uint16_t wins;
} root_saved_player_t;

typedef struct {
    uint8_t  map_idx;
    uint8_t  deck_idx;
    uint8_t  player_count;
    uint8_t  winner_seat;      /* 0..player_count-1 (turn order = winner_seat + 1) */
    uint8_t  winner_faction;   /* 0..12 */
    uint16_t rounds;
    uint32_t duration_sec;
    char     names[ROOT_MAX_PLAYERS][ROOT_NAME_LEN];
    uint8_t  factions[ROOT_MAX_PLAYERS];
} root_match_record_t;

typedef struct {
    uint32_t magic;
    uint16_t version;
    uint16_t saved_count;
    uint32_t total_matches;
    uint16_t turn_order_games[ROOT_MAX_PLAYERS];
    uint16_t turn_order_wins[ROOT_MAX_PLAYERS];
    root_saved_player_t players[ROOT_MAX_SAVED_PLAYERS];
    uint16_t history_count;
    root_match_record_t history[ROOT_MAX_HISTORY];
} root_db_t;

typedef struct {
    /* Roster selected before ADSET */
    int  roster_count;
    char roster_names[ROOT_MAX_PLAYERS][ROOT_NAME_LEN];

    /* ADSET outputs */
    int  map_idx;
    int  deck_idx;

    /* Clockwise turn order: seat 0 = 1st, seat 1 = 2nd, ..., seat N-1 = Nth */
    int  player_count;
    char seat_names[ROOT_MAX_PLAYERS][ROOT_NAME_LEN];
    int  seat_factions[ROOT_MAX_PLAYERS]; /* -1 until drafted */

    /* ADSET Step D draft pool (player_count + 1 factions) */
    int  pool_count;
    int  pool_factions[ROOT_MAX_POOL];
    int  pool_picked_by[ROOT_MAX_POOL]; /* -1 available, else seat idx */
    bool militant_drafted;
    int  draft_pick_step;               /* 0..player_count-1 */
    int  draft_cursor;                  /* 0..pool_count-1 */

    /* Live match state */
    bool     active;
    bool     paused;
    bool     winner_recorded;
    int      active_seat;               /* 0..player_count-1 */
    int      round_number;              /* 1+ */
    int      total_turns;               /* 1+ */
    uint32_t match_elapsed_sec;
    uint32_t turn_elapsed_sec;
} root_match_t;

extern const root_map_info_t     root_maps[ROOT_MAP_COUNT];
extern const root_deck_info_t    root_decks[ROOT_DECK_COUNT];
extern const root_faction_info_t root_factions[ROOT_FACTION_COUNT];

extern root_db_t    root_db;
extern root_match_t root_match;

/* Persistence & Saved Players */
void root_db_init(void);
void root_db_save(void);
int  root_db_find_player(const char *name);
int  root_db_add_player(const char *name);
bool root_db_remove_player(int idx);
void root_db_record_match(int winner_seat);

/* Pre-ADSET Match Roster Helpers */
void root_roster_clear(void);
int  root_roster_find(const char *name);
bool root_roster_toggle(const char *name);
bool root_roster_add(const char *name);

/* ADSET Step A-D Logic */
void root_adset_begin(void);
void root_adset_roll_map(void);
void root_adset_step_map(int delta);
void root_adset_roll_deck(void);
void root_adset_step_deck(int delta);
void root_adset_roll_seats(void);
void root_adset_deal_factions(void);
int  root_adset_current_picker_seat(void);
bool root_adset_is_pool_locked(int pool_idx);
bool root_adset_can_pick(int pool_idx);
bool root_adset_pick_faction(int pool_idx); /* returns true once all players have drafted */
void root_adset_step_cursor(int delta);
bool root_adset_draft_complete(void);

/* Active Gameplay */
void root_match_start(void);
void root_match_pass_turn(void);
void root_match_tick_sec(void);
void root_match_end(void);

/* Ordinal helper ("1st", "2nd", ..., "6th") */
const char *root_ordinal(int pos_1based);

#ifdef __cplusplus
}
#endif

#endif /* _ROOT_GAME_H */
