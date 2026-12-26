#ifndef _FF6_THEME_H
#define _FF6_THEME_H

#include "types.h"

/* ==========================================================================
   Final Fantasy VII Rebirth Modern UI Theme Palette & Helpers
   Sleek Midgar cobalt backdrops, smoked-slate glass panels, 1px hairline
   steel-cyan borders, luminous Mako cyan accents, and warm amber headers.
   ========================================================================== */

/* FF7 Rebirth Deep Cobalt-Midnight Backdrops & Smoked Slate Panels */
#define FF6_BG_TOP          0x071C42
#define FF6_BG_BOT          0x020714
#define FF6_WIN_TOP         0x1E2C42
#define FF6_WIN_BOT         0x0F1829
#define FF6_WIN_ELEV_TOP    0x1048BA
#define FF6_WIN_ELEV_BOT    0x072366
#define FF6_WIN_PRESS_TOP   0x1F6BFF
#define FF6_WIN_PRESS_BOT   0x0D3DA6

/* FF7 Rebirth Crisp 1px Hairline Steel-Cyan Borders */
#define FF6_BORDER_SILVER   0x5E8AC0
#define FF6_BORDER_MUTED    0x3B5882
#define FF6_OUTLINE_DARK    0x020612

/* FF7 Rebirth Semantic Accents (Mako Cyan, Amber Header Gold, Materia Green) */
#define FF6_GOLD            0xE6B85C
#define FF6_CYAN            0x4FD1FF
#define FF6_GREEN           0x3CE896
#define FF6_MAKO_GLOW       0x10B896
#define FF6_MAKO_MAIN       0x24F0BE
#define FF6_MAKO_CORE       0xA8FFEC
#define FF6_RED             0xFF4057
#define FF6_RED_TOP         0x7D1B2A
#define FF6_RED_BOT         0x380A14
#define FF6_TEXT            0xF6F9FF
#define FF6_SUBTEXT         0x9FB7D6
#define FF6_HINT            0x6D86A8
#define FF6_ARC_TRACK       0x0A1A36

/* Deep FF7R Midgar Cobalt-to-Midnight Screen Backdrop */
static inline void ff6_style_screen(lv_obj_t *scr)
{
    if (scr == NULL) return;
    lv_obj_set_style_bg_color(scr, lv_color_hex(FF6_BG_TOP), 0);
    lv_obj_set_style_bg_grad_color(scr, lv_color_hex(FF6_BG_BOT), 0);
    lv_obj_set_style_bg_grad_dir(scr, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
}

/* FF7R Smoked-Slate Glass Panel with Crisp 1px Hairline Steel-Cyan Border */
static inline void ff6_style_window(lv_obj_t *obj, lv_coord_t radius)
{
    if (obj == NULL) return;
    lv_coord_t r = (radius > 4) ? 4 : radius;
    lv_obj_set_style_radius(obj, r, 0);
    lv_obj_set_style_bg_color(obj, lv_color_hex(FF6_WIN_TOP), 0);
    lv_obj_set_style_bg_grad_color(obj, lv_color_hex(FF6_WIN_BOT), 0);
    lv_obj_set_style_bg_grad_dir(obj, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(obj, 1, 0);
    lv_obj_set_style_border_color(obj, lv_color_hex(FF6_BORDER_SILVER), 0);
    lv_obj_set_style_border_opa(obj, LV_OPA_COVER, 0);
    lv_obj_set_style_outline_width(obj, 1, 0);
    lv_obj_set_style_outline_color(obj, lv_color_hex(FF6_OUTLINE_DARK), 0);
    lv_obj_set_style_outline_pad(obj, 0, 0);
}

/* FF7R Interactive Menu Row / Button (electric cobalt highlight on press) */
static inline void ff6_style_btn(lv_obj_t *btn, lv_coord_t radius)
{
    if (btn == NULL) return;
    ff6_style_window(btn, radius);
    lv_obj_set_style_bg_color(btn, lv_color_hex(FF6_WIN_PRESS_TOP), LV_STATE_PRESSED);
    lv_obj_set_style_bg_grad_color(btn, lv_color_hex(FF6_WIN_PRESS_BOT), LV_STATE_PRESSED);
    lv_obj_set_style_border_color(btn, lv_color_hex(FF6_CYAN), LV_STATE_PRESSED);
}

/* FF7R Sleek Electric-Cobalt Pill (Turn pill, Undo pill, status chips) */
static inline void ff6_style_pill(lv_obj_t *pill, lv_coord_t radius)
{
    if (pill == NULL) return;
    lv_coord_t r = (radius > 4) ? 4 : radius;
    lv_obj_set_style_radius(pill, r, 0);
    lv_obj_set_style_bg_color(pill, lv_color_hex(FF6_WIN_ELEV_TOP), 0);
    lv_obj_set_style_bg_grad_color(pill, lv_color_hex(FF6_WIN_ELEV_BOT), 0);
    lv_obj_set_style_bg_grad_dir(pill, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(pill, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(pill, 1, 0);
    lv_obj_set_style_border_color(pill, lv_color_hex(FF6_CYAN), 0);
    lv_obj_set_style_border_opa(pill, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(pill, lv_color_hex(FF6_WIN_PRESS_TOP), LV_STATE_PRESSED);
    lv_obj_set_style_border_color(pill, lv_color_hex(FF6_TEXT), LV_STATE_PRESSED);
}

/* FF7R Sleek Crimson Danger / Clear / Reset Button */
static inline void ff6_style_danger_btn(lv_obj_t *btn, lv_coord_t radius)
{
    if (btn == NULL) return;
    lv_coord_t r = (radius > 4) ? 4 : radius;
    lv_obj_set_style_radius(btn, r, 0);
    lv_obj_set_style_bg_color(btn, lv_color_hex(FF6_RED_TOP), 0);
    lv_obj_set_style_bg_grad_color(btn, lv_color_hex(FF6_RED_BOT), 0);
    lv_obj_set_style_bg_grad_dir(btn, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(btn, 1, 0);
    lv_obj_set_style_border_color(btn, lv_color_hex(FF6_RED), 0);
    lv_obj_set_style_bg_color(btn, lv_color_hex(FF6_RED), LV_STATE_PRESSED);
}

/* FF7R Mako Center Hub Medallion (sleek concentric cyan ring) */
static inline void ff6_style_hub(lv_obj_t *hub)
{
    if (hub == NULL) return;
    lv_obj_set_style_bg_color(hub, lv_color_hex(FF6_BG_TOP), 0);
    lv_obj_set_style_bg_grad_color(hub, lv_color_hex(FF6_BG_BOT), 0);
    lv_obj_set_style_bg_grad_dir(hub, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(hub, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(hub, 2, 0);
    lv_obj_set_style_border_color(hub, lv_color_hex(FF6_CYAN), 0);
    lv_obj_set_style_outline_width(hub, 1, 0);
    lv_obj_set_style_outline_color(hub, lv_color_hex(FF6_OUTLINE_DARK), 0);
    lv_obj_set_style_outline_pad(hub, 1, 0);
}

#endif /* _FF6_THEME_H */
