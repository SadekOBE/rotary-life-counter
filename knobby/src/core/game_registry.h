#ifndef _GAME_REGISTRY_H
#define _GAME_REGISTRY_H

#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define GAME_MOD_MAX 12

/* Stable numeric IDs for every registered game mod (safe to serialize in
   ESP-NOW headers, SPIFFS filenames, and Google Sheets sync tags). */
typedef enum {
    GAME_ID_NONE = 0,
    GAME_ID_MTG  = 1,
    GAME_ID_ROOT = 2,
    /* Future game mods: assign the next unused integer ID here. */
} game_mod_id_t;

/* Plugin interface implemented by each isolated game folder under
   knobby/src/mods/<game>/. Core code (knob.c, welcome.c, settings.c)
   interacts with games strictly through this vtable so editing or adding
   one game never impacts any other game. */
typedef struct game_mod {
    game_mod_id_t id;
    const char   *name;             /* Full display name (e.g. "Magic") */
    const char   *short_name;       /* Short title for Home Screen header */
    uint32_t      accent_hex;       /* Home Screen card glow & dot color */

    /* Build the game's custom Home Screen emblem inside the 118x166 card. */
    void (*build_symbol)(lv_obj_t *card_btn);

    /* Lifecycle */
    void (*init)(void);             /* Called once at boot (keep light; new mods may lazy-build UI in enter()) */
    void (*enter)(void);            /* Called when selected from the Home Screen carousel */
    void (*exit)(void);             /* Optional cleanup when returning to Home Screen */

    /* Screen ownership & input routing */
    bool (*owns_screen)(lv_obj_t *scr);
    bool (*is_gameplay_screen)(lv_obj_t *scr);
    void (*on_gameplay_wake)(void);
    bool (*on_knob)(lv_obj_t *scr, knob_event_t k, int dir, int step);
    bool (*on_swipe)(lv_obj_t *scr, knob_swipe_direction_t dir);
    bool (*on_back)(lv_obj_t *scr);
    bool (*suppress_touch_click_sfx)(lv_obj_t *scr);

    /* Optional hooks */
    void (*on_reset)(void);
    void (*on_boot_sync)(void);
} game_mod_t;

void game_registry_register_all(void);
void game_registry_init_all(void);
bool game_registry_register(const game_mod_t *mod);

int               game_registry_count(void);
const game_mod_t *game_registry_get(int index);
const game_mod_t *game_registry_find_by_id(game_mod_id_t id);
const game_mod_t *game_registry_active(void);
void              game_registry_set_active(const game_mod_t *mod);
const game_mod_t *game_registry_find_owner(lv_obj_t *scr);

#ifdef __cplusplus
}
#endif

#endif // _GAME_REGISTRY_H
