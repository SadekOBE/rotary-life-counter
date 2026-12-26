#ifndef _GAME_H
#define _GAME_H

#include "../../core/types.h"

typedef enum {
	COUNTER_TYPE_COMMANDER_TAX = 0,
	COUNTER_TYPE_PARTNER_TAX,
	COUNTER_TYPE_POISON,
	COUNTER_TYPE_STORM,
	COUNTER_TYPE_COUNT,
} counter_type_t;

typedef struct {
	const char *menu_label;
	const char *display_name;
	const char *badge_text;
	const char *icon_text;
	uint32_t accent_color;
	bool enabled;
} counter_definition_t;

// ---------- state ----------
extern int active_enemy_count;
extern enemy_state_t enemies[MAX_ENEMY_COUNT];
extern int selected_enemy;
extern int player_life[MAX_DISPLAY_PLAYERS];
extern bool player_selected[MAX_DISPLAY_PLAYERS];
extern char player_names[MAX_GAME_PLAYERS][16];
extern int menu_player;
extern int cmd_damage_totals[MAX_GAME_PLAYERS][MAX_DISPLAY_PLAYERS];
extern int cmd_damage_target;
extern int all_damage_value;
extern int pending_life_delta;
extern bool life_preview_active;
extern int dice_result;
extern int player_counters[MAX_DISPLAY_PLAYERS][COUNTER_TYPE_COUNT];
extern counter_type_t counter_edit_type;
extern int counter_edit_value;
extern bool player_eliminated[MAX_DISPLAY_PLAYERS];

// ---------- Commander table states & Partner damage ----------
#define DAY_NIGHT_NONE  0
#define DAY_NIGHT_DAY   1
#define DAY_NIGHT_NIGHT 2

extern int monarch_player;          /* -1 = none, 0..MAX_DISPLAY_PLAYERS-1 */
extern int initiative_player;       /* -1 = none, 0..MAX_DISPLAY_PLAYERS-1 */
extern int day_night_state;         /* DAY_NIGHT_NONE / DAY / NIGHT */
extern bool player_has_partner[MAX_GAME_PLAYERS];
extern int partner_cmd_damage_totals[MAX_GAME_PLAYERS][MAX_DISPLAY_PLAYERS];

void set_monarch_player(int player);
void set_monarch_direct(int player);
void set_initiative_player(int player);
void cycle_day_night(void);
void toggle_day_night(void);
void ui_mp_start_monarch_draw_anim(int player);
void ui_mp_stop_monarch_draw_anim(void);

// ---------- Floating Quick-Undo Pill ----------
bool quick_undo_available(void);
const char *quick_undo_label(void);
void perform_quick_undo(void);
void dismiss_quick_undo(void);

// ---------- Drag-to-Attack & Combat ----------
void open_direct_cmd_damage(int attacker, int defender);
void apply_combat_damage(int attacker, int defender, int amount, bool is_cmdr, bool has_lifelink);
bool ui_mp_combat_modal_active(void);
void ui_mp_combat_knob_delta(int delta);
void ui_mp_combat_close(void);
bool ui_mp_counter_modal_active(void);
void ui_mp_counter_modal_knob_delta(int delta);
void ui_mp_counter_modal_close(void);
void set_player_counter_direct(int player, counter_type_t type, int new_value);

// ---------- Per-Player Chess Timer & Stopwatch ----------
#define CHESS_TIMER_OFF       0
#define CHESS_TIMER_STOPWATCH 1
#define CHESS_TIMER_COUNTUP   CHESS_TIMER_STOPWATCH
#define CHESS_TIMER_20M       2
#define CHESS_TIMER_30M       3
#define CHESS_TIMER_40M       4
#define CHESS_TIMER_COUNT     5

extern int chess_timer_mode;
extern bool chess_timer_running;
extern int chess_active_player;
extern int32_t chess_player_ms[MAX_DISPLAY_PLAYERS];
#define BLITZ_INITIAL_HOURGLASSES 5
extern int blitz_hourglasses[MAX_DISPLAY_PLAYERS];
extern void ui_mp_start_hourglass_break_anim(int player);

void chess_set_mode(int mode, int start_player);
void chess_cycle_mode(int start_player);
void chess_pass_turn(void);
void chess_set_active_player(int player);
void chess_toggle_pause(void);
void chess_reset_clocks(void);
const char *chess_mode_label(void);

// ---------- Game Turn Counter, Active Turn Sync & Menu Pause ----------
extern int game_turn_number;
extern int turn_active_player;
extern int match_winner_player;

void advance_game_turn(void);
void rewind_game_turn(void);
void set_turn_active_player(int player);
void timers_pause_for_menu(void);
void timers_resume_from_menu(void);
void timers_stop_for_win(void);
void check_match_victory(void);
void ui_mp_start_win_celebration(int winner_seat);
void ui_mp_stop_win_celebration(void);

// ---------- functions ----------
void knob_life_init(void);
void knob_life_reset(void);
void damage_enter(void);
void add_damage_to_selected_enemy(int delta);
int damage_pending_delta(void);
void damage_apply(void);
void damage_cancel(void);
void change_player_life(int delta);
void change_all_damage(int delta);
void apply_life_delta(int player, int delta);

// ---------- player selection set ----------
int selection_count(void);
bool is_player_selected(int player);
void selection_clear(void);
void selection_toggle(int player);
void selection_set_single(int player);
void undo_life_change(int player, int delta);
void undo_cmd_damage(int source, int target, int delta);
void undo_counter_change(int player, int counter_type, int delta);
void prepare_cmd_damage_for_player(int target);
void life_preview_commit_cb(lv_timer_t *timer);
void begin_counter_edit(int player, counter_type_t type);
void change_counter_edit(int delta);
int counter_edit_pending_delta(void);
int apply_counter_edit(void);
int get_counter_value(int player, counter_type_t type);
const counter_definition_t *get_counter_definition(counter_type_t type);
bool counter_type_is_enabled(counter_type_t type);
void start_player_selection_animation(void);
void stop_player_selection_animation(void);
bool player_selection_animation_active(void);
bool player_selection_linger_active(void);

bool elimination_action_available(int player);
void undo_elimination_action(int player);
void manual_eliminate_player(int player);
void manual_uneliminate_player(int player);

void check_player_elimination(int player);

// ---------- player colors ----------
extern int player_color_index[MAX_DISPLAY_PLAYERS];
extern bool player_life_color[MAX_DISPLAY_PLAYERS];
extern bool player_has_override[MAX_DISPLAY_PLAYERS];

lv_color_t get_player_color_vib(int index, int vibrancy);
lv_color_t get_player_base_color(int index);
lv_color_t get_player_active_color(int index);
lv_color_t get_player_text_color(int index);
lv_color_t get_player_preview_color(int index, int delta);
lv_color_t get_custom_color_vib(int index, int vibrancy);
const char *get_custom_color_name(int index);
lv_color_t get_effective_player_color(int player_i, int color_i, int vibrancy);
int get_cmd_target_player_index(int row);

extern int match_initial_first_player;
void game_set_initial_first_player(int seat);
int game_get_seat_turn_order(int seat, int player_count);
void game_get_finish_turn_orders(int winner_seat, int player_count, uint8_t out_place_to[4]);
#endif // _GAME_H
