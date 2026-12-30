#include "ui_mp.h"
#include "../../core/net_sync.h"
#include "../../../knobby_leds.h"
#include "../../core/ff6_theme.h"
#include "../../core/ff6_sprites.h"
#include "../../../knobby_haptics.h"
#include "ui_player_menu.h"
#include "ui_1p.h"
#include "game.h"
#include "../../core/storage.h"
#include "../../core/hw.h"
#include "profiles.h"

static lv_obj_t *add_low_battery_icon(lv_obj_t *parent)
{
    lv_obj_t *batt = lv_label_create(parent);
    lv_label_set_text(batt, LV_SYMBOL_BATTERY_EMPTY);
    lv_obj_set_style_text_color(batt, lv_palette_main(LV_PALETTE_RED), 0);
    lv_obj_set_style_text_font(batt, &lv_font_montserrat_22, 0);
    lv_obj_align(batt, LV_ALIGN_TOP_MID, 0, 28);
    battery_icon_register(batt);
    return batt;
}

static lv_obj_t *mp_battery_icon = NULL;

#include <string.h>

// ---------- screens ----------
lv_obj_t *screen_multiplayer = NULL;

// ---------- layout specs ----------
typedef struct {
    lv_coord_t x, y, w, h;
    lv_coord_t nudge_x;     /* x offset for life/name labels in non-centric modes */
    int player_index;       /* which player this panel displays */
    int color_index;        /* color slot (differs from player only for 2p) */
    /* Pie-slice panels: full-screen with an angular wedge mask. Angles use
       the LVGL arc convention (0 = 3 o'clock, clockwise, degrees). Both 0
       means a plain rectangular panel. All slice geometry — label anchors,
       text rotation, counter arc, separators — derives from these angles
       at layout-build time. */
    int16_t wedge_start;
    int16_t wedge_end;
} mp_panel_spec_t;

static bool spec_is_wedge(const mp_panel_spec_t *spec)
{
    return spec->wedge_start != spec->wedge_end;
}

/* True when this device is in an ESP-NOW multiplayer match with a claimed seat. */
static bool mp_is_espnow_seated(int panel_count)
{
    int local = net_sync_get_local_seat();
    return (net_sync_status() != NET_SYNC_OFF &&
            panel_count > 1 &&
            local >= 0 && local < panel_count);
}

/* In ESP-NOW multiplayer each player holds their own personal knob, so every
 * life total, name, and badge stays upright (0 deg, ORIENTATION_MODE_ABSOLUTE)
 * facing the holder for instant readability and targeting. Single-device mode
 * honors the NVS orientation setting. */
static int mp_effective_orientation(int panel_count)
{
    if (mp_is_espnow_seated(panel_count)) {
        return ORIENTATION_MODE_ABSOLUTE;
    }
    return nvs_get_orientation();
}

/* Radial label distance (% of WEDGE_LABEL_RADIUS) tuned per wedge player count
 * so life/name/badges stay centered between the 64px center hub and 360px bezel. */
static int mp_wedge_r_pct(int panel_count)
{
    if (panel_count >= 6) return 114;
    if (panel_count == 5) return 110;
    return 93;
}

/* Rotate panel->player mapping to match each player's real-world tabletop seat
 * perspective in ESP-NOW multiplayer:
 *   - 4P (2x2 rectangular Commander table): bottom side (seats 0, 3) sees 0°
 *     (P1=BL, P2=TL, P3=TR, P4=BR); top side (seats 1, 2) flips the table 180°
 *     (P3=BL, P4=TL, P1=TR, P2=BR) so your side is always on the bottom and
 *     left/right/across/diagonal opponents match the physical table.
 *   - 6P (3-on-3 rectangular table): bottom side (seats 0, 1, 5) sees 0°;
 *     top side (seats 2, 3, 4) flips the table 180° (shift = 3).
 *   - 2P / 3P / 5P (symmetric tables): rotates local seat to bottom (6 o'clock).
 * Unchanged in single-device mode. */
static int mp_panel_player(const mp_panel_spec_t *spec, int panel_count)
{
    if (mp_is_espnow_seated(panel_count)) {
        int local = net_sync_get_local_seat();
        if (panel_count == 4) {
            int shift = (local == 1 || local == 2) ? 2 : 0;
            return (spec->player_index + shift) % 4;
        }
        if (panel_count == 6) {
            int shift = (local >= 2 && local <= 4) ? 3 : 0;
            return (spec->player_index + shift) % 6;
        }
        return (spec->player_index + local) % panel_count;
    }
    return spec->player_index;
}

/* ---------- wedge geometry, derived once per layout rebuild ----------
   Everything that depends on the slice angles (label anchors, text
   rotation, counter arc, separators) reads this cache, so the spec's
   wedge_start/wedge_end stay the single source of truth and refresh/draw
   paths do no trigonometry. */
#define WEDGE_CX 180
#define WEDGE_CY 180
#define WEDGE_LABEL_RADIUS 88

typedef struct {
    int16_t bis_deg;                /* slice bisector angle */
    lv_coord_t label_dx, label_dy;  /* label anchor offset from center */
} wedge_geom_t;

static wedge_geom_t wedge_geom[MULTIPLAYER_COUNT];
static lv_point_t wedge_sep_ends[MULTIPLAYER_COUNT];
static int wedge_sep_count = 0;

/* Round an lv_trigo_sin/cos value (scaled 1<<15) projected to a radius */
static lv_coord_t wedge_polar(int16_t trig, int radius)
{
    int32_t v = (int32_t)trig * radius;
    return (lv_coord_t)((v + (v >= 0 ? 16384 : -16384)) / 32768);
}

static int16_t wedge_bisector_deg(const mp_panel_spec_t *spec)
{
    int delta = (spec->wedge_end >= spec->wedge_start)
              ? spec->wedge_end - spec->wedge_start
              : 360 - spec->wedge_start + spec->wedge_end;
    return (int16_t)((spec->wedge_start + delta / 2) % 360);
}

static void wedge_compute_geometry(const mp_panel_spec_t *panels, int panel_count)
{
    int i;

    wedge_sep_count = 0;
    for (i = 0; i < panel_count && i < MULTIPLAYER_COUNT; i++) {
        const mp_panel_spec_t *spec = &panels[i];
        int16_t bis = wedge_bisector_deg(spec);

        wedge_geom[i].bis_deg = bis;
        wedge_geom[i].label_dx = wedge_polar(lv_trigo_cos(bis), WEDGE_LABEL_RADIUS);
        wedge_geom[i].label_dy = wedge_polar(lv_trigo_sin(bis), WEDGE_LABEL_RADIUS);

        /* One boundary per panel covers every separator exactly once */
        wedge_sep_ends[i].x = WEDGE_CX + wedge_polar(lv_trigo_cos(spec->wedge_start), 180);
        wedge_sep_ends[i].y = WEDGE_CY + wedge_polar(lv_trigo_sin(spec->wedge_start), 180);
        wedge_sep_count++;
    }
}

typedef struct {
    int panel_count;
    const mp_panel_spec_t *panels;
    int16_t (*angle_fn)(int orientation_mode, int panel_index);
    bool switch_font_by_orientation;
} mp_layout_spec_t;

/* ---------- shared widget state ---------- */
static struct {
    lv_obj_t *panels[MULTIPLAYER_COUNT];
    lv_obj_t *life_labels[MULTIPLAYER_COUNT];
    lv_obj_t *life_outlines[MULTIPLAYER_COUNT][4];
    lv_obj_t *name_labels[MULTIPLAYER_COUNT];
    lv_obj_t *counter_rows[MULTIPLAYER_COUNT][COUNTER_TYPE_COUNT];
    lv_obj_t *counter_values[MULTIPLAYER_COUNT][COUNTER_TYPE_COUNT];
    lv_obj_t *chess_btns[MULTIPLAYER_COUNT];
    lv_obj_t *chess_labels[MULTIPLAYER_COUNT];
    lv_obj_t *status_badges[MULTIPLAYER_COUNT];
    lv_obj_t *status_labels[MULTIPLAYER_COUNT];
    lv_obj_t *turn_btns[MULTIPLAYER_COUNT];
    lv_obj_t *turn_labels[MULTIPLAYER_COUNT];
    lv_obj_t *poison_badges[MULTIPLAYER_COUNT];
    lv_obj_t *poison_labels[MULTIPLAYER_COUNT];
    lv_obj_t *storm_badges[MULTIPLAYER_COUNT];
    lv_obj_t *storm_labels[MULTIPLAYER_COUNT];
    lv_obj_t *monarch_btns[MULTIPLAYER_COUNT];
    lv_obj_t *art_imgs[MULTIPLAYER_COUNT];
    lv_obj_t *skull_overlays[MULTIPLAYER_COUNT];
    lv_obj_t *hg_badges[MULTIPLAYER_COUNT];
    lv_obj_t *hg_labels[MULTIPLAYER_COUNT];
    uint32_t art_applied_gen[MULTIPLAYER_COUNT];
    uint16_t art_applied_zoom[MULTIPLAYER_COUNT];
    int16_t art_applied_angle[MULTIPLAYER_COUNT];
    lv_opa_t art_applied_opa[MULTIPLAYER_COUNT];
    bool art_visible[MULTIPLAYER_COUNT];
    lv_coord_t center_x[MULTIPLAYER_COUNT];
    lv_coord_t center_y[MULTIPLAYER_COUNT];
    const mp_layout_spec_t *layout;
    int built_local_seat;
} mp_state;

static lv_timer_t *select_timeout_timer = NULL;
static lv_obj_t *mp_hub_btn = NULL;
static lv_obj_t *mp_undo_pill = NULL;
static lv_obj_t *mp_undo_pill_lbl = NULL;
static lv_obj_t *selection_border_overlay = NULL;
static lv_obj_t *mp_mako_ring_overlay = NULL;
static int32_t   mp_mako_sweep_deg = 360;
static bool      mp_mako_ring_visible = false;
static int       mp_mako_last_turn_player = -2;
static lv_obj_t *mp_rematch_pill = NULL;
static lv_obj_t *mp_remake_pill = NULL;
static lv_obj_t *mp_day_night_btn = NULL;

static void mp_mako_anim_cb(void *var, int32_t v)
{
    (void)var;
    if (v < 0) v = 0;
    if (v > 360) v = 360;
    mp_mako_sweep_deg = v;
    if (mp_mako_ring_overlay != NULL) {
        lv_obj_invalidate(mp_mako_ring_overlay);
    }
}

static void event_mako_ring_draw(lv_event_t *e)
{
    lv_draw_ctx_t *draw_ctx = lv_event_get_draw_ctx(e);
    if (draw_ctx == NULL || mp_mako_sweep_deg <= 0) return;

    lv_point_t center = {180, 180};
    uint16_t start_a, end_a;
    if (mp_mako_sweep_deg >= 360) {
        start_a = 0;
        end_a = 360;
    } else {
        int half = (int)(mp_mako_sweep_deg / 2);
        if (half < 1) half = 1;
        start_a = (uint16_t)((90 + 360 - half) % 360);
        end_a   = (uint16_t)((90 + half) % 360);
    }

    lv_draw_arc_dsc_t dsc;

    /* Layer 1: Outer Lifestream teal aura */
    lv_draw_arc_dsc_init(&dsc);
    dsc.color   = lv_color_hex(FF6_MAKO_GLOW);
    dsc.width   = 12;
    dsc.opa     = 160;
    dsc.rounded = 1;
    lv_draw_arc(draw_ctx, &dsc, &center, 180, start_a, end_a);

    /* Layer 2: Luminous FF7 Mako energy primary ring */
    lv_draw_arc_dsc_init(&dsc);
    dsc.color   = lv_color_hex(FF6_MAKO_MAIN);
    dsc.width   = 6;
    dsc.opa     = LV_OPA_COVER;
    dsc.rounded = 1;
    lv_draw_arc(draw_ctx, &dsc, &center, 179, start_a, end_a);

    /* Layer 3: Bright glowing inner Mako filament */
    lv_draw_arc_dsc_init(&dsc);
    dsc.color   = lv_color_hex(FF6_MAKO_CORE);
    dsc.width   = 2;
    dsc.opa     = 225;
    dsc.rounded = 1;
    lv_draw_arc(draw_ctx, &dsc, &center, 176, start_a, end_a);
}

/* ---------- Draggable Monarch Crown state ---------- */
static bool monarch_drag_active = false;
static int monarch_drag_src_player = -1;
static int monarch_drag_target_player = -1;
static lv_point_t monarch_drag_start_pt = {0, 0};
static lv_point_t monarch_drag_cur_pt = {0, 0};
static lv_obj_t *monarch_drag_overlay = NULL;

/* ---------- Monarch End-of-Turn Draw-a-Card Animation state ---------- */
static lv_obj_t *monarch_draw_overlay = NULL;
static lv_obj_t *monarch_draw_lbl = NULL;
static lv_timer_t *monarch_draw_timer = NULL;
static int monarch_draw_frame = 0;
static int monarch_draw_total_frames = 22;
static int monarch_draw_panel = -1;
static lv_coord_t monarch_draw_cx = 180;
static lv_coord_t monarch_draw_cy = 180;
static int16_t monarch_draw_angle = 0;

/* ---------- Blitz Breaking Hourglass Animation ---------- */
static lv_obj_t *hg_break_overlay = NULL;
static lv_obj_t *hg_break_lbl = NULL;
static lv_timer_t *hg_break_timer = NULL;
static int hg_break_frame = 0;
static const int hg_break_total_frames = 22;
static lv_coord_t hg_break_cx = 180;
static lv_coord_t hg_break_cy = 180;
static int16_t hg_break_angle = 0;

/* ---------- Drag-to-Attack state ---------- */
static bool drag_attack_active = false;
static bool drag_moved_far = false;
static bool suppress_next_click = false;
static int drag_src_player = -1;
static int drag_src_panel = -1;
static int drag_target_player = -1;
static int drag_target_panel = -1;
static lv_point_t drag_start_pt = {0, 0};
static lv_point_t drag_cur_pt = {0, 0};
static lv_obj_t *drag_overlay = NULL;
static lv_obj_t *drag_badge = NULL;
static lv_obj_t *drag_badge_lbl = NULL;

/* ---------- Quick Combat Popup Menu (after Drag-to-Attack) ---------- */
static lv_obj_t *combat_modal = NULL;
static lv_obj_t *combat_title_lbl = NULL;
static lv_obj_t *combat_dmg_lbl = NULL;
static lv_obj_t *combat_cmdr_btn = NULL;
static lv_obj_t *combat_link_btn = NULL;
static int combat_attacker = -1;
static int combat_defender = -1;
static int combat_damage_val = 1;
static bool combat_is_cmdr = false;
static bool combat_has_lifelink = false;

/* ---------- Quick Counter Edit Popup (Long-Press Poison / Storm) ---------- */
static lv_obj_t *counter_modal = NULL;
static lv_obj_t *counter_modal_title_lbl = NULL;
static lv_obj_t *counter_modal_val_lbl = NULL;
static lv_obj_t *counter_modal_apply_btn = NULL;
static int counter_modal_player = -1;
static counter_type_t counter_modal_type = COUNTER_TYPE_POISON;
static int counter_modal_val = 0;

/* ---------- Win Confetti Celebration state (zero-heap-bloat custom draw) ---------- */
#define CONFETTI_COUNT 48
typedef struct {
    int32_t x_fp;     /* 8.8 fixed point */
    int32_t y_fp;
    int16_t vx_fp;
    int16_t vy_fp;
    uint8_t w;
    uint8_t h;
    uint8_t phase;
    uint8_t spin;
    uint32_t color_hex;
} confetti_p_t;

static confetti_p_t confetti_pts[CONFETTI_COUNT];
static lv_obj_t *confetti_overlay = NULL;
static lv_obj_t *confetti_banner = NULL;
static lv_obj_t *confetti_banner_lbl = NULL;
static lv_timer_t *confetti_timer = NULL;
static int confetti_frames_left = 0;

/* ---------- small helpers ---------- */
static const lv_font_t *get_counter_badge_font(const counter_definition_t *definition)
{
    if (definition != NULL && definition->icon_text != NULL) {
        return &mana_counter_icons_16;
    }

    return &lv_font_montserrat_14;
}

static const char *get_counter_badge_text(const counter_definition_t *definition)
{
    if (definition == NULL) return "?";
    if (definition->icon_text != NULL) return definition->icon_text;
    if (definition->badge_text != NULL) return definition->badge_text;
    return "?";
}

static inline void mp_set_text_if_changed(lv_obj_t *lbl, const char *txt)
{
    if (lbl == NULL || txt == NULL) return;
    const char *cur = lv_label_get_text(lbl);
    if (cur != NULL && strcmp(cur, txt) == 0) return;
    lv_label_set_text(lbl, txt);
}

static inline void mp_set_text_color_if_changed(lv_obj_t *obj, lv_color_t c)
{
    if (obj == NULL) return;
    if (lv_obj_get_style_text_color(obj, LV_PART_MAIN).full == c.full) return;
    lv_obj_set_style_text_color(obj, c, 0);
}

static inline void mp_set_text_font_if_changed(lv_obj_t *obj, const lv_font_t *f)
{
    if (obj == NULL) return;
    if (lv_obj_get_style_text_font(obj, LV_PART_MAIN) == f) return;
    lv_obj_set_style_text_font(obj, f, 0);
}

static inline void mp_set_bg_color_if_changed(lv_obj_t *obj, lv_color_t c)
{
    if (obj == NULL) return;
    if (lv_obj_get_style_bg_color(obj, LV_PART_MAIN).full == c.full) return;
    lv_obj_set_style_bg_color(obj, c, 0);
}

static inline void mp_set_bg_opa_if_changed(lv_obj_t *obj, lv_opa_t opa)
{
    if (obj == NULL) return;
    if (lv_obj_get_style_bg_opa(obj, LV_PART_MAIN) == opa) return;
    lv_obj_set_style_bg_opa(obj, opa, 0);
}

static inline void mp_set_border_color_if_changed(lv_obj_t *obj, lv_color_t c)
{
    if (obj == NULL) return;
    if (lv_obj_get_style_border_color(obj, LV_PART_MAIN).full == c.full) return;
    lv_obj_set_style_border_color(obj, c, 0);
}

static inline void mp_set_border_width_if_changed(lv_obj_t *obj, lv_coord_t w)
{
    if (obj == NULL) return;
    if (lv_obj_get_style_border_width(obj, LV_PART_MAIN) == w) return;
    lv_obj_set_style_border_width(obj, w, 0);
}

static inline void mp_set_radius_if_changed(lv_obj_t *obj, lv_coord_t r)
{
    if (obj == NULL) return;
    if (lv_obj_get_style_radius(obj, LV_PART_MAIN) == r) return;
    lv_obj_set_style_radius(obj, r, 0);
}

static inline void mp_set_size_if_changed(lv_obj_t *obj, lv_coord_t w, lv_coord_t h)
{
    if (obj == NULL) return;
    if (lv_obj_get_style_width(obj, LV_PART_MAIN) == w &&
        lv_obj_get_style_height(obj, LV_PART_MAIN) == h) return;
    lv_obj_set_size(obj, w, h);
}

static inline void mp_align_if_changed(lv_obj_t *obj, lv_align_t align, lv_coord_t x, lv_coord_t y)
{
    if (obj == NULL) return;
    if (lv_obj_get_style_align(obj, LV_PART_MAIN) == align &&
        lv_obj_get_style_x(obj, LV_PART_MAIN) == x &&
        lv_obj_get_style_y(obj, LV_PART_MAIN) == y) return;
    lv_obj_align(obj, align, x, y);
}

static inline void mp_set_visible(lv_obj_t *obj, bool vis)
{
    if (obj == NULL) return;
    bool hidden = lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN);
    if (vis && hidden) {
        lv_obj_clear_flag(obj, LV_OBJ_FLAG_HIDDEN);
    } else if (!vis && !hidden) {
        lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    }
}

static void apply_object_rotation(lv_obj_t *obj, int16_t angle, int pivot_x, int pivot_y)
{
    if (obj == NULL) return;

    if (lv_obj_get_style_transform_angle(obj, LV_PART_MAIN) != angle) {
        lv_obj_set_style_transform_angle(obj, angle, 0);
    }
    if (angle != 0) {
        lv_obj_update_layout(obj);
        lv_coord_t px = lv_obj_get_width(obj) / 2 + pivot_x;
        lv_coord_t py = lv_obj_get_height(obj) / 2 + pivot_y;
        if (lv_obj_get_style_transform_pivot_x(obj, LV_PART_MAIN) != px) {
            lv_obj_set_style_transform_pivot_x(obj, px, 0);
        }
        if (lv_obj_get_style_transform_pivot_y(obj, LV_PART_MAIN) != py) {
            lv_obj_set_style_transform_pivot_y(obj, py, 0);
        }
    }
}

