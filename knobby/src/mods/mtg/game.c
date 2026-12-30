#include "ui_mp.h"
#include "game.h"
#include "../../../knobby_haptics.h"
#include "../../../knobby_audio.h"
#include "../../core/storage.h"
#include "damage_log.h"
#include "esp_random.h"
#if !defined(SIMULATOR) && !defined(__EMSCRIPTEN__)
#include "esp_timer.h"
#endif
#include "../../core/net_sync.h"
#include "profiles.h"
#include "../../core/welcome.h"
#include "../../core/hw.h"
#include "timer.h"
// Forward declarations for UI refresh (defined in screen modules)
extern void refresh_player_ui(void);
extern void refresh_player_life_fast(void);
extern void refresh_select_ui(void);
extern void refresh_damage_ui(void);
extern void refresh_all_damage_ui(void);
extern void refresh_rename_ui(void);
extern void select_kick_timer(void);

// ---------- state ----------
int active_enemy_count = 3;

enemy_state_t enemies[MAX_ENEMY_COUNT] = {
    {"P1", 0}, {"P2", 0}, {"P3", 0}, {"P4", 0}, {"P5", 0}
};

int selected_enemy = -1;
int dice_result = 0;

int player_life[MAX_DISPLAY_PLAYERS] = {40, 40, 40, 40, 40, 40};
bool player_selected[MAX_DISPLAY_PLAYERS] = {false};
char player_names[MAX_GAME_PLAYERS][16] = {
    "P1", "P2", "P3", "P4", "P5", "P6"
};
int menu_player = 0;
int cmd_damage_totals[MAX_GAME_PLAYERS][MAX_DISPLAY_PLAYERS] = {{0}};
int all_damage_value = 0;
int cmd_damage_target = -1;
static int damage_start_value = 0;
int pending_life_delta = 0;
bool life_preview_active = false;
int player_counters[MAX_DISPLAY_PLAYERS][COUNTER_TYPE_COUNT] = {{0}};
counter_type_t counter_edit_type = COUNTER_TYPE_COMMANDER_TAX;
int counter_edit_value = 0;
bool player_eliminated[MAX_DISPLAY_PLAYERS] = {false};
int monarch_player = -1;
int initiative_player = -1;
int day_night_state = DAY_NIGHT_NONE;
bool player_has_partner[MAX_GAME_PLAYERS] = {false};
int partner_cmd_damage_totals[MAX_GAME_PLAYERS][MAX_DISPLAY_PLAYERS] = {{0}};
/* Conceded players (manual elimination) tracked apart from auto-elimination,
   so an undo that recomputes auto conditions can't revive someone who
   manually conceded while still above 0 life. */
static bool player_manually_eliminated[MAX_DISPLAY_PLAYERS] = {false};

typedef struct {
    bool valid;
    uint8_t event_type;
    int source;
    int delta;
} elimination_action_t;

static elimination_action_t elimination_action[MAX_DISPLAY_PLAYERS] = {{0}};

// ---------- Floating Quick-Undo state ----------
typedef struct {
    bool valid;
    uint8_t event_type;
    int player;
    int source;
    int delta;
    char label[28];
} quick_undo_state_t;

static quick_undo_state_t quick_undo = {0};
static lv_timer_t *quick_undo_timer = NULL;

static void record_quick_undo(uint8_t event_type, int player, int source, int delta)
{
    if (player < 0 || player >= MAX_DISPLAY_PLAYERS || delta == 0) return;

    quick_undo.valid = true;
    quick_undo.event_type = event_type;
    quick_undo.player = player;
    quick_undo.source = source;
    quick_undo.delta = delta;

    if (event_type == LOG_EVT_LIFE) {
        snprintf(quick_undo.label, sizeof(quick_undo.label), "Undo %s %+d",
                 player_names[player], delta);
    } else if (event_type == LOG_EVT_CMD_DAMAGE) {
        snprintf(quick_undo.label, sizeof(quick_undo.label), "Undo Cmd %+d", delta);
    } else if (event_type == LOG_EVT_COUNTER) {
        const counter_definition_t *def = get_counter_definition((counter_type_t)source);
        const char *tag = (def != NULL && def->badge_text != NULL) ? def->badge_text : "Cnt";
        snprintf(quick_undo.label, sizeof(quick_undo.label), "Undo %s %+d", tag, delta);
    } else {
        snprintf(quick_undo.label, sizeof(quick_undo.label), "Undo");
    }

    if (quick_undo_timer != NULL) {
        lv_timer_reset(quick_undo_timer);
        lv_timer_resume(quick_undo_timer);
    }
}

static void quick_undo_timeout_cb(lv_timer_t *timer)
{
    (void)timer;
    quick_undo.valid = false;
    if (quick_undo_timer != NULL) {
        lv_timer_pause(quick_undo_timer);
    }
    refresh_player_ui();
}

bool quick_undo_available(void)
{
    return quick_undo.valid;
}

const char *quick_undo_label(void)
{
    return quick_undo.valid ? quick_undo.label : "Undo";
}

void dismiss_quick_undo(void)
{
    quick_undo.valid = false;
    if (quick_undo_timer != NULL) {
        lv_timer_pause(quick_undo_timer);
    }
}

void perform_quick_undo(void)
{
    quick_undo_state_t act;
    if (!quick_undo.valid) return;

    act = quick_undo;
    dismiss_quick_undo();

    if (act.event_type == LOG_EVT_LIFE) {
        undo_life_change(act.player, act.delta);
    } else if (act.event_type == LOG_EVT_CMD_DAMAGE) {
        undo_life_change(act.player, act.delta);
        undo_cmd_damage(act.source, act.player, act.delta);
    } else if (act.event_type == LOG_EVT_COUNTER) {
        undo_counter_change(act.player, act.source, act.delta);
    }

    damage_log_remove_last_for(act.player, act.event_type);
    check_match_victory();
    refresh_player_ui();
}

// ---------- Game Turn Counter & Active Turn state ----------
int game_turn_number = 1;
int turn_active_player = 0;
static bool suppress_turn_pass_sfx = false;
int match_winner_player = -1;
static int turn_starting_player = 0;
int match_initial_first_player = 0;
static int elim_order[MAX_DISPLAY_PLAYERS];
static int elim_order_count = 0;

void game_set_initial_first_player(int seat)
{
    if (seat >= 0 && seat < MAX_DISPLAY_PLAYERS) match_initial_first_player = seat;
}

static void record_elimination_seat(int seat)
{
    if (seat < 0 || seat >= MAX_DISPLAY_PLAYERS) return;
    for (int i = 0; i < elim_order_count; i++) {
        if (elim_order[i] == seat) return;
    }
    if (elim_order_count < MAX_DISPLAY_PLAYERS) {
        elim_order[elim_order_count++] = seat;
    }
}

static void remove_elimination_seat(int seat)
{
    for (int i = 0; i < elim_order_count; i++) {
        if (elim_order[i] == seat) {
            for (int j = i; j < elim_order_count - 1; j++) elim_order[j] = elim_order[j + 1];
            elim_order_count--;
            return;
        }
    }
}

int game_get_seat_turn_order(int seat, int player_count)
{
    if (player_count <= 0) return 0;
    int first = match_initial_first_player % player_count;
    if (first < 0) first = 0;
    int offset = (seat - first + player_count) % player_count;
    return offset + 1; /* 1-based turn order: 1st..4th */
}

void game_get_finish_turn_orders(int winner_seat, int player_count, uint8_t out_place_to[4])
{
    for (int i = 0; i < 4; i++) out_place_to[i] = 0;
    if (player_count <= 0 || winner_seat < 0 || winner_seat >= player_count) return;
    out_place_to[0] = (uint8_t)game_get_seat_turn_order(winner_seat, player_count);
    int slot = 1;
    /* Reverse elimination order: last eliminated = 2nd, prior = 3rd, first eliminated = 4th */
    for (int i = elim_order_count - 1; i >= 0 && slot < 4; i--) {
        int s = elim_order[i];
        if (s != winner_seat && s >= 0 && s < player_count) {
            out_place_to[slot++] = (uint8_t)game_get_seat_turn_order(s, player_count);
        }
    }
}
static bool chess_paused_by_menu = false;
static bool turn_paused_by_menu = false;

// ---------- Per-Player Chess Timer state ----------
int chess_timer_mode = CHESS_TIMER_OFF;
bool chess_timer_running = false;
int chess_active_player = 0;
int32_t chess_player_ms[MAX_DISPLAY_PLAYERS] = {0};

static lv_timer_t *chess_tick_timer = NULL;
static uint32_t chess_last_tick_ms = 0;
static int32_t chess_last_shown_sec = -1;
static void chess_ensure_timer(void);

int blitz_hourglasses[MAX_DISPLAY_PLAYERS] = {
    BLITZ_INITIAL_HOURGLASSES, BLITZ_INITIAL_HOURGLASSES,
    BLITZ_INITIAL_HOURGLASSES, BLITZ_INITIAL_HOURGLASSES,
    BLITZ_INITIAL_HOURGLASSES, BLITZ_INITIAL_HOURGLASSES
};

/* Blitz per-turn schedule:
   T1: 0:45, T2: 1:00, T3: 1:30, T4: 2:00, T5: 2:45,
   T6: 3:15, T7: 3:30, T8: 3:15, T9: 3:00, T10+: 2:45 */
static int32_t blitz_turn_ms(int turn)
{
    static const int32_t sec_table[10] = {
        45, 60, 90, 120, 165, 195, 210, 195, 180, 165
    };
    if (turn < 1) turn = 1;
    if (turn > 10) turn = 10;
    return sec_table[turn - 1] * 1000;
}

static int32_t chess_initial_ms_for_mode(int mode)
{
    switch (mode) {
        case CHESS_TIMER_20M: return blitz_turn_ms(1);
        case CHESS_TIMER_30M: return 30 * 60 * 1000;
        case CHESS_TIMER_40M: return 40 * 60 * 1000;
        default:              return 0;
    }
}



static lv_timer_t *life_preview_timer = NULL;

