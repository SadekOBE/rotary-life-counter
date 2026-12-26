#ifndef _TIMER_H
#define _TIMER_H

#include "../../core/types.h"

// ---------- screens ----------
extern lv_obj_t *screen_timer_menu;

// ---------- state ----------
extern bool turn_timer_enabled;
extern bool turn_indicator_visible;
extern bool turn_ui_visible;
extern uint32_t turn_elapsed_ms;
extern uint32_t turn_started_ms;
extern int turn_number;

// ---------- functions ----------
void knob_timer_init(void);
void build_timer_menu_screen(void);
void open_timer_menu(void);
void refresh_timer_menu_ui(void);
void turn_timer_start_fresh(void);
void turn_timer_reset(void);
void turn_timer_sync_pause(void);
uint32_t get_turn_elapsed_ms(void);

// event callbacks used in screen builders
void event_tool_timer(lv_event_t *e);
void event_turn_tap(lv_event_t *e);

#endif // _TIMER_H
