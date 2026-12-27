#include "game_registry.h"
#include "../mods/mtg/mtg_mod.h"
#include "../mods/root/root_mod.h"

static const game_mod_t *registered_mods[GAME_MOD_MAX];
static int               registered_count = 0;
static const game_mod_t *active_mod = NULL;
static bool              registry_populated = false;

bool game_registry_register(const game_mod_t *mod)
{
    if (mod == NULL || registered_count >= GAME_MOD_MAX) return false;
    for (int i = 0; i < registered_count; i++) {
        if (registered_mods[i] == mod || registered_mods[i]->id == mod->id) {
            return true;
        }
    }
    registered_mods[registered_count++] = mod;
    if (active_mod == NULL) {
        active_mod = mod;
    }
    return true;
}

void game_registry_register_all(void)
{
    if (registry_populated) return;
    registry_populated = true;

    /* Register installed game mods in Home Screen carousel order.
       To add a new game, create knobby/src/mods/<game>/ and register it here. */
    game_registry_register(mtg_mod_get());
    game_registry_register(root_mod_get());
}

void game_registry_init_all(void)
{
    game_registry_register_all();
    for (int i = 0; i < registered_count; i++) {
        if (registered_mods[i] != NULL && registered_mods[i]->init != NULL) {
            registered_mods[i]->init();
        }
    }
}

int game_registry_count(void)
{
    return registered_count;
}

const game_mod_t *game_registry_get(int index)
{
    if (index < 0 || index >= registered_count) return NULL;
    return registered_mods[index];
}

const game_mod_t *game_registry_find_by_id(game_mod_id_t id)
{
    for (int i = 0; i < registered_count; i++) {
        if (registered_mods[i] != NULL && registered_mods[i]->id == id) {
            return registered_mods[i];
        }
    }
    return NULL;
}

const game_mod_t *game_registry_active(void)
{
    if (active_mod == NULL && registered_count > 0) {
        active_mod = registered_mods[0];
    }
    return active_mod;
}

void game_registry_set_active(const game_mod_t *mod)
{
    if (mod == NULL) return;
    if (active_mod != NULL && active_mod != mod && active_mod->exit != NULL) {
        active_mod->exit();
    }
    active_mod = mod;
}

const game_mod_t *game_registry_find_owner(lv_obj_t *scr)
{
    if (scr == NULL) return NULL;
    if (active_mod != NULL && active_mod->owns_screen != NULL &&
        active_mod->owns_screen(scr)) {
        return active_mod;
    }
    for (int i = 0; i < registered_count; i++) {
        const game_mod_t *m = registered_mods[i];
        if (m != NULL && m != active_mod && m->owns_screen != NULL &&
            m->owns_screen(scr)) {
            return m;
        }
    }
    return NULL;
}