/* Per-player Lamport versions for Table Sync, scoped by a game epoch.
   Every local commit bumps the touched player's version and broadcasts
   a full state snapshot; adopting a remote block adopts its version.
   The epoch dominates the comparison (see net_sync_apply_state), so
   versions from different games are never compared against each other.
   uint16 wrap is handled with serial arithmetic. */
static uint16_t game_epoch = 0;
static bool host_match_started = false;

bool net_sync_host_match_started(void)
{
    if (net_sync_is_host()) return !match_setup_pending;
    return host_match_started;
}
static uint16_t player_version[MAX_DISPLAY_PLAYERS] = {0};
static uint16_t names_version = 0;
static uint16_t turn_version = 0;
static uint8_t  local_roulette_seq = 0;
static int8_t   local_roulette_target = 0;

static void start_synced_player_selection_animation(int target_player);

static void clear_player_elimination_action(int player);

static void net_sync_commit_player(int player)
{
    player_version[player]++;
    net_sync_send_state();
}

static void net_sync_commit_turn(void)
{
    turn_version++;
    net_sync_send_state();
}

void net_sync_commit_names(void)
{
    names_version++;
    net_sync_send_names();
}

void net_sync_begin_game(void)
{
    int i;
    game_epoch++;
    host_match_started = !match_setup_pending;
    turn_version = 1;
    for (i = 0; i < MAX_DISPLAY_PLAYERS; i++) player_version[i] = 1;
    if (names_version == 0) names_version = 1;
}

void net_sync_reset_versions(void)
{
    int i;
    game_epoch = 0;
    host_match_started = false;
    turn_version = 0;
    local_roulette_seq = 0;
    memset(player_version, 0, sizeof(player_version));
    names_version = 0;
    /* Joining a table: elimination-undo bookkeeping and the event log
       refer to a game this device is leaving behind; replaying either
       against adopted state would corrupt life and mirror the
       corruption table-wide. */
    for (i = 0; i < MAX_DISPLAY_PLAYERS; i++)
        clear_player_elimination_action(i);
    dismiss_quick_undo();
    damage_log_reset();
    dismiss_quick_undo();
    game_turn_number = 1;
    turn_active_player = 0;
    turn_starting_player = 0;
    match_initial_first_player = 0;
    elim_order_count = 0;
    match_winner_player = -1;
    chess_paused_by_menu = false;
    turn_paused_by_menu = false;
    stats_match_started();
    chess_reset_clocks();
}

#define MANA_ICON_COMMANDER "\xEE\xA7\x86"
#define MANA_ICON_PARTY     "\xEE\xA6\x87"
#define MANA_ICON_SKULL     "\xEE\x98\x98"
#define MANA_ICON_LEVEL     "\xEE\xA4\x80"

static const counter_definition_t counter_definitions[COUNTER_TYPE_COUNT] = {
    {"Commander\nTax", "Commander Tax", "C", MANA_ICON_COMMANDER, 0xA84300, true},
    {"Partner\nTax",   "Partner Tax",   "P", MANA_ICON_PARTY,     0x1565C0, true},
    {"Poison",         "Poison",        "!", MANA_ICON_SKULL,     0x2E7D32, true},
    {"Storm",          "Storm",         "S", NULL,                0x5E35B1, true},
};

static void clear_player_elimination_action(int player)
{
    if (player < 0 || player >= MAX_DISPLAY_PLAYERS) return;
    elimination_action[player].valid = false;
}

static void set_player_elimination_action(int player, uint8_t event_type, int source, int delta)
{
    if (player < 0 || player >= MAX_DISPLAY_PLAYERS) return;
    elimination_action[player].valid = true;
    elimination_action[player].event_type = event_type;
    elimination_action[player].source = source;
    elimination_action[player].delta = delta;
}

bool elimination_action_available(int player)
{
    if (player < 0 || player >= MAX_DISPLAY_PLAYERS) return false;
    return elimination_action[player].valid;
}

void undo_elimination_action(int player)
{
    if (!elimination_action_available(player)) return;

    elimination_action_t action = elimination_action[player];
    clear_player_elimination_action(player);

    if (action.event_type == LOG_EVT_LIFE) {
        undo_life_change(player, action.delta);
    } else if (action.event_type == LOG_EVT_CMD_DAMAGE) {
        undo_life_change(player, action.delta);
        undo_cmd_damage(action.source, player, action.delta);
    } else if (action.event_type == LOG_EVT_COUNTER) {
        undo_counter_change(player, action.source, action.delta);
    }

    /* Drop the log entry that caused the elimination so the same event can't
       be undone a second time from the Event Log. The eliminating event is
       the newest one for this player (eliminated players accrue no more). */
    damage_log_remove_last_for(player, action.event_type);
}

void check_player_elimination(int player)
{
    if (player < 0 || player >= MAX_DISPLAY_PLAYERS) return;
    bool was_eliminated = player_eliminated[player];
    bool now_eliminated = false;

    /* Elimination is a multiplayer concept: with a single tracked player
       there is no eliminated-menu route in the 1p UI, so eliminating
       player 0 would brick the counter until reset. */
    if (nvs_get_auto_eliminate() && nvs_get_players_to_track() > 1) {
        if (player_life[player] <= 0) {
            now_eliminated = true;
        } else {
            for (int i = 0; i < MAX_GAME_PLAYERS; i++) {
                if (i != player && (cmd_damage_totals[i][player] >= 21 || partner_cmd_damage_totals[i][player] >= 21)) {
                    now_eliminated = true;
                    break;
                }
            }
            if (!now_eliminated && player_counters[player][COUNTER_TYPE_POISON] >= 10) {
                now_eliminated = true;
            }
        }
    }

    if (player_manually_eliminated[player]) {
        now_eliminated = true;
    }

    player_eliminated[player] = now_eliminated;
    if (!now_eliminated) {
        clear_player_elimination_action(player);
    } else if (player_selected[player]) {
        /* An eliminated player is no longer a life-change target: drop it
           from the selection so the knob doesn't preview onto a dead panel
           that can't be tapped to deselect. */
        player_selected[player] = false;
        select_kick_timer();
    }

    if (was_eliminated != now_eliminated) {
        if (now_eliminated) {
            int track = nvs_get_players_to_track();
            knobby_audio_play(SFX_PLAYER_DEATH);
            if (track > 1) {
                /* If the round's starting player was eliminated, shift start to next alive */
                if (player == turn_starting_player) {
                    for (int step = 1; step <= track; step++) {
                        int cand = (player + step) % track;
                        if (!player_eliminated[cand]) {
                            turn_starting_player = cand;
                            break;
                        }
                    }
                }
                /* If active player was eliminated, pass turn to next alive player */
                if (player == turn_active_player) {
                    suppress_turn_pass_sfx = true;
                    advance_game_turn();
                    suppress_turn_pass_sfx = false;
                }
            }
        }
        check_match_victory();
        refresh_player_ui();
    }
}

void check_match_victory(void)
{
    int track = nvs_get_players_to_track();
    int alive_cnt = 0;
    int dead_cnt = 0;
    int last_alive = -1;

    if (track <= 1) return;

    for (int k = 0; k < track && k < MAX_DISPLAY_PLAYERS; k++) {
        if (player_eliminated[k] || player_life[k] <= 0) {
            dead_cnt++;
        } else {
            alive_cnt++;
            last_alive = k;
        }
    }

    if (alive_cnt == 1 && dead_cnt >= 1 && last_alive >= 0) {
        if (match_winner_player != last_alive) {
            match_winner_player = last_alive;
            timers_stop_for_win();
            stats_record_match_win(last_alive);
            ui_mp_start_win_celebration(last_alive);
            refresh_player_ui();
        }
    } else if (match_winner_player >= 0) {
        /* A winning elimination was undone — restore active match state! */
        match_winner_player = -1;
        ui_mp_stop_win_celebration();
    ui_mp_stop_monarch_draw_anim();
        stats_undo_current_match_win();
        stats_match_resumed();
        if (chess_timer_mode != CHESS_TIMER_OFF) {
            chess_timer_running = true;
            chess_paused_by_menu = false;
            chess_ensure_timer();
        }
        refresh_player_ui();
    }
}

void manual_eliminate_player(int player)
{
    if (player < 0 || player >= MAX_DISPLAY_PLAYERS) return;
    if (player_eliminated[player]) return;
    /* Same solo-mode exemption as check_player_elimination. */
    if (nvs_get_players_to_track() <= 1) return;
    player_eliminated[player] = true;
    player_manually_eliminated[player] = true;
    knobby_audio_play(SFX_PLAYER_DEATH);
    record_elimination_seat(player);
    clear_player_elimination_action(player);
    if (player_selected[player]) {
        player_selected[player] = false;
        select_kick_timer();
    }
    net_sync_commit_player(player);
    {
        int track = nvs_get_players_to_track();
        if (track > 1) {
            if (player == turn_starting_player) {
                for (int step = 1; step <= track; step++) {
                    int cand = (player + step) % track;
                    if (!player_eliminated[cand]) {
                        turn_starting_player = cand;
                        break;
                    }
                }
            }
            if (player == turn_active_player) {
                suppress_turn_pass_sfx = true;
                advance_game_turn();
                suppress_turn_pass_sfx = false;
            }
            check_match_victory();
        }
    }
    refresh_player_ui();
}

void manual_uneliminate_player(int player)
{
    int i;
    if (player < 0 || player >= MAX_DISPLAY_PLAYERS) return;
    if (!player_eliminated[player]) return;
    player_eliminated[player] = false;
    remove_elimination_seat(player);
    player_manually_eliminated[player] = false;
    match_winner_player = -1;
    clear_player_elimination_action(player);
    /* A remotely-caused elimination arrives with no local
       elimination_action to undo, so revival must also clear whatever
       condition would instantly re-kill the player — otherwise they
       come back at e.g. -2 life and re-die on the next touch. Pull
       each lethal condition just below its threshold, but only when
       auto-elimination would actually re-fire (same gate as
       check_player_elimination): with it off, life <= 0 or poison >=
       10 are legitimate alive states that must not be rewritten. */
    if (nvs_get_auto_eliminate() && nvs_get_players_to_track() > 1) {
        if (player_life[player] < 1) player_life[player] = 1;
        if (player_counters[player][COUNTER_TYPE_POISON] > 9)
            player_counters[player][COUNTER_TYPE_POISON] = 9;
        for (i = 0; i < MAX_GAME_PLAYERS; i++) {
            if (cmd_damage_totals[i][player] > 20)
                cmd_damage_totals[i][player] = 20;
            if (partner_cmd_damage_totals[i][player] > 20)
                partner_cmd_damage_totals[i][player] = 20;
        }
    }
    check_match_victory();
    net_sync_commit_player(player);
    refresh_player_ui();
}

