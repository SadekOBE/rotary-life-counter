#ifndef _WELCOME_H
#define _WELCOME_H

#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

extern lv_obj_t *screen_welcome_game;
extern lv_obj_t *screen_welcome_mode;
extern lv_obj_t *screen_welcome_join;

void build_welcome_screens(void);
void open_welcome_game_screen(void);
void open_welcome_mode_screen(void);
void open_welcome_join_screen(void);
void welcome_carousel_step(int delta);
bool welcome_handle_back(lv_obj_t *screen);
void welcome_auto_enter_table_from_host(void);

#ifdef __cplusplus
}
#endif

#endif /* _WELCOME_H */
