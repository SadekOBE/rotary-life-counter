#include "root_mod.h"
#include "root_game.h"
#include "root_ui.h"
#include "../../../knobby_leds.h"

/* ---------- Home Screen Root Woodland Emblem (118x166 card) ---------- */

static void add_leaf_dot(lv_obj_t *parent, lv_coord_t x, lv_coord_t y,
                         lv_coord_t w, lv_coord_t h, uint32_t hex, uint32_t rim)
{
    lv_obj_t *p = lv_obj_create(parent);
    lv_obj_remove_style_all(p);
    lv_obj_set_size(p, w, h);
    lv_obj_set_pos(p, x, y);
    lv_obj_set_style_radius(p, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(p, lv_color_hex(hex), 0);
    lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(p, 1, 0);
    lv_obj_set_style_border_color(p, lv_color_hex(rim), 0);
    lv_obj_clear_flag(p, LV_OBJ_FLAG_CLICKABLE);
}

static void root_build_home_symbol(lv_obj_t *card_btn)
{
    /* Deep woodland forest inner border */
    lv_obj_t *frame = lv_obj_create(card_btn);
    lv_obj_remove_style_all(frame);
    lv_obj_set_size(frame, 102, 150);
    lv_obj_center(frame);
    lv_obj_set_style_radius(frame, 8, 0);
    lv_obj_set_style_bg_color(frame, lv_color_hex(0x284C31), 0);
    lv_obj_set_style_bg_grad_color(frame, lv_color_hex(0x132619), 0);
    lv_obj_set_style_bg_grad_dir(frame, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(frame, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(frame, 2, 0);
    lv_obj_set_style_border_color(frame, lv_color_hex(0xD8AD60), 0);
    lv_obj_clear_flag(frame, LV_OBJ_FLAG_CLICKABLE);

    /* Woodland canopy emblem (oak tree & trunk on warm parchment medallion) */
    lv_obj_t *med = lv_obj_create(frame);
    lv_obj_remove_style_all(med);
    lv_obj_set_size(med, 74, 74);
    lv_obj_align(med, LV_ALIGN_TOP_MID, 0, 14);
    lv_obj_set_style_radius(med, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(med, lv_color_hex(0xE8DBB8), 0);
    lv_obj_set_style_bg_opa(med, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(med, 2, 0);
    lv_obj_set_style_border_color(med, lv_color_hex(0x5A452A), 0);
    lv_obj_clear_flag(med, LV_OBJ_FLAG_CLICKABLE);

    /* Tree trunk */
    lv_obj_t *trunk = lv_obj_create(med);
    lv_obj_remove_style_all(trunk);
    lv_obj_set_size(trunk, 10, 26);
    lv_obj_set_pos(trunk, 30, 36);
    lv_obj_set_style_radius(trunk, 3, 0);
    lv_obj_set_style_bg_color(trunk, lv_color_hex(0x6B4423), 0);
    lv_obj_set_style_bg_opa(trunk, LV_OPA_COVER, 0);
    lv_obj_clear_flag(trunk, LV_OBJ_FLAG_CLICKABLE);

    /* Roots flaring at base */
    lv_obj_t *roots = lv_obj_create(med);
    lv_obj_remove_style_all(roots);
    lv_obj_set_size(roots, 28, 7);
    lv_obj_set_pos(roots, 21, 56);
    lv_obj_set_style_radius(roots, 3, 0);
    lv_obj_set_style_bg_color(roots, lv_color_hex(0x5A381B), 0);
    lv_obj_set_style_bg_opa(roots, LV_OPA_COVER, 0);
    lv_obj_clear_flag(roots, LV_OBJ_FLAG_CLICKABLE);

    /* Stylized woodland canopy clusters */
    add_leaf_dot(med, 12, 24, 24, 24, 0x3B7D3E, 0x204A23);
    add_leaf_dot(med, 34, 24, 24, 24, 0x2F6E35, 0x1B401F);
    add_leaf_dot(med, 21, 11, 28, 26, 0x4E9A4B, 0x285A28);
    /* Autumn golden acorn/highlight dot */
    add_leaf_dot(med, 30, 22, 10, 10, 0xE2B76E, 0x8F6322);

    /* Classic Root parchment scroll title banner */
    lv_obj_t *scroll = lv_obj_create(frame);
    lv_obj_remove_style_all(scroll);
    lv_obj_set_size(scroll, 86, 26);
    lv_obj_align(scroll, LV_ALIGN_BOTTOM_MID, 0, -26);
    lv_obj_set_style_radius(scroll, 4, 0);
    lv_obj_set_style_bg_color(scroll, lv_color_hex(0xF3E7C8), 0);
    lv_obj_set_style_bg_opa(scroll, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(scroll, 2, 0);
    lv_obj_set_style_border_color(scroll, lv_color_hex(0x5A452A), 0);
    lv_obj_clear_flag(scroll, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *title = lv_label_create(scroll);
    lv_label_set_text(title, "ROOT");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(0x2B1A0E), 0);
    lv_obj_center(title);

    /* Split Militant (crimson) & Insurgent (navy) micro-ribbon underneath */
    lv_obj_t *m_bar = lv_obj_create(frame);
    lv_obj_remove_style_all(m_bar);
    lv_obj_set_size(m_bar, 34, 10);
    lv_obj_set_pos(m_bar, 14, 128);
    lv_obj_set_style_radius(m_bar, 2, 0);
    lv_obj_set_style_bg_color(m_bar, lv_color_hex(0x7A1919), 0);
    lv_obj_set_style_bg_opa(m_bar, LV_OPA_COVER, 0);
    lv_obj_clear_flag(m_bar, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *i_bar = lv_obj_create(frame);
    lv_obj_remove_style_all(i_bar);
    lv_obj_set_size(i_bar, 34, 10);
    lv_obj_set_pos(i_bar, 50, 128);
    lv_obj_set_style_radius(i_bar, 2, 0);
    lv_obj_set_style_bg_color(i_bar, lv_color_hex(0x143C6E), 0);
    lv_obj_set_style_bg_opa(i_bar, LV_OPA_COVER, 0);
    lv_obj_clear_flag(i_bar, LV_OBJ_FLAG_CLICKABLE);
}

/* ---------- Mod Lifecycle ---------- */

static void root_mod_init(void)
{
    /* Lightweight boot init: load Root SPIFFS DB only; screens lazy-build on enter() */
    root_db_init();
}

static void root_mod_enter(void)
{
    root_ui_open_hub();
}

static void root_mod_exit(void)
{
    root_ui_pause_timers();
    knobby_leds_off();
}

static void root_mod_reset(void)
{
    root_match_end();
    root_ui_pause_timers();
    knobby_leds_off();
}

static bool root_mod_suppress_touch_sfx(lv_obj_t *scr)
{
    return root_ui_is_gameplay_screen(scr);
}

static const game_mod_t root_game_mod = {
    .id                       = GAME_ID_ROOT,
    .name                     = "Root",
    .short_name               = "ROOT",
    .accent_hex               = 0x5EC27E,
    .build_symbol             = root_build_home_symbol,
    .init                     = root_mod_init,
    .enter                    = root_mod_enter,
    .exit                     = root_mod_exit,
    .owns_screen              = root_ui_owns_screen,
    .is_gameplay_screen       = root_ui_is_gameplay_screen,
    .on_gameplay_wake         = root_ui_on_gameplay_wake,
    .on_knob                  = root_ui_on_knob,
    .on_swipe                 = root_ui_on_swipe,
    .on_back                  = root_ui_on_back,
    .suppress_touch_click_sfx = root_mod_suppress_touch_sfx,
    .on_reset                 = root_mod_reset,
    .on_boot_sync             = NULL,
};

const game_mod_t *root_mod_get(void)
{
    return &root_game_mod;
}