// ---------- player colors ----------
static const uint32_t player_color_table[MAX_GAME_PLAYERS][LIFE_VIB_COUNT] = {
    /*  dim        mid        vivid  */
    {0x024D3A, 0x06D6A0, 0x66FFD9},  /* P1 green  (bottom-left) */
    {0x2A0A4D, 0x7B1FE0, 0x9C4DFF},  /* P2 purple (top-left)    */
    {0x0A3A4D, 0x29B6F6, 0x4FC3F7},  /* P3 blue   (top-right)   */
    {0x4D4400, 0xFFD600, 0xFFEA61},  /* P4 yellow (bottom-right) */
    {0x4D1C1C, 0xF44336, 0xFF5252},  /* P5 red    */
    {0x4D3300, 0xFF9800, 0xFFB74D},  /* P6 orange */
};

// ---------- custom color palette (18 colors) ----------
static const uint32_t custom_color_table[CUSTOM_COLOR_COUNT][LIFE_VIB_COUNT] = {
    /*  dim        mid        vivid  */
    {0x024D3A, 0x06D6A0, 0x66FFD9},  /*  0 Green (logo) */
    {0x2A0A4D, 0x7B1FE0, 0x9C4DFF},  /*  1 Purple */
    {0x0A3A4D, 0x29B6F6, 0x4FC3F7},  /*  2 Blue   */
    {0x4D4400, 0xFFD600, 0xFFEA61},  /*  3 Yellow */
    {0x4D1C1C, 0xF44336, 0xFF5252},  /*  4 Red    */
    {0x4D3300, 0xFF9800, 0xFFB74D},  /*  5 Orange */
    {0x004D4D, 0x00BCD4, 0x4DD0E1},  /*  6 Cyan   */
    {0x3D0A4D, 0xE040FB, 0xEA80FC},  /*  7 Pink   */
    {0x2D4D00, 0x8BC34A, 0xAED581},  /*  8 Lime   */
    {0x0A0A4D, 0x3F51B5, 0x7986CB},  /*  9 Indigo */
    {0x4D0A2A, 0xE91E63, 0xF06292},  /* 10 Rose   */
    {0x333333, 0xAAAAAA, 0xFFFFFF},  /* 11 White  */
    {0x00332E, 0x009688, 0x4DB6AC},  /* 12 Teal   */
    {0x4D3800, 0xFFC107, 0xFFD54F},  /* 13 Amber  */
    {0x2E1F16, 0x795548, 0xA1887F},  /* 14 Brown  */
    {0x1E2D33, 0x607D8B, 0x90A4AE},  /* 15 Gray   */
    {0x1A3D1A, 0xA5D6A7, 0x4CAF50},  /* 16 Sage   */
    {0x0A0A0A, 0x303030, 0x505050},  /* 17 Black  */
};

static const char *custom_color_names[CUSTOM_COLOR_COUNT] = {
    "Green", "Purple", "Blue", "Yellow",
    "Red", "Orange", "Cyan", "Pink",
    "Lime", "Indigo", "Rose", "White",
    "Teal", "Amber", "Brown", "Gray",
    "Sage", "Black",
};

// ---------- per-player color state (runtime only, lost on reboot) ----------
int player_color_index[MAX_DISPLAY_PLAYERS] = {0, 1, 2, 3, 4, 5};
bool player_life_color[MAX_DISPLAY_PLAYERS] = {false};
bool player_has_override[MAX_DISPLAY_PLAYERS] = {false};

lv_color_t get_player_color_vib(int index, int vibrancy)
{
    if (index < 0 || index >= MAX_GAME_PLAYERS) return lv_color_hex(0x303030);
    if (vibrancy < 0 || vibrancy >= LIFE_VIB_COUNT) vibrancy = LIFE_VIB_MID;
    return lv_color_hex(player_color_table[index][vibrancy]);
}

lv_color_t get_player_base_color(int index)
{
    return get_player_color_vib(index, LIFE_VIB_MID);
}

lv_color_t get_player_active_color(int index)
{
    return get_player_color_vib(index, LIFE_VIB_VIV);
}

lv_color_t get_player_text_color(int index)
{
    lv_color_t bg = get_player_base_color(index);
    return color_is_light(bg) ? lv_color_black() : lv_color_white();
}

lv_color_t get_player_preview_color(int index, int delta)
{
    if (index == 3) {
        /* P4 yellow: dark red / dark green for contrast */
        return (delta < 0) ? lv_color_hex(0x7A1020) : lv_color_hex(0x215A2A);
    }
    if (index == 0) {
        /* P1 green: bright red / white for contrast on green bg */
        return (delta < 0) ? lv_palette_main(LV_PALETTE_RED) : lv_color_white();
    }
    return (delta < 0) ? lv_palette_main(LV_PALETTE_RED) : lv_palette_main(LV_PALETTE_GREEN);
}

lv_color_t get_custom_color_vib(int index, int vibrancy)
{
    if (index < 0 || index >= CUSTOM_COLOR_COUNT) index = 0;
    if (vibrancy < 0 || vibrancy >= LIFE_VIB_COUNT) vibrancy = LIFE_VIB_MID;
    return lv_color_hex(custom_color_table[index][vibrancy]);
}

const char *get_custom_color_name(int index)
{
    if (index < 0 || index >= CUSTOM_COLOR_COUNT) index = 0;
    return custom_color_names[index];
}

lv_color_t get_effective_player_color(int player_i, int color_i, int vibrancy)
{
    if (player_i >= 0 && player_i < MAX_DISPLAY_PLAYERS && player_has_override[player_i]) {
        return get_custom_color_vib(player_color_index[player_i], vibrancy);
    }
    return get_player_color_vib(color_i, vibrancy);
}

int get_cmd_target_player_index(int row)
{
    int skip_player;
    int num = nvs_get_num_players();
    int count = 0;
    int i;

    if (row < 0 || row >= active_enemy_count) return row;

    if (cmd_damage_target >= 0) {
        skip_player = cmd_damage_target;
    } else {
        /* No explicit target — only hidden-screen repaints and the
           sim's direct navigation reach this (every live flow sets
           cmd_damage_target first): map as if the owner, player 0,
           were the target, so the enemy rows show players 1..n-1. */
        skip_player = 0;
    }

    for (i = 0; i < num; i++) {
        if (i == skip_player) continue;
        if (count == row) return i;
        count++;
    }

    return row;
}

const counter_definition_t *get_counter_definition(counter_type_t type)
{
    if (type < 0 || type >= COUNTER_TYPE_COUNT) return NULL;
    return &counter_definitions[type];
}

bool counter_type_is_enabled(counter_type_t type)
{
    const counter_definition_t *definition = get_counter_definition(type);

    return (definition != NULL) && definition->enabled;
}

int get_counter_value(int player, counter_type_t type)
{
    if (player < 0 || player >= MAX_DISPLAY_PLAYERS) return 0;
    if (type < 0 || type >= COUNTER_TYPE_COUNT) return 0;

    return player_counters[player][type];
}

void begin_counter_edit(int player, counter_type_t type)
{
    if (player < 0 || player >= MAX_DISPLAY_PLAYERS) return;
    if (type < 0 || type >= COUNTER_TYPE_COUNT) return;

    menu_player = player;
    counter_edit_type = type;
    counter_edit_value = player_counters[player][type];
}

void change_counter_edit(int delta)
{
    counter_edit_value = clamp_counter(counter_edit_value + delta);
}

/* Knob turns since the editor opened, i.e. the delta apply_counter_edit()
   will commit against the player's live counter. */
int counter_edit_pending_delta(void)
{
    if (menu_player < 0 || menu_player >= MAX_DISPLAY_PLAYERS) return 0;
    if (counter_edit_type < 0 || counter_edit_type >= COUNTER_TYPE_COUNT) return 0;
    return counter_edit_value - player_counters[menu_player][counter_edit_type];
}

int apply_counter_edit(void)
{
    int player = menu_player;
    int old_value;
    int change_delta;

    if (player < 0 || player >= MAX_DISPLAY_PLAYERS) return 0;
    if (counter_edit_type < 0 || counter_edit_type >= COUNTER_TYPE_COUNT) return 0;
    /* Same remote-elimination race guard as damage_apply. */
    if (player_eliminated[player]) return 0;

    old_value = player_counters[player][counter_edit_type];
    counter_edit_value = clamp_counter(counter_edit_value);
    change_delta = counter_edit_value - old_value;
    player_counters[player][counter_edit_type] = counter_edit_value;

    if (change_delta != 0) {
        damage_log_add(player, change_delta, LOG_EVT_COUNTER, counter_edit_type);
        record_quick_undo(LOG_EVT_COUNTER, player, counter_edit_type, change_delta);
        if (counter_edit_type == COUNTER_TYPE_POISON &&
            old_value < 10 && counter_edit_value >= 10) {
            set_player_elimination_action(player, LOG_EVT_COUNTER, counter_edit_type, change_delta);
        }
        if (counter_edit_type == COUNTER_TYPE_POISON) {
            check_player_elimination(player);
        }
        net_sync_commit_player(player);
    }

    return change_delta;
}

