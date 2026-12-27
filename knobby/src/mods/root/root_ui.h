#ifndef _ROOT_UI_H
#define _ROOT_UI_H

#include "../../core/types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Screens owned by the Root mod (lazy-built on first enter) */
extern lv_obj_t *root_scr_hub;
extern lv_obj_t *root_scr_players;
extern lv_obj_t *root_scr_kb;
extern lv_obj_t *root_scr_adset_map;
extern lv_obj_t *root_scr_adset_deck;
extern lv_obj_t *root_scr_adset_seats;
extern lv_obj_t *root_scr_adset_draft;
extern lv_obj_t *root_scr_ready;
extern lv_obj_t *root_scr_play;
extern lv_obj_t *root_scr_menu;
extern lv_obj_t *root_scr_winner;
extern lv_obj_t *root_scr_stats;

void root_ui_ensure_built(void);
void root_ui_open_hub(void);
void root_ui_pause_timers(void);
void root_ui_on_gameplay_wake(void);

bool root_ui_owns_screen(lv_obj_t *scr);
bool root_ui_is_gameplay_screen(lv_obj_t *scr);
bool root_ui_on_knob(lv_obj_t *scr, knob_event_t k, int dir, int step);
bool root_ui_on_swipe(lv_obj_t *scr, knob_swipe_direction_t dir);
bool root_ui_on_back(lv_obj_t *scr);

#ifdef SIMULATOR
void root_ui_sim_open(int demo_screen);
#endif

#ifdef __cplusplus
}
#endif

#endif /* _ROOT_UI_H */