static void create_counter_row(lv_obj_t *parent, counter_type_t type,
                               lv_obj_t **row_out, lv_obj_t **value_out, int player_index)
{
    const counter_definition_t *definition = get_counter_definition(type);
    lv_obj_t *row;
    lv_obj_t *glyph;

    row = make_plain_box(parent, 34, 34);
    lv_obj_add_flag(row, LV_OBJ_FLAG_HIDDEN);

    glyph = lv_label_create(row);
    lv_label_set_text(glyph, get_counter_badge_text(definition));
    lv_obj_set_style_text_color(glyph, get_player_text_color(player_index), 0);
    lv_obj_set_style_text_font(glyph,
        (type == COUNTER_TYPE_POISON) ? &mana_poison_icon_bold_16
                                      : get_counter_badge_font(definition), 0);
    lv_obj_align(glyph, LV_ALIGN_TOP_MID, 0, 0);

    *value_out = lv_label_create(row);
    lv_label_set_text(*value_out, "0");
    lv_obj_set_style_text_color(*value_out, get_player_text_color(player_index), 0);
    lv_obj_set_style_text_font(*value_out, &lv_font_montserrat_14, 0);
    lv_obj_align(*value_out, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_style_text_align(*value_out, LV_TEXT_ALIGN_CENTER, 0);

    *row_out = row;
}

static void apply_label_rotation(lv_obj_t *life_lbl, lv_obj_t *name_lbl,
                                  int16_t angle, int life_pivot_y, int name_pivot_y)
{
    apply_object_rotation(life_lbl, angle, 0, life_pivot_y);
    apply_object_rotation(name_lbl, angle, 0, name_pivot_y);
}

static void get_counter_equator_anchor(lv_obj_t *panel,
                                       lv_coord_t *anchor_x, lv_coord_t *anchor_y)
{
    lv_obj_t *parent;
    lv_coord_t panel_y;
    lv_coord_t panel_h;
    lv_coord_t parent_h;
    lv_coord_t panel_center_y;
    lv_coord_t target_world_y;
    const lv_coord_t equator_gap = 24;
    const lv_coord_t edge_margin = 24;

    if (anchor_x == NULL || anchor_y == NULL) return;

    *anchor_x = 0;
    *anchor_y = 0;
    if (panel == NULL) return;

    parent = lv_obj_get_parent(panel);
    if (parent == NULL) return;

    panel_y = lv_obj_get_y(panel);
    panel_h = lv_obj_get_height(panel);
    parent_h = lv_obj_get_height(parent);
    panel_center_y = panel_y + (panel_h / 2);

    target_world_y = (parent_h / 2) + ((panel_center_y < (parent_h / 2)) ? -equator_gap : equator_gap);
    if (target_world_y < panel_y + edge_margin) target_world_y = panel_y + edge_margin;
    if (target_world_y > panel_y + panel_h - edge_margin) target_world_y = panel_y + panel_h - edge_margin;

    *anchor_x = 0;
    *anchor_y = target_world_y - panel_center_y;
}

static int16_t get_counter_row_angle(int orientation_mode, const mp_panel_spec_t *spec,
                                     lv_obj_t *panel, int16_t panel_angle)
{
    /* Wedge panels: counters follow the slice angle in every orientation,
       matching the life/name labels */
    if (spec_is_wedge(spec)) return panel_angle;

    if (orientation_mode == ORIENTATION_MODE_CENTRIC) {
        lv_obj_t *parent;

        if (panel == NULL) return 0;

        parent = lv_obj_get_parent(panel);
        if (parent == NULL) return 0;

        if ((lv_obj_get_y(panel) + (lv_obj_get_height(panel) / 2)) < (lv_obj_get_height(parent) / 2)) {
            return 1800;
        }

        return 0;
    }

    return panel_angle;
}

/* ---------- per-mode angle functions ---------- */
static int16_t get_2p_orientation_angle(int mode, int panel_index)
{
    if (mode == ORIENTATION_MODE_ABSOLUTE) return 0;
    return (panel_index == 0) ? 1800 : 0;
}

static int16_t get_3p_orientation_angle(int mode, int panel_index)
{
    switch (mode) {
        case ORIENTATION_MODE_CENTRIC:
            /* Bisector minus 90 so text reads upright from each seat */
            return (int16_t)(((wedge_geom[panel_index].bis_deg + 270) % 360) * 10);
        case ORIENTATION_MODE_TABLETOP:
            return (panel_index < 2) ? 1800 : 0;
        default:
            return 0;
    }
}

static int16_t get_4p_orientation_angle(int mode, int panel_index)
{
    static const int16_t angled_rot[MULTIPLAYER_COUNT] = {450, 1350, 2250, 3150};

    switch (mode) {
        case ORIENTATION_MODE_CENTRIC:
            return angled_rot[panel_index];
        case ORIENTATION_MODE_TABLETOP:
            return (panel_index == 1 || panel_index == 2) ? 1800 : 0;
        default:
            return 0;
    }
}

/* ---------- per-mode panel specs ---------- */
/* 2p: top = P2 (player 1), bottom = P1 (player 0). Colors intentionally swapped. */
static const mp_panel_spec_t panels_2p[] = {
    {0,   0, 360, 178, 0, 1, 0},
    {0, 182, 360, 178, 0, 0, 1},
};

/* 3p: three equal 120-degree pie slices — top-left = P2, top-right = P3,
   bottom = P1. Bisectors at 210/330/90 degrees. */
static const mp_panel_spec_t panels_3p[] = {
    {0, 0, 360, 360, 0, 1, 1, 150, 270},
    {0, 0, 360, 360, 0, 2, 2, 270,  30},
    {0, 0, 360, 360, 0, 0, 0,  30, 150},
};

/* 4p: quadrants in order P1, P2, P3, P4 */
static const mp_panel_spec_t panels_4p[] = {
    {  0, 180, 180, 180,  10, 0, 0},
    {  0,   0, 180, 180,  10, 1, 1},
    {180,   0, 180, 180, -10, 2, 2},
    {180, 180, 180, 180, -10, 3, 3},
};

static const mp_layout_spec_t layout_2p = {
    .panel_count = 2,
    .panels = panels_2p,
    .angle_fn = get_2p_orientation_angle,
    .switch_font_by_orientation = false,
};

static const mp_layout_spec_t layout_3p = {
    .panel_count = 3,
    .panels = panels_3p,
    .angle_fn = get_3p_orientation_angle,
    .switch_font_by_orientation = true,
};

static const mp_layout_spec_t layout_4p = {
    .panel_count = 4,
    .panels = panels_4p,
    .angle_fn = get_4p_orientation_angle,
    .switch_font_by_orientation = true,
};

static int16_t get_wedge_orientation_angle(int mode, int panel_index)
{
    switch (mode) {
        case ORIENTATION_MODE_CENTRIC:
            return (int16_t)(((wedge_geom[panel_index].bis_deg + 270) % 360) * 10);
        case ORIENTATION_MODE_TABLETOP:
            return (wedge_geom[panel_index].bis_deg > 180) ? 1800 : 0;
        default:
            return 0;
    }
}

/* 5p: five equal 72-degree slices */
static const mp_panel_spec_t panels_5p[] = {
    {0, 0, 360, 360, 0, 0, 0,  54, 126},
    {0, 0, 360, 360, 0, 1, 1, 126, 198},
    {0, 0, 360, 360, 0, 2, 2, 198, 270},
    {0, 0, 360, 360, 0, 3, 3, 270, 342},
    {0, 0, 360, 360, 0, 4, 4, 342,  54},
};

/* 6p: six equal 60-degree slices */
static const mp_panel_spec_t panels_6p[] = {
    {0, 0, 360, 360, 0, 0, 0,  60, 120},
    {0, 0, 360, 360, 0, 1, 1, 120, 180},
    {0, 0, 360, 360, 0, 2, 2, 180, 240},
    {0, 0, 360, 360, 0, 3, 3, 240, 300},
    {0, 0, 360, 360, 0, 4, 4, 300, 360},
    {0, 0, 360, 360, 0, 5, 5,   0,  60},
};

static const mp_layout_spec_t layout_5p = {
    .panel_count = 5,
    .panels = panels_5p,
    .angle_fn = get_wedge_orientation_angle,
    .switch_font_by_orientation = true,
};

static const mp_layout_spec_t layout_6p = {
    .panel_count = 6,
    .panels = panels_6p,
    .angle_fn = get_wedge_orientation_angle,
    .switch_font_by_orientation = true,
};

static const mp_layout_spec_t *get_layout(int track)
{
    if (track == 2) return &layout_2p;
    if (track == 3) return &layout_3p;
    if (track == 4) return &layout_4p;
    if (track == 5) return &layout_5p;
    return &layout_6p;
}

/* Snap a player's seat angle to upright-or-flipped (display-rotation step
   0 or 2) so menus can face them via the hardware rotation. Exact for
   tabletop (only 0/180 there); centric's diagonal seats flip like tabletop
   — top-half seats 180, bottom-half upright — since sideways (90/270)
   menus read as weird rather than helpful. Always 0 in ESP-NOW seated mode
   (personal knob facing local player), absolute mode, or single-player. */
int mp_player_seat_rotation(int player)
{
    int track = nvs_get_players_to_track();
    int mode = nvs_get_orientation();
    const mp_layout_spec_t *layout;
    int i;

    if (track < 2 || mp_is_espnow_seated(track) || mode == ORIENTATION_MODE_ABSOLUTE) return 0;
    layout = get_layout(track);
    for (i = 0; i < layout->panel_count; i++) {
        if (mp_panel_player(&layout->panels[i], layout->panel_count) == player) {
            int16_t angle = layout->angle_fn(mode, i); /* 0.1-degree units */
            return ((angle + 900) / 1800 * 2) & 3;
        }
    }
    return 0;
}

/* ---------- per-panel refresh ---------- */
static void refresh_counter_rows(const mp_panel_spec_t *spec, int16_t wedge_bis,
                                 lv_obj_t *panel, lv_obj_t **rows, lv_obj_t **value_labels,
                                 int player_index, lv_color_t text_color,
                                 int16_t panel_angle, int16_t row_angle)
{
    int type;
    int visible_count = 0;
    int visible_types[COUNTER_TYPE_COUNT];
    char buf[8];
    const lv_coord_t step = 30;
    lv_coord_t anchor_x = 0;
    lv_coord_t anchor_y = 0;

    (void)panel_angle;
    if (!spec_is_wedge(spec)) {
        get_counter_equator_anchor(panel, &anchor_x, &anchor_y);
    }

    for (type = 0; type < COUNTER_TYPE_COUNT; type++) {
        if (rows[type] == NULL || value_labels[type] == NULL) continue;

        /* Poison and Storm have dedicated icon + count pills directly below the player's name */
        if (type == COUNTER_TYPE_POISON ||
            type == COUNTER_TYPE_STORM ||
            !counter_type_is_enabled((counter_type_t)type) ||
            get_counter_value(player_index, (counter_type_t)type) <= 0) {
            mp_set_visible(rows[type], false);
            continue;
        }

        visible_types[visible_count] = type;
        visible_count++;
    }

    for (type = 0; type < visible_count; type++) {
        int value;
        int counter_type = visible_types[type];
        lv_coord_t x_offset = (lv_coord_t)((type * step) - ((visible_count - 1) * step / 2));
        lv_coord_t local_x;
        lv_coord_t local_y;

        if (spec_is_wedge(spec)) {
            /* Badges on an arc near the rim, centered on the wedge
               bisector: constant clearance from both the rim and the
               life/name labels regardless of badge count. */
            const int radius = 152;
            const int step_deg = 12;
            int a = (wedge_bis + ((visible_count - 1) * step_deg / 2)
                     - (type * step_deg) + 360) % 360;
            local_x = wedge_polar(lv_trigo_cos((int16_t)a), radius);
            local_y = wedge_polar(lv_trigo_sin((int16_t)a), radius);
        } else {
            local_x = anchor_x + x_offset;
            local_y = anchor_y;
        }

        value = get_counter_value(player_index, (counter_type_t)counter_type);

        snprintf(buf, sizeof(buf), "%d", value);
        mp_set_text_if_changed(value_labels[counter_type], buf);
        mp_set_text_color_if_changed(value_labels[counter_type], text_color);
        {
            lv_obj_t *glyph = lv_obj_get_child(rows[counter_type], 0);
            if (glyph != NULL) {
                mp_set_text_color_if_changed(glyph, text_color);
            }
        }
        mp_set_visible(rows[counter_type], true);
        mp_align_if_changed(rows[counter_type], LV_ALIGN_CENTER, local_x, local_y);
        apply_object_rotation(rows[counter_type], row_angle, 0, 0);
    }
}

/* Rotate local offset (lx, ly) by angle in tenths of a degree (0/900/1800/2700) */
static void rot_offset(int16_t angle10, int lx, int ly, lv_coord_t *ox, lv_coord_t *oy)
{
    int deg = ((angle10 / 10) % 360 + 360) % 360;
    if (deg >= 45 && deg < 135) {
        *ox = (lv_coord_t)(-ly);
        *oy = (lv_coord_t)(lx);
    } else if (deg >= 135 && deg < 225) {
        *ox = (lv_coord_t)(-lx);
        *oy = (lv_coord_t)(-ly);
    } else if (deg >= 225 && deg < 315) {
        *ox = (lv_coord_t)(ly);
        *oy = (lv_coord_t)(-lx);
    } else {
        *ox = (lv_coord_t)(lx);
        *oy = (lv_coord_t)(ly);
    }
}

static void draw_rot_rect(lv_draw_ctx_t *ctx, lv_draw_rect_dsc_t *rd,
                          lv_coord_t cx, lv_coord_t cy, int16_t angle10,
                          int lx, int ly, int rw, int rh)
{
    lv_coord_t ox, oy;
    int deg = ((angle10 / 10) % 360 + 360) % 360;
    rot_offset(angle10, lx, ly, &ox, &oy);
    int hw = (deg == 90 || deg == 270) ? (rh / 2) : (rw / 2);
    int hh = (deg == 90 || deg == 270) ? (rw / 2) : (rh / 2);
    lv_area_t a = {
        (lv_coord_t)(cx + ox - hw), (lv_coord_t)(cy + oy - hh),
        (lv_coord_t)(cx + ox + hw), (lv_coord_t)(cy + oy + hh)
    };
    lv_draw_rect(ctx, rd, &a);
}

/* Cartoony skull covering a dead player's play area */
static void event_skull_overlay_paint(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (mp_state.layout == NULL || idx < 0 || idx >= mp_state.layout->panel_count) return;
    const mp_layout_spec_t *layout = mp_state.layout;
    const mp_panel_spec_t *spec = &layout->panels[idx];
    int p = mp_panel_player(spec, layout->panel_count);
    if (!player_eliminated[p]) return;

    lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
    int16_t ang = layout->angle_fn(mp_effective_orientation(layout->panel_count), idx);
    lv_coord_t cx = mp_state.center_x[idx];
    lv_coord_t cy = mp_state.center_y[idx];
    int sc = (layout->panel_count >= 5) ? 75 : (layout->panel_count == 2 ? 120 : 100);

    lv_draw_rect_dsc_t rd;
    lv_draw_rect_dsc_init(&rd);
    rd.radius = LV_RADIUS_CIRCLE;
    rd.bg_color = lv_color_hex(0x0E0E12);
    rd.bg_opa = LV_OPA_70;
    draw_rot_rect(ctx, &rd, cx, cy, ang, 0, 0, (92 * sc) / 100, (92 * sc) / 100);

    lv_draw_line_dsc_t ld;
    lv_draw_line_dsc_init(&ld);
    ld.color = lv_color_hex(0xD8D8E0);
    ld.width = (lv_coord_t)((7 * sc) / 100);
    ld.round_start = 1;
    ld.round_end = 1;
    {
        lv_coord_t ox1, oy1, ox2, oy2;
        int bx = (34 * sc) / 100, by = (26 * sc) / 100;
        rot_offset(ang, -bx, -by, &ox1, &oy1);
        rot_offset(ang,  bx,  by, &ox2, &oy2);
        lv_point_t p1 = {(lv_coord_t)(cx + ox1), (lv_coord_t)(cy + oy1)};
        lv_point_t p2 = {(lv_coord_t)(cx + ox2), (lv_coord_t)(cy + oy2)};
        lv_draw_line(ctx, &ld, &p1, &p2);
        rot_offset(ang,  bx, -by, &ox1, &oy1);
        rot_offset(ang, -bx,  by, &ox2, &oy2);
        p1.x = (lv_coord_t)(cx + ox1); p1.y = (lv_coord_t)(cy + oy1);
        p2.x = (lv_coord_t)(cx + ox2); p2.y = (lv_coord_t)(cy + oy2);
        lv_draw_line(ctx, &ld, &p1, &p2);
    }

    lv_draw_rect_dsc_init(&rd);
    rd.radius = (lv_coord_t)((10 * sc) / 100);
    rd.bg_color = lv_color_hex(0xF5F5F7);
    rd.bg_opa = LV_OPA_COVER;
    rd.border_color = lv_color_hex(0x1C1C22);
    rd.border_width = 2;
    draw_rot_rect(ctx, &rd, cx, cy, ang, 0, (19 * sc) / 100, (36 * sc) / 100, (24 * sc) / 100);

    rd.radius = LV_RADIUS_CIRCLE;
    draw_rot_rect(ctx, &rd, cx, cy, ang, 0, (-4 * sc) / 100, (60 * sc) / 100, (52 * sc) / 100);

    lv_draw_rect_dsc_init(&rd);
    rd.radius = LV_RADIUS_CIRCLE;
    rd.bg_color = lv_color_hex(0x141418);
    rd.bg_opa = LV_OPA_COVER;
    draw_rot_rect(ctx, &rd, cx, cy, ang, (-13 * sc) / 100, (-4 * sc) / 100, (16 * sc) / 100, (18 * sc) / 100);
    draw_rot_rect(ctx, &rd, cx, cy, ang, ( 13 * sc) / 100, (-4 * sc) / 100, (16 * sc) / 100, (18 * sc) / 100);

    rd.bg_color = lv_color_white();
    draw_rot_rect(ctx, &rd, cx, cy, ang, (-16 * sc) / 100, (-8 * sc) / 100, (5 * sc) / 100, (5 * sc) / 100);
    draw_rot_rect(ctx, &rd, cx, cy, ang, ( 10 * sc) / 100, (-8 * sc) / 100, (5 * sc) / 100, (5 * sc) / 100);

    rd.radius = 3;
    rd.bg_color = lv_color_hex(0x141418);
    draw_rot_rect(ctx, &rd, cx, cy, ang, 0, (9 * sc) / 100, (8 * sc) / 100, (10 * sc) / 100);

    rd.radius = 1;
    draw_rot_rect(ctx, &rd, cx, cy, ang, (-8 * sc) / 100, (24 * sc) / 100, (3 * sc) / 100, (11 * sc) / 100);
    draw_rot_rect(ctx, &rd, cx, cy, ang, ( 0 * sc) / 100, (24 * sc) / 100, (3 * sc) / 100, (11 * sc) / 100);
    draw_rot_rect(ctx, &rd, cx, cy, ang, ( 8 * sc) / 100, (24 * sc) / 100, (3 * sc) / 100, (11 * sc) / 100);
}

/* Mini golden hourglass icon painted on the left of each Blitz hourglass pill */
static void event_hg_icon_paint(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target(e);
    lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
    lv_area_t a;
    lv_obj_get_coords(obj, &a);
    lv_coord_t cx = (lv_coord_t)(a.x1 + 9);
    lv_coord_t cy = (lv_coord_t)((a.y1 + a.y2) / 2);

    lv_draw_rect_dsc_t rd;
    lv_draw_rect_dsc_init(&rd);
    rd.bg_color = lv_color_hex(0xFFD60A);
    rd.bg_opa = LV_OPA_COVER;
    rd.radius = 1;
    lv_area_t top = {(lv_coord_t)(cx - 4), (lv_coord_t)(cy - 5), (lv_coord_t)(cx + 4), (lv_coord_t)(cy - 4)};
    lv_area_t bot = {(lv_coord_t)(cx - 4), (lv_coord_t)(cy + 4), (lv_coord_t)(cx + 4), (lv_coord_t)(cy + 5)};
    lv_draw_rect(ctx, &rd, &top);
    lv_draw_rect(ctx, &rd, &bot);

    rd.bg_color = lv_color_hex(0xFF9F0A);
    lv_area_t b1 = {(lv_coord_t)(cx - 3), (lv_coord_t)(cy - 4), (lv_coord_t)(cx + 3), (lv_coord_t)(cy - 1)};
    lv_area_t b2 = {(lv_coord_t)(cx - 3), (lv_coord_t)(cy + 1), (lv_coord_t)(cx + 3), (lv_coord_t)(cy + 4)};
    lv_draw_rect(ctx, &rd, &b1);
    lv_draw_rect(ctx, &rd, &b2);

    lv_area_t mid = {(lv_coord_t)(cx - 1), (lv_coord_t)(cy - 1), (lv_coord_t)(cx + 1), (lv_coord_t)(cy + 1)};
    lv_draw_rect(ctx, &rd, &mid);
}

static lv_color_t refresh_mp_panel(lv_obj_t *panel, lv_obj_t *life_lbl, lv_obj_t *name_lbl, int i, int color_i)
{
    char buf[8];
    bool selected = is_player_selected(i);
    bool preview_here = life_preview_active && selected;
    lv_color_t bg_color;
    lv_color_t text_color;

    {
        int vib;
        if ((drag_attack_active && (i == drag_src_player || i == drag_target_player)) ||
            (monarch_drag_active && i == monarch_drag_target_player)) {
            vib = LIFE_VIB_VIV;
        } else if (selection_count() == 0) {
            vib = LIFE_VIB_MID;
        } else {
            vib = selected ? LIFE_VIB_VIV : LIFE_VIB_DIM;
        }
        bg_color = get_effective_player_color(i, color_i, vib);
        text_color = color_is_light(bg_color) ? lv_color_black() : lv_color_white();
    }

    if (player_eliminated[i]) {
        bg_color = lv_color_hex(0x404040);
        text_color = lv_color_hex(0x808080);
    }

    /* Only write the color when it actually changed: every style write
       invalidates the whole panel, which on full-screen wedge panels means
       a full-screen redraw. (bg_opa is set once at build time.) */
    mp_set_bg_color_if_changed(panel, bg_color);

    if (life_lbl != NULL) {
        if (preview_here) {
            snprintf(buf, sizeof(buf), "%+d", pending_life_delta);
            mp_set_text_if_changed(life_lbl, buf);
            lv_color_t preview_c = (pending_life_delta < 0)
                                 ? lv_color_hex(0xFF453A)
                                 : lv_color_hex(0x30D158);
            mp_set_text_color_if_changed(life_lbl, preview_c);
        } else {
            snprintf(buf, sizeof(buf), "%d", player_life[i]);
            mp_set_text_if_changed(life_lbl, buf);
            mp_set_text_color_if_changed(life_lbl, lv_color_white());
        }
    }

    if (name_lbl != NULL) {
        if (preview_here) {
            char total_buf[16];
            int new_total = player_life[i] + pending_life_delta;
            snprintf(total_buf, sizeof(total_buf), "= %d", new_total);
            mp_set_text_if_changed(name_lbl, total_buf);
        } else if (mp_state.layout != NULL &&
                   mp_is_espnow_seated(mp_state.layout->panel_count) &&
                   i == net_sync_get_local_seat()) {
            char you_buf[24];
            if (mp_state.layout->panel_count > 4) {
                snprintf(you_buf, sizeof(you_buf), "YOU");
            } else {
                snprintf(you_buf, sizeof(you_buf), "%s (YOU)", player_names[i]);
            }
            mp_set_text_if_changed(name_lbl, you_buf);
        } else {
            mp_set_text_if_changed(name_lbl, player_names[i]);
        }
        mp_set_text_color_if_changed(name_lbl, text_color);
    }

    return text_color;
}

/* ---------- unified refresh ---------- */
void refresh_multiplayer_ui(void)
{
    const mp_layout_spec_t *layout = mp_state.layout;
    int orientation_mode;
    int i;

    if (layout == NULL) return;
    {
        int track = layout->panel_count;
        const mp_layout_spec_t *want_layout = get_layout(track);
        int want_local = mp_is_espnow_seated(track) ? net_sync_get_local_seat() : -1;
        if (layout != want_layout || mp_state.built_local_seat != want_local) {
            rebuild_multiplayer_layout(track);
            return;
        }
    }
    orientation_mode = mp_effective_orientation(layout->panel_count);

    bool is_crowded = (layout->panel_count > 4);

    for (i = 0; i < layout->panel_count; i++) {
        const mp_panel_spec_t *spec = &layout->panels[i];
        int p = mp_panel_player(spec, layout->panel_count);
        lv_obj_t *panel = mp_state.panels[i];
        lv_obj_t *life_lbl = mp_state.life_labels[i];
        lv_obj_t *name_lbl = mp_state.name_labels[i];
        int16_t angle = layout->angle_fn(orientation_mode, i);
        int16_t counter_angle = get_counter_row_angle(orientation_mode, spec, panel, angle);
        lv_coord_t nx = (orientation_mode != ORIENTATION_MODE_CENTRIC) ? spec->nudge_x : 0;
        lv_coord_t bx = nx;
        lv_coord_t by = 0;
        lv_color_t text_color;

        if (spec_is_wedge(spec)) {
            /* Wedge panels are full-screen: anchor on wedge bisector tuned for zero clipping */
            int r_pct = mp_wedge_r_pct(layout->panel_count);
            bx = (lv_coord_t)((wedge_geom[i].label_dx * r_pct) / 100);
            by = (lv_coord_t)((wedge_geom[i].label_dy * r_pct) / 100);
        } else if (layout->panel_count == 4) {
            /* Pull 4P quadrants gently inward so multi-icon rows, Turn pill & Blitz
               hourglass stay 100% inside both the 180x180 panel seam and round bezel.
               When upright (angle==0, e.g. ESP-NOW), top quadrants need extra headroom below. */
            bx = (spec->x == 0) ? 24 : -24;
            by = (spec->y == 0) ? ((angle == 0) ? 12 : 24) : ((angle == 0) ? -22 : -24);
        } else if (layout->panel_count == 2) {
            bx = 0;
            by = (spec->y == 0) ? ((angle == 0) ? -12 : 4) : ((angle == 0) ? 12 : -4);
        }

        text_color = refresh_mp_panel(panel, life_lbl, name_lbl,
                                      p, (mp_is_espnow_seated(layout->panel_count) ? p : spec->color_index));

        /* Scryfall Commander Art-Crop Background Image (dirty-tracked to avoid costly full-screen redraws) */
        if (mp_state.art_imgs[i] != NULL) {
            if (player_art_img_ready[p] && !player_eliminated[p]) {
                uint16_t art_zoom = 256;
                if (spec_is_wedge(spec)) {
                    art_zoom = is_crowded ? 280 : (layout->panel_count == 4 ? 350 : 380);
                } else {
                    uint32_t zx = ((uint32_t)spec->w * 256U) / 180U + 16U;
                    uint32_t zy = ((uint32_t)spec->h * 256U) / 132U + 16U;
                    art_zoom = (uint16_t)((zx > zy) ? zx : zy);
                }
                bool dim_art = (selection_count() > 0 && !is_player_selected(p));
                lv_opa_t want_opa = dim_art ? LV_OPA_50 : LV_OPA_COVER;
                bool gen_changed = (!mp_state.art_visible[i] || mp_state.art_applied_gen[i] != player_art_gen[p]);
                bool geom_changed = (mp_state.art_applied_zoom[i] != art_zoom || mp_state.art_applied_angle[i] != angle);

                if (gen_changed) {
                    lv_img_set_src(mp_state.art_imgs[i], &player_art_img_dsc[p]);
                    mp_state.art_applied_gen[i] = player_art_gen[p];
                }
                if (gen_changed || geom_changed) {
                    if (spec_is_wedge(spec)) {
                        lv_obj_align(mp_state.art_imgs[i], LV_ALIGN_CENTER, bx, by);
                    } else {
                        lv_obj_align(mp_state.art_imgs[i], LV_ALIGN_CENTER, 0, 0);
                    }
                    lv_img_set_zoom(mp_state.art_imgs[i], art_zoom);
                    lv_img_set_angle(mp_state.art_imgs[i], angle);
                    mp_state.art_applied_zoom[i] = art_zoom;
                    mp_state.art_applied_angle[i] = angle;
                }
                if (!mp_state.art_visible[i]) {
                    lv_obj_clear_flag(mp_state.art_imgs[i], LV_OBJ_FLAG_HIDDEN);
                    mp_state.art_visible[i] = true;
                }
                if (mp_state.art_applied_opa[i] != want_opa) {
                    lv_obj_set_style_img_opa(mp_state.art_imgs[i], want_opa, 0);
                    mp_state.art_applied_opa[i] = want_opa;
                }
                if (gen_changed) {
                    lv_obj_invalidate(mp_state.art_imgs[i]);
                }

                /* Crisp white idle numbers over commander art; keep red/green during +/- preview */
                text_color = lv_color_white();
                if (life_lbl != NULL && !(life_preview_active && is_player_selected(p))) {
                    mp_set_text_color_if_changed(life_lbl, lv_color_white());
                }
                mp_set_text_color_if_changed(name_lbl, lv_color_white());
            } else if (mp_state.art_visible[i]) {
                lv_obj_add_flag(mp_state.art_imgs[i], LV_OBJ_FLAG_HIDDEN);
                mp_state.art_visible[i] = false;
            }
        }

        /* Proportional scaling: half-size 12px player names, tight non-clipping pills */
        {
            const lv_font_t *life_font;
            const lv_font_t *name_font = (layout->panel_count == 2)
                                             ? &lv_font_montserrat_14
                                             : &lv_font_montserrat_12;
            lv_coord_t life_pivot_y;
            lv_coord_t name_off_y;
            bool art_active = (mp_state.art_visible[i] && !player_eliminated[p]);
            bool preview_on = (life_preview_active && is_player_selected(p));
            bool hide_name = (art_active && !preview_on);

            lv_coord_t clk_shift = (chess_timer_mode != CHESS_TIMER_OFF) ? (is_crowded ? 6 : 8) : 0;
            if (is_crowded) {
                life_font = &lv_font_montserrat_bold_36;
                life_pivot_y = (hide_name ? 0 : 4) - clk_shift;
                name_off_y = 15 + clk_shift;
            } else if (layout->panel_count == 2) {
                life_font = &lv_font_montserrat_bold_56;
                life_pivot_y = (hide_name ? 2 : 8) - clk_shift;
                name_off_y = 22 + clk_shift;
            } else {
                life_font = &lv_font_montserrat_bold_44;
                life_pivot_y = (hide_name ? 1 : 6) - clk_shift;
                name_off_y = 18 + clk_shift;
            }

            if (life_lbl != NULL) {
                bool show_life = !player_eliminated[p];
                const char *ltxt = lv_label_get_text(life_lbl);
                static const lv_coord_t ol_dx[4] = { -1, 1, 0, 0 };
                static const lv_coord_t ol_dy[4] = { 0, 0, -1, 1 };
                for (int k = 0; k < 4; k++) {
                    lv_obj_t *ol = mp_state.life_outlines[i][k];
                    if (ol != NULL) {
                        mp_set_visible(ol, show_life);
                        if (show_life) {
                            mp_set_text_if_changed(ol, ltxt);
                            mp_set_text_font_if_changed(ol, life_font);
                            mp_align_if_changed(ol, LV_ALIGN_CENTER, bx + ol_dx[k], by - life_pivot_y + ol_dy[k]);
                            apply_object_rotation(ol, angle, 0, life_pivot_y);
                        }
                    }
                }
                mp_set_visible(life_lbl, show_life);
                if (show_life) {
                    mp_set_text_font_if_changed(life_lbl, life_font);
                    mp_align_if_changed(life_lbl, LV_ALIGN_CENTER, bx, by - life_pivot_y);
                }
            }
            if (name_lbl != NULL) {
                mp_set_visible(name_lbl, !hide_name);
                if (!hide_name) {
                    mp_set_text_font_if_changed(name_lbl, name_font);
                    mp_align_if_changed(name_lbl, LV_ALIGN_CENTER, bx, by + name_off_y);
                }
            }
            apply_label_rotation(life_lbl, name_lbl, angle, life_pivot_y, -name_off_y);
        }

        refresh_counter_rows(spec, wedge_geom[i].bis_deg, panel,
                             mp_state.counter_rows[i], mp_state.counter_values[i],
                             p, text_color, angle, counter_angle);

        /* Below-Name Bottom Area: Spaced Icons Row (Monarch Crown, Poison, Storm) + Turn Pill */
        {
            int poison_val = get_counter_value(p, COUNTER_TYPE_POISON);
            int storm_val = get_counter_value(p, COUNTER_TYPE_STORM);
            bool show_monarch = (monarch_player == p && !player_eliminated[p]);
            bool show_poison = (poison_val > 0 && !player_eliminated[p]);
            bool show_storm = (storm_val > 0 && !player_eliminated[p]);
            bool is_winner_here = (match_winner_player >= 0 && match_winner_player == p && !player_eliminated[p]);
            bool is_turn_here = (!is_winner_here && p == turn_active_player && !player_eliminated[p]);

            lv_obj_t *row_objs[3];
            lv_coord_t row_w[3];
            int row_cnt = 0;

            lv_coord_t clk_shift_icon = (chess_timer_mode != CHESS_TIMER_OFF) ? (is_crowded ? 6 : 8) : 0;
            lv_coord_t icon_y = (is_crowded ? 31 : (layout->panel_count == 2 ? 44 : 39)) + clk_shift_icon;
            lv_coord_t monarch_w = is_crowded ? 28 : (layout->panel_count == 2 ? 38 : (layout->panel_count == 3 ? 36 : 34));
            lv_coord_t monarch_h = is_crowded ? 21 : (layout->panel_count == 2 ? 28 : (layout->panel_count == 3 ? 25 : 24));
            lv_coord_t badge_w   = is_crowded ? 34 : (layout->panel_count == 2 ? 44 : (layout->panel_count == 3 ? 40 : 38));
            lv_coord_t badge_h   = is_crowded ? 16 : (layout->panel_count == 2 ? 21 : (layout->panel_count == 3 ? 20 : 19));

            /* 1. Draggable Monarch Gold Crown Token */
            if (mp_state.monarch_btns[i] != NULL) {
                if (show_monarch) {
                    mp_set_size_if_changed(mp_state.monarch_btns[i], monarch_w, monarch_h);
                    mp_set_radius_if_changed(mp_state.monarch_btns[i], monarch_h / 2);
                    mp_set_visible(mp_state.monarch_btns[i], true);
                    row_objs[row_cnt] = mp_state.monarch_btns[i];
                    row_w[row_cnt] = monarch_w;
                    row_cnt++;
                } else {
                    mp_set_visible(mp_state.monarch_btns[i], false);
                }
            }

            /* 2. Persistent Toxic-Green Poison Icon + Count (Hold to edit) */
            if (mp_state.poison_badges[i] != NULL && mp_state.poison_labels[i] != NULL) {
                if (show_poison) {
                    char pbuf[12];
                    snprintf(pbuf, sizeof(pbuf), "%d", poison_val);
                    mp_set_text_if_changed(mp_state.poison_labels[i], pbuf);
                    mp_set_text_color_if_changed(mp_state.poison_labels[i],
                        (poison_val >= 8) ? lv_color_hex(0xFF453A) : lv_color_white());

                    mp_set_size_if_changed(mp_state.poison_badges[i], badge_w, badge_h);
                    mp_set_radius_if_changed(mp_state.poison_badges[i], badge_h / 2);
                    mp_set_border_color_if_changed(mp_state.poison_badges[i],
                        (poison_val >= 8) ? lv_color_hex(0xFF453A) : lv_color_hex(0x30D158));
                    mp_set_visible(mp_state.poison_badges[i], true);
                    row_objs[row_cnt] = mp_state.poison_badges[i];
                    row_w[row_cnt] = badge_w;
                    row_cnt++;
                } else {
                    mp_set_visible(mp_state.poison_badges[i], false);
                }
            }

            /* 3. Persistent Storm Lightning Icon + Count (Hold to edit) */
            if (mp_state.storm_badges[i] != NULL && mp_state.storm_labels[i] != NULL) {
                if (show_storm) {
                    char sbuf[12];
                    snprintf(sbuf, sizeof(sbuf), "%d", storm_val);
                    mp_set_text_if_changed(mp_state.storm_labels[i], sbuf);
                    mp_set_size_if_changed(mp_state.storm_badges[i], badge_w, badge_h);
                    mp_set_radius_if_changed(mp_state.storm_badges[i], badge_h / 2);
                    mp_set_visible(mp_state.storm_badges[i], true);
                    row_objs[row_cnt] = mp_state.storm_badges[i];
                    row_w[row_cnt] = badge_w;
                    row_cnt++;
                } else {
                    mp_set_visible(mp_state.storm_badges[i], false);
                }
            }

            /* Distribute all active below-name icons evenly with clean spacing */
            if (row_cnt > 0) {
                lv_coord_t gap = is_crowded ? ((row_cnt >= 3) ? 4 : 6)
                                            : (layout->panel_count == 2 ? 10 : ((row_cnt >= 3) ? 6 : 9));
                lv_coord_t total_w = (lv_coord_t)((row_cnt - 1) * gap);
                lv_coord_t cur_x;
                int r;
                for (r = 0; r < row_cnt; r++) total_w += row_w[r];
                cur_x = (lv_coord_t)(-total_w / 2);
                for (r = 0; r < row_cnt; r++) {
                    lv_coord_t ox = (lv_coord_t)(cur_x + row_w[r] / 2);
                    mp_align_if_changed(row_objs[r], LV_ALIGN_CENTER, bx + ox, by + icon_y);
                    apply_object_rotation(row_objs[r], angle, -ox, -icon_y);
                    cur_x += row_w[r] + gap;
                }
            }

            /* Turn / Winner pill + Blitz Hourglass pill: share the safe below-name row
               (centered individually or side-by-side when both visible) so hourglasses
               never clip past panel seams or the 360px circular bezel in any 2P-6P layout. */
            {
                bool show_turn = (is_winner_here || is_turn_here) &&
                                 (mp_state.turn_btns[i] != NULL && mp_state.turn_labels[i] != NULL);
                bool show_hg   = (chess_timer_mode == CHESS_TIMER_20M && !player_eliminated[p]) &&
                                 (mp_state.hg_badges[i] != NULL && mp_state.hg_labels[i] != NULL);
                lv_coord_t pill_w = is_crowded ? 42 : (layout->panel_count == 2 ? 66 : 58);
                lv_coord_t pill_h = is_crowded ? 16 : (layout->panel_count == 2 ? 20 : 18);
                lv_coord_t hg_w   = is_crowded ? 34 : 38;
                lv_coord_t hg_h   = is_crowded ? 16 : 18;
                lv_coord_t bottom_y = (row_cnt > 0)
                                          ? ((is_crowded ? 49 : (layout->panel_count == 2 ? 64 : 58)) + clk_shift_icon)
                                          : icon_y;
                lv_coord_t turn_ox = 0;
                lv_coord_t hg_ox   = 0;
                if (show_turn && show_hg) {
                    lv_coord_t hgap = is_crowded ? 3 : 5;
                    lv_coord_t tw = (lv_coord_t)(pill_w + hgap + hg_w);
                    turn_ox = (lv_coord_t)(-tw / 2 + pill_w / 2);
                    hg_ox   = (lv_coord_t)( tw / 2 - hg_w / 2);
                }

                if (mp_state.turn_btns[i] != NULL && mp_state.turn_labels[i] != NULL) {
                    if (show_turn) {
                        mp_set_size_if_changed(mp_state.turn_btns[i], pill_w, pill_h);
                        mp_set_radius_if_changed(mp_state.turn_btns[i], pill_h / 2);
                        mp_set_text_font_if_changed(mp_state.turn_labels[i], &lv_font_montserrat_12);

                        if (is_winner_here) {
                            mp_set_text_if_changed(mp_state.turn_labels[i], is_crowded ? "WIN" : (LV_SYMBOL_OK " WIN"));
                            mp_set_bg_color_if_changed(mp_state.turn_btns[i], lv_color_hex(0xFFD60A));
                            mp_set_border_color_if_changed(mp_state.turn_btns[i], lv_color_white());
                            mp_set_text_color_if_changed(mp_state.turn_labels[i], lv_color_black());
                        } else {
                            char turn_buf[20];
                            snprintf(turn_buf, sizeof(turn_buf), is_crowded ? "T%d" : "Turn %d", game_turn_number);
                            mp_set_text_if_changed(mp_state.turn_labels[i], turn_buf);
                            mp_set_bg_color_if_changed(mp_state.turn_btns[i], lv_color_hex(0x1C1C1E));
                            mp_set_border_color_if_changed(mp_state.turn_btns[i], lv_color_white());
                            mp_set_text_color_if_changed(mp_state.turn_labels[i], lv_color_white());
                        }
                        mp_set_visible(mp_state.turn_btns[i], true);
                        mp_align_if_changed(mp_state.turn_btns[i], LV_ALIGN_CENTER, bx + turn_ox, by + bottom_y);
                        apply_object_rotation(mp_state.turn_btns[i], angle, -turn_ox, -bottom_y);
                    } else {
                        mp_set_visible(mp_state.turn_btns[i], false);
                    }
                }

                if (mp_state.hg_badges[i] != NULL && mp_state.hg_labels[i] != NULL) {
                    if (show_hg) {
                        char hbuf[8];
                        int hg = blitz_hourglasses[p];
                        snprintf(hbuf, sizeof(hbuf), "%d", hg);
                        mp_set_size_if_changed(mp_state.hg_badges[i], hg_w, hg_h);
                        mp_set_radius_if_changed(mp_state.hg_badges[i], hg_h / 2);
                        mp_set_text_if_changed(mp_state.hg_labels[i], hbuf);
                        mp_set_text_color_if_changed(mp_state.hg_labels[i],
                            (hg == 0) ? lv_color_hex(0xFF453A) : lv_color_hex(0xFFD60A));
                        mp_set_border_color_if_changed(mp_state.hg_badges[i],
                            (hg == 0) ? lv_color_hex(0xFF453A) : lv_color_hex(0xFFD60A));
                        mp_set_visible(mp_state.hg_badges[i], true);
                        mp_align_if_changed(mp_state.hg_badges[i], LV_ALIGN_CENTER, bx + hg_ox, by + bottom_y);
                        apply_object_rotation(mp_state.hg_badges[i], angle, -hg_ox, -bottom_y);
                    } else {
                        mp_set_visible(mp_state.hg_badges[i], false);
                    }
                }
            }
        }

        /* Compact, non-clipping Per-player Chess Clock pill */
        if (mp_state.chess_btns[i] != NULL && mp_state.chess_labels[i] != NULL) {
            if (chess_timer_mode == CHESS_TIMER_OFF || player_eliminated[p]) {
                mp_set_visible(mp_state.chess_btns[i], false);
            } else {
                char tbuf[20];
                int32_t total_sec = (chess_player_ms[p] + 999) / 1000;
                int mins = (int)(total_sec / 60);
                int secs = (int)(total_sec % 60);
                bool is_active = (p == chess_active_player);
                bool flagged = (chess_timer_mode != CHESS_TIMER_COUNTUP && chess_player_ms[p] == 0);
                lv_coord_t cw = is_crowded ? 66 : (layout->panel_count == 2 ? 96 : 82);
                lv_coord_t ch = is_crowded ? 24 : (layout->panel_count == 2 ? 30 : 28);
                lv_coord_t cy_off = is_crowded ? 33 : (layout->panel_count == 2 ? 51 : 41);

                mp_set_size_if_changed(mp_state.chess_btns[i], cw, ch);
                mp_set_radius_if_changed(mp_state.chess_btns[i], ch / 2);
                mp_set_border_width_if_changed(mp_state.chess_btns[i], 1);
                mp_set_border_color_if_changed(mp_state.chess_btns[i],
                    is_active ? lv_color_hex(0x30D158) : lv_color_hex(0x666666));
                mp_set_text_font_if_changed(mp_state.chess_labels[i],
                    is_crowded ? &lv_font_montserrat_14 : &lv_font_montserrat_16);

                if (is_active && !chess_timer_running && !is_crowded) {
                    snprintf(tbuf, sizeof(tbuf), LV_SYMBOL_PAUSE " %d:%02d", mins, secs);
                } else {
                    snprintf(tbuf, sizeof(tbuf), "%d:%02d", mins, secs);
                }
                mp_set_text_if_changed(mp_state.chess_labels[i], tbuf);

                if (is_active) {
                    if (flagged) {
                        mp_set_bg_color_if_changed(mp_state.chess_btns[i], lv_color_hex(0xD50000));
                        mp_set_text_color_if_changed(mp_state.chess_labels[i], lv_color_white());
                    } else if (!chess_timer_running) {
                        mp_set_bg_color_if_changed(mp_state.chess_btns[i], lv_color_hex(0xFFB300));
                        mp_set_text_color_if_changed(mp_state.chess_labels[i], lv_color_black());
                    } else {
                        mp_set_bg_color_if_changed(mp_state.chess_btns[i], lv_color_hex(0x141414));
                        mp_set_text_color_if_changed(mp_state.chess_labels[i], lv_color_hex(0x30D158));
                    }
                    mp_set_bg_opa_if_changed(mp_state.chess_btns[i], LV_OPA_COVER);
                } else {
                    mp_set_bg_color_if_changed(mp_state.chess_btns[i], lv_color_hex(0x141414));
                    mp_set_bg_opa_if_changed(mp_state.chess_btns[i], LV_OPA_70);
                    mp_set_text_color_if_changed(mp_state.chess_labels[i], lv_color_hex(0xDDDDDD));
                }

                mp_set_visible(mp_state.chess_btns[i], true);
                mp_align_if_changed(mp_state.chess_btns[i], LV_ALIGN_CENTER, bx, by - cy_off);
                apply_object_rotation(mp_state.chess_btns[i], angle, 0, cy_off);
            }
        }

        /* Cartoony skull covering eliminated player's play area (Z-order fixed at build time) */
        if (mp_state.skull_overlays[i] != NULL) {
            mp_set_visible(mp_state.skull_overlays[i], player_eliminated[p]);
        }

        /* Per-player Initiative badge pill (above life total; Monarch is now below player name) */
        if (mp_state.status_badges[i] != NULL && mp_state.status_labels[i] != NULL) {
            if (initiative_player == p && !player_eliminated[p]) {
                bool clk_on = (chess_timer_mode != CHESS_TIMER_OFF);
                lv_coord_t ix_off = (layout->panel_count == 2 && clk_on) ? -58 : 0;
                lv_coord_t iy_off = is_crowded ? (clk_on ? -48 : -33)
                                               : (layout->panel_count == 2 ? -50 : (clk_on ? -58 : -40));

                mp_set_size_if_changed(mp_state.status_badges[i], is_crowded ? 42 : 66, 17);
                mp_set_text_if_changed(mp_state.status_labels[i], is_crowded ? "INIT" : "INITIATIVE");
                mp_set_text_font_if_changed(mp_state.status_labels[i], &lv_font_montserrat_12);
                mp_set_bg_color_if_changed(mp_state.status_badges[i], lv_color_hex(0x00897B));
                mp_set_text_color_if_changed(mp_state.status_labels[i], lv_color_white());
                mp_set_visible(mp_state.status_badges[i], true);
                mp_align_if_changed(mp_state.status_badges[i], LV_ALIGN_CENTER, bx + ix_off, by + iy_off);
                apply_object_rotation(mp_state.status_badges[i], angle, -ix_off, -iy_off);
            } else {
                mp_set_visible(mp_state.status_badges[i], false);
            }
        }
    }

    /* Only invalidate the full-screen selection border overlay when selection/linger/elim state changes */
    if (selection_border_overlay != NULL) {
        static uint32_t last_sel_hash = 0xFFFFFFFFu;
        uint32_t sel_hash = player_selection_linger_active() ? (1u << 24) : 0u;
        for (int k = 0; k < layout->panel_count && k < MULTIPLAYER_COUNT; k++) {
            int pk = mp_panel_player(&layout->panels[k], layout->panel_count);
            if (is_player_selected(pk)) sel_hash |= (1u << k);
            if (player_eliminated[pk])  sel_hash |= (1u << (k + 8));
        }
        sel_hash |= ((uint32_t)layout->panel_count << 16);
        if (sel_hash != last_sel_hash) {
            last_sel_hash = sel_hash;
            lv_obj_invalidate(selection_border_overlay);
        }
    }

    /* Post-game Rematch! & Remake pills when a winner is declared */
    {
        bool show_win_actions = (match_winner_player >= 0 &&
                                 !drag_attack_active &&
                                 !ui_mp_combat_modal_active() &&
                                 !ui_mp_counter_modal_active());
        mp_set_visible(mp_rematch_pill, show_win_actions);
        mp_set_visible(mp_remake_pill, show_win_actions);
    }

    /* Bottom-docked Floating Quick-Undo Pill (never covers the center Settings hub!) */
    if (mp_undo_pill != NULL && mp_undo_pill_lbl != NULL) {
        if (quick_undo_available() && !drag_attack_active) {
            char ubuf[36];
            snprintf(ubuf, sizeof(ubuf), LV_SYMBOL_REFRESH " %s", quick_undo_label());
            mp_set_text_if_changed(mp_undo_pill_lbl, ubuf);
            mp_set_visible(mp_undo_pill, true);
        } else {
            mp_set_visible(mp_undo_pill, false);
        }
    }

    /* Tappable Sun/Moon Day/Night button on the neutral right equator */
    if (mp_day_night_btn != NULL) {
        static int last_dn_painted = DAY_NIGHT_NONE;
        bool show_dn = (day_night_state != DAY_NIGHT_NONE &&
                        match_winner_player < 0 &&
                        !drag_attack_active &&
                        !monarch_drag_active &&
                        !ui_mp_combat_modal_active() &&
                        !ui_mp_counter_modal_active());
        if (show_dn) {
            bool is_day = (day_night_state == DAY_NIGHT_DAY);
            bool was_hidden = lv_obj_has_flag(mp_day_night_btn, LV_OBJ_FLAG_HIDDEN);
            mp_set_bg_color_if_changed(mp_day_night_btn,
                lv_color_hex(is_day ? 0x3A2800 : 0x161B38));
            mp_set_border_color_if_changed(mp_day_night_btn,
                lv_color_hex(is_day ? 0xFFD60A : 0x64D2FF));
            mp_set_visible(mp_day_night_btn, true);
            if (!was_hidden && last_dn_painted != day_night_state) {
                lv_obj_invalidate(mp_day_night_btn);
            }
            last_dn_painted = day_night_state;
        } else {
            mp_set_visible(mp_day_night_btn, false);
        }
    }

    /* ESP-NOW Active-Turn Mako Energy Border Ring (forms around the 360x360
       screen perimeter on the knob of whoever's turn it currently is;
       Z-order is fixed once in rebuild_multiplayer_layout() so dialing life
       never triggers a 360x360 Z-order ping-pong flush!) */
    if (mp_mako_ring_overlay != NULL) {
        int local_seat = mp_is_espnow_seated(layout->panel_count) ? net_sync_get_local_seat() : -1;
        bool is_my_turn = (local_seat >= 0 &&
                           local_seat < layout->panel_count &&
                           turn_active_player == local_seat &&
                           !player_eliminated[local_seat] &&
                           match_winner_player < 0 &&
                           !player_selection_animation_active());
        bool show_ring = (is_my_turn &&
                          !ui_mp_combat_modal_active() &&
                          !ui_mp_counter_modal_active() &&
                          confetti_frames_left == 0);
        if (show_ring) {
            bool turn_just_arrived = (!mp_mako_ring_visible &&
                                      mp_mako_last_turn_player >= 0 &&
                                      mp_mako_last_turn_player != turn_active_player);
            mp_set_visible(mp_mako_ring_overlay, true);
            if (turn_just_arrived) {
                lv_anim_del(&mp_mako_sweep_deg, mp_mako_anim_cb);
                mp_mako_sweep_deg = 12;
                lv_anim_t a;
                lv_anim_init(&a);
                lv_anim_set_var(&a, &mp_mako_sweep_deg);
                lv_anim_set_exec_cb(&a, mp_mako_anim_cb);
                lv_anim_set_values(&a, 12, 360);
                lv_anim_set_time(&a, 550);
                lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
                lv_anim_start(&a);
            } else if (!mp_mako_ring_visible) {
                lv_anim_del(&mp_mako_sweep_deg, mp_mako_anim_cb);
                mp_mako_sweep_deg = 360;
                lv_obj_invalidate(mp_mako_ring_overlay);
            }
            mp_mako_ring_visible = true;
        } else {
            if (mp_mako_ring_visible) {
                lv_anim_del(&mp_mako_sweep_deg, mp_mako_anim_cb);
                mp_mako_ring_visible = false;
            }
            mp_set_visible(mp_mako_ring_overlay, false);
        }
        if (!player_selection_animation_active() && turn_active_player >= 0) {
            mp_mako_last_turn_player = turn_active_player;
        }
    }

    if (mp_hub_btn != NULL) {
        bool hide_hub = (drag_attack_active || monarch_drag_active ||
                         ui_mp_combat_modal_active() || ui_mp_counter_modal_active());
        mp_set_visible(mp_hub_btn, !hide_hub);
    }

    /* Update K718 13-LED ring (15% brightness, active player's turn only) */
    {
        bool low_clk = (chess_timer_mode != CHESS_TIMER_OFF &&
                        chess_timer_mode != CHESS_TIMER_COUNTUP &&
                        turn_active_player >= 0 && turn_active_player < MAX_DISPLAY_PLAYERS &&
                        chess_player_ms[turn_active_player] <= 30000);
        knobby_leds_update_match(turn_active_player,
                                 net_sync_get_local_seat(),
                                 layout->panel_count,
                                 player_selection_animation_active(),
                                 player_selection_linger_active(),
                                 low_clk,
                                 lv_scr_act() == screen_multiplayer);
    }
}

/* ---------- events ---------- */
static void event_multiplayer_select(lv_event_t *e)
{
    int player = (int)(intptr_t)lv_event_get_user_data(e);
    bool had_pending;
    bool was_selected;

    if (suppress_next_click) {
        suppress_next_click = false;
        return;
    }
    if (drag_attack_active) return;
    if (player < 0 || player >= MULTIPLAYER_COUNT) return;
    if (player_eliminated[player]) return;

    /* A tap during the first-player roulette stops the spin and leaves
       nothing selected (the spinning highlight is not a real selection). */
    if (player_selection_animation_active()) {
        stop_player_selection_animation();
        selection_clear();
        refresh_multiplayer_ui();
        return;
    }

    /* Capture state before committing: the commit clears the selection in
       multi-select mode, so we can't read it afterwards. */
    had_pending = life_preview_active;
    was_selected = is_player_selected(player);

    /* Apply any pending delta to the current set before the selection
       changes. */
    if (life_preview_active) {
        life_preview_commit_cb(NULL);
    }

    if (nvs_get_multi_select()) {
        if (had_pending) {
            /* A pending change was just applied (and the set cleared).
               Tapping a player that was part of the set ends the operation
               with nothing selected; tapping a different player starts a
               fresh selection with just that player. */
            if (!was_selected) {
                selection_set_single(player);
            }
        } else {
            /* No pending change: tap toggles this player in/out of the set. */
            selection_toggle(player);
        }
    } else {
        /* Single-select (default): tapping the only selected player deselects;
           tapping any other player switches the selection to it. */
        if (was_selected && selection_count() == 1) {
            selection_clear();
        } else {
            selection_set_single(player);
        }
    }
    select_kick_timer();
    refresh_multiplayer_ui();
}

static void event_multiplayer_open_menu(lv_event_t *e)
{
    int player = (int)(intptr_t)lv_event_get_user_data(e);

    if (drag_attack_active || drag_moved_far || suppress_next_click) return;
    if (player < 0 || player >= MULTIPLAYER_COUNT) return;

    if (player_selection_animation_active()) {
        stop_player_selection_animation();
        selection_clear();
    }

    /* Resolve any pending dialed delta before leaving the screen, so the
       auto-commit can't fire later against a context the user left. */
    if (life_preview_active) {
        life_preview_commit_cb(NULL);
    }

    /* A long-press is a deliberate gesture, so it always opens the
       pressed player's menu (e.g. to apply commander damage), even when
       one or more players are selected for life changes; the selection
       is left untouched. */
    if (player_eliminated[player]) {
        menu_player = player;
        load_screen_if_needed(screen_eliminated_player_menu);
        lv_indev_wait_release(lv_indev_get_act());
        return;
    }

    open_player_menu(player);
    lv_indev_wait_release(lv_indev_get_act());
}

/* Zero-lag life-only fast refresh during knob turns: updates ONLY the selected
   seat(s)' life/outline/preview labels without touching art, layout, or full-screen overlays. */
void ui_mp_refresh_life_fast(void)
{
    const mp_layout_spec_t *layout = mp_state.layout;
    if (layout == NULL) return;

    for (int i = 0; i < layout->panel_count; i++) {
        int p = mp_panel_player(&layout->panels[i], layout->panel_count);
        if (!is_player_selected(p) || player_eliminated[p]) continue;

        lv_obj_t *life_lbl = mp_state.life_labels[i];
        lv_obj_t *name_lbl = mp_state.name_labels[i];
        char buf[16];

        if (life_lbl != NULL) {
            if (life_preview_active) {
                snprintf(buf, sizeof(buf), "%+d", pending_life_delta);
                lv_label_set_text(life_lbl, buf);
                lv_color_t pc = (pending_life_delta < 0)
                              ? lv_color_hex(0xFF453A)
                              : lv_color_hex(0x30D158);
                lv_obj_set_style_text_color(life_lbl, pc, 0);
            } else {
                snprintf(buf, sizeof(buf), "%d", player_life[p]);
                lv_label_set_text(life_lbl, buf);
                lv_obj_set_style_text_color(life_lbl, lv_color_white(), 0);
            }
            for (int k = 0; k < 4; k++) {
                if (mp_state.life_outlines[i][k] != NULL) {
                    lv_label_set_text(mp_state.life_outlines[i][k], buf);
                }
            }
        }

        if (name_lbl != NULL) {
            if (life_preview_active) {
                snprintf(buf, sizeof(buf), "= %d", player_life[p] + pending_life_delta);
                lv_label_set_text(name_lbl, buf);
                lv_obj_clear_flag(name_lbl, LV_OBJ_FLAG_HIDDEN);
            } else {
                lv_label_set_text(name_lbl, player_names[p]);
                if (mp_state.art_visible[i]) {
                    lv_obj_add_flag(name_lbl, LV_OBJ_FLAG_HIDDEN);
                } else {
                    lv_obj_clear_flag(name_lbl, LV_OBJ_FLAG_HIDDEN);
                }
            }
        }
    }
}

void ui_mp_refresh_chess_clock_fast(void)
{
    if (screen_multiplayer == NULL || lv_scr_act() != screen_multiplayer || mp_state.layout == NULL) {
        return;
    }
    const mp_layout_spec_t *layout = mp_state.layout;
    for (int i = 0; i < layout->panel_count; i++) {
        int p = mp_panel_player(&layout->panels[i], layout->panel_count);
        if (p == chess_active_player && mp_state.chess_labels[i] != NULL) {
            char tbuf[20];
            int32_t total_sec = (chess_player_ms[p] + 999) / 1000;
            int mins = (int)(total_sec / 60);
            int secs = (int)(total_sec % 60);
            snprintf(tbuf, sizeof(tbuf), "%d:%02d", mins, secs);
            lv_label_set_text(mp_state.chess_labels[i], tbuf);
            return;
        }
    }
}

/* ---------- selection timeout ---------- */
static void select_timeout_cb(lv_timer_t *timer)
{
    (void)timer;
    /* Apply a still-pending dialed delta rather than silently dropping it.
       (Today the 3s preview always commits before the >=5s timeout, but
       nothing else enforces that ordering.) */
    if (life_preview_active) {
        life_preview_commit_cb(NULL);
    }
    selection_clear();
    if (select_timeout_timer != NULL)
        lv_timer_pause(select_timeout_timer);
    refresh_multiplayer_ui();
}

void select_kick_timer(void)
{
    int idx = nvs_get_deselect_timeout();
    int ms = deselect_ms[idx];

    if (select_timeout_timer == NULL) {
        select_timeout_timer = lv_timer_create(select_timeout_cb, 15000, NULL);
        lv_timer_pause(select_timeout_timer);
    }
    if (selection_count() > 0 && ms > 0) {
        lv_timer_set_period(select_timeout_timer, (uint32_t)ms);
        lv_timer_reset(select_timeout_timer);
        lv_timer_resume(select_timeout_timer);
    } else {
        lv_timer_pause(select_timeout_timer);
    }
}

/* ---------- pie-slice (wedge) panels ----------
   Full-screen panels clipped to an angular wedge with a draw-time angle
   mask (the arc widget's primitive), and hit-tested by angle so taps land
   on the right slice. This avoids rotating containers, whose transform
   layers would not fit in the LVGL heap. */
static lv_draw_mask_angle_param_t wedge_mask_params[MULTIPLAYER_COUNT];
static int16_t wedge_mask_ids[MULTIPLAYER_COUNT];

static bool wedge_contains_angle(const mp_panel_spec_t *spec, int angle)
{
    if (spec->wedge_start <= spec->wedge_end)
        return angle >= spec->wedge_start && angle < spec->wedge_end;
    /* range wraps past 0 degrees */
    return angle >= spec->wedge_start || angle < spec->wedge_end;
}

static void event_wedge_panel(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    const mp_panel_spec_t *spec;
    lv_event_code_t code = lv_event_get_code(e);

    if (mp_state.layout == NULL || idx < 0 || idx >= mp_state.layout->panel_count)
        return;
    spec = &mp_state.layout->panels[idx];

    if (code == LV_EVENT_COVER_CHECK) {
        /* The wedge mask means this panel does not fully cover its
           rectangle, so siblings underneath must still be drawn. */
        lv_cover_check_info_t *info = lv_event_get_param(e);
        info->res = LV_COVER_RES_MASKED;
    } else if (code == LV_EVENT_DRAW_MAIN_BEGIN) {
        lv_draw_mask_angle_init(&wedge_mask_params[idx], WEDGE_CX, WEDGE_CY,
                                spec->wedge_start, spec->wedge_end);
        wedge_mask_ids[idx] = lv_draw_mask_add(&wedge_mask_params[idx], NULL);
    } else if (code == LV_EVENT_DRAW_MAIN_END) {
        /* Remove before children draw so labels are not clipped */
        lv_draw_mask_remove_id(wedge_mask_ids[idx]);
    } else if (code == LV_EVENT_HIT_TEST) {
        lv_hit_test_info_t *info = lv_event_get_param(e);
        int dx = info->point->x - WEDGE_CX;
        int dy = info->point->y - WEDGE_CY;
        if (dx == 0 && dy == 0) dx = 1; /* lv_atan2 needs a non-zero vector */
        /* lv_atan2(y, x) matches the mask/arc angle convention
           (0 = 3 o'clock, clockwise) — same call order as lv_arc */
        info->res = wedge_contains_angle(spec, lv_atan2(dy, dx));
    }
}

static lv_draw_mask_angle_param_t wedge_art_mask_params[MULTIPLAYER_COUNT];
static int16_t wedge_art_mask_ids[MULTIPLAYER_COUNT];

static void event_wedge_art_mask(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    const mp_panel_spec_t *spec;
    lv_event_code_t code = lv_event_get_code(e);

    if (mp_state.layout == NULL || idx < 0 || idx >= mp_state.layout->panel_count)
        return;
    spec = &mp_state.layout->panels[idx];
    if (!spec_is_wedge(spec)) return;

    if (code == LV_EVENT_DRAW_MAIN_BEGIN) {
        lv_draw_mask_angle_init(&wedge_art_mask_params[idx], WEDGE_CX, WEDGE_CY,
                                spec->wedge_start, spec->wedge_end);
        wedge_art_mask_ids[idx] = lv_draw_mask_add(&wedge_art_mask_params[idx], NULL);
    } else if (code == LV_EVENT_DRAW_MAIN_END) {
        lv_draw_mask_remove_id(wedge_art_mask_ids[idx]);
    }
}

static void event_wedge_separators(lv_event_t *e)
{
    static const lv_point_t sep_center = {WEDGE_CX, WEDGE_CY};
    lv_draw_ctx_t *draw_ctx = lv_event_get_draw_ctx(e);
    lv_draw_line_dsc_t dsc;
    int s;

    lv_draw_line_dsc_init(&dsc);
    dsc.color = lv_color_black();
    dsc.width = 2;
    for (s = 0; s < wedge_sep_count; s++) {
        lv_draw_line(draw_ctx, &dsc, &sep_center, &wedge_sep_ends[s]);
    }
}

static void draw_gold_bezel_arc(lv_draw_ctx_t *draw_ctx, lv_draw_line_dsc_t *dsc,
                                int start_deg, int end_deg, int radius)
{
    int span = end_deg - start_deg;
    int step = 5;
    int a;
    lv_point_t p0, p1;

    if (span <= 0) span += 360;
    p0.x = (lv_coord_t)(WEDGE_CX + wedge_polar(lv_trigo_cos((int16_t)(start_deg % 360)), radius));
    p0.y = (lv_coord_t)(WEDGE_CY + wedge_polar(lv_trigo_sin((int16_t)(start_deg % 360)), radius));

    for (a = step; a <= span; a += step) {
        int cur = (start_deg + a) % 360;
        p1.x = (lv_coord_t)(WEDGE_CX + wedge_polar(lv_trigo_cos((int16_t)cur), radius));
        p1.y = (lv_coord_t)(WEDGE_CY + wedge_polar(lv_trigo_sin((int16_t)cur), radius));
        lv_draw_line(draw_ctx, dsc, &p0, &p1);
        p0 = p1;
    }
    if ((span % step) != 0) {
        int cur = (start_deg + span) % 360;
        p1.x = (lv_coord_t)(WEDGE_CX + wedge_polar(lv_trigo_cos((int16_t)cur), radius));
        p1.y = (lv_coord_t)(WEDGE_CY + wedge_polar(lv_trigo_sin((int16_t)cur), radius));
        lv_draw_line(draw_ctx, dsc, &p0, &p1);
    }
}

/* Draws a crisp 5px gold (#FFD60A) border around every selected player area,
   supporting both single-select and multi-select across 2P..6P layouts. */
static void event_selection_borders_draw(lv_event_t *e)
{
    lv_draw_ctx_t *draw_ctx = lv_event_get_draw_ctx(e);
    const mp_layout_spec_t *layout = mp_state.layout;
    lv_draw_line_dsc_t dsc;
    int i;

    if (layout == NULL || selection_count() == 0) return;

    lv_draw_line_dsc_init(&dsc);
    if (player_selection_linger_active()) {
        dsc.color = lv_color_white();
        dsc.width = 6;
    } else {
        dsc.color = lv_color_hex(FF6_CYAN);
        dsc.width = 5;
    }
    dsc.round_start = 1;
    dsc.round_end = 1;

    for (i = 0; i < layout->panel_count; i++) {
        const mp_panel_spec_t *spec = &layout->panels[i];
        int p = mp_panel_player(spec, layout->panel_count);

        if (!is_player_selected(p) || player_eliminated[p]) continue;

        if (spec_is_wedge(spec)) {
            lv_point_t center = {WEDGE_CX, WEDGE_CY};
            lv_point_t r1 = {
                (lv_coord_t)(WEDGE_CX + wedge_polar(lv_trigo_cos(spec->wedge_start), 177)),
                (lv_coord_t)(WEDGE_CY + wedge_polar(lv_trigo_sin(spec->wedge_start), 177))
            };
            lv_point_t r2 = {
                (lv_coord_t)(WEDGE_CX + wedge_polar(lv_trigo_cos(spec->wedge_end), 177)),
                (lv_coord_t)(WEDGE_CY + wedge_polar(lv_trigo_sin(spec->wedge_end), 177))
            };
            lv_draw_line(draw_ctx, &dsc, &center, &r1);
            lv_draw_line(draw_ctx, &dsc, &center, &r2);
            draw_gold_bezel_arc(draw_ctx, &dsc, spec->wedge_start, spec->wedge_end, 177);
        } else if (layout->panel_count == 2) {
            if (spec->y == 0) {
                /* Top half (P2) */
                lv_point_t a = {3, 176}, b = {357, 176};
                lv_draw_line(draw_ctx, &dsc, &a, &b);
                draw_gold_bezel_arc(draw_ctx, &dsc, 180, 360, 177);
            } else {
                /* Bottom half (P1) */
                lv_point_t a = {3, 184}, b = {357, 184};
                lv_draw_line(draw_ctx, &dsc, &a, &b);
                draw_gold_bezel_arc(draw_ctx, &dsc, 0, 180, 177);
            }
        } else {
            /* 4P quadrants */
            if (spec->x == 0 && spec->y >= 180) {
                /* BL (P1): arc 90..180 */
                lv_point_t a = {3, 182}, b = {178, 182}, c = {178, 357};
                lv_draw_line(draw_ctx, &dsc, &a, &b);
                lv_draw_line(draw_ctx, &dsc, &b, &c);
                draw_gold_bezel_arc(draw_ctx, &dsc, 90, 180, 177);
            } else if (spec->x == 0 && spec->y == 0) {
                /* TL (P2): arc 180..270 */
                lv_point_t a = {3, 178}, b = {178, 178}, c = {178, 3};
                lv_draw_line(draw_ctx, &dsc, &a, &b);
                lv_draw_line(draw_ctx, &dsc, &b, &c);
                draw_gold_bezel_arc(draw_ctx, &dsc, 180, 270, 177);
            } else if (spec->x >= 180 && spec->y == 0) {
                /* TR (P3): arc 270..360 */
                lv_point_t a = {182, 3}, b = {182, 178}, c = {357, 178};
                lv_draw_line(draw_ctx, &dsc, &a, &b);
                lv_draw_line(draw_ctx, &dsc, &b, &c);
                draw_gold_bezel_arc(draw_ctx, &dsc, 270, 360, 177);
            } else {
                /* BR (P4): arc 0..90 */
                lv_point_t a = {182, 357}, b = {182, 182}, c = {357, 182};
                lv_draw_line(draw_ctx, &dsc, &a, &b);
                lv_draw_line(draw_ctx, &dsc, &b, &c);
                draw_gold_bezel_arc(draw_ctx, &dsc, 0, 90, 177);
            }
        }
    }
}


/* ---------- Center Hub, Chess Clock & Quick-Undo callbacks ---------- */
extern void open_quad_menu(void);
extern void reset_all_values(void);

static bool suppress_hub_click = false;

static void event_mp_center_hub_tap(lv_event_t *e)
{
    (void)e;
    if (suppress_hub_click) {
        suppress_hub_click = false;
        return;
    }
    if (drag_attack_active) return;
    if (player_selection_animation_active()) {
        stop_player_selection_animation();
        selection_clear();
    }
    if (life_preview_active) {
        life_preview_commit_cb(NULL);
    }
    advance_game_turn();
}

static void event_mp_center_hub_hold(lv_event_t *e)
{
    (void)e;
    if (drag_attack_active) return;
    suppress_hub_click = true;
    if (player_selection_animation_active()) {
        stop_player_selection_animation();
        selection_clear();
    }
    if (life_preview_active) {
        life_preview_commit_cb(NULL);
    }
    lv_indev_wait_release(lv_indev_get_act());
    open_quad_menu();
}

static void event_mp_quick_undo(lv_event_t *e)
{
    (void)e;
    perform_quick_undo();
}

static void event_mp_rematch(lv_event_t *e)
{
    (void)e;
    reset_all_values();
}

static void event_mp_remake(lv_event_t *e)
{
    (void)e;
    ui_mp_stop_win_celebration();
    timers_stop_for_win();
    match_setup_pending = true;
    open_match_setup_screen();
}

static bool suppress_mp_turn_click = false;

static void event_turn_pill_tap(lv_event_t *e)
{
    (void)e;
    if (suppress_mp_turn_click) {
        suppress_mp_turn_click = false;
        return;
    }
    if (player_selection_animation_active()) {
        stop_player_selection_animation();
        selection_clear();
    }
    advance_game_turn();
}

static void event_turn_pill_hold(lv_event_t *e)
{
    (void)e;
    suppress_mp_turn_click = true;
    if (player_selection_animation_active()) {
        stop_player_selection_animation();
        selection_clear();
    }
    rewind_game_turn();
    lv_indev_wait_release(lv_indev_get_act());
}

static void event_chess_clock_tap(lv_event_t *e)
{
    int player = (int)(intptr_t)lv_event_get_user_data(e);
    if (player < 0 || player >= MULTIPLAYER_COUNT) return;
    /* Tapping a chess clock pill only switches/takes chess clock priority (turn passes via Center Hub). */
    chess_set_active_player(player);
}

static void event_chess_clock_hold(lv_event_t *e)
{
    (void)e;
    chess_toggle_pause();
    lv_indev_wait_release(lv_indev_get_act());
}


/* ---------- Quick Combat Popup Menu (Drag-to-Attack) ---------- */
static void refresh_quick_combat_ui(void)
{
    if (combat_title_lbl != NULL && combat_attacker >= 0 && combat_defender >= 0) {
        char tbuf[48];
        snprintf(tbuf, sizeof(tbuf), "%s " LV_SYMBOL_RIGHT " %s",
                 player_names[combat_attacker], player_names[combat_defender]);
        lv_label_set_text(combat_title_lbl, tbuf);
    }
    if (combat_dmg_lbl != NULL) {
        char dbuf[16];
        snprintf(dbuf, sizeof(dbuf), "%d", combat_damage_val);
        lv_label_set_text(combat_dmg_lbl, dbuf);
    }
    if (combat_cmdr_btn != NULL) {
        lv_obj_set_style_bg_color(combat_cmdr_btn,
            combat_is_cmdr ? lv_color_hex(0xA84300) : lv_color_hex(0x1E1E28), 0);
        lv_obj_set_style_border_color(combat_cmdr_btn,
            combat_is_cmdr ? lv_color_hex(0xFFB300) : lv_color_hex(0x38383A), 0);
    }
    if (combat_link_btn != NULL) {
        lv_obj_set_style_bg_color(combat_link_btn,
            combat_has_lifelink ? lv_color_hex(0x133B2E) : lv_color_hex(0x1E1E28), 0);
        lv_obj_set_style_border_color(combat_link_btn,
            combat_has_lifelink ? lv_color_hex(0x30D158) : lv_color_hex(0x38383A), 0);
    }
}

static void event_combat_delta(lv_event_t *e)
{
    int d = (int)(intptr_t)lv_event_get_user_data(e);
    combat_damage_val += d;
    if (combat_damage_val < 1) combat_damage_val = 1;
    if (combat_damage_val > 999) combat_damage_val = 999;
    refresh_quick_combat_ui();
}

static void event_combat_toggle_cmdr(lv_event_t *e)
{
    (void)e;
    combat_is_cmdr = !combat_is_cmdr;
    refresh_quick_combat_ui();
}

static void event_combat_toggle_lifelink(lv_event_t *e)
{
    (void)e;
    combat_has_lifelink = !combat_has_lifelink;
    refresh_quick_combat_ui();
}

static void event_combat_cancel(lv_event_t *e)
{
    (void)e;
    ui_mp_combat_close();
}

static void event_combat_apply(lv_event_t *e)
{
    (void)e;
    if (combat_modal != NULL) {
        lv_obj_add_flag(combat_modal, LV_OBJ_FLAG_HIDDEN);
    }
    apply_combat_damage(combat_attacker, combat_defender,
                        combat_damage_val, combat_is_cmdr, combat_has_lifelink);
}

static void open_quick_combat_menu(int attacker, int defender)
{
    if (combat_modal == NULL) return;
    combat_attacker = attacker;
    combat_defender = defender;
    combat_damage_val = 1;
    combat_is_cmdr = false;
    combat_has_lifelink = false;
    refresh_quick_combat_ui();
    {
        int16_t ang = 0;
        if (mp_state.layout != NULL && mp_state.layout->angle_fn != NULL &&
            !mp_is_espnow_seated(mp_state.layout->panel_count)) {
            int orient = nvs_get_orientation();
            for (int k = 0; k < mp_state.layout->panel_count; k++) {
                if (mp_panel_player(&mp_state.layout->panels[k], mp_state.layout->panel_count) == attacker) {
                    ang = mp_state.layout->angle_fn(orient, k);
                    break;
                }
            }
        }
        apply_object_rotation(combat_modal, ang, 0, 0);
    }
    if (mp_hub_btn != NULL) lv_obj_add_flag(mp_hub_btn, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(combat_modal, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(combat_modal);
}

bool ui_mp_combat_modal_active(void)
{
    return combat_modal != NULL && !lv_obj_has_flag(combat_modal, LV_OBJ_FLAG_HIDDEN);
}

void ui_mp_combat_knob_delta(int delta)
{
    if (!ui_mp_combat_modal_active()) return;
    combat_damage_val += delta;
    if (combat_damage_val < 1) combat_damage_val = 1;
    if (combat_damage_val > 999) combat_damage_val = 999;
    refresh_quick_combat_ui();
}

void ui_mp_combat_close(void)
{
    if (combat_modal != NULL) {
        lv_obj_add_flag(combat_modal, LV_OBJ_FLAG_HIDDEN);
    }
    refresh_multiplayer_ui();
}

/* ---------- Quick Counter Edit Popup (Hold Poison / Storm below name) ---------- */
static void refresh_quick_counter_modal_ui(void)
{
    bool is_storm = (counter_modal_type == COUNTER_TYPE_STORM);
    uint32_t accent = is_storm ? 0xBF5AF2 : 0x30D158;

    if (counter_modal != NULL) {
        lv_obj_set_style_border_color(counter_modal, lv_color_hex(accent), 0);
    }
    if (counter_modal_title_lbl != NULL &&
        counter_modal_player >= 0 && counter_modal_player < MAX_DISPLAY_PLAYERS) {
        char tbuf[48];
        if (is_storm) {
            snprintf(tbuf, sizeof(tbuf), LV_SYMBOL_CHARGE " %s  Storm", player_names[counter_modal_player]);
        } else {
            snprintf(tbuf, sizeof(tbuf), "%s  Poison", player_names[counter_modal_player]);
        }
        lv_label_set_text(counter_modal_title_lbl, tbuf);
    }
    if (counter_modal_val_lbl != NULL) {
        char vbuf[16];
        snprintf(vbuf, sizeof(vbuf), "%d", counter_modal_val);
        lv_label_set_text(counter_modal_val_lbl, vbuf);
        if (!is_storm && counter_modal_val >= 8) {
            lv_obj_set_style_text_color(counter_modal_val_lbl, lv_color_hex(0xFF453A), 0);
        } else {
            lv_obj_set_style_text_color(counter_modal_val_lbl, lv_color_hex(accent), 0);
        }
    }
    if (counter_modal_apply_btn != NULL) {
        lv_obj_set_style_bg_color(counter_modal_apply_btn, lv_color_hex(accent), 0);
    }
}

static void open_quick_counter_modal(int player, counter_type_t type)
{
    if (counter_modal == NULL) return;
    if (player < 0 || player >= MAX_DISPLAY_PLAYERS || player_eliminated[player]) return;
    if (life_preview_active) {
        life_preview_commit_cb(NULL);
    }
    counter_modal_player = player;
    counter_modal_type = type;
    counter_modal_val = get_counter_value(player, type);
    refresh_quick_counter_modal_ui();
    lv_obj_clear_flag(counter_modal, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(counter_modal);
    refresh_multiplayer_ui();
}

static void event_poison_badge_hold(lv_event_t *e)
{
    int player = (int)(intptr_t)lv_event_get_user_data(e);
    open_quick_counter_modal(player, COUNTER_TYPE_POISON);
    lv_indev_wait_release(lv_indev_get_act());
}

static void event_storm_badge_hold(lv_event_t *e)
{
    int player = (int)(intptr_t)lv_event_get_user_data(e);
    open_quick_counter_modal(player, COUNTER_TYPE_STORM);
    lv_indev_wait_release(lv_indev_get_act());
}

static void event_counter_modal_delta(lv_event_t *e)
{
    int d = (int)(intptr_t)lv_event_get_user_data(e);
    counter_modal_val = clamp_counter(counter_modal_val + d);
    refresh_quick_counter_modal_ui();
}

static void event_counter_modal_cancel(lv_event_t *e)
{
    (void)e;
    ui_mp_counter_modal_close();
}

static void event_counter_modal_apply(lv_event_t *e)
{
    int p = counter_modal_player;
    counter_type_t t = counter_modal_type;
    int v = counter_modal_val;
    (void)e;
    counter_modal_player = -1;
    if (counter_modal != NULL) {
        lv_obj_add_flag(counter_modal, LV_OBJ_FLAG_HIDDEN);
    }
    set_player_counter_direct(p, t, v);
}

bool ui_mp_counter_modal_active(void)
{
    return counter_modal != NULL && !lv_obj_has_flag(counter_modal, LV_OBJ_FLAG_HIDDEN);
}

void ui_mp_counter_modal_knob_delta(int delta)
{
    if (!ui_mp_counter_modal_active()) return;
    counter_modal_val = clamp_counter(counter_modal_val + delta);
    refresh_quick_counter_modal_ui();
}

void ui_mp_counter_modal_close(void)
{
    counter_modal_player = -1;
    if (counter_modal != NULL) {
        lv_obj_add_flag(counter_modal, LV_OBJ_FLAG_HIDDEN);
    }
    refresh_multiplayer_ui();
}

/* ---------- Drag-to-Attack gesture & overlay ---------- */
static bool mp_panel_at_point(lv_point_t pt, int *panel_out, int *player_out)
{
    const mp_layout_spec_t *layout = mp_state.layout;
    int i;

    if (layout == NULL) return false;

    for (i = 0; i < layout->panel_count; i++) {
        const mp_panel_spec_t *spec = &layout->panels[i];
        if (spec_is_wedge(spec)) {
            int dx = pt.x - WEDGE_CX;
            int dy = pt.y - WEDGE_CY;
            if ((dx * dx + dy * dy) <= (180 * 180)) {
                if (dx == 0 && dy == 0) dx = 1;
                if (wedge_contains_angle(spec, lv_atan2(dy, dx))) {
                    if (panel_out) *panel_out = i;
                    if (player_out) *player_out = mp_panel_player(spec, layout->panel_count);
                    return true;
                }
            }
        } else {
            if (pt.x >= spec->x && pt.x < (spec->x + spec->w) &&
                pt.y >= spec->y && pt.y < (spec->y + spec->h)) {
                if (panel_out) *panel_out = i;
                if (player_out) *player_out = mp_panel_player(spec, layout->panel_count);
                return true;
            }
        }
    }
    return false;
}

static void event_drag_overlay_draw(lv_event_t *e)
{
    lv_draw_ctx_t *draw_ctx = lv_event_get_draw_ctx(e);
    lv_draw_line_dsc_t line_dsc;
    lv_draw_rect_dsc_t rect_dsc;
    lv_point_t pts[2];
    lv_area_t dot_area;
    int dx, dy;

    if (!drag_attack_active || drag_src_panel < 0 || drag_src_panel >= MULTIPLAYER_COUNT) {
        return;
    }

    pts[0].x = mp_state.center_x[drag_src_panel];
    pts[0].y = mp_state.center_y[drag_src_panel];
    if (drag_target_panel >= 0 && drag_target_panel < MULTIPLAYER_COUNT) {
        pts[1].x = mp_state.center_x[drag_target_panel];
        pts[1].y = mp_state.center_y[drag_target_panel];
    } else {
        pts[1] = drag_cur_pt;
    }

    dx = pts[1].x - pts[0].x;
    dy = pts[1].y - pts[0].y;

    /* FF7 Rebirth outer deep-cobalt halo shaft for crisp contrast over any art */
    lv_draw_line_dsc_init(&line_dsc);
    line_dsc.color = lv_color_hex(0x020A1E);
    line_dsc.width = 9;
    line_dsc.round_start = 1;
    line_dsc.round_end = 1;
    lv_draw_line(draw_ctx, &line_dsc, &pts[0], &pts[1]);

    /* Luminous Mako Cyan attack vector shaft */
    line_dsc.color = lv_color_hex(FF6_CYAN);
    line_dsc.width = 5;
    lv_draw_line(draw_ctx, &line_dsc, &pts[0], &pts[1]);

    /* Ice-white energy core along the vector */
    line_dsc.color = lv_color_hex(0xE8F9FF);
    line_dsc.width = 2;
    lv_draw_line(draw_ctx, &line_dsc, &pts[0], &pts[1]);

    /* Arrowhead barbs pointing toward target */
    if ((dx * dx + dy * dy) >= (18 * 18)) {
        int16_t ang = lv_atan2(dy, dx);
        int16_t b1 = (int16_t)((ang + 152) % 360);
        int16_t b2 = (int16_t)((ang + 208) % 360);
        lv_point_t w1 = {
            (lv_coord_t)(pts[1].x + wedge_polar(lv_trigo_cos(b1), 22)),
            (lv_coord_t)(pts[1].y + wedge_polar(lv_trigo_sin(b1), 22))
        };
        lv_point_t w2 = {
            (lv_coord_t)(pts[1].x + wedge_polar(lv_trigo_cos(b2), 22)),
            (lv_coord_t)(pts[1].y + wedge_polar(lv_trigo_sin(b2), 22))
        };

        line_dsc.color = lv_color_hex(0x020A1E);
        line_dsc.width = 9;
        lv_draw_line(draw_ctx, &line_dsc, &pts[1], &w1);
        lv_draw_line(draw_ctx, &line_dsc, &pts[1], &w2);

        line_dsc.color = lv_color_hex(FF6_CYAN);
        line_dsc.width = 5;
        lv_draw_line(draw_ctx, &line_dsc, &pts[1], &w1);
        lv_draw_line(draw_ctx, &line_dsc, &pts[1], &w2);

        line_dsc.color = lv_color_hex(0xE8F9FF);
        line_dsc.width = 2;
        lv_draw_line(draw_ctx, &line_dsc, &pts[1], &w1);
        lv_draw_line(draw_ctx, &line_dsc, &pts[1], &w2);
    }

    /* FF7R Mako targeting reticle at arrowhead tip */
    lv_draw_rect_dsc_init(&rect_dsc);
    rect_dsc.radius = LV_RADIUS_CIRCLE;
    rect_dsc.bg_color = (drag_target_panel >= 0) ? lv_color_hex(FF6_CYAN) : lv_color_hex(FF6_BORDER_SILVER);
    rect_dsc.bg_opa = LV_OPA_COVER;
    rect_dsc.border_color = lv_color_white();
    rect_dsc.border_width = 2;
    dot_area.x1 = pts[1].x - 8;
    dot_area.y1 = pts[1].y - 8;
    dot_area.x2 = pts[1].x + 8;
    dot_area.y2 = pts[1].y + 8;
    lv_draw_rect(draw_ctx, &rect_dsc, &dot_area);
}

static void event_panel_drag_gesture(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    int panel_idx = (int)(intptr_t)lv_event_get_user_data(e);
    lv_indev_t *indev = lv_indev_get_act();
    lv_point_t pt;

    if (mp_state.layout == NULL || panel_idx < 0 || panel_idx >= mp_state.layout->panel_count) {
        return;
    }

    if (code == LV_EVENT_PRESSED) {
        int p = mp_panel_player(&mp_state.layout->panels[panel_idx], mp_state.layout->panel_count);
        suppress_next_click = false;
        drag_attack_active = false;
        drag_moved_far = false;
        drag_src_panel = panel_idx;
        drag_src_player = p;
        drag_target_panel = -1;
        drag_target_player = -1;
        if (indev != NULL) {
            lv_indev_get_point(indev, &drag_start_pt);
            drag_cur_pt = drag_start_pt;
        }
    } else if (code == LV_EVENT_PRESSING) {
        int dx, dy, dist2;
        int hit_panel = -1;
        int hit_player = -1;

        if (indev == NULL || drag_src_player < 0 || player_eliminated[drag_src_player]) return;
        if (drag_src_player != turn_active_player) return;
        if (player_selection_animation_active()) return;

        lv_indev_get_point(indev, &pt);
        drag_cur_pt = pt;
        dx = pt.x - drag_start_pt.x;
        dy = pt.y - drag_start_pt.y;
        dist2 = dx * dx + dy * dy;

        if (dist2 >= (18 * 18)) {
            drag_moved_far = true;
        }

        mp_panel_at_point(pt, &hit_panel, &hit_player);

        static lv_point_t drag_prev_tip = {0, 0};
        static uint32_t drag_last_inv_ms = 0;
        bool just_started = false;

        if (!drag_attack_active && dist2 >= (22 * 22)) {
            drag_attack_active = true;
            just_started = true;
            drag_prev_tip.x = mp_state.center_x[drag_src_panel];
            drag_prev_tip.y = mp_state.center_y[drag_src_panel];
            drag_last_inv_ms = 0;
            if (drag_overlay != NULL) {
                lv_obj_clear_flag(drag_overlay, LV_OBJ_FLAG_HIDDEN);
                lv_obj_move_foreground(drag_overlay);
            }
            if (drag_badge != NULL) {
                lv_obj_clear_flag(drag_badge, LV_OBJ_FLAG_HIDDEN);
                lv_obj_move_foreground(drag_badge);
            }
        }

        if (drag_attack_active) {
            int prev_target = drag_target_player;
            if (hit_player >= 0 && hit_player != drag_src_player && !player_eliminated[hit_player]) {
                drag_target_player = hit_player;
                drag_target_panel = hit_panel;
            } else {
                drag_target_player = -1;
                drag_target_panel = -1;
            }

            bool target_changed = (prev_target != drag_target_player);
            if ((just_started || target_changed) && drag_badge != NULL && drag_badge_lbl != NULL) {
                char bbuf[40];
                if (drag_target_player >= 0) {
                    snprintf(bbuf, sizeof(bbuf), "%s " LV_SYMBOL_RIGHT " %s",
                             player_names[drag_src_player], player_names[drag_target_player]);
                } else {
                    snprintf(bbuf, sizeof(bbuf), "%s " LV_SYMBOL_RIGHT " ...",
                             player_names[drag_src_player]);
                }
                lv_label_set_text(drag_badge_lbl, bbuf);
            }

            if (drag_overlay != NULL) {
                lv_point_t cur_tip;
                if (drag_target_panel >= 0 && drag_target_panel < MULTIPLAYER_COUNT) {
                    cur_tip.x = mp_state.center_x[drag_target_panel];
                    cur_tip.y = mp_state.center_y[drag_target_panel];
                } else {
                    cur_tip = drag_cur_pt;
                }
                uint32_t now_ms = lv_tick_get();
                int mdx = cur_tip.x - drag_prev_tip.x;
                int mdy = cur_tip.y - drag_prev_tip.y;
                bool moved_enough = (mdx * mdx + mdy * mdy) >= 9; /* >= 3 px */
                bool time_ok = ((uint32_t)(now_ms - drag_last_inv_ms) >= 25U);

                if (just_started || target_changed || (drag_target_panel < 0 && moved_enough && time_ok)) {
                    lv_coord_t sx = mp_state.center_x[drag_src_panel];
                    lv_coord_t sy = mp_state.center_y[drag_src_panel];
                    lv_coord_t x1 = sx, x2 = sx, y1 = sy, y2 = sy;
                    if (drag_prev_tip.x < x1) x1 = drag_prev_tip.x;
                    if (drag_prev_tip.x > x2) x2 = drag_prev_tip.x;
                    if (drag_prev_tip.y < y1) y1 = drag_prev_tip.y;
                    if (drag_prev_tip.y > y2) y2 = drag_prev_tip.y;
                    if (cur_tip.x < x1) x1 = cur_tip.x;
                    if (cur_tip.x > x2) x2 = cur_tip.x;
                    if (cur_tip.y < y1) y1 = cur_tip.y;
                    if (cur_tip.y > y2) y2 = cur_tip.y;

                    lv_area_t dirty;
                    dirty.x1 = (x1 > 28) ? (lv_coord_t)(x1 - 28) : 0;
                    dirty.y1 = (y1 > 28) ? (lv_coord_t)(y1 - 28) : 0;
                    dirty.x2 = (x2 < 331) ? (lv_coord_t)(x2 + 28) : 359;
                    dirty.y2 = (y2 < 331) ? (lv_coord_t)(y2 + 28) : 359;
                    lv_obj_invalidate_area(drag_overlay, &dirty);

                    drag_prev_tip = cur_tip;
                    drag_last_inv_ms = now_ms;
                }
            }

            if (target_changed) {
                refresh_multiplayer_ui();
            }
        }
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        bool was_drag = drag_attack_active || drag_moved_far;
        int src = drag_src_player;
        int dst = drag_target_player;

        drag_attack_active = false;
        drag_moved_far = false;
        drag_src_player = -1;
        drag_src_panel = -1;
        drag_target_player = -1;
        drag_target_panel = -1;

        if (drag_overlay != NULL) lv_obj_add_flag(drag_overlay, LV_OBJ_FLAG_HIDDEN);
        if (drag_badge != NULL) lv_obj_add_flag(drag_badge, LV_OBJ_FLAG_HIDDEN);

        if (was_drag) {
            suppress_next_click = true;
            refresh_multiplayer_ui();
            if (src >= 0 && dst >= 0 && src != dst && !player_eliminated[dst]) {
                open_quick_combat_menu(src, dst);
            }
        }
    }
}

/* ---------- Win Confetti Celebration Engine ---------- */
static void event_confetti_overlay_draw(lv_event_t *e)
{
    lv_draw_ctx_t *draw_ctx = lv_event_get_draw_ctx(e);
    lv_draw_rect_dsc_t dsc;
    int i;

    if (confetti_frames_left <= 0) return;

    lv_draw_rect_dsc_init(&dsc);
    dsc.radius = 2;
    dsc.bg_opa = (confetti_frames_left < 14)
                     ? (lv_opa_t)((confetti_frames_left * 255) / 14)
                     : LV_OPA_COVER;

    for (i = 0; i < CONFETTI_COUNT; i++) {
        const confetti_p_t *c = &confetti_pts[i];
        int cx = c->x_fp >> 8;
        int cy = c->y_fp >> 8;
        if (cx < -12 || cx > 372 || cy < -12 || cy > 372) continue;

        /* Tumbling width/height modulation via LVGL sin lookup */
        int16_t s = lv_trigo_sin((int16_t)((c->phase * 10) % 360));
        int cur_h = (int)c->h * (128 + (s >> 9)) / 256;
        if (cur_h < 3) cur_h = 3;

        lv_area_t a;
        a.x1 = (lv_coord_t)(cx - c->w / 2);
        a.y1 = (lv_coord_t)(cy - cur_h / 2);
        a.x2 = (lv_coord_t)(a.x1 + c->w);
        a.y2 = (lv_coord_t)(a.y1 + cur_h);
        dsc.bg_color = lv_color_hex(c->color_hex);
        lv_draw_rect(draw_ctx, &dsc, &a);
    }
}

static void confetti_timer_cb(lv_timer_t *t)
{
    int i;
    (void)t;

    if (confetti_frames_left <= 0 || lv_scr_act() != screen_multiplayer) {
        ui_mp_stop_win_celebration();
        return;
    }

    for (i = 0; i < CONFETTI_COUNT; i++) {
        confetti_p_t *c = &confetti_pts[i];
        c->x_fp += c->vx_fp;
        c->y_fp += c->vy_fp;
        c->vy_fp = (int16_t)(c->vy_fp + 48);      /* gravity */
        c->vx_fp = (int16_t)((c->vx_fp * 98) / 100); /* air drag */
        c->phase = (uint8_t)(c->phase + c->spin);
    }

    confetti_frames_left--;
    if (confetti_overlay != NULL) {
        lv_obj_invalidate(confetti_overlay);
    }
    if (confetti_frames_left <= 0) {
        ui_mp_stop_win_celebration();
    }
}

void ui_mp_start_win_celebration(int winner_seat)
{
    knobby_haptics_play(HAPTIC_VICTORY);
    static const uint32_t palette[7] = {
        0xFFD60A, 0x30D158, 0x0A84FF, 0xBF5AF2, 0xFF453A, 0xFF9F0A, 0xFFFFFF
    };
    uint32_t seed = lv_tick_get() ^ 0x5A3C961Du;
    int i;

    if (confetti_overlay == NULL) return;

    for (i = 0; i < CONFETTI_COUNT; i++) {
        confetti_p_t *c = &confetti_pts[i];
        seed = seed * 1664525u + 1013904223u;
        int ang = (int)(seed % 360u);
        seed = seed * 1664525u + 1013904223u;
        int spd = 550 + (int)(seed % 1400u); /* 2.1 .. 7.6 px/frame in 8.8 fp */
        c->x_fp = (180 << 8);
        c->y_fp = (170 << 8);
        c->vx_fp = (int16_t)(((int32_t)lv_trigo_cos((int16_t)ang) * spd) >> 15);
        c->vy_fp = (int16_t)((((int32_t)lv_trigo_sin((int16_t)ang) * spd) >> 15) - 620);
        c->w = (uint8_t)(6 + (i % 5));
        c->h = (uint8_t)(8 + ((i * 3) % 6));
        c->phase = (uint8_t)(i * 7);
        c->spin = (uint8_t)(2 + (i % 4));
        c->color_hex = palette[i % 7];
    }

    confetti_frames_left = 68; /* ~2.2 seconds at 33ms/frame */
    lv_obj_clear_flag(confetti_overlay, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(confetti_overlay);

    if (confetti_banner != NULL && confetti_banner_lbl != NULL &&
        winner_seat >= 0 && winner_seat < MAX_DISPLAY_PLAYERS) {
        char bbuf[40];
        snprintf(bbuf, sizeof(bbuf), LV_SYMBOL_OK " %s Wins!", player_names[winner_seat]);
        lv_label_set_text(confetti_banner_lbl, bbuf);
        lv_obj_clear_flag(confetti_banner, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(confetti_banner);
    }

    if (confetti_timer == NULL) {
        confetti_timer = lv_timer_create(confetti_timer_cb, 33, NULL);
    } else {
        lv_timer_resume(confetti_timer);
    }
}

void ui_mp_stop_win_celebration(void)
{
    confetti_frames_left = 0;
    if (confetti_timer != NULL) {
        lv_timer_pause(confetti_timer);
    }
    if (confetti_overlay != NULL) {
        lv_obj_add_flag(confetti_overlay, LV_OBJ_FLAG_HIDDEN);
    }
    if (confetti_banner != NULL) {
        lv_obj_add_flag(confetti_banner, LV_OBJ_FLAG_HIDDEN);
    }
    if (mp_hub_btn != NULL && !drag_attack_active && !ui_mp_combat_modal_active()) {
        lv_obj_clear_flag(mp_hub_btn, LV_OBJ_FLAG_HIDDEN);
    }
}

/* ---------- Custom Vector Drawing: Gold Monarch Crown ---------- */
static void draw_gold_crown_at(lv_draw_ctx_t *draw_ctx, lv_coord_t cx, lv_coord_t cy, int scale_pct)
{
    lv_draw_line_dsc_t ld;
    lv_draw_rect_dsc_t rd;
    lv_coord_t hw = (lv_coord_t)((9 * scale_pct) / 100);
    lv_coord_t hh = (lv_coord_t)((6 * scale_pct) / 100);
    lv_coord_t base_y = cy + hh;
    lv_coord_t mid_y = cy - (hh / 5);
    lv_coord_t peak_y = cy - hh;
    lv_coord_t side_peak_y = cy - (hh * 3) / 4;

    /* Base band */
    lv_draw_rect_dsc_init(&rd);
    rd.bg_color = lv_color_hex(0xFFD60A);
    rd.bg_opa = LV_OPA_COVER;
    rd.radius = 2;
    lv_area_t base = {(lv_coord_t)(cx - hw), (lv_coord_t)(base_y - 4), (lv_coord_t)(cx + hw), base_y};
    lv_draw_rect(draw_ctx, &rd, &base);

    /* 3-peak crown body strokes */
    lv_draw_line_dsc_init(&ld);
    ld.color = lv_color_hex(0xFFD60A);
    ld.width = (lv_coord_t)((3 * scale_pct) / 100);
    if (ld.width < 2) ld.width = 2;
    ld.round_start = 1;
    ld.round_end = 1;

    lv_point_t bl = {(lv_coord_t)(cx - hw + 1), (lv_coord_t)(base_y - 2)};
    lv_point_t tl = {(lv_coord_t)(cx - hw), side_peak_y};
    lv_point_t vl = {(lv_coord_t)(cx - hw / 2), mid_y};
    lv_point_t tc = {cx, peak_y};
    lv_point_t vr = {(lv_coord_t)(cx + hw / 2), mid_y};
    lv_point_t tr = {(lv_coord_t)(cx + hw), side_peak_y};
    lv_point_t br = {(lv_coord_t)(cx + hw - 1), (lv_coord_t)(base_y - 2)};

    lv_draw_line(draw_ctx, &ld, &bl, &tl);
    lv_draw_line(draw_ctx, &ld, &tl, &vl);
    lv_draw_line(draw_ctx, &ld, &vl, &tc);
    lv_draw_line(draw_ctx, &ld, &tc, &vr);
    lv_draw_line(draw_ctx, &ld, &vr, &tr);
    lv_draw_line(draw_ctx, &ld, &tr, &br);

    /* Center inner fill pillar so the crown looks solid */
    lv_point_t bc = {cx, (lv_coord_t)(base_y - 2)};
    lv_draw_line(draw_ctx, &ld, &bc, &tc);

    /* Ruby jewel on center peak */
    rd.bg_color = lv_color_hex(0xFF453A);
    rd.radius = LV_RADIUS_CIRCLE;
    lv_coord_t jr = (lv_coord_t)((2 * scale_pct) / 100);
    if (jr < 2) jr = 2;
    lv_area_t j = {(lv_coord_t)(cx - jr), (lv_coord_t)(peak_y - jr), (lv_coord_t)(cx + jr), (lv_coord_t)(peak_y + jr)};
    lv_draw_rect(draw_ctx, &rd, &j);
}

static void event_monarch_btn_draw(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target(e);
    lv_draw_ctx_t *draw_ctx = lv_event_get_draw_ctx(e);
    lv_coord_t cx = (obj->coords.x1 + obj->coords.x2) / 2;
    lv_coord_t cy = (obj->coords.y1 + obj->coords.y2) / 2;
    lv_coord_t bh = obj->coords.y2 - obj->coords.y1;
    int scale = (bh >= 26) ? 128 : ((bh >= 23) ? 116 : 98);
    draw_gold_crown_at(draw_ctx, cx, cy, scale);
}

static void event_monarch_drag_overlay_draw(lv_event_t *e)
{
    lv_draw_ctx_t *draw_ctx = lv_event_get_draw_ctx(e);
    lv_draw_rect_dsc_t rd;
    lv_area_t halo;

    if (!monarch_drag_active) return;

    lv_draw_rect_dsc_init(&rd);
    rd.radius = LV_RADIUS_CIRCLE;
    rd.bg_color = lv_color_hex(0x2B2105);
    rd.bg_opa = LV_OPA_90;
    rd.border_color = lv_color_hex(0xFFD60A);
    rd.border_width = 2;
    halo.x1 = monarch_drag_cur_pt.x - 22;
    halo.y1 = monarch_drag_cur_pt.y - 22;
    halo.x2 = monarch_drag_cur_pt.x + 22;
    halo.y2 = monarch_drag_cur_pt.y + 22;
    lv_draw_rect(draw_ctx, &rd, &halo);

    draw_gold_crown_at(draw_ctx, monarch_drag_cur_pt.x, monarch_drag_cur_pt.y, 135);
}

static void event_monarch_crown_drag(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    int player = (int)(intptr_t)lv_event_get_user_data(e);
    lv_indev_t *indev = lv_indev_get_act();
    lv_point_t pt;

    if (code == LV_EVENT_PRESSED) {
        monarch_drag_active = false;
        monarch_drag_src_player = player;
        monarch_drag_target_player = -1;
        if (indev != NULL) {
            lv_indev_get_point(indev, &monarch_drag_start_pt);
            monarch_drag_cur_pt = monarch_drag_start_pt;
        }
    } else if (code == LV_EVENT_PRESSING) {
        int dx, dy;
        int hit_panel = -1;
        int hit_player = -1;
        if (indev == NULL) return;

        lv_indev_get_point(indev, &pt);
        monarch_drag_cur_pt = pt;
        dx = pt.x - monarch_drag_start_pt.x;
        dy = pt.y - monarch_drag_start_pt.y;

        if (!monarch_drag_active && (dx * dx + dy * dy) >= (12 * 12)) {
            monarch_drag_active = true;
            if (monarch_drag_overlay != NULL) {
                lv_obj_clear_flag(monarch_drag_overlay, LV_OBJ_FLAG_HIDDEN);
                lv_obj_move_foreground(monarch_drag_overlay);
            }
        }

        if (monarch_drag_active) {
            int prev_t = monarch_drag_target_player;
            mp_panel_at_point(pt, &hit_panel, &hit_player);
            if (hit_player >= 0 && hit_player != monarch_drag_src_player && !player_eliminated[hit_player]) {
                monarch_drag_target_player = hit_player;
            } else {
                monarch_drag_target_player = -1;
            }
            if (monarch_drag_overlay != NULL) {
                lv_obj_invalidate(monarch_drag_overlay);
            }
            if (prev_t != monarch_drag_target_player) {
                refresh_multiplayer_ui();
            }
        }
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        bool was_dragging = monarch_drag_active;
        int dst = monarch_drag_target_player;

        monarch_drag_active = false;
        monarch_drag_src_player = -1;
        monarch_drag_target_player = -1;

        if (monarch_drag_overlay != NULL) {
            lv_obj_add_flag(monarch_drag_overlay, LV_OBJ_FLAG_HIDDEN);
        }
        if (was_dragging && dst >= 0 && !player_eliminated[dst]) {
            set_monarch_direct(dst);
        } else {
            refresh_multiplayer_ui();
        }
    }
}

/* ---------- Custom Vector Drawing: Tappable Day (Sun) / Night (Moon) Icon ---------- */
static void event_day_night_btn_draw(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target(e);
    lv_draw_ctx_t *draw_ctx = lv_event_get_draw_ctx(e);
    lv_coord_t cx = (obj->coords.x1 + obj->coords.x2) / 2;
    lv_coord_t cy = (obj->coords.y1 + obj->coords.y2) / 2;
    lv_draw_rect_dsc_t rd;

    if (day_night_state == DAY_NIGHT_DAY) {
        /* Golden Sun: central disc + 8 radiating rays */
        lv_draw_line_dsc_t ld;
        lv_draw_line_dsc_init(&ld);
        ld.color = lv_color_hex(0xFFD60A);
        ld.width = 2;
        ld.round_start = 1;
        ld.round_end = 1;
        for (int a = 0; a < 360; a += 45) {
            lv_point_t p1 = {
                (lv_coord_t)(cx + wedge_polar(lv_trigo_cos((int16_t)a), 8)),
                (lv_coord_t)(cy + wedge_polar(lv_trigo_sin((int16_t)a), 8))
            };
            lv_point_t p2 = {
                (lv_coord_t)(cx + wedge_polar(lv_trigo_cos((int16_t)a), 12)),
                (lv_coord_t)(cy + wedge_polar(lv_trigo_sin((int16_t)a), 12))
            };
            lv_draw_line(draw_ctx, &ld, &p1, &p2);
        }
        lv_draw_rect_dsc_init(&rd);
        rd.radius = LV_RADIUS_CIRCLE;
        rd.bg_color = lv_color_hex(0xFFD60A);
        rd.bg_opa = LV_OPA_COVER;
        lv_area_t sun = {(lv_coord_t)(cx - 6), (lv_coord_t)(cy - 6), (lv_coord_t)(cx + 6), (lv_coord_t)(cy + 6)};
        lv_draw_rect(draw_ctx, &rd, &sun);
    } else if (day_night_state == DAY_NIGHT_NIGHT) {
        /* Crescent Moon + tiny silver star */
        lv_draw_rect_dsc_init(&rd);
        rd.radius = LV_RADIUS_CIRCLE;
        rd.bg_color = lv_color_hex(0xD8EEFF);
        rd.bg_opa = LV_OPA_COVER;
        lv_area_t moon = {(lv_coord_t)(cx - 8), (lv_coord_t)(cy - 8), (lv_coord_t)(cx + 8), (lv_coord_t)(cy + 8)};
        lv_draw_rect(draw_ctx, &rd, &moon);

        /* Inner dark cutout circle shifted up-right to form crescent */
        rd.bg_color = lv_color_hex(0x161B38);
        lv_area_t cut = {(lv_coord_t)(cx - 3), (lv_coord_t)(cy - 10), (lv_coord_t)(cx + 11), (lv_coord_t)(cy + 4)};
        lv_draw_rect(draw_ctx, &rd, &cut);

        /* Tiny star dot */
        rd.bg_color = lv_color_hex(0xFFD60A);
        lv_area_t st = {(lv_coord_t)(cx + 4), (lv_coord_t)(cy - 6), (lv_coord_t)(cx + 7), (lv_coord_t)(cy - 3)};
        lv_draw_rect(draw_ctx, &rd, &st);
    }
}

static void event_day_night_tap(lv_event_t *e)
{
    (void)e;
    toggle_day_night();
}

/* ---------- Monarch End-of-Turn Big Card-Drawn-From-Deck Animation ---------- */
static void event_monarch_draw_anim_paint(lv_event_t *e)
{
    lv_draw_ctx_t *draw_ctx = lv_event_get_draw_ctx(e);
    lv_draw_rect_dsc_t rd;
    lv_coord_t cx = monarch_draw_cx;
    lv_coord_t cy = monarch_draw_cy;
    lv_opa_t opa;
    int slide;
    int progress;

    if (monarch_draw_frame <= 0) return;

    /* Phase 1 (0..18): ease-out slide card out of deck;
       Phase 2 (19..36): hold prominently;
       Phase 3 (37..44): smooth fade out */
    progress = monarch_draw_total_frames - monarch_draw_frame; /* 0..43 */
    if (progress < 9) {
        int rem = 9 - progress;
        slide = 34 - ((34 * rem * rem) / (9 * 9));
    } else {
        slide = 34;
    }

    if (monarch_draw_frame < 5) {
        opa = (lv_opa_t)((monarch_draw_frame * 255) / 5);
    } else {
        opa = LV_OPA_COVER;
    }

    /* Flip slide direction for top-half seats (angle 180 deg) so card draws toward player */
    int dir = (monarch_draw_angle >= 900 && monarch_draw_angle <= 2700) ? 1 : -1;

    /* 1. Stacked Deck (3 offset card backs) */
    lv_draw_rect_dsc_init(&rd);
    rd.radius = 6;
    rd.bg_opa = opa;
    rd.border_opa = opa;
    rd.border_width = 2;

    for (int layer = 2; layer >= 0; layer--) {
        lv_coord_t dx = (lv_coord_t)(-14 + layer * 2);
        lv_coord_t dy = (lv_coord_t)(dir * (-6 + layer * 3));
        lv_area_t dk = {
            (lv_coord_t)(cx + dx - 22), (lv_coord_t)(cy + dy - 30),
            (lv_coord_t)(cx + dx + 22), (lv_coord_t)(cy + dy + 30)
        };
        rd.bg_color = lv_color_hex((layer == 0) ? 0x3D2B1F : 0x241912);
        rd.border_color = lv_color_hex(0x9C7A3C);
        lv_draw_rect(draw_ctx, &rd, &dk);
    }

    /* Inner card-back oval motif on top of deck */
    rd.radius = 12;
    rd.bg_color = lv_color_hex(0x6E4C2E);
    rd.border_width = 1;
    rd.border_color = lv_color_hex(0xD4AF37);
    lv_area_t oval = {(lv_coord_t)(cx - 26), (lv_coord_t)(cy + dir * (-6) - 18),
                      (lv_coord_t)(cx - 2),  (lv_coord_t)(cy + dir * (-6) + 18)};
    lv_draw_rect(draw_ctx, &rd, &oval);

    /* 2. Big Drawn Card sliding out from deck with gleaming gold border */
    lv_coord_t card_cx = (lv_coord_t)(cx + 12 + (slide / 3));
    lv_coord_t card_cy = (lv_coord_t)(cy + dir * (-6 + slide));
    lv_area_t card = {
        (lv_coord_t)(card_cx - 26), (lv_coord_t)(card_cy - 36),
        (lv_coord_t)(card_cx + 26), (lv_coord_t)(card_cy + 36)
    };

    /* Soft dark drop shadow */
    lv_draw_rect_dsc_init(&rd);
    rd.radius = 7;
    rd.bg_color = lv_color_black();
    rd.bg_opa = (lv_opa_t)(opa / 2);
    lv_area_t sh = {(lv_coord_t)(card.x1 + 3), (lv_coord_t)(card.y1 + 4),
                    (lv_coord_t)(card.x2 + 3), (lv_coord_t)(card.y2 + 4)};
    lv_draw_rect(draw_ctx, &rd, &sh);

    /* Card body */
    lv_draw_rect_dsc_init(&rd);
    rd.radius = 7;
    rd.bg_color = lv_color_hex(0x1C1C26);
    rd.bg_opa = opa;
    rd.border_color = lv_color_hex(0xFFD60A);
    rd.border_width = 3;
    rd.border_opa = opa;
    lv_draw_rect(draw_ctx, &rd, &card);

    /* Golden MTG art frame inside card */
    rd.radius = 3;
    rd.bg_color = lv_color_hex(0x3B2D0B);
    rd.border_width = 1;
    rd.border_color = lv_color_hex(0xD4AF37);
    lv_area_t art = {(lv_coord_t)(card_cx - 20), (lv_coord_t)(card_cy - 22),
                     (lv_coord_t)(card_cx + 20), (lv_coord_t)(card_cy + 4)};
    lv_draw_rect(draw_ctx, &rd, &art);

    /* Crown emblem inside the drawn card's art box */
    if (opa > LV_OPA_50) {
        draw_gold_crown_at(draw_ctx, card_cx, (lv_coord_t)(card_cy - 9), 115);
    }

    /* Update floating "DRAW!" label position to ride on the drawn card */
    if (monarch_draw_lbl != NULL) {
        lv_obj_set_pos(monarch_draw_lbl, (lv_coord_t)(card_cx - 22), (lv_coord_t)(card_cy + 10));
        lv_obj_set_style_text_opa(monarch_draw_lbl, opa, 0);
    }
}

static void monarch_draw_timer_cb(lv_timer_t *t)
{
    (void)t;
    if (monarch_draw_frame <= 0 || lv_scr_act() != screen_multiplayer) {
        ui_mp_stop_monarch_draw_anim();
        return;
    }
    monarch_draw_frame--;
    if (monarch_draw_overlay != NULL) {
        lv_obj_invalidate(monarch_draw_overlay);
    }
    if (monarch_draw_frame <= 0) {
        ui_mp_stop_monarch_draw_anim();
    }
}

void ui_mp_start_monarch_draw_anim(int player)
{
    const mp_layout_spec_t *layout = mp_state.layout;
    int found = -1;
    int i;

    if (layout == NULL || monarch_draw_overlay == NULL) return;
    for (i = 0; i < layout->panel_count; i++) {
        if (mp_panel_player(&layout->panels[i], layout->panel_count) == player) {
            found = i;
            break;
        }
    }
    if (found < 0) return;

    monarch_draw_panel = found;
    monarch_draw_angle = layout->angle_fn(mp_effective_orientation(layout->panel_count), found);

    /* Center animation in the Monarch's player area, clamped gently inward for circular bezel */
    {
        int dx = mp_state.center_x[found] - 180;
        int dy = mp_state.center_y[found] - 180;
        monarch_draw_cx = (lv_coord_t)(180 + (dx * 82) / 100);
        monarch_draw_cy = (lv_coord_t)(180 + (dy * 82) / 100);
    }

    monarch_draw_frame = monarch_draw_total_frames;
    lv_obj_clear_flag(monarch_draw_overlay, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(monarch_draw_overlay);

    if (monarch_draw_lbl != NULL) {
        lv_label_set_text(monarch_draw_lbl, "DRAW!");
        lv_obj_clear_flag(monarch_draw_lbl, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_transform_angle(monarch_draw_lbl, monarch_draw_angle, 0);
        lv_obj_set_style_transform_pivot_x(monarch_draw_lbl, 22, 0);
        lv_obj_set_style_transform_pivot_y(monarch_draw_lbl, 8, 0);
        lv_obj_move_foreground(monarch_draw_lbl);
    }

    if (monarch_draw_timer == NULL) {
        monarch_draw_timer = lv_timer_create(monarch_draw_timer_cb, 33, NULL);
    } else {
        lv_timer_resume(monarch_draw_timer);
    }
}

void ui_mp_stop_monarch_draw_anim(void)
{
    monarch_draw_frame = 0;
    monarch_draw_panel = -1;
    if (monarch_draw_timer != NULL) {
        lv_timer_pause(monarch_draw_timer);
    }
    if (monarch_draw_overlay != NULL) {
        lv_obj_add_flag(monarch_draw_overlay, LV_OBJ_FLAG_HIDDEN);
    }
    if (monarch_draw_lbl != NULL) {
        lv_obj_add_flag(monarch_draw_lbl, LV_OBJ_FLAG_HIDDEN);
    }
}

/* ---------- Blitz Breaking Hourglass Animation ---------- */
static void ui_mp_stop_hourglass_break_anim(void)
{
    hg_break_frame = 0;
    if (hg_break_timer != NULL) lv_timer_pause(hg_break_timer);
    if (hg_break_overlay != NULL) lv_obj_add_flag(hg_break_overlay, LV_OBJ_FLAG_HIDDEN);
    if (hg_break_lbl != NULL) lv_obj_add_flag(hg_break_lbl, LV_OBJ_FLAG_HIDDEN);
}

static void event_hg_break_paint(lv_event_t *e)
{
    if (hg_break_frame <= 0) return;
    lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
    int progress = hg_break_total_frames - hg_break_frame;
    lv_opa_t opa = (hg_break_frame < 6) ? (lv_opa_t)((hg_break_frame * 255) / 6) : LV_OPA_COVER;
    int split = (progress * 18) / hg_break_total_frames;

    lv_draw_rect_dsc_t rd;
    lv_draw_rect_dsc_init(&rd);
    rd.bg_opa = opa;
    rd.radius = 4;

    rd.bg_color = lv_color_hex(0xFFD60A);
    draw_rot_rect(ctx, &rd, hg_break_cx, hg_break_cy, hg_break_angle, -split / 2, -16 - split, 28, 6);
    rd.bg_color = lv_color_hex(0xFF9F0A);
    draw_rot_rect(ctx, &rd, hg_break_cx, hg_break_cy, hg_break_angle, -split / 2, -7 - split, 18, 12);

    rd.bg_color = lv_color_hex(0xFFD60A);
    draw_rot_rect(ctx, &rd, hg_break_cx, hg_break_cy, hg_break_angle, split / 2, 16 + split, 28, 6);
    rd.bg_color = lv_color_hex(0xFF9F0A);
    draw_rot_rect(ctx, &rd, hg_break_cx, hg_break_cy, hg_break_angle, split / 2, 7 + split, 18, 12);

    rd.radius = LV_RADIUS_CIRCLE;
    rd.bg_color = lv_color_hex(0xFFE066);
    int sp = 6 + progress * 2;
    draw_rot_rect(ctx, &rd, hg_break_cx, hg_break_cy, hg_break_angle, -sp, -sp / 2, 6, 6);
    draw_rot_rect(ctx, &rd, hg_break_cx, hg_break_cy, hg_break_angle,  sp,  sp / 2, 6, 6);
    draw_rot_rect(ctx, &rd, hg_break_cx, hg_break_cy, hg_break_angle, -sp / 2,  sp, 5, 5);
    draw_rot_rect(ctx, &rd, hg_break_cx, hg_break_cy, hg_break_angle,  sp / 2, -sp, 5, 5);

    if (hg_break_lbl != NULL) {
        lv_obj_set_style_text_opa(hg_break_lbl, opa, 0);
    }
}

static void hg_break_timer_cb(lv_timer_t *t)
{
    (void)t;
    if (hg_break_frame <= 0 || lv_scr_act() != screen_multiplayer) {
        ui_mp_stop_hourglass_break_anim();
        return;
    }
    hg_break_frame--;
    if (hg_break_overlay != NULL) lv_obj_invalidate(hg_break_overlay);
    if (hg_break_frame <= 0) ui_mp_stop_hourglass_break_anim();
}

void ui_mp_start_hourglass_break_anim(int player)
{
    const mp_layout_spec_t *layout = mp_state.layout;
    if (layout == NULL || hg_break_overlay == NULL) return;
    int found = -1;
    for (int i = 0; i < layout->panel_count; i++) {
        if (mp_panel_player(&layout->panels[i], layout->panel_count) == player) { found = i; break; }
    }
    if (found < 0) return;

    hg_break_angle = layout->angle_fn(mp_effective_orientation(layout->panel_count), found);
    hg_break_cx = mp_state.center_x[found];
    hg_break_cy = mp_state.center_y[found];
    hg_break_frame = hg_break_total_frames;

    lv_obj_clear_flag(hg_break_overlay, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(hg_break_overlay);
    if (hg_break_lbl != NULL) {
        lv_label_set_text(hg_break_lbl, "+30s");
        lv_obj_set_pos(hg_break_lbl, (lv_coord_t)(hg_break_cx - 24), (lv_coord_t)(hg_break_cy - 8));
        lv_obj_set_style_transform_angle(hg_break_lbl, hg_break_angle, 0);
        lv_obj_set_style_transform_pivot_x(hg_break_lbl, 24, 0);
        lv_obj_set_style_transform_pivot_y(hg_break_lbl, 8, 0);
        lv_obj_clear_flag(hg_break_lbl, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(hg_break_lbl);
    }
    if (hg_break_timer == NULL) {
        hg_break_timer = lv_timer_create(hg_break_timer_cb, 33, NULL);
    } else {
        lv_timer_resume(hg_break_timer);
    }
}

/* ---------- layout rebuild ---------- */
void rebuild_multiplayer_layout(int track)
{
    const mp_layout_spec_t *layout = get_layout(track);
    int i;

    if (screen_multiplayer == NULL) return;

    if (mp_battery_icon != NULL) {
        battery_icon_unregister(mp_battery_icon);
        mp_battery_icon = NULL;
    }

    ui_mp_stop_win_celebration();
    ui_mp_stop_monarch_draw_anim();
    monarch_drag_active = false;
    monarch_drag_src_player = -1;
    monarch_drag_target_player = -1;
    drag_attack_active = false;
    counter_modal_player = -1;

    lv_anim_del(&mp_mako_sweep_deg, mp_mako_anim_cb);
    mp_mako_ring_overlay = NULL;
    mp_mako_ring_visible = false;
    mp_mako_sweep_deg = 360;
    mp_mako_last_turn_player = -2;

    lv_obj_clean(screen_multiplayer);
    memset(&mp_state, 0, sizeof(mp_state));
    mp_state.layout = layout;
    mp_state.built_local_seat = mp_is_espnow_seated(layout->panel_count) ? net_sync_get_local_seat() : -1;

    if (layout->panel_count > 0 && spec_is_wedge(&layout->panels[0])) {
        wedge_compute_geometry(layout->panels, layout->panel_count);
    }

    for (i = 0; i < layout->panel_count; i++) {
        const mp_panel_spec_t *spec = &layout->panels[i];
        int p = mp_panel_player(spec, layout->panel_count);
        lv_obj_t *panel;
        lv_obj_t *name_lbl;
        lv_obj_t *life_lbl;

        panel = lv_btn_create(screen_multiplayer);
        lv_obj_remove_style_all(panel);
        lv_obj_add_flag(panel, LV_OBJ_FLAG_PRESS_LOCK);
        lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
        lv_obj_set_size(panel, spec->w, spec->h);
        lv_obj_set_pos(panel, spec->x, spec->y);
        lv_obj_set_style_radius(panel, 0, 0);
        lv_obj_set_style_shadow_width(panel, 0, 0);
        if (spec_is_wedge(spec)) {
            /* Wedges adjoin; separators are drawn as lines on top */
            lv_obj_set_style_border_width(panel, 0, 0);
            lv_obj_add_flag(panel, LV_OBJ_FLAG_ADV_HITTEST);
            /* Register per event code so the dispatcher filters the many
               events (presses, draw phases) the handler doesn't act on */
            lv_obj_add_event_cb(panel, event_wedge_panel, LV_EVENT_COVER_CHECK, (void *)(intptr_t)i);
            lv_obj_add_event_cb(panel, event_wedge_panel, LV_EVENT_DRAW_MAIN_BEGIN, (void *)(intptr_t)i);
            lv_obj_add_event_cb(panel, event_wedge_panel, LV_EVENT_DRAW_MAIN_END, (void *)(intptr_t)i);
            lv_obj_add_event_cb(panel, event_wedge_panel, LV_EVENT_HIT_TEST, (void *)(intptr_t)i);
        } else {
            lv_obj_set_style_border_width(panel, 1, 0);
            lv_obj_set_style_border_color(panel, lv_color_black(), 0);
        }
        lv_obj_add_event_cb(panel, event_multiplayer_select, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t)p);
        lv_obj_add_event_cb(panel, event_multiplayer_open_menu, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)p);
        lv_obj_add_event_cb(panel, event_panel_drag_gesture, LV_EVENT_PRESSED, (void *)(intptr_t)i);
        lv_obj_add_event_cb(panel, event_panel_drag_gesture, LV_EVENT_PRESSING, (void *)(intptr_t)i);
        lv_obj_add_event_cb(panel, event_panel_drag_gesture, LV_EVENT_RELEASED, (void *)(intptr_t)i);
        lv_obj_add_event_cb(panel, event_panel_drag_gesture, LV_EVENT_PRESS_LOST, (void *)(intptr_t)i);
        lv_obj_set_style_border_width(panel, 1, 0);
        lv_obj_set_style_border_color(panel, lv_color_hex(FF6_BORDER_SILVER), 0);
        lv_obj_set_style_border_opa(panel, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_grad_color(panel, lv_color_hex(FF6_BG_BOT), 0);
        lv_obj_set_style_bg_grad_dir(panel, LV_GRAD_DIR_VER, 0);
        mp_state.panels[i] = panel;

        if (spec_is_wedge(spec)) {
            int r_pct = mp_wedge_r_pct(layout->panel_count);
            mp_state.center_x[i] = WEDGE_CX + (lv_coord_t)((wedge_geom[i].label_dx * r_pct) / 100);
            mp_state.center_y[i] = WEDGE_CY + (lv_coord_t)((wedge_geom[i].label_dy * r_pct) / 100);
        } else {
            mp_state.center_x[i] = spec->x + (spec->w / 2);
            mp_state.center_y[i] = spec->y + (spec->h / 2);
        }

        /* Scryfall Commander Art-Crop background image */
        {
            lv_obj_t *art = lv_img_create(panel);
            lv_img_set_antialias(art, false);
            lv_obj_add_flag(art, LV_OBJ_FLAG_HIDDEN);
            lv_obj_clear_flag(art, LV_OBJ_FLAG_CLICKABLE);
            if (spec_is_wedge(spec)) {
                lv_obj_add_event_cb(art, event_wedge_art_mask, LV_EVENT_DRAW_MAIN_BEGIN, (void *)(intptr_t)i);
                lv_obj_add_event_cb(art, event_wedge_art_mask, LV_EVENT_DRAW_MAIN_END, (void *)(intptr_t)i);
            } else {
                lv_obj_set_style_clip_corner(panel, true, 0);
            }
            mp_state.art_imgs[i] = art;
        }

        name_lbl = lv_label_create(panel);
        lv_label_set_text(name_lbl, player_names[p]);
        lv_obj_set_style_text_color(name_lbl, lv_color_white(), 0);
        lv_obj_set_style_text_font(name_lbl, &lv_font_montserrat_12, 0);
        lv_obj_align(name_lbl, LV_ALIGN_CENTER, 0, 18);
        mp_state.name_labels[i] = name_lbl;

        /* Dedicated Poison Icon + Count button below player name (Press & Hold to quick-edit) */
        {
            lv_obj_t *pbox = lv_btn_create(panel);
            lv_obj_remove_style_all(pbox);
            lv_obj_clear_flag(pbox, LV_OBJ_FLAG_PRESS_LOCK);
            lv_obj_add_flag(pbox, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_size(pbox, 38, 19);
            lv_obj_set_ext_click_area(pbox, 4);
            lv_obj_set_style_radius(pbox, 10, 0);
            lv_obj_set_style_bg_color(pbox, lv_color_hex(0x0E2A14), 0);
            lv_obj_set_style_bg_opa(pbox, LV_OPA_COVER, 0);
            lv_obj_set_style_bg_color(pbox, lv_color_hex(0x1B4D25), LV_STATE_PRESSED);
            lv_obj_set_style_border_width(pbox, 1, 0);
            lv_obj_set_style_border_color(pbox, lv_color_hex(0x30D158), 0);
            lv_obj_add_flag(pbox, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_event_cb(pbox, event_poison_badge_hold, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)p);

            lv_obj_t *pico = lv_label_create(pbox);
            lv_label_set_text(pico, "\xEE\x98\x98");
            lv_obj_set_style_text_color(pico, lv_color_hex(0x30D158), 0);
            lv_obj_set_style_text_font(pico, &mana_poison_icon_bold_16, 0);
            lv_obj_align(pico, LV_ALIGN_LEFT_MID, 3, 0);

            lv_obj_t *plbl = lv_label_create(pbox);
            lv_label_set_text(plbl, "0");
            lv_obj_set_style_text_color(plbl, lv_color_white(), 0);
            lv_obj_set_style_text_font(plbl, &lv_font_montserrat_12, 0);
            lv_obj_align(plbl, LV_ALIGN_RIGHT_MID, -5, 0);

            mp_state.poison_badges[i] = pbox;
            mp_state.poison_labels[i] = plbl;
        }

        /* Dedicated Storm Lightning Icon + Count button below player name (Press & Hold to quick-edit) */
        {
            lv_obj_t *stbox = lv_btn_create(panel);
            lv_obj_remove_style_all(stbox);
            lv_obj_clear_flag(stbox, LV_OBJ_FLAG_PRESS_LOCK);
            lv_obj_add_flag(stbox, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_size(stbox, 38, 19);
            lv_obj_set_ext_click_area(stbox, 4);
            lv_obj_set_style_radius(stbox, 10, 0);
            lv_obj_set_style_bg_color(stbox, lv_color_hex(0x221042), 0);
            lv_obj_set_style_bg_opa(stbox, LV_OPA_COVER, 0);
            lv_obj_set_style_bg_color(stbox, lv_color_hex(0x3C1D73), LV_STATE_PRESSED);
            lv_obj_set_style_border_width(stbox, 1, 0);
            lv_obj_set_style_border_color(stbox, lv_color_hex(0xBF5AF2), 0);
            lv_obj_add_flag(stbox, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_event_cb(stbox, event_storm_badge_hold, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)p);

            lv_obj_t *sico = lv_label_create(stbox);
            lv_label_set_text(sico, LV_SYMBOL_CHARGE);
            lv_obj_set_style_text_color(sico, lv_color_hex(0xFFD60A), 0);
            lv_obj_set_style_text_font(sico, &lv_font_montserrat_12, 0);
            lv_obj_align(sico, LV_ALIGN_LEFT_MID, 5, 0);

            lv_obj_t *slbl = lv_label_create(stbox);
            lv_label_set_text(slbl, "0");
            lv_obj_set_style_text_color(slbl, lv_color_white(), 0);
            lv_obj_set_style_text_font(slbl, &lv_font_montserrat_12, 0);
            lv_obj_align(slbl, LV_ALIGN_RIGHT_MID, -5, 0);

            mp_state.storm_badges[i] = stbox;
            mp_state.storm_labels[i] = slbl;
        }

        /* Draggable Monarch Gold Crown Icon button (larger, positioned below player name) */
        {
            lv_obj_t *mbtn = lv_btn_create(panel);
            lv_obj_remove_style_all(mbtn);
            lv_obj_add_flag(mbtn, LV_OBJ_FLAG_PRESS_LOCK);
            lv_obj_set_size(mbtn, 36, 25);
            lv_obj_set_ext_click_area(mbtn, 4);
            lv_obj_set_style_radius(mbtn, 12, 0);
            lv_obj_set_style_bg_color(mbtn, lv_color_hex(0x2B2105), 0);
            lv_obj_set_style_bg_opa(mbtn, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(mbtn, 1, 0);
            lv_obj_set_style_border_color(mbtn, lv_color_hex(0xFFD60A), 0);
            lv_obj_add_flag(mbtn, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_event_cb(mbtn, event_monarch_btn_draw, LV_EVENT_DRAW_MAIN, NULL);
            lv_obj_add_event_cb(mbtn, event_monarch_crown_drag, LV_EVENT_PRESSED, (void *)(intptr_t)p);
            lv_obj_add_event_cb(mbtn, event_monarch_crown_drag, LV_EVENT_PRESSING, (void *)(intptr_t)p);
            lv_obj_add_event_cb(mbtn, event_monarch_crown_drag, LV_EVENT_RELEASED, (void *)(intptr_t)p);
            lv_obj_add_event_cb(mbtn, event_monarch_crown_drag, LV_EVENT_PRESS_LOST, (void *)(intptr_t)p);
            mp_state.monarch_btns[i] = mbtn;
        }

        for (int k = 0; k < 4; k++) {
            lv_obj_t *ol = lv_label_create(panel);
            lv_label_set_text(ol, "40");
            lv_obj_set_style_text_color(ol, lv_color_black(), 0);
            lv_obj_set_style_text_font(ol, &lv_font_montserrat_bold_56, 0);
            lv_obj_align(ol, LV_ALIGN_CENTER, 0, -10);
            mp_state.life_outlines[i][k] = ol;
        }

        life_lbl = lv_label_create(panel);
        lv_label_set_text(life_lbl, "40");
        lv_obj_set_style_text_color(life_lbl, lv_color_white(), 0);
        lv_obj_set_style_text_font(life_lbl, &lv_font_montserrat_bold_56, 0);
        lv_obj_align(life_lbl, LV_ALIGN_CENTER, 0, -10);
        mp_state.life_labels[i] = life_lbl;

        for (int c = 0; c < COUNTER_TYPE_COUNT; c++) {
            create_counter_row(panel, (counter_type_t)c,
                &mp_state.counter_rows[i][c],
                &mp_state.counter_values[i][c], p);
        }

        /* Per-player Chess Clock pill */
        {
            lv_obj_t *cbtn = lv_btn_create(panel);
            lv_obj_remove_style_all(cbtn);
            lv_obj_set_size(cbtn, 72, 22);
            lv_obj_set_style_radius(cbtn, 11, 0);
            lv_obj_set_style_bg_color(cbtn, lv_color_hex(0x141414), 0);
            lv_obj_set_style_bg_opa(cbtn, LV_OPA_70, 0);
            lv_obj_add_flag(cbtn, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_event_cb(cbtn, event_chess_clock_tap, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t)p);
            lv_obj_add_event_cb(cbtn, event_chess_clock_hold, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)p);

            lv_obj_t *clbl = lv_label_create(cbtn);
            lv_label_set_text(clbl, "0:00");
            lv_obj_set_style_text_color(clbl, lv_color_white(), 0);
            lv_obj_set_style_text_font(clbl, &lv_font_montserrat_14, 0);
            lv_obj_center(clbl);

            mp_state.chess_btns[i] = cbtn;
            mp_state.chess_labels[i] = clbl;
        }

        /* Blitz Mode Hourglass counter pill (bottom of player's play area) */
        {
            lv_obj_t *hgb = make_plain_box(panel, 40, 20);
            lv_obj_set_style_radius(hgb, 10, 0);
            lv_obj_set_style_bg_color(hgb, lv_color_hex(0x1C1808), 0);
            lv_obj_set_style_bg_opa(hgb, LV_OPA_80, 0);
            lv_obj_set_style_border_width(hgb, 1, 0);
            lv_obj_set_style_border_color(hgb, lv_color_hex(0xFFD60A), 0);
            lv_obj_add_event_cb(hgb, event_hg_icon_paint, LV_EVENT_DRAW_MAIN, NULL);
            lv_obj_add_flag(hgb, LV_OBJ_FLAG_HIDDEN);
            lv_obj_t *hgl = lv_label_create(hgb);
            lv_label_set_text(hgl, "5");
            lv_obj_set_style_text_color(hgl, lv_color_hex(0xFFD60A), 0);
            lv_obj_set_style_text_font(hgl, &lv_font_montserrat_12, 0);
            lv_obj_align(hgl, LV_ALIGN_RIGHT_MID, -7, 0);
            mp_state.hg_badges[i] = hgb;
            mp_state.hg_labels[i] = hgl;
        }

        /* Cartoony skull overlay covering eliminated player's play area */
        {
            lv_obj_t *sk = make_plain_box(panel, spec_is_wedge(spec) ? 360 : spec->w,
                                          spec_is_wedge(spec) ? 360 : spec->h);
            lv_obj_set_pos(sk, 0, 0);
            lv_obj_add_flag(sk, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_event_cb(sk, event_skull_overlay_paint, LV_EVENT_DRAW_MAIN, (void *)(intptr_t)i);
            mp_state.skull_overlays[i] = sk;
        }

        /* Per-player Monarch / Initiative / Ascend status pill */
        {
            lv_obj_t *sbox = make_plain_box(panel, 76, 18);
            lv_obj_set_style_radius(sbox, 9, 0);
            lv_obj_set_style_bg_color(sbox, lv_color_hex(0xD4AF37), 0);
            lv_obj_set_style_bg_opa(sbox, LV_OPA_COVER, 0);
            lv_obj_add_flag(sbox, LV_OBJ_FLAG_HIDDEN);

            lv_obj_t *slbl = lv_label_create(sbox);
            lv_label_set_text(slbl, "");
            lv_obj_set_style_text_color(slbl, lv_color_black(), 0);
            lv_obj_set_style_text_font(slbl, &lv_font_montserrat_14, 0);
            lv_obj_center(slbl);

            mp_state.status_badges[i] = sbox;
            mp_state.status_labels[i] = slbl;
        }

        /* Active Player Turn Pill (always visible on current player's turn; tap to pass) */
        {
            lv_obj_t *tbtn = lv_btn_create(panel);
            lv_obj_remove_style_all(tbtn);
            lv_obj_set_size(tbtn, 76, 22);
            lv_obj_set_style_radius(tbtn, 11, 0);
            lv_obj_set_style_bg_color(tbtn, lv_color_hex(0x1C1C1E), 0);
            lv_obj_set_style_bg_opa(tbtn, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(tbtn, 1, 0);
            lv_obj_set_style_border_color(tbtn, lv_color_hex(0xFFFFFF), 0);
            lv_obj_set_style_bg_color(tbtn, lv_color_hex(0x2E2E3E), LV_STATE_PRESSED);
            lv_obj_add_flag(tbtn, LV_OBJ_FLAG_HIDDEN);
            ff6_style_pill(tbtn, 6);
        lv_obj_add_event_cb(tbtn, event_turn_pill_tap, LV_EVENT_SHORT_CLICKED, NULL);
            lv_obj_add_event_cb(tbtn, event_turn_pill_hold, LV_EVENT_LONG_PRESSED, NULL);

            lv_obj_t *tlbl = lv_label_create(tbtn);
            lv_label_set_text(tlbl, "Turn 1");
            lv_obj_set_style_text_color(tlbl, lv_color_white(), 0);
            lv_obj_set_style_text_font(tlbl, &lv_font_montserrat_14, 0);
            lv_obj_center(tlbl);

            mp_state.turn_btns[i] = tbtn;
            mp_state.turn_labels[i] = tlbl;
        }

        /* Keep skull overlay permanently topmost within its panel */
        if (mp_state.skull_overlays[i] != NULL) {
            lv_obj_move_foreground(mp_state.skull_overlays[i]);
        }
    }

    if (layout->panel_count > 0 && spec_is_wedge(&layout->panels[0])) {
        /* Transparent overlay that draws the separator lines between
           slices (LV_USE_LINE is disabled, so draw them directly). */
        lv_obj_t *sep = make_plain_box(screen_multiplayer, 360, 360);
        lv_obj_set_pos(sep, 0, 0);
        lv_obj_add_event_cb(sep, event_wedge_separators, LV_EVENT_DRAW_MAIN, NULL);
    }

    /* Gold Selection Border Overlay (renders above panels & separators, non-clickable) */
    selection_border_overlay = make_plain_box(screen_multiplayer, 360, 360);
    lv_obj_set_pos(selection_border_overlay, 0, 0);
    lv_obj_add_event_cb(selection_border_overlay, event_selection_borders_draw, LV_EVENT_DRAW_MAIN, NULL);

    /* ESP-NOW Active-Turn Mako Energy Border Ring (non-clickable perimeter overlay) */
    mp_mako_ring_overlay = make_plain_box(screen_multiplayer, 360, 360);
    lv_obj_set_pos(mp_mako_ring_overlay, 0, 0);
    lv_obj_add_flag(mp_mako_ring_overlay, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(mp_mako_ring_overlay, event_mako_ring_draw, LV_EVENT_DRAW_MAIN, NULL);

    /* Drag-to-Attack vector overlay & badge */
    drag_overlay = make_plain_box(screen_multiplayer, 360, 360);
    lv_obj_set_pos(drag_overlay, 0, 0);
    lv_obj_add_flag(drag_overlay, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(drag_overlay, event_drag_overlay_draw, LV_EVENT_DRAW_MAIN, NULL);

    drag_badge = make_plain_box(screen_multiplayer, 148, 30);
    lv_obj_set_style_radius(drag_badge, 15, 0);
    lv_obj_set_style_bg_color(drag_badge, lv_color_hex(0x141414), 0);
    lv_obj_set_style_bg_opa(drag_badge, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(drag_badge, 2, 0);
    lv_obj_set_style_border_color(drag_badge, lv_color_hex(FF6_CYAN), 0);
    lv_obj_align(drag_badge, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_flag(drag_badge, LV_OBJ_FLAG_HIDDEN);

    drag_badge_lbl = lv_label_create(drag_badge);
    lv_label_set_text(drag_badge_lbl, "");
    lv_obj_set_style_text_color(drag_badge_lbl, lv_color_white(), 0);
    lv_obj_set_style_text_font(drag_badge_lbl, &lv_font_montserrat_14, 0);
    lv_obj_center(drag_badge_lbl);

    /* LifeTap-style circular center hub menu button */
    mp_hub_btn = lv_btn_create(screen_multiplayer);
    lv_obj_remove_style_all(mp_hub_btn);
    lv_obj_set_size(mp_hub_btn, 64, 64);
    lv_obj_set_ext_click_area(mp_hub_btn, 14);
    lv_obj_set_style_radius(mp_hub_btn, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(mp_hub_btn, lv_color_hex(0x1C1C1E), 0);
    lv_obj_set_style_bg_opa(mp_hub_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(mp_hub_btn, 2, 0);
    lv_obj_set_style_border_color(mp_hub_btn, lv_color_hex(0x38383A), 0);
    lv_obj_set_style_bg_color(mp_hub_btn, lv_color_hex(0x282834), LV_STATE_PRESSED);
    lv_obj_align(mp_hub_btn, LV_ALIGN_CENTER, 0, 0);
    ff6_style_hub(mp_hub_btn);
    {
        lv_obj_t *crys = lv_img_create(mp_hub_btn);
        lv_img_set_src(crys, &ff6_img_crystal);
        lv_obj_center(crys);
        lv_obj_clear_flag(crys, LV_OBJ_FLAG_CLICKABLE);
    }
    lv_obj_add_event_cb(mp_hub_btn, event_mp_center_hub_tap, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_add_event_cb(mp_hub_btn, event_mp_center_hub_hold, LV_EVENT_LONG_PRESSED, NULL);

    {
        lv_obj_t *hub_ico = lv_label_create(mp_hub_btn);
        lv_label_set_text(hub_ico, LV_SYMBOL_SETTINGS);
        lv_obj_set_style_text_color(hub_ico, lv_color_white(), 0);
        lv_obj_set_style_text_font(hub_ico, &lv_font_montserrat_22, 0);
        lv_obj_center(hub_ico);
    }

    /* Bottom-docked Floating Quick-Undo Pill (keeps center Settings hub unobstructed) */
    mp_undo_pill = lv_btn_create(screen_multiplayer);
    lv_obj_remove_style_all(mp_undo_pill);
    lv_obj_set_size(mp_undo_pill, 136, 26);
    lv_obj_set_style_radius(mp_undo_pill, 13, 0);
    lv_obj_set_style_bg_color(mp_undo_pill, lv_color_hex(0x1C1C1E), 0);
    lv_obj_set_style_bg_opa(mp_undo_pill, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(mp_undo_pill, 2, 0);
    lv_obj_set_style_border_color(mp_undo_pill, lv_color_hex(0x30D158), 0);
    lv_obj_align(mp_undo_pill, LV_ALIGN_BOTTOM_MID, 0, -10);
    ff6_style_pill(mp_undo_pill, 6);
    lv_obj_add_flag(mp_undo_pill, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(mp_undo_pill, event_mp_quick_undo, LV_EVENT_CLICKED, NULL);

    mp_undo_pill_lbl = lv_label_create(mp_undo_pill);
    lv_label_set_text(mp_undo_pill_lbl, LV_SYMBOL_REFRESH " Undo");
    lv_obj_set_style_text_color(mp_undo_pill_lbl, lv_color_white(), 0);
    lv_obj_set_style_text_font(mp_undo_pill_lbl, &lv_font_montserrat_14, 0);
    lv_obj_center(mp_undo_pill_lbl);

    /* Quick Combat Popup Card (appears when Drag-to-Attack lands on an opponent) */
    combat_modal = make_plain_box(screen_multiplayer, 240, 210);
    lv_obj_set_style_radius(combat_modal, 22, 0);
    lv_obj_set_style_bg_color(combat_modal, lv_color_hex(0x1C1C1E), 0);
    lv_obj_set_style_bg_opa(combat_modal, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(combat_modal, 2, 0);
    lv_obj_set_style_border_color(combat_modal, lv_color_hex(FF6_CYAN), 0);
    lv_obj_align(combat_modal, LV_ALIGN_CENTER, 0, 0);
    ff6_style_window(combat_modal, 10);
    lv_obj_add_flag(combat_modal, LV_OBJ_FLAG_HIDDEN | LV_OBJ_FLAG_CLICKABLE);

    combat_title_lbl = lv_label_create(combat_modal);
    lv_label_set_text(combat_title_lbl, "P1 -> P2");
    lv_obj_set_style_text_color(combat_title_lbl, lv_color_white(), 0);
    lv_obj_set_style_text_font(combat_title_lbl, &lv_font_montserrat_16, 0);
    lv_obj_align(combat_title_lbl, LV_ALIGN_TOP_MID, 0, 12);

    /* Damage stepper row: [-1]  [Damage]  [+1]  [+5] */
    {
        lv_obj_t *b_m1 = lv_btn_create(combat_modal);
        lv_obj_remove_style_all(b_m1);
        lv_obj_set_size(b_m1, 38, 34);
        lv_obj_set_pos(b_m1, 14, 42);
        lv_obj_set_style_radius(b_m1, 10, 0);
        lv_obj_set_style_bg_color(b_m1, lv_color_hex(0x262634), 0);
        lv_obj_set_style_bg_opa(b_m1, LV_OPA_COVER, 0);
        lv_obj_add_event_cb(b_m1, event_combat_delta, LV_EVENT_CLICKED, (void *)(intptr_t)-1);
        lv_obj_t *lm1 = lv_label_create(b_m1);
        lv_label_set_text(lm1, "-1");
        lv_obj_set_style_text_color(lm1, lv_color_white(), 0);
        lv_obj_set_style_text_font(lm1, &lv_font_montserrat_16, 0);
        lv_obj_center(lm1);

        combat_dmg_lbl = lv_label_create(combat_modal);
        lv_label_set_text(combat_dmg_lbl, "1");
        lv_obj_set_style_text_color(combat_dmg_lbl, lv_color_hex(FF6_CYAN), 0);
        lv_obj_set_style_text_font(combat_dmg_lbl, &lv_font_montserrat_32, 0);
        lv_obj_align(combat_dmg_lbl, LV_ALIGN_TOP_MID, -12, 40);

        lv_obj_t *b_p1 = lv_btn_create(combat_modal);
        lv_obj_remove_style_all(b_p1);
        lv_obj_set_size(b_p1, 38, 34);
        lv_obj_set_pos(b_p1, 140, 42);
        lv_obj_set_style_radius(b_p1, 10, 0);
        lv_obj_set_style_bg_color(b_p1, lv_color_hex(0x262634), 0);
        lv_obj_set_style_bg_opa(b_p1, LV_OPA_COVER, 0);
        lv_obj_add_event_cb(b_p1, event_combat_delta, LV_EVENT_CLICKED, (void *)(intptr_t)1);
        lv_obj_t *lp1 = lv_label_create(b_p1);
        lv_label_set_text(lp1, "+1");
        lv_obj_set_style_text_color(lp1, lv_color_white(), 0);
        lv_obj_set_style_text_font(lp1, &lv_font_montserrat_16, 0);
        lv_obj_center(lp1);

        lv_obj_t *b_p5 = lv_btn_create(combat_modal);
        lv_obj_remove_style_all(b_p5);
        lv_obj_set_size(b_p5, 42, 34);
        lv_obj_set_pos(b_p5, 184, 42);
        lv_obj_set_style_radius(b_p5, 10, 0);
        lv_obj_set_style_bg_color(b_p5, lv_color_hex(0x262634), 0);
        lv_obj_set_style_bg_opa(b_p5, LV_OPA_COVER, 0);
        lv_obj_add_event_cb(b_p5, event_combat_delta, LV_EVENT_CLICKED, (void *)(intptr_t)5);
        lv_obj_t *lp5 = lv_label_create(b_p5);
        lv_label_set_text(lp5, "+5");
        lv_obj_set_style_text_color(lp5, lv_color_white(), 0);
        lv_obj_set_style_text_font(lp5, &lv_font_montserrat_16, 0);
        lv_obj_center(lp5);
    }

    /* Quick Combat Modifiers: [Cmndr Dmg] | [Lifelink] */
    combat_cmdr_btn = lv_btn_create(combat_modal);
    lv_obj_remove_style_all(combat_cmdr_btn);
    lv_obj_set_size(combat_cmdr_btn, 102, 36);
    lv_obj_set_pos(combat_cmdr_btn, 14, 90);
    lv_obj_set_style_radius(combat_cmdr_btn, 12, 0);
    lv_obj_set_style_bg_color(combat_cmdr_btn, lv_color_hex(0x1E1E28), 0);
    lv_obj_set_style_bg_opa(combat_cmdr_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(combat_cmdr_btn, 1, 0);
    lv_obj_set_style_border_color(combat_cmdr_btn, lv_color_hex(0x38383A), 0);
    lv_obj_add_event_cb(combat_cmdr_btn, event_combat_toggle_cmdr, LV_EVENT_CLICKED, NULL);
    {
        lv_obj_t *lc = lv_label_create(combat_cmdr_btn);
        lv_label_set_text(lc, "Cmndr Dmg");
        lv_obj_set_style_text_color(lc, lv_color_white(), 0);
        lv_obj_set_style_text_font(lc, &lv_font_montserrat_14, 0);
        lv_obj_center(lc);
    }

    combat_link_btn = lv_btn_create(combat_modal);
    lv_obj_remove_style_all(combat_link_btn);
    lv_obj_set_size(combat_link_btn, 102, 36);
    lv_obj_set_pos(combat_link_btn, 124, 90);
    lv_obj_set_style_radius(combat_link_btn, 12, 0);
    lv_obj_set_style_bg_color(combat_link_btn, lv_color_hex(0x1E1E28), 0);
    lv_obj_set_style_bg_opa(combat_link_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(combat_link_btn, 1, 0);
    lv_obj_set_style_border_color(combat_link_btn, lv_color_hex(0x38383A), 0);
    lv_obj_add_event_cb(combat_link_btn, event_combat_toggle_lifelink, LV_EVENT_CLICKED, NULL);
    {
        lv_obj_t *ll = lv_label_create(combat_link_btn);
        lv_label_set_text(ll, "Lifelink");
        lv_obj_set_style_text_color(ll, lv_color_white(), 0);
        lv_obj_set_style_text_font(ll, &lv_font_montserrat_14, 0);
        lv_obj_center(ll);
    }

    /* Action Buttons: [Cancel] | [Deal!] */
    {
        lv_obj_t *b_can = lv_btn_create(combat_modal);
        lv_obj_remove_style_all(b_can);
        lv_obj_set_size(b_can, 96, 38);
        lv_obj_set_pos(b_can, 14, 146);
        lv_obj_set_style_radius(b_can, 14, 0);
        lv_obj_set_style_bg_color(b_can, lv_color_hex(0x282834), 0);
        lv_obj_set_style_bg_opa(b_can, LV_OPA_COVER, 0);
        lv_obj_add_event_cb(b_can, event_combat_cancel, LV_EVENT_CLICKED, NULL);
        lv_obj_t *lcan = lv_label_create(b_can);
        lv_label_set_text(lcan, "Cancel");
        lv_obj_set_style_text_color(lcan, lv_color_white(), 0);
        lv_obj_set_style_text_font(lcan, &lv_font_montserrat_14, 0);
        lv_obj_center(lcan);

        lv_obj_t *b_ok = lv_btn_create(combat_modal);
        lv_obj_remove_style_all(b_ok);
        lv_obj_set_size(b_ok, 108, 38);
        lv_obj_set_pos(b_ok, 118, 146);
        lv_obj_set_style_radius(b_ok, 14, 0);
        lv_obj_set_style_bg_color(b_ok, lv_color_hex(FF6_WIN_ELEV_TOP), 0);
        lv_obj_set_style_bg_grad_color(b_ok, lv_color_hex(FF6_WIN_ELEV_BOT), 0);
        lv_obj_set_style_bg_grad_dir(b_ok, LV_GRAD_DIR_VER, 0);
        lv_obj_set_style_bg_opa(b_ok, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(b_ok, 1, 0);
        lv_obj_set_style_border_color(b_ok, lv_color_hex(FF6_CYAN), 0);
        lv_obj_add_event_cb(b_ok, event_combat_apply, LV_EVENT_CLICKED, NULL);
        lv_obj_t *lok = lv_label_create(b_ok);
        lv_label_set_text(lok, "Deal Damage");
        lv_obj_set_style_text_color(lok, lv_color_white(), 0);
        lv_obj_set_style_text_font(lok, &lv_font_montserrat_14, 0);
        lv_obj_center(lok);
    }

    /* Quick Counter Edit Popup Card (appears on press-and-hold of Poison / Storm icon) */
    counter_modal = make_plain_box(screen_multiplayer, 232, 186);
    lv_obj_set_style_radius(counter_modal, 22, 0);
    lv_obj_set_style_bg_color(counter_modal, lv_color_hex(0x1C1C1E), 0);
    lv_obj_set_style_bg_opa(counter_modal, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(counter_modal, 2, 0);
    lv_obj_set_style_border_color(counter_modal, lv_color_hex(0x30D158), 0);
    lv_obj_align(counter_modal, LV_ALIGN_CENTER, 0, 0);
    ff6_style_window(counter_modal, 10);
    lv_obj_add_flag(counter_modal, LV_OBJ_FLAG_HIDDEN | LV_OBJ_FLAG_CLICKABLE);

    counter_modal_title_lbl = lv_label_create(counter_modal);
    lv_label_set_text(counter_modal_title_lbl, "P1  Poison");
    lv_obj_set_style_text_color(counter_modal_title_lbl, lv_color_white(), 0);
    lv_obj_set_style_text_font(counter_modal_title_lbl, &lv_font_montserrat_16, 0);
    lv_obj_align(counter_modal_title_lbl, LV_ALIGN_TOP_MID, 0, 14);

    {
        lv_obj_t *bm1 = lv_btn_create(counter_modal);
        lv_obj_remove_style_all(bm1);
        lv_obj_set_size(bm1, 40, 38);
        lv_obj_set_pos(bm1, 12, 48);
        lv_obj_set_style_radius(bm1, 12, 0);
        lv_obj_set_style_bg_color(bm1, lv_color_hex(0x2C2C2E), 0);
        lv_obj_set_style_bg_opa(bm1, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(bm1, lv_color_hex(0x3A3A3C), LV_STATE_PRESSED);
        lv_obj_add_event_cb(bm1, event_counter_modal_delta, LV_EVENT_CLICKED, (void *)(intptr_t)-1);
        lv_obj_t *lm1 = lv_label_create(bm1);
        lv_label_set_text(lm1, "-1");
        lv_obj_set_style_text_color(lm1, lv_color_white(), 0);
        lv_obj_set_style_text_font(lm1, &lv_font_montserrat_16, 0);
        lv_obj_center(lm1);

        counter_modal_val_lbl = lv_label_create(counter_modal);
        lv_label_set_text(counter_modal_val_lbl, "0");
        lv_obj_set_style_text_color(counter_modal_val_lbl, lv_color_hex(0x30D158), 0);
        lv_obj_set_style_text_font(counter_modal_val_lbl, &lv_font_montserrat_32, 0);
        lv_obj_align(counter_modal_val_lbl, LV_ALIGN_TOP_MID, -14, 48);

        lv_obj_t *bp1 = lv_btn_create(counter_modal);
        lv_obj_remove_style_all(bp1);
        lv_obj_set_size(bp1, 40, 38);
        lv_obj_set_pos(bp1, 132, 48);
        lv_obj_set_style_radius(bp1, 12, 0);
        lv_obj_set_style_bg_color(bp1, lv_color_hex(0x2C2C2E), 0);
        lv_obj_set_style_bg_opa(bp1, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(bp1, lv_color_hex(0x3A3A3C), LV_STATE_PRESSED);
        lv_obj_add_event_cb(bp1, event_counter_modal_delta, LV_EVENT_CLICKED, (void *)(intptr_t)1);
        lv_obj_t *lp1 = lv_label_create(bp1);
        lv_label_set_text(lp1, "+1");
        lv_obj_set_style_text_color(lp1, lv_color_white(), 0);
        lv_obj_set_style_text_font(lp1, &lv_font_montserrat_16, 0);
        lv_obj_center(lp1);

        lv_obj_t *bp5 = lv_btn_create(counter_modal);
        lv_obj_remove_style_all(bp5);
        lv_obj_set_size(bp5, 42, 38);
        lv_obj_set_pos(bp5, 178, 48);
        lv_obj_set_style_radius(bp5, 12, 0);
        lv_obj_set_style_bg_color(bp5, lv_color_hex(0x2C2C2E), 0);
        lv_obj_set_style_bg_opa(bp5, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(bp5, lv_color_hex(0x3A3A3C), LV_STATE_PRESSED);
        lv_obj_add_event_cb(bp5, event_counter_modal_delta, LV_EVENT_CLICKED, (void *)(intptr_t)5);
        lv_obj_t *lp5 = lv_label_create(bp5);
        lv_label_set_text(lp5, "+5");
        lv_obj_set_style_text_color(lp5, lv_color_white(), 0);
        lv_obj_set_style_text_font(lp5, &lv_font_montserrat_16, 0);
        lv_obj_center(lp5);

        lv_obj_t *chint = lv_label_create(counter_modal);
        lv_label_set_text(chint, "Tap or turn knob (0 clears)");
        lv_obj_set_style_text_color(chint, lv_color_hex(0x98989F), 0);
        lv_obj_set_style_text_font(chint, &lv_font_montserrat_12, 0);
        lv_obj_align(chint, LV_ALIGN_TOP_MID, 0, 98);

        lv_obj_t *bcan = lv_btn_create(counter_modal);
        lv_obj_remove_style_all(bcan);
        lv_obj_set_size(bcan, 96, 38);
        lv_obj_set_pos(bcan, 14, 130);
        lv_obj_set_style_radius(bcan, 14, 0);
        lv_obj_set_style_bg_color(bcan, lv_color_hex(0x2C2C2E), 0);
        lv_obj_set_style_bg_opa(bcan, LV_OPA_COVER, 0);
        lv_obj_add_event_cb(bcan, event_counter_modal_cancel, LV_EVENT_CLICKED, NULL);
        lv_obj_t *lcan = lv_label_create(bcan);
        lv_label_set_text(lcan, "Cancel");
        lv_obj_set_style_text_color(lcan, lv_color_white(), 0);
        lv_obj_set_style_text_font(lcan, &lv_font_montserrat_14, 0);
        lv_obj_center(lcan);

        counter_modal_apply_btn = lv_btn_create(counter_modal);
        lv_obj_remove_style_all(counter_modal_apply_btn);
        lv_obj_set_size(counter_modal_apply_btn, 102, 38);
        lv_obj_set_pos(counter_modal_apply_btn, 116, 130);
        lv_obj_set_style_radius(counter_modal_apply_btn, 14, 0);
        lv_obj_set_style_bg_color(counter_modal_apply_btn, lv_color_hex(0x30D158), 0);
        lv_obj_set_style_bg_opa(counter_modal_apply_btn, LV_OPA_COVER, 0);
        lv_obj_add_event_cb(counter_modal_apply_btn, event_counter_modal_apply, LV_EVENT_CLICKED, NULL);
        lv_obj_t *lap = lv_label_create(counter_modal_apply_btn);
        lv_label_set_text(lap, "Apply");
        lv_obj_set_style_text_color(lap, lv_color_black(), 0);
        lv_obj_set_style_text_font(lap, &lv_font_montserrat_14, 0);
        lv_obj_center(lap);
    }

    /* Post-Game Action Pills: [Rematch!]  (hub)  [Remake] along the center equator */
    mp_rematch_pill = lv_btn_create(screen_multiplayer);
    lv_obj_remove_style_all(mp_rematch_pill);
    lv_obj_set_size(mp_rematch_pill, 100, 34);
    lv_obj_set_pos(mp_rematch_pill, 56, 163);
    lv_obj_set_style_radius(mp_rematch_pill, 17, 0);
    lv_obj_set_style_bg_color(mp_rematch_pill, lv_color_hex(0x30D158), 0);
    lv_obj_set_style_bg_opa(mp_rematch_pill, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(mp_rematch_pill, 2, 0);
    lv_obj_set_style_border_color(mp_rematch_pill, lv_color_black(), 0);
    lv_obj_set_style_bg_color(mp_rematch_pill, lv_color_hex(0x24A847), LV_STATE_PRESSED);
    lv_obj_add_flag(mp_rematch_pill, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(mp_rematch_pill, event_mp_rematch, LV_EVENT_CLICKED, NULL);
    {
        lv_obj_t *lrm = lv_label_create(mp_rematch_pill);
        lv_label_set_text(lrm, LV_SYMBOL_REFRESH " Rematch!");
        lv_obj_set_style_text_color(lrm, lv_color_black(), 0);
        lv_obj_set_style_text_font(lrm, &lv_font_montserrat_12, 0);
        lv_obj_center(lrm);
    }

    mp_remake_pill = lv_btn_create(screen_multiplayer);
    lv_obj_remove_style_all(mp_remake_pill);
    lv_obj_set_size(mp_remake_pill, 100, 34);
    lv_obj_set_pos(mp_remake_pill, 204, 163);
    lv_obj_set_style_radius(mp_remake_pill, 17, 0);
    lv_obj_set_style_bg_color(mp_remake_pill, lv_color_hex(0x1C1C1E), 0);
    lv_obj_set_style_bg_opa(mp_remake_pill, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(mp_remake_pill, 2, 0);
    lv_obj_set_style_border_color(mp_remake_pill, lv_color_hex(0x0A84FF), 0);
    lv_obj_set_style_bg_color(mp_remake_pill, lv_color_hex(0x2C2C2E), LV_STATE_PRESSED);
    lv_obj_add_flag(mp_remake_pill, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(mp_remake_pill, event_mp_remake, LV_EVENT_CLICKED, NULL);
    {
        lv_obj_t *lmk = lv_label_create(mp_remake_pill);
        lv_label_set_text(lmk, LV_SYMBOL_HOME " Remake");
        lv_obj_set_style_text_color(lmk, lv_color_hex(0x0A84FF), 0);
        lv_obj_set_style_text_font(lmk, &lv_font_montserrat_12, 0);
        lv_obj_center(lmk);
    }

    /* Full-screen Win Celebration Confetti Overlay & Floating Banner (non-blocking) */
    confetti_overlay = make_plain_box(screen_multiplayer, 360, 360);
    lv_obj_set_pos(confetti_overlay, 0, 0);
    lv_obj_add_flag(confetti_overlay, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(confetti_overlay, event_confetti_overlay_draw, LV_EVENT_DRAW_MAIN, NULL);

    confetti_banner = make_plain_box(screen_multiplayer, 184, 34);
    lv_obj_set_style_radius(confetti_banner, 17, 0);
    lv_obj_set_style_bg_color(confetti_banner, lv_color_hex(0xFFD60A), 0);
    lv_obj_set_style_bg_opa(confetti_banner, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(confetti_banner, 2, 0);
    lv_obj_set_style_border_color(confetti_banner, lv_color_white(), 0);
    lv_obj_align(confetti_banner, LV_ALIGN_CENTER, 0, -40);
    lv_obj_add_flag(confetti_banner, LV_OBJ_FLAG_HIDDEN);

    confetti_banner_lbl = lv_label_create(confetti_banner);
    lv_label_set_text(confetti_banner_lbl, "Winner!");
    lv_obj_set_style_text_color(confetti_banner_lbl, lv_color_black(), 0);
    lv_obj_set_style_text_font(confetti_banner_lbl, &lv_font_montserrat_16, 0);
    lv_obj_center(confetti_banner_lbl);

    /* Tappable Sun/Moon Day/Night button on right center equator (accessible to all players) */
    mp_day_night_btn = lv_btn_create(screen_multiplayer);
    lv_obj_remove_style_all(mp_day_night_btn);
    lv_obj_clear_flag(mp_day_night_btn, LV_OBJ_FLAG_PRESS_LOCK);
    lv_obj_set_size(mp_day_night_btn, 32, 32);
    lv_obj_set_ext_click_area(mp_day_night_btn, 6);
    lv_obj_set_style_radius(mp_day_night_btn, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(mp_day_night_btn, lv_color_hex(0x3A2800), 0);
    lv_obj_set_style_bg_opa(mp_day_night_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(mp_day_night_btn, 2, 0);
    lv_obj_set_style_border_color(mp_day_night_btn, lv_color_hex(0xFFD60A), 0);
    lv_obj_align(mp_day_night_btn, LV_ALIGN_CENTER, 48, 0);
    lv_obj_add_flag(mp_day_night_btn, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(mp_day_night_btn, event_day_night_btn_draw, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(mp_day_night_btn, event_day_night_tap, LV_EVENT_CLICKED, NULL);

    /* Floating Monarch Crown Drag-to-Transfer Overlay */
    monarch_drag_overlay = make_plain_box(screen_multiplayer, 360, 360);
    lv_obj_set_pos(monarch_drag_overlay, 0, 0);
    lv_obj_add_flag(monarch_drag_overlay, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(monarch_drag_overlay, event_monarch_drag_overlay_draw, LV_EVENT_DRAW_MAIN, NULL);

    /* Monarch End-of-Turn Big Card-Drawn-From-Deck Animation Overlay */
    monarch_draw_overlay = make_plain_box(screen_multiplayer, 360, 360);
    lv_obj_set_pos(monarch_draw_overlay, 0, 0);
    lv_obj_add_flag(monarch_draw_overlay, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(monarch_draw_overlay, event_monarch_draw_anim_paint, LV_EVENT_DRAW_MAIN, NULL);

    monarch_draw_lbl = lv_label_create(screen_multiplayer);
    lv_label_set_text(monarch_draw_lbl, "DRAW!");
    lv_obj_set_width(monarch_draw_lbl, 44);
    lv_obj_set_style_text_align(monarch_draw_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(monarch_draw_lbl, lv_color_hex(0xFFD60A), 0);
    lv_obj_set_style_text_font(monarch_draw_lbl, &lv_font_montserrat_12, 0);
    lv_obj_clear_flag(monarch_draw_lbl, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(monarch_draw_lbl, LV_OBJ_FLAG_HIDDEN);

    hg_break_overlay = make_plain_box(screen_multiplayer, 360, 360);
    lv_obj_set_pos(hg_break_overlay, 0, 0);
    lv_obj_add_flag(hg_break_overlay, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(hg_break_overlay, event_hg_break_paint, LV_EVENT_DRAW_MAIN, NULL);

    hg_break_lbl = lv_label_create(screen_multiplayer);
    lv_label_set_text(hg_break_lbl, "+30s");
    lv_obj_set_width(hg_break_lbl, 48);
    lv_obj_set_style_text_align(hg_break_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(hg_break_lbl, lv_color_hex(0xFFD60A), 0);
    lv_obj_set_style_text_font(hg_break_lbl, &lv_font_montserrat_14, 0);
    lv_obj_clear_flag(hg_break_lbl, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(hg_break_lbl, LV_OBJ_FLAG_HIDDEN);

    mp_battery_icon = add_low_battery_icon(screen_multiplayer);

    /* Establish fixed canonical Z-order once so refresh_multiplayer_ui() never
       ping-pongs lv_obj_move_foreground() on 360x360 overlays every tick. */
    if (selection_border_overlay != NULL) lv_obj_move_foreground(selection_border_overlay);
    if (mp_mako_ring_overlay != NULL)     lv_obj_move_foreground(mp_mako_ring_overlay);
    if (mp_rematch_pill != NULL)          lv_obj_move_foreground(mp_rematch_pill);
    if (mp_remake_pill != NULL)           lv_obj_move_foreground(mp_remake_pill);
    if (mp_undo_pill != NULL)             lv_obj_move_foreground(mp_undo_pill);
    if (mp_day_night_btn != NULL)         lv_obj_move_foreground(mp_day_night_btn);
    if (mp_hub_btn != NULL)               lv_obj_move_foreground(mp_hub_btn);
    if (drag_overlay != NULL)             lv_obj_move_foreground(drag_overlay);
    if (drag_badge != NULL)               lv_obj_move_foreground(drag_badge);
    if (monarch_drag_overlay != NULL)     lv_obj_move_foreground(monarch_drag_overlay);
    if (monarch_draw_overlay != NULL)     lv_obj_move_foreground(monarch_draw_overlay);
    if (monarch_draw_lbl != NULL)         lv_obj_move_foreground(monarch_draw_lbl);
    if (hg_break_overlay != NULL)         lv_obj_move_foreground(hg_break_overlay);
    if (hg_break_lbl != NULL)             lv_obj_move_foreground(hg_break_lbl);
    if (combat_modal != NULL)             lv_obj_move_foreground(combat_modal);
    if (counter_modal != NULL)            lv_obj_move_foreground(counter_modal);
    if (confetti_overlay != NULL)         lv_obj_move_foreground(confetti_overlay);
    if (confetti_banner != NULL)          lv_obj_move_foreground(confetti_banner);
    if (mp_battery_icon != NULL)          lv_obj_move_foreground(mp_battery_icon);

    refresh_multiplayer_ui();
}

/* ---------- screen lifecycle ---------- */
void build_multiplayer_screen(void)
{
    screen_multiplayer = lv_obj_create(NULL);
    lv_obj_set_size(screen_multiplayer, 360, 360);
    ff6_style_screen(screen_multiplayer);
    lv_obj_set_style_border_width(screen_multiplayer, 0, 0);
    lv_obj_set_scrollbar_mode(screen_multiplayer, LV_SCROLLBAR_MODE_OFF);

    rebuild_multiplayer_layout(nvs_get_players_to_track());
}