void set_player_counter_direct(int player, counter_type_t type, int new_value)
{
    int old_value;
    int change_delta;

    if (player < 0 || player >= MAX_DISPLAY_PLAYERS) return;
    if (type < 0 || type >= COUNTER_TYPE_COUNT) return;
    if (player_eliminated[player]) return;

    old_value = player_counters[player][type];
    new_value = clamp_counter(new_value);
    change_delta = new_value - old_value;
    player_counters[player][type] = new_value;

    if (change_delta != 0) {
        damage_log_add(player, change_delta, LOG_EVT_COUNTER, type);
        record_quick_undo(LOG_EVT_COUNTER, player, type, change_delta);
        if (type == COUNTER_TYPE_POISON && old_value < 10 && new_value >= 10) {
            set_player_elimination_action(player, LOG_EVT_COUNTER, type, change_delta);
        }
        if (type == COUNTER_TYPE_POISON) {
            check_player_elimination(player);
        }
        check_match_victory();
        net_sync_commit_player(player);
    }

    refresh_player_ui();
}

// ---------- player selection set ----------
int selection_count(void)
{
    int i, n = 0;
    for (i = 0; i < MAX_DISPLAY_PLAYERS; i++)
        if (player_selected[i]) n++;
    return n;
}

bool is_player_selected(int player)
{
    if (player < 0 || player >= MAX_DISPLAY_PLAYERS) return false;
    return player_selected[player];
}

void selection_clear(void)
{
    int i;
    for (i = 0; i < MAX_DISPLAY_PLAYERS; i++)
        player_selected[i] = false;
}

void selection_toggle(int player)
{
    if (player < 0 || player >= MAX_DISPLAY_PLAYERS) return;
    if (player_eliminated[player]) return;
    player_selected[player] = !player_selected[player];
}

void selection_set_single(int player)
{
    selection_clear();
    if (player < 0 || player >= MAX_DISPLAY_PLAYERS) return;
    if (player_eliminated[player]) return;
    player_selected[player] = true;
}

/* The single entry point for committing a life change as a game event:
   log + clamp + elimination-undo action + elimination check. Any path
   that applies life deltas (knob commit, All Damage) must use this so
   the elimination machinery can't be bypassed. */
void apply_life_delta(int player, int delta)
{
    int old_life;
    bool was_eliminated;
    bool just_died;

    if (player < 0 || player >= MAX_DISPLAY_PLAYERS) return;
    if (player_eliminated[player]) return;
    old_life = player_life[player];
    was_eliminated = player_eliminated[player];
    damage_log_add(player, delta, LOG_EVT_LIFE, -1);
    record_quick_undo(LOG_EVT_LIFE, player, -1, delta);
    player_life[player] = clamp_life(player_life[player] + delta);
    if (player_life[player] <= 0) {
        set_player_elimination_action(player, LOG_EVT_LIFE, -1, delta);
    }
    check_player_elimination(player);
    just_died = (!was_eliminated && player_eliminated[player]) ||
                (nvs_get_players_to_track() <= 1 && old_life > 0 && player_life[player] <= 0);
    if (just_died) {
        if (nvs_get_players_to_track() <= 1) {
            knobby_audio_play(SFX_PLAYER_DEATH);
        }
    } else if (delta < 0) {
        knobby_audio_play(SFX_DAMAGE);
    } else if (delta > 0 && (nvs_get_players_to_track() <= 1 || player == turn_active_player)) {
        knobby_audio_play(SFX_LIFE_GAIN);
    }
    check_match_victory();
    net_sync_commit_player(player);
}

void apply_combat_damage(int attacker, int defender, int amount, bool is_cmdr, bool has_lifelink)
{
    if (amount <= 0) return;
    if (attacker < 0 || attacker >= MAX_DISPLAY_PLAYERS) return;
    if (defender < 0 || defender >= MAX_DISPLAY_PLAYERS) return;
    if (attacker == defender || player_eliminated[defender]) return;

    if (is_cmdr) {
        bool was_eliminated = player_eliminated[defender];
        cmd_damage_totals[attacker][defender] += amount;
        damage_log_add(defender, -amount, LOG_EVT_CMD_DAMAGE, attacker);
        record_quick_undo(LOG_EVT_CMD_DAMAGE, defender, attacker, -amount);
        player_life[defender] = clamp_life(player_life[defender] - amount);
        if (cmd_damage_totals[attacker][defender] >= 21) {
            knobby_haptics_play(HAPTIC_LETHAL_CMDR);
        }
        if (cmd_damage_totals[attacker][defender] >= 21 || player_life[defender] <= 0) {
            set_player_elimination_action(defender, LOG_EVT_CMD_DAMAGE, attacker, -amount);
        }
        check_player_elimination(defender);
        if (!(!was_eliminated && player_eliminated[defender])) {
            knobby_audio_play(SFX_DAMAGE);
        }
        check_match_victory();
        net_sync_commit_player(defender);
    } else {
        apply_life_delta(defender, -amount);
    }

    /* Dealing combat damage via attack vector to the Monarch steals the Crown! */
    if (monarch_player == defender && !player_eliminated[attacker]) {
        monarch_player = attacker;
        net_sync_send_state();
    }

    if (has_lifelink && !player_eliminated[attacker]) {
        apply_life_delta(attacker, amount);
    }

    refresh_player_ui();
    refresh_select_ui();
}

// ---------- life preview ----------
void life_preview_commit_cb(lv_timer_t *timer)
{
    int track = nvs_get_players_to_track();
    int i;

    (void)timer;

    if (!life_preview_active || selection_count() == 0) {
        pending_life_delta = 0;
        life_preview_active = false;
        if (life_preview_timer != NULL) {
            lv_timer_pause(life_preview_timer);
        }
        return;
    }

    for (i = 0; i < track && i < MAX_DISPLAY_PLAYERS; i++) {
        if (!player_selected[i]) continue;
        apply_life_delta(i, pending_life_delta);
    }
    pending_life_delta = 0;
    life_preview_active = false;
    if (life_preview_timer != NULL) {
        lv_timer_pause(life_preview_timer);
    }
    /* Applying a life change ends the operation: in multi-select mode clear
       the selection so the next tap starts a fresh selection. Otherwise
       sequential per-player damage keeps stacking players into the set. */
    if (nvs_get_multi_select()) {
        selection_clear();
        select_kick_timer();
    }
    refresh_player_ui();
}

// ---------- life changes ----------
void damage_enter(void)
{
    if (selected_enemy >= 0 && selected_enemy < active_enemy_count)
        damage_start_value = enemies[selected_enemy].damage;
    else
        damage_start_value = 0;
}

void add_damage_to_selected_enemy(int delta)
{
    if (selected_enemy < 0 || selected_enemy >= active_enemy_count) return;

    enemies[selected_enemy].damage += delta;
    if (enemies[selected_enemy].damage < 0)
        enemies[selected_enemy].damage = 0;

    refresh_damage_ui();
}

/* Knob turns since the editor opened, i.e. the delta damage_apply()
   will commit. The staged value lives in enemies[].damage; this is the
   difference against the snapshot damage_enter() took. */
int damage_pending_delta(void)
{
    if (selected_enemy < 0 || selected_enemy >= active_enemy_count) return 0;
    return enemies[selected_enemy].damage - damage_start_value;
}

void damage_apply(void)
{
    int delta;
    int source;

    if (selected_enemy < 0 || selected_enemy >= active_enemy_count) return;
    if (cmd_damage_target < 0 || cmd_damage_target >= MAX_DISPLAY_PLAYERS) return;
    /* Unreachable locally (the editor only opens for a live target),
       but a remote elimination can race an open editor: eliminated
       players accrue no more (same rule as apply_life_delta), and
       committing here would overwrite their elimination-undo action. */
    if (player_eliminated[cmd_damage_target]) return;

    delta = enemies[selected_enemy].damage - damage_start_value;
    if (delta == 0) return;

    source = get_cmd_target_player_index(selected_enemy);
    cmd_damage_totals[source][cmd_damage_target] = enemies[selected_enemy].damage;
    damage_log_add(cmd_damage_target, -delta, LOG_EVT_CMD_DAMAGE, source);
    record_quick_undo(LOG_EVT_CMD_DAMAGE, cmd_damage_target, source, -delta);
    player_life[cmd_damage_target] = clamp_life(player_life[cmd_damage_target] - delta);
    if (cmd_damage_totals[source][cmd_damage_target] >= 21) {
        knobby_haptics_play(HAPTIC_LETHAL_CMDR);
    }
    {
        bool was_eliminated = player_eliminated[cmd_damage_target];
        if (cmd_damage_totals[source][cmd_damage_target] >= 21 || player_life[cmd_damage_target] <= 0) {
            set_player_elimination_action(cmd_damage_target, LOG_EVT_CMD_DAMAGE, source, -delta);
        }
        check_player_elimination(cmd_damage_target);
        if (delta > 0 && !(!was_eliminated && player_eliminated[cmd_damage_target])) {
            knobby_audio_play(SFX_DAMAGE);
        }
    }
    check_match_victory();
    net_sync_commit_player(cmd_damage_target);

    refresh_select_ui();
}

void damage_cancel(void)
{
    if (selected_enemy >= 0 && selected_enemy < active_enemy_count)
        enemies[selected_enemy].damage = damage_start_value;
}

void change_player_life(int delta)
{
    /* The shared delta applies to every currently-selected player. Clamp it
       to the headroom of the selected set so the previewed totals always
       equal what the commit will store and overshoot detents at the life
       cap are absorbed instead of accumulating. */
    int track = nvs_get_players_to_track();
    int max_up = LIFE_MAX;
    int min_down = LIFE_MIN;
    int i;

    /* The roulette walks the selection every tick, so a delta dialed
       mid-spin would land on whichever player the wheel stops at. */
    if (player_selection_animation_active()) return;

    if (selection_count() == 0) {
        int local_seat = net_sync_get_local_seat();
        if (local_seat >= 0 && local_seat < track && !player_eliminated[local_seat]) {
            selection_set_single(local_seat);
        } else {
            return;
        }
    }

    select_kick_timer();

    for (i = 0; i < track && i < MAX_DISPLAY_PLAYERS; i++) {
        if (!player_selected[i] || player_eliminated[i]) continue;
        if (LIFE_MAX - player_life[i] < max_up) max_up = LIFE_MAX - player_life[i];
        if (LIFE_MIN - player_life[i] > min_down) min_down = LIFE_MIN - player_life[i];
    }

    pending_life_delta += delta;
    if (pending_life_delta > max_up) pending_life_delta = max_up;
    if (pending_life_delta < min_down) pending_life_delta = min_down;
    life_preview_active = (pending_life_delta != 0);

    if (life_preview_timer != NULL) {
        if (life_preview_active) {
            lv_timer_reset(life_preview_timer);
            lv_timer_resume(life_preview_timer);
        } else {
            lv_timer_pause(life_preview_timer);
        }
    }

    refresh_player_life_fast();
}

void prepare_cmd_damage_for_player(int target)
{
    int i, row = 0;
    int num = nvs_get_num_players();

    cmd_damage_target = target;

    for (i = 0; i < num; i++) {
        if (i == target) continue;
        if (row < MAX_ENEMY_COUNT) {
            enemies[row].damage = cmd_damage_totals[i][target];
            row++;
        }
    }
}

void change_all_damage(int delta)
{
    all_damage_value += delta;
    if (all_damage_value < 0) all_damage_value = 0;
    refresh_all_damage_ui();
}

// ---------- undo ----------
void undo_life_change(int player, int delta)
{
    if (player < 0 || player >= MAX_DISPLAY_PLAYERS) return;

    player_life[player] = clamp_life(player_life[player] - delta);
    check_player_elimination(player);
    check_match_victory();
    net_sync_commit_player(player);
    refresh_player_ui();
    refresh_select_ui();
}

void undo_cmd_damage(int source, int target, int delta)
{
    if (source < 0 || source >= MAX_GAME_PLAYERS) return;
    if (target < 0 || target >= MAX_DISPLAY_PLAYERS) return;
    cmd_damage_totals[source][target] += delta;
    if (cmd_damage_totals[source][target] < 0)
        cmd_damage_totals[source][target] = 0;
    check_player_elimination(target);
    check_match_victory();
    net_sync_commit_player(target);
}

void undo_counter_change(int player, int counter_type, int delta)
{
    if (counter_type < 0 || counter_type >= COUNTER_TYPE_COUNT) return;
    if (player < 0 || player >= MAX_DISPLAY_PLAYERS) return;

    player_counters[player][counter_type] = clamp_counter(
        player_counters[player][counter_type] - delta
    );
    if (counter_type == COUNTER_TYPE_POISON) {
        check_player_elimination(player);
    }
    check_match_victory();
    net_sync_commit_player(player);
    refresh_player_ui();
}

// ---------- reset ----------
void knob_life_reset(void)
{
    int starting_life = nvs_get_life_total();
    int num = nvs_get_num_players();
    int i;

    active_enemy_count = num - 1;
    if (active_enemy_count < 0) active_enemy_count = 0;
    if (active_enemy_count > MAX_ENEMY_COUNT) active_enemy_count = MAX_ENEMY_COUNT;

    damage_log_reset();

    pending_life_delta = 0;
    selection_clear();
    life_preview_active = false;
    selected_enemy = -1;
    dice_result = 0;

    for (i = 0; i < MAX_ENEMY_COUNT; i++) {
        enemies[i].damage = 0;
    }

    for (i = 0; i < MAX_DISPLAY_PLAYERS; i++) {
        player_life[i] = starting_life;
    }
    menu_player = 0;
    cmd_damage_target = -1;
    memset(cmd_damage_totals, 0, sizeof(cmd_damage_totals));
    memset(partner_cmd_damage_totals, 0, sizeof(partner_cmd_damage_totals));
    monarch_player = -1;
    initiative_player = -1;
    day_night_state = DAY_NIGHT_NONE;
    memset(player_counters, 0, sizeof(player_counters));
    memset(player_eliminated, 0, sizeof(player_eliminated));
    memset(player_manually_eliminated, 0, sizeof(player_manually_eliminated));
    for (i = 0; i < MAX_DISPLAY_PLAYERS; i++) clear_player_elimination_action(i);
    dismiss_quick_undo();
    ui_mp_stop_win_celebration();
    ui_mp_stop_monarch_draw_anim();
    match_winner_player = -1;
    game_turn_number = 1;
    turn_active_player = 0;
    turn_starting_player = 0;
    match_initial_first_player = 0;
    elim_order_count = 0;
    chess_paused_by_menu = false;
    turn_paused_by_menu = false;
    stats_match_started();
    all_damage_value = 0;
    counter_edit_type = COUNTER_TYPE_COMMANDER_TAX;
    counter_edit_value = 0;

    /* A reset starts a new game: bump the epoch (which outranks any
       version drift a strayed device accumulated) and broadcast once. */
    net_sync_begin_game();
    net_sync_send_state();

    if (chess_timer_mode != CHESS_TIMER_OFF) {
        chess_reset_clocks();
        chess_active_player = 0;
        chess_timer_running = true;
        chess_ensure_timer();
    }

    if (life_preview_timer != NULL) {
        lv_timer_pause(life_preview_timer);
    }
}

// ---------- init ----------
void knob_life_init(void)
{
    int starting_life = nvs_get_life_total();
    int num = nvs_get_num_players();
    int i;

    active_enemy_count = num - 1;
    if (active_enemy_count < 0) active_enemy_count = 0;
    if (active_enemy_count > MAX_ENEMY_COUNT) active_enemy_count = MAX_ENEMY_COUNT;

    for (i = 0; i < MAX_DISPLAY_PLAYERS; i++) {
        player_life[i] = starting_life;
    }
    memset(player_counters, 0, sizeof(player_counters));
    counter_edit_type = COUNTER_TYPE_COMMANDER_TAX;
    counter_edit_value = 0;

    life_preview_timer = lv_timer_create(life_preview_commit_cb, 3000, NULL);
    if (life_preview_timer != NULL) {
        lv_timer_pause(life_preview_timer);
    }

    quick_undo_timer = lv_timer_create(quick_undo_timeout_cb, 6000, NULL);
    if (quick_undo_timer != NULL) {
        lv_timer_pause(quick_undo_timer);
    }
}

// ---------- player selection animation ----------
static lv_timer_t *player_select_anim_timer = NULL;
static int player_select_anim_steps = 0;
static int player_select_anim_period = 0;
static bool player_select_linger = false;
static int roulette_idx = 0;

/* Multi-source entropy RNG (hardware TRNG + microsecond timer + xorshift32 avalanche)
   with rejection sampling so every starting seat has exact uniform probability. */
static uint32_t knobby_true_rand_u32(void)
{
    static uint32_t state = 0x9E3779B9u;
    uint32_t hw = esp_random();
    uint32_t tk = lv_tick_get();
#if !defined(SIMULATOR) && !defined(__EMSCRIPTEN__)
    uint64_t us = (uint64_t)esp_timer_get_time();
    uint32_t tmix = (uint32_t)(us ^ (us >> 32)) * 2654435761u;
#else
    uint32_t tmix = tk * 2654435761u;
#endif
    state ^= hw ^ tmix ^ (tk << 13);
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state ^ esp_random();
}

static uint32_t knobby_rand_uniform(uint32_t bound)
{
    if (bound <= 1u) return 0u;
    uint32_t limit = (0xFFFFFFFFu / bound) * bound;
    uint32_t r;
    do {
        r = knobby_true_rand_u32();
    } while (r >= limit);
    return r % bound;
}

static void player_select_anim_cb(lv_timer_t *timer)
{
    int track = nvs_get_players_to_track();
    (void)timer;

    if (track <= 1) {
        player_select_linger = false;
        lv_timer_pause(player_select_anim_timer);
        return;
    }

    /* Phase 2: 1-second white-border linger finished -> start match */
    if (player_select_linger) {
        player_select_linger = false;
        lv_timer_pause(player_select_anim_timer);
        match_winner_player = -1;
        turn_active_player = roulette_idx;
        turn_starting_player = roulette_idx;
        game_set_initial_first_player(roulette_idx);
        game_turn_number = 1;
        net_sync_commit_turn();
        selection_clear();
        if (chess_timer_mode != CHESS_TIMER_OFF) {
            chess_reset_clocks();
            chess_active_player = roulette_idx;
            chess_timer_running = true;
            chess_last_tick_ms = lv_tick_get();
        }
        select_kick_timer();
        refresh_player_ui();
        return;
    }

    /* Phase 1: spinning roulette step */
    roulette_idx = (roulette_idx + 1) % track;
    turn_active_player = roulette_idx;
    turn_starting_player = roulette_idx;
    game_set_initial_first_player(roulette_idx);
    chess_active_player = roulette_idx;
    selection_set_single(roulette_idx);
    select_kick_timer();
    refresh_player_ui();

    player_select_anim_steps--;
    if (player_select_anim_steps <= 0) {
        /* Landed on starting player: linger bright white border for 1 second */
        player_select_linger = true;
        match_winner_player = -1;
        turn_active_player = roulette_idx;
        turn_starting_player = roulette_idx;
        game_set_initial_first_player(roulette_idx);
        game_turn_number = 1;
        selection_set_single(roulette_idx);
        knobby_haptics_play(HAPTIC_TURN_PASS);
    knobby_audio_play(SFX_TURN_PASS);
        lv_timer_set_period(player_select_anim_timer, 1000);
        lv_timer_reset(player_select_anim_timer);
        refresh_player_ui();
    } else {
        /* Linear deceleration */
        player_select_anim_period += (200 / (player_select_anim_steps + 1));
        if (player_select_anim_period > 600) player_select_anim_period = 600;
        lv_timer_set_period(player_select_anim_timer, player_select_anim_period);
    }
}

void start_player_selection_animation(void)
{
    int track = nvs_get_players_to_track();
    int random_stops;

    if (track <= 1) return;
    if (!nvs_get_random_first()) return;

    if (player_select_anim_timer == NULL) {
        player_select_anim_timer = lv_timer_create(player_select_anim_cb, 50, NULL);
    }

    /* Unbiased uniform random pick across [0, track-1] */
    {
        int target_player = (int)knobby_rand_uniform((uint32_t)track);
        int start_idx = (int)knobby_rand_uniform((uint32_t)track);
        int delta_to_target = (target_player - start_idx + track) % track;
        int full_laps = 2 + (int)knobby_rand_uniform(2u); /* 2 or 3 full rotations */

        random_stops = full_laps * track + delta_to_target;
        if (random_stops < track * 2) random_stops += track;
        roulette_idx = start_idx;
        local_roulette_seq++;
        local_roulette_target = (int8_t)target_player;
        net_sync_commit_turn();
    }

    player_select_linger = false;
    player_select_anim_steps = random_stops;
    player_select_anim_period = 40; /* start fast */
    turn_active_player = roulette_idx;
    turn_starting_player = roulette_idx;
    game_set_initial_first_player(roulette_idx);
    chess_active_player = roulette_idx;
    chess_timer_running = false; /* hold clock until roulette settles */
    selection_set_single(roulette_idx);
    select_kick_timer();

    lv_timer_set_period(player_select_anim_timer, player_select_anim_period);
    lv_timer_resume(player_select_anim_timer);
}

static void start_synced_player_selection_animation(int target_player)
{
    int track = nvs_get_players_to_track();
    if (track <= 1 || target_player < 0 || target_player >= track) return;
    if (player_select_anim_timer == NULL) {
        player_select_anim_timer = lv_timer_create(player_select_anim_cb, 50, NULL);
    }
    int start_idx = (target_player + 1) % track;
    int delta_to_target = (target_player - start_idx + track) % track;
    int random_stops = 2 * track + delta_to_target;
    roulette_idx = start_idx;
    player_select_linger = false;
    player_select_anim_steps = random_stops;
    player_select_anim_period = 40;
    turn_active_player = roulette_idx;
    turn_starting_player = roulette_idx;
    game_set_initial_first_player(roulette_idx);
    chess_active_player = roulette_idx;
    chess_timer_running = false;
    selection_set_single(roulette_idx);
    select_kick_timer();
    lv_timer_set_period(player_select_anim_timer, player_select_anim_period);
    lv_timer_resume(player_select_anim_timer);
}

void stop_player_selection_animation(void)
{
    bool was_linger = player_select_linger;
    player_select_anim_steps = 0;
    player_select_linger = false;
    if (player_select_anim_timer != NULL) {
        lv_timer_del(player_select_anim_timer);
        player_select_anim_timer = NULL;
    }
    if (was_linger && chess_timer_mode != CHESS_TIMER_OFF) {
        chess_reset_clocks();
        chess_active_player = turn_active_player;
        chess_timer_running = true;
        chess_last_tick_ms = lv_tick_get();
    }
}

bool player_selection_animation_active(void)
{
    return player_select_anim_timer != NULL && (player_select_anim_steps > 0 || player_select_linger);
}

bool player_selection_linger_active(void)
{
    return player_select_linger;
}

// ---------- table sync (ESP-NOW) ----------
_Static_assert(NET_SYNC_MAX_PLAYERS == MAX_DISPLAY_PLAYERS, "packet layout");
_Static_assert(NET_SYNC_MAX_SOURCES == MAX_GAME_PLAYERS, "packet layout");
_Static_assert(sizeof(((net_sync_player_t *)0)->counters) / sizeof(int16_t)
               == COUNTER_TYPE_COUNT, "packet layout");
_Static_assert(sizeof(((net_sync_names_t *)0)->names) == sizeof(player_names),
               "packet layout");

void net_sync_fill_names(net_sync_names_t *out)
{
    int i;
    /* Copy per-row through snprintf, not one memcpy: bytes past each
       name's NUL are residue from earlier longer names and must not
       go out on the air (also keeps roster comparison canonical). */
    memset(out, 0, sizeof(*out));
    out->version = names_version;
    for (i = 0; i < MAX_GAME_PLAYERS; i++)
        snprintf(out->names[i], NET_SYNC_NAME_LEN, "%s", player_names[i]);
}

/* Adopt a remote roster. Whole-set LWW on the roster version (serial
   arithmetic, MAC tiebreak), like a single state block. Runs on the
   main task, same as net_sync_apply_state. */
void net_sync_apply_names(const net_sync_names_t *in, int wins_ties)
{
    int16_t newer = (int16_t)(in->version - names_version);
    int i;

    if (newer < 0) {
        /* Same self-healing as state: answer a stale roster so the
           sender converges without waiting for a rename or invite. */
        net_sync_send_reply();
        return;
    }
    if (newer == 0 && !wins_ties) return;
    names_version = in->version;
    if (memcmp(player_names, in->names, sizeof(player_names)) == 0) return;
    memcpy(player_names, in->names, sizeof(player_names));
    /* Wire bytes are untrusted: every name must terminate. */
    for (i = 0; i < MAX_GAME_PLAYERS; i++)
        player_names[i][sizeof(player_names[i]) - 1] = '\0';
    /* Same refresh set as a local rename (rename.c). */
    refresh_player_ui();
    refresh_select_ui();
    refresh_damage_ui();
    refresh_rename_ui();
}

void net_sync_fill_state(net_sync_state_t *out)
{
    int p, s, c;

    memset(out, 0, sizeof(*out));
    out->epoch = game_epoch;
    out->monarch = (int8_t)monarch_player;
    out->initiative = (int8_t)initiative_player;
    out->day_night = (uint8_t)(day_night_state & 0x03u);
    if (!match_setup_pending) {
        out->day_night |= NET_SYNC_MATCH_STARTED_BIT;
    }
    out->player_count = (uint8_t)nvs_get_players_to_track();
    out->match_winner = (int8_t)match_winner_player;
    out->seat_claims = net_sync_get_seat_claims();
    out->turn_version = turn_version;
    out->turn_active = (int8_t)turn_active_player;
    out->turn_starting = (int8_t)turn_starting_player;
    out->turn_number = (uint16_t)((game_turn_number > 0) ? game_turn_number : 1);
    out->chess_mode = (uint8_t)chess_timer_mode;
    out->chess_active = (int8_t)chess_active_player;
    out->chess_running = chess_timer_running ? 1 : 0;
    out->roulette_seq = local_roulette_seq;
    out->roulette_target = local_roulette_target;
    { int sl = nvs_get_life_total(); out->reserved_flags = (uint8_t)((sl > 0 && sl <= 255) ? sl : 0); }
    for (p = 0; p < MAX_DISPLAY_PLAYERS; p++) {
        net_sync_player_t *rp = &out->players[p];
        rp->version = player_version[p];
        rp->life = (int16_t)player_life[p];
        out->chess_ms[p] = chess_player_ms[p];
        out->blitz_hg[p] = (uint8_t)((blitz_hourglasses[p] < 0) ? 0 : blitz_hourglasses[p]);
        for (c = 0; c < COUNTER_TYPE_COUNT; c++)
            rp->counters[c] = (int16_t)player_counters[p][c];
        for (s = 0; s < MAX_GAME_PLAYERS; s++) {
            int v = cmd_damage_totals[s][p];
            rp->cmd_damage[s] = (uint8_t)((v < 0) ? 0 : (v > 255) ? 255 : v);
            int pv = partner_cmd_damage_totals[s][p];
            out->partner_cmd_damage[s][p] = (uint8_t)((pv < 0) ? 0 : (pv > 255) ? 255 : pv);
        }
        if (player_eliminated[p]) rp->eliminated |= NET_SYNC_ELIM;
        if (player_manually_eliminated[p]) rp->eliminated |= NET_SYNC_ELIM_MANUAL;
    }
}

/* Adopt a remote state snapshot. Runs on the main (LVGL) task — packets
   are queued by the radio and drained from loop() — so UI refresh is
   safe here. The game epoch dominates: a newer epoch (new game started
   or reset elsewhere) is adopted wholesale, an older one is rejected
   and answered with our own state (anti-entropy: the stale device
   converges in one exchange instead of waiting out the beacon). Within
   the same epoch, a player's block is adopted iff its version is newer
   (serial arithmetic, so uint16 wrap is fine); equal versions defer to
   the sender with the higher MAC so both devices pick the same winner.

   State is adopted directly — never route remote state through the
   apply/undo helpers: they bump versions and re-broadcast, and they'd
   re-derive elimination that the sender already decided. The damage
   log stays a per-device view of local actions. */
void net_sync_apply_state(const net_sync_state_t *in, int wins_ties)
{
    bool changed = false;
    bool remote_stale = false;
    bool remote_turn_changed = false;
    bool remote_roulette_started = false;
    bool any_remote_death = false;
    bool any_remote_damage = false;
    bool any_remote_turn_heal = false;
    int16_t epoch_newer = (int16_t)(in->epoch - game_epoch);
    int p, s, c;

    if (epoch_newer < 0) {
        net_sync_send_reply();
        return;
    }
    if (epoch_newer > 0) {
        game_epoch = in->epoch;
        /* A new game from the table: local elimination-undo actions
           and the event log refer to a game that no longer exists
           (see net_sync_reset_versions). */
        for (p = 0; p < MAX_DISPLAY_PLAYERS; p++)
            clear_player_elimination_action(p);
        elim_order_count = 0;
        damage_log_reset();
    }

    if (monarch_player != in->monarch) {
        monarch_player = (in->monarch >= -1 && in->monarch < MAX_DISPLAY_PLAYERS) ? in->monarch : -1;
        changed = true;
    }
    if (initiative_player != in->initiative) {
        initiative_player = (in->initiative >= -1 && in->initiative < MAX_DISPLAY_PLAYERS) ? in->initiative : -1;
        changed = true;
    }
    {
        uint8_t dn_val = (uint8_t)(in->day_night & 0x03u);
        bool started = ((in->day_night & NET_SYNC_MATCH_STARTED_BIT) != 0);
        if (day_night_state != dn_val && dn_val <= DAY_NIGHT_NIGHT) {
            day_night_state = dn_val;
            changed = true;
        }
        if (!net_sync_is_host()) {
            host_match_started = started;
        }
    }
    if (in->player_count >= 2 && in->player_count <= MAX_DISPLAY_PLAYERS) {
        bool count_changed = (nvs_get_players_to_track() != (int)in->player_count) ||
                             (nvs_get_num_players() != (int)in->player_count);
        if (count_changed) {
            nvs_set_num_players((int)in->player_count);
            nvs_set_players_to_track((int)in->player_count);
            rebuild_multiplayer_layout((int)in->player_count);
            changed = true;
        }
    }
    if (in->reserved_flags > 0 && nvs_get_life_total() != (int)in->reserved_flags) {
        nvs_set_life_total((int)in->reserved_flags);
        changed = true;
    }
    net_sync_merge_seat_claims(in->seat_claims);
    if (in->match_winner >= -1 && in->match_winner < MAX_DISPLAY_PLAYERS &&
        match_winner_player != in->match_winner) {
        match_winner_player = in->match_winner;
        changed = true;
    }
    {
        int16_t t_newer = (int16_t)(in->turn_version - turn_version);
        if (epoch_newer > 0 || t_newer > 0 || (t_newer == 0 && wins_ties)) {
            int prev_turn_active = turn_active_player;
            turn_version = in->turn_version;
            if (in->turn_active >= 0 && in->turn_active < MAX_DISPLAY_PLAYERS) {
                if (turn_active_player != in->turn_active) changed = true;
                turn_active_player = in->turn_active;
            }
            if (in->turn_starting >= 0 && in->turn_starting < MAX_DISPLAY_PLAYERS) {
                turn_starting_player = in->turn_starting;
                if (epoch_newer > 0 || in->turn_number <= 1) {
                    game_set_initial_first_player(in->turn_starting);
                }
            }
            if (in->turn_number > 0 && game_turn_number != (int)in->turn_number) {
                game_turn_number = (int)in->turn_number;
                changed = true;
            }
            if (in->chess_mode < CHESS_TIMER_COUNT && chess_timer_mode != (int)in->chess_mode) {
                chess_timer_mode = (int)in->chess_mode;
                changed = true;
            }
            if (in->chess_active >= 0 && in->chess_active < MAX_DISPLAY_PLAYERS) {
                if (chess_active_player != in->chess_active) changed = true;
                chess_active_player = in->chess_active;
            }
            chess_timer_running = (in->chess_running != 0);
            for (p = 0; p < MAX_DISPLAY_PLAYERS; p++) {
                chess_player_ms[p] = in->chess_ms[p];
                blitz_hourglasses[p] = (int)in->blitz_hg[p];
            }
            if (chess_timer_mode != CHESS_TIMER_OFF && chess_timer_running) {
                chess_ensure_timer();
            }
            if (prev_turn_active != turn_active_player) {
                if (epoch_newer == 0) {
                    remote_turn_changed = true;
                }
                if (net_sync_get_local_seat() == turn_active_player) {
                    activity_kick();
                    knobby_haptics_play(HAPTIC_TURN_PASS);
                }
            }
            if (in->roulette_seq != local_roulette_seq && in->roulette_seq != 0) {
                local_roulette_seq = in->roulette_seq;
                local_roulette_target = in->roulette_target;
                remote_roulette_started = true;
                start_synced_player_selection_animation((int)in->roulette_target);
            }
        }
    }


    for (p = 0; p < MAX_DISPLAY_PLAYERS; p++) {
        const net_sync_player_t *rp = &in->players[p];
        int16_t newer = (int16_t)(rp->version - player_version[p]);
        bool was_eliminated = player_eliminated[p];
        bool now_eliminated = (rp->eliminated & NET_SYNC_ELIM) != 0;
        bool p_changed = false;
        int life = clamp_life(rp->life);

        /* Same epoch: per-player Lamport rule. A newer epoch adopts
           every block regardless of version drift. */
        if (epoch_newer == 0 && (newer < 0 || (newer == 0 && !wins_ties))) {
            if (newer < 0) remote_stale = true;
            continue;
        }

        int old_life = player_life[p];
        if (old_life != life) {
            if (epoch_newer == 0 && !was_eliminated && !now_eliminated) {
                if (life < old_life) {
                    any_remote_damage = true;
                } else if (life > old_life &&
                           (p == turn_active_player || nvs_get_players_to_track() <= 1)) {
                    any_remote_turn_heal = true;
                }
            }
            player_life[p] = life;
            /* A pending preview was dialed against a total that no
               longer exists: if this player is in the current
               selection, drop the whole group's proposal (it is one
               shared delta) so a duplicate entry can't silently
               double-apply — the user sees the total snap and can
               re-dial. Changes to unselected players compose as
               usual. The selection itself stays: the grouping is
               still valid intent, only the number was invalidated. */
            if (life_preview_active && player_selected[p]) {
                pending_life_delta = 0;
                life_preview_active = false;
                if (life_preview_timer != NULL) {
                    lv_timer_pause(life_preview_timer);
                }
                select_kick_timer();
            }
            p_changed = true;
        }
        for (c = 0; c < COUNTER_TYPE_COUNT; c++) {
            int v = clamp_counter(rp->counters[c]);
            if (player_counters[p][c] != v) {
                player_counters[p][c] = v;
                p_changed = true;
            }
        }
        for (s = 0; s < MAX_GAME_PLAYERS; s++) {
            if (cmd_damage_totals[s][p] != rp->cmd_damage[s]) {
                cmd_damage_totals[s][p] = rp->cmd_damage[s];
                p_changed = true;
            }
            if (partner_cmd_damage_totals[s][p] != in->partner_cmd_damage[s][p]) {
                partner_cmd_damage_totals[s][p] = in->partner_cmd_damage[s][p];
                p_changed = true;
            }
        }
        if (was_eliminated != now_eliminated) {
            if (epoch_newer == 0 && now_eliminated) {
                any_remote_death = true;
            }
            player_eliminated[p] = now_eliminated;
            if (!now_eliminated) {
                clear_player_elimination_action(p);
            } else if (player_selected[p]) {
                /* Same rule as check_player_elimination: an eliminated
                   player leaves the selection set. */
                player_selected[p] = false;
                select_kick_timer();
            }
            p_changed = true;
        } else if (was_eliminated && p_changed) {
            /* Still eliminated but the block changed underneath (a
               missed revive+re-kill): the stored undo action belongs
               to the old elimination and would restore the wrong
               amount. Undo then falls back to the revive clamps. */
            clear_player_elimination_action(p);
        }
        player_manually_eliminated[p] =
            now_eliminated && (rp->eliminated & NET_SYNC_ELIM_MANUAL) != 0;
        player_version[p] = rp->version;
        changed = changed || p_changed;
    }

    if (epoch_newer == 0) {
        if (any_remote_death) {
            knobby_audio_play(SFX_PLAYER_DEATH);
        } else if (any_remote_damage) {
            knobby_audio_play(SFX_DAMAGE);
        } else if (any_remote_turn_heal) {
            knobby_audio_play(SFX_LIFE_GAIN);
        } else if (remote_turn_changed && !remote_roulette_started && !player_selection_animation_active()) {
            knobby_audio_play(SFX_TURN_PASS);
        }
    }

    if (changed) {
        refresh_player_ui();
        refresh_select_ui();
    }
    /* The sender is behind and we adopted nothing: answer immediately
       so its lost-update window is one exchange, not a 5s beacon. */
    if (remote_stale && !changed) {
        net_sync_send_reply();
    }
    /* A fresh joiner can adopt the table's epoch while still awaiting
       the roster (every invite-window names packet lost): announcing
       its version-0 roster makes any peer see it as stale and reply
       with the real one (see net_sync_apply_names). */
    if (epoch_newer > 0 && names_version == 0) {
        net_sync_send_names();
        net_sync_send_commanders();
    }
    if (!net_sync_is_host() && host_match_started) {
        welcome_auto_enter_table_from_host();
    }
}

// ---------- Commander table state helpers ----------
void set_monarch_player(int player)
{
    if (player < -1 || player >= MAX_DISPLAY_PLAYERS) return;
    monarch_player = (monarch_player == player) ? -1 : player;
    net_sync_send_state();
    refresh_player_ui();
}

void set_monarch_direct(int player)
{
    if (player < 0 || player >= MAX_DISPLAY_PLAYERS) return;
    if (player_eliminated[player]) return;
    if (monarch_player != player) {
        monarch_player = player;
        net_sync_send_state();
        refresh_player_ui();
    }
}

void set_initiative_player(int player)
{
    if (player < -1 || player >= MAX_DISPLAY_PLAYERS) return;
    initiative_player = (initiative_player == player) ? -1 : player;
    net_sync_send_state();
    refresh_player_ui();
}

void cycle_day_night(void)
{
    day_night_state = (day_night_state + 1) % 3;
    net_sync_send_state();
    refresh_player_ui();
}

void toggle_day_night(void)
{
    if (day_night_state == DAY_NIGHT_DAY) {
        day_night_state = DAY_NIGHT_NIGHT;
    } else {
        day_night_state = DAY_NIGHT_DAY;
    }
    net_sync_send_state();
    refresh_player_ui();
}

// ---------- Per-Player Chess Timer implementation ----------
static void chess_tick_cb(lv_timer_t *timer)
{
    uint32_t now = lv_tick_get();
    uint32_t elapsed = now - chess_last_tick_ms;
    int track = nvs_get_players_to_track();
    int32_t shown_sec;

    (void)timer;
    chess_last_tick_ms = now;

    if (chess_timer_mode == CHESS_TIMER_OFF || !chess_timer_running || track <= 1) {
        if (chess_tick_timer != NULL) lv_timer_pause(chess_tick_timer);
        return;
    }

    if (chess_active_player < 0 || chess_active_player >= track ||
        player_eliminated[chess_active_player]) {
        chess_pass_turn();
        return;
    }

    if (chess_timer_mode == CHESS_TIMER_COUNTUP) {
        chess_player_ms[chess_active_player] += (int32_t)elapsed;
        if (chess_player_ms[chess_active_player] > 359999000) {
            chess_player_ms[chess_active_player] = 359999000;
        }
    } else {
        chess_player_ms[chess_active_player] -= (int32_t)elapsed;
        if (chess_player_ms[chess_active_player] <= 0) {
            chess_player_ms[chess_active_player] = 0;
        }
    }

    /* Blitz mode: immediately consume an hourglass (+30s) or eliminate at 0ms */
    if (chess_timer_mode == CHESS_TIMER_20M && chess_player_ms[chess_active_player] <= 0) {
        int p = chess_active_player;
        if (blitz_hourglasses[p] > 0) {
            blitz_hourglasses[p]--;
            chess_player_ms[p] = 30 * 1000;
            chess_last_shown_sec = 30;
            knobby_haptics_play(HAPTIC_HOURGLASS_BREAK);
            refresh_player_ui();
            ui_mp_start_hourglass_break_anim(p);
        } else {
            chess_player_ms[p] = 0;
            chess_last_shown_sec = 0;
            knobby_haptics_play(HAPTIC_ELIMINATED);
            manual_eliminate_player(p);
        }
        return;
    }

    shown_sec = (chess_player_ms[chess_active_player] + 999) / 1000;
    if (shown_sec != chess_last_shown_sec) {
        chess_last_shown_sec = shown_sec;
        /* 5-second final-minute haptic warning for 30m/40m chess timers (disabled in Blitz) */
        if (chess_timer_mode != CHESS_TIMER_COUNTUP && chess_timer_mode != CHESS_TIMER_20M &&
            shown_sec > 0 && shown_sec <= 60 && (shown_sec % 5 == 0)) {
            knobby_haptics_play(HAPTIC_LOW_CLOCK);
        }
        if (chess_timer_mode != CHESS_TIMER_COUNTUP && chess_player_ms[chess_active_player] <= 0) {
            knobby_haptics_play(HAPTIC_ELIMINATED);
            refresh_player_ui();
        } else {
            extern void ui_mp_refresh_chess_clock_fast(void);
            ui_mp_refresh_chess_clock_fast();
        }
    }
}

static void chess_ensure_timer(void)
{
    bool active = (chess_timer_mode != CHESS_TIMER_OFF &&
                   chess_timer_running &&
                   nvs_get_players_to_track() > 1);
    if (chess_tick_timer == NULL) {
        if (!active) return;
        chess_tick_timer = lv_timer_create(chess_tick_cb, 250, NULL);
    }
    chess_last_tick_ms = lv_tick_get();
    chess_last_shown_sec = -1;
    if (chess_tick_timer != NULL) {
        if (active) lv_timer_resume(chess_tick_timer);
        else        lv_timer_pause(chess_tick_timer);
    }
}

void chess_reset_clocks(void)
{
    int i;
    int32_t init_ms = chess_initial_ms_for_mode(chess_timer_mode);
    for (i = 0; i < MAX_DISPLAY_PLAYERS; i++) {
        chess_player_ms[i] = init_ms;
        blitz_hourglasses[i] = BLITZ_INITIAL_HOURGLASSES;
    }
    chess_active_player = 0;
    chess_timer_running = (chess_timer_mode != CHESS_TIMER_OFF);
    chess_last_tick_ms = lv_tick_get();
    chess_last_shown_sec = -1;
}

void chess_set_mode(int mode, int start_player)
{
    int track = nvs_get_players_to_track();
    int active = (start_player > 0 && start_player < track) ? start_player : turn_active_player;

    if (mode < CHESS_TIMER_OFF || mode >= CHESS_TIMER_COUNT) {
        mode = CHESS_TIMER_OFF;
    }
    chess_timer_mode = mode;
    chess_reset_clocks();
    if (active >= 0 && active < track && !player_eliminated[active]) {
        chess_active_player = active;
    }
    if (chess_timer_mode != CHESS_TIMER_OFF) {
        chess_ensure_timer();
    }
    refresh_player_ui();
}

void chess_cycle_mode(int start_player)
{
    chess_set_mode((chess_timer_mode + 1) % CHESS_TIMER_COUNT, start_player);
}

static void unselect_all_on_turn_change(void)
{
    if (life_preview_active) {
        life_preview_commit_cb(NULL);
    }
    if (selection_count() > 0) {
        selection_clear();
        select_kick_timer();
    }
}

void advance_game_turn(void)
{
    if (net_sync_status() != NET_SYNC_OFF) {
        int local_seat = net_sync_get_local_seat();
        if (local_seat >= 0 && local_seat != turn_active_player) {
            return;
        }
    }
    int track = nvs_get_players_to_track();
    int prev_active = turn_active_player;
    int step, next;
    bool monarch_passed = (monarch_player >= 0 &&
                           prev_active == monarch_player &&
                           !player_eliminated[monarch_player] &&
                           match_winner_player < 0);

    unselect_all_on_turn_change();

    if (track <= 1) {
        game_turn_number++;
        if (!suppress_turn_pass_sfx) {
            knobby_audio_play(SFX_TURN_PASS);
        }
        refresh_player_ui();
        return;
    }

    bool found_alive = false;
    for (step = 1; step <= track; step++) {
        next = (turn_active_player + step) % track;
        if (!player_eliminated[next]) {
            if (next == turn_starting_player) {
                game_turn_number++;
            }
            turn_active_player = next;
            found_alive = true;
            break;
        }
    }
    if (!found_alive) {
        if (chess_timer_mode != CHESS_TIMER_OFF) {
            chess_timer_running = false;
        }
        return;
    }

    knobby_haptics_play(HAPTIC_TURN_PASS);
    if (!suppress_turn_pass_sfx) {
        knobby_audio_play(SFX_TURN_PASS);
    }
    if (chess_timer_mode != CHESS_TIMER_OFF) {
        chess_active_player = turn_active_player;
        if (chess_timer_mode == CHESS_TIMER_20M) {
            chess_player_ms[turn_active_player] = blitz_turn_ms(game_turn_number);
        }
        chess_timer_running = true;
        chess_ensure_timer();
    }

    net_sync_commit_turn();
    refresh_player_ui();

    if (monarch_passed) {
        ui_mp_start_monarch_draw_anim(prev_active);
    }
}

void rewind_game_turn(void)
{
    if (net_sync_status() != NET_SYNC_OFF) {
        int local_seat = net_sync_get_local_seat();
        if (local_seat >= 0 && local_seat != turn_active_player) {
            return;
        }
    }
    int track = nvs_get_players_to_track();
    int step, prev;

    unselect_all_on_turn_change();

    if (track <= 1) {
        if (game_turn_number > 1) {
            game_turn_number--;
            refresh_player_ui();
        }
        return;
    }

    if (game_turn_number <= 1 && turn_active_player == turn_starting_player) {
        return;
    }

    for (step = 1; step <= track; step++) {
        prev = (turn_active_player - step + track * 2) % track;
        if (!player_eliminated[prev]) {
            if (turn_active_player == turn_starting_player && game_turn_number > 1) {
                game_turn_number--;
            }
            turn_active_player = prev;
            break;
        }
    }

    if (chess_timer_mode != CHESS_TIMER_OFF) {
        chess_active_player = turn_active_player;
        chess_timer_running = true;
        chess_paused_by_menu = false;
        chess_ensure_timer();
    }

    net_sync_commit_turn();
    refresh_player_ui();
}

void set_turn_active_player(int player)
{
    int track = nvs_get_players_to_track();
    if (player < 0 || player >= track || player_eliminated[player]) return;

    unselect_all_on_turn_change();
    turn_active_player = player;
    if (chess_timer_mode != CHESS_TIMER_OFF) {
        chess_active_player = player;
        chess_timer_running = true;
        chess_paused_by_menu = false;
        chess_ensure_timer();
    }
    net_sync_commit_turn();
    refresh_player_ui();
}

void chess_pass_turn(void)
{
    advance_game_turn();
}

void chess_set_active_player(int player)
{
    int track = nvs_get_players_to_track();
    if (chess_timer_mode == CHESS_TIMER_OFF) return;
    if (player < 0 || player >= track || player_eliminated[player]) return;

    /* Priority response: move only the chess clock, keeping turn_active_player & turn number intact */
    chess_active_player = player;
    chess_timer_running = true;
    chess_paused_by_menu = false;
    chess_ensure_timer();
    net_sync_commit_turn();
    refresh_player_ui();
}

void chess_toggle_pause(void)
{
    if (chess_timer_mode == CHESS_TIMER_OFF) return;
    chess_paused_by_menu = false;
    chess_timer_running = !chess_timer_running;
    chess_ensure_timer();
    net_sync_commit_turn();
    refresh_player_ui();
}

void timers_pause_for_menu(void)
{
    if (chess_timer_mode != CHESS_TIMER_OFF && chess_timer_running) {
        chess_timer_running = false;
        chess_paused_by_menu = true;
        if (chess_tick_timer != NULL) lv_timer_pause(chess_tick_timer);
    }
    if (turn_timer_enabled) {
        turn_elapsed_ms = get_turn_elapsed_ms();
        turn_timer_enabled = false;
        turn_paused_by_menu = true;
        turn_timer_sync_pause();
    }
}

void timers_stop_for_win(void)
{
    chess_timer_running = false;
    chess_paused_by_menu = false;
    if (chess_tick_timer != NULL) lv_timer_pause(chess_tick_timer);
    if (turn_timer_enabled) {
        turn_elapsed_ms = get_turn_elapsed_ms();
        turn_timer_enabled = false;
        turn_timer_sync_pause();
    }
    turn_paused_by_menu = false;
    stats_match_ended();
}

void timers_resume_from_menu(void)
{
    if (match_winner_player >= 0) {
        chess_paused_by_menu = false;
        turn_paused_by_menu = false;
        refresh_player_ui();
        return;
    }
    if (chess_paused_by_menu) {
        chess_paused_by_menu = false;
        if (chess_timer_mode != CHESS_TIMER_OFF) {
            chess_timer_running = true;
            chess_ensure_timer();
        }
    }
    if (turn_paused_by_menu) {
        turn_paused_by_menu = false;
        turn_started_ms = lv_tick_get();
        turn_timer_enabled = true;
        turn_timer_sync_pause();
    }
    refresh_player_ui();
}

const char *chess_mode_label(void)
{
    switch (chess_timer_mode) {
        case CHESS_TIMER_STOPWATCH: return "Stopwatch";
        case CHESS_TIMER_20M:       return "Blitz";
        case CHESS_TIMER_30M:       return "Chess 30m";
        case CHESS_TIMER_40M:       return "Chess 40m";
        default:                    return "Off";
    }
}
