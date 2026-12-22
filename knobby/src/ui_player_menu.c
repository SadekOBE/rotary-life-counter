#include "ui_player_menu.h"
#if !defined(SIMULATOR) && !defined(__EMSCRIPTEN__)
#include "../knobby_audio.h"
#else
static inline void knobby_audio_play(int sfx) { (void)sfx; }
#define SFX_MENU_NAV 2
#endif
#include "ff6_theme.h"
#include "damage_log.h"
#include "game.h"
#include "rename.h"
#include "settings.h"
#include "storage.h"
#include "ui_1p.h"
#include "profiles.h"

// ---------- screens ----------
lv_obj_t *screen_player_menu = NULL;
lv_obj_t *screen_player_all_damage = NULL;
lv_obj_t *screen_counter_menu = NULL;
lv_obj_t *screen_counter_edit = NULL;
lv_obj_t *screen_eliminated_player_menu = NULL;
lv_obj_t *screen_player_color_menu = NULL;
lv_obj_t *screen_player_color_picker = NULL;

// ---------- widgets ----------
static lv_obj_t *label_all_damage_title = NULL;
static lv_obj_t *label_all_damage_value = NULL;
static lv_obj_t *label_all_damage_hint = NULL;
static lv_obj_t *cb_include_myself = NULL;
static lv_obj_t *cb_all_dmg_lifelink = NULL;
static lv_obj_t *label_counter_edit_title = NULL;
static lv_obj_t *label_counter_edit_value = NULL;
static lv_obj_t *label_counter_edit_hint = NULL;
static lv_obj_t *label_counter_edit_icon = NULL;
static lv_obj_t *label_counter_edit_delta = NULL;

// ---------- forward declarations ----------
static void open_all_damage_screen(void);
static void open_counter_edit_screen(counter_type_t type);

// ---------- refresh ----------
static int count_all_damage_targets(bool include_myself) {
  int i;
  int cnt = 0;
  int track = nvs_get_players_to_track();
  for (i = 0; i < track && i < MAX_DISPLAY_PLAYERS; i++) {
    if (player_eliminated[i]) continue;
    if (i == menu_player && !include_myself) continue;
    cnt++;
  }
  return cnt;
}

void refresh_all_damage_ui(void) {
  char buf[48];
  bool include_myself = false;
  bool has_lifelink = false;

  if (cb_include_myself != NULL) {
    include_myself = lv_obj_has_state(cb_include_myself, LV_STATE_CHECKED);
  }
  if (cb_all_dmg_lifelink != NULL) {
    has_lifelink = lv_obj_has_state(cb_all_dmg_lifelink, LV_STATE_CHECKED);
  }

  if (label_all_damage_title != NULL) {
    lv_label_set_text(label_all_damage_title, include_myself ? "All Players" : "All Opponents");
  }

  if (label_all_damage_value != NULL) {
    snprintf(buf, sizeof(buf), "Damage: %d", all_damage_value);
    lv_label_set_text(label_all_damage_value, buf);
  }

  if (cb_all_dmg_lifelink != NULL) {
    int targets = count_all_damage_targets(include_myself);
    int gain = all_damage_value * targets;
    if (has_lifelink && gain > 0) {
      snprintf(buf, sizeof(buf), "Lifelink (+%d)", gain);
    } else {
      snprintf(buf, sizeof(buf), "Lifelink");
    }
    lv_checkbox_set_text(cb_all_dmg_lifelink, buf);
    lv_obj_set_style_text_color(cb_all_dmg_lifelink,
        has_lifelink ? lv_color_hex(0x30D158) : lv_color_white(), 0);
  }

  if (label_all_damage_hint != NULL) {
    int targets = count_all_damage_targets(include_myself);
    int gain = all_damage_value * targets;
    if (has_lifelink && gain > 0) {
      int net = include_myself ? (gain - all_damage_value) : gain;
      snprintf(buf, sizeof(buf), "%s gains %+d life", player_names[menu_player], net);
      lv_label_set_text(label_all_damage_hint, buf);
      lv_obj_set_style_text_color(label_all_damage_hint, lv_color_hex(0x30D158), 0);
    } else {
      lv_label_set_text(label_all_damage_hint, "Turn knob, then apply");
      lv_obj_set_style_text_color(label_all_damage_hint, lv_color_hex(0x7A7A7A), 0);
    }
  }
}

void refresh_counter_edit_ui(void) {
  char title_buf[48];
  char value_buf[16];
  const counter_definition_t *definition =
      get_counter_definition(counter_edit_type);

  if (definition == NULL)
    return;

  if (label_counter_edit_icon != NULL) {
    if (definition->icon_text != NULL) {
      const lv_font_t *icon_font = (counter_edit_type == COUNTER_TYPE_POISON)
                                       ? &mana_poison_icon_bold_16
                                       : &mana_counter_icons_16;
      lv_label_set_text(label_counter_edit_icon, definition->icon_text);
      lv_obj_set_style_text_font(label_counter_edit_icon, icon_font, 0);
    } else {
      lv_label_set_text(label_counter_edit_icon,
                        definition->badge_text ? definition->badge_text : "");
      lv_obj_set_style_text_font(label_counter_edit_icon, &lv_font_montserrat_22, 0);
    }
  }

  if (label_counter_edit_title != NULL) {
    snprintf(title_buf, sizeof(title_buf), "%s\n%s", player_names[menu_player],
             definition->display_name);
    lv_label_set_text(label_counter_edit_title, title_buf);
  }

  if (label_counter_edit_value != NULL) {
    snprintf(value_buf, sizeof(value_buf), "%d", counter_edit_value);
    lv_label_set_text(label_counter_edit_value, value_buf);
  }

  if (label_counter_edit_delta != NULL) {
    int delta = counter_edit_pending_delta();

    if (delta != 0) {
      /* Undialed knob delta, annotated above the (already-updated) count:
         life-screen colors, green up, red down. */
      snprintf(value_buf, sizeof(value_buf), "%+d", delta);
      lv_label_set_text(label_counter_edit_delta, value_buf);
      lv_obj_set_style_text_color(label_counter_edit_delta,
                                  (delta > 0) ? lv_color_hex(0x30D158)
                                              : lv_color_hex(0xFF1744),
                                  0);
      lv_obj_clear_flag(label_counter_edit_delta, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_add_flag(label_counter_edit_delta, LV_OBJ_FLAG_HIDDEN);
    }
  }
}

// ---------- navigation ----------
void open_player_menu(int player_index) {
  knobby_audio_play(SFX_MENU_NAV);
  menu_player = player_index;
  load_screen_if_needed(screen_player_menu);
}

static lv_obj_t *btn_status_monarch = NULL;
static lv_obj_t *btn_status_initiative = NULL;
static lv_obj_t *btn_status_day_night = NULL;
static lv_obj_t *lbl_status_day_night = NULL;
static lv_obj_t *lbl_counter_tile_val[COUNTER_TYPE_COUNT] = {NULL};

static void refresh_counter_menu_statuses(void) {
  if (btn_status_monarch != NULL) {
    bool active = (monarch_player == menu_player);
    lv_obj_set_style_bg_color(btn_status_monarch,
                              active ? lv_color_hex(0xD4AF37) : lv_color_hex(FF6_WIN_TOP), 0);
  }
  if (btn_status_initiative != NULL) {
    bool active = (initiative_player == menu_player);
    lv_obj_set_style_bg_color(btn_status_initiative,
                              active ? lv_color_hex(0x00897B) : lv_color_hex(FF6_WIN_TOP), 0);
  }
  if (btn_status_day_night != NULL && lbl_status_day_night != NULL) {
    if (day_night_state == DAY_NIGHT_DAY) {
      lv_label_set_text(lbl_status_day_night, "Day");
      lv_obj_set_style_bg_color(btn_status_day_night, lv_color_hex(0xF9A825), 0);
    } else if (day_night_state == DAY_NIGHT_NIGHT) {
      lv_label_set_text(lbl_status_day_night, "Night");
      lv_obj_set_style_bg_color(btn_status_day_night, lv_color_hex(0x283593), 0);
    } else {
      lv_label_set_text(lbl_status_day_night, "Day/Night");
      lv_obj_set_style_bg_color(btn_status_day_night, lv_color_hex(FF6_WIN_TOP), 0);
    }
  }
  for (int i = 0; i < COUNTER_TYPE_COUNT; i++) {
    if (lbl_counter_tile_val[i] != NULL) {
      int v = get_counter_value(menu_player, (counter_type_t)i);
      if (v > 0) {
        char vbuf[12];
        snprintf(vbuf, sizeof(vbuf), "%d", v);
        lv_label_set_text(lbl_counter_tile_val[i], vbuf);
        lv_obj_clear_flag(lbl_counter_tile_val[i], LV_OBJ_FLAG_HIDDEN);
      } else {
        lv_obj_add_flag(lbl_counter_tile_val[i], LV_OBJ_FLAG_HIDDEN);
      }
    }
  }
}

void open_counter_menu(void) {
  refresh_counter_menu_statuses();
  load_screen_if_needed(screen_counter_menu);
}

static void open_all_damage_screen(void) {
  all_damage_value = 0;
  if (cb_include_myself != NULL) {
    char cb_buf[64];
    snprintf(cb_buf, sizeof(cb_buf), "Include myself (%s)", player_names[menu_player]);
    lv_checkbox_set_text(cb_include_myself, cb_buf);
    lv_obj_clear_state(cb_include_myself, LV_STATE_CHECKED);
  }
  if (cb_all_dmg_lifelink != NULL) {
    lv_obj_clear_state(cb_all_dmg_lifelink, LV_STATE_CHECKED);
  }
  refresh_all_damage_ui();
  load_screen_if_needed(screen_player_all_damage);
}

static void open_counter_edit_screen(counter_type_t type) {
  begin_counter_edit(menu_player, type);
  refresh_counter_edit_ui();
  load_screen_if_needed(screen_counter_edit);
}

// ---------- events ----------
static void event_menu_rename(lv_event_t *e) {
  (void)e;
  open_rename_screen();
}

static void event_menu_rename_all(lv_event_t *e) {
  (void)e;
  open_rename_all_screen();
  lv_indev_wait_release(lv_indev_get_act());
}

static void event_menu_cmd_damage(lv_event_t *e) {
  (void)e;
  prepare_cmd_damage_for_player(menu_player);
  open_select_screen();
}

static void event_menu_all_damage(lv_event_t *e) {
  (void)e;
  open_all_damage_screen();
}

static void event_menu_counters(lv_event_t *e) {
  (void)e;
  open_counter_menu();
}

static void event_eliminated_undo(lv_event_t *e) {
  (void)e;
  if (elimination_action_available(menu_player)) {
    undo_elimination_action(menu_player);
  } else {
    manual_uneliminate_player(menu_player);
  }
  back_to_main();
}

static void event_menu_eliminate(lv_event_t *e) {
  (void)e;
  manual_eliminate_player(menu_player);
  back_to_main();
  lv_indev_wait_release(lv_indev_get_act());
}

static void event_counter_select(lv_event_t *e) {
  counter_type_t type = (counter_type_t)(intptr_t)lv_event_get_user_data(e);
  open_counter_edit_screen(type);
}

static void event_toggle_monarch(lv_event_t *e) {
  (void)e;
  set_monarch_player(menu_player);
  refresh_counter_menu_statuses();
}

static void event_toggle_initiative(lv_event_t *e) {
  (void)e;
  set_initiative_player(menu_player);
  refresh_counter_menu_statuses();
}

static void event_cycle_day_night(lv_event_t *e) {
  (void)e;
  cycle_day_night();
  refresh_counter_menu_statuses();
}



static void event_all_damage_apply(lv_event_t *e) {
  int i;
  int track = nvs_get_players_to_track();
  int hit_count = 0;
  bool include_myself = false;
  bool has_lifelink = false;

  (void)e;

  if (all_damage_value <= 0) {
    back_to_main();
    return;
  }

  if (cb_include_myself != NULL) {
    include_myself = lv_obj_has_state(cb_include_myself, LV_STATE_CHECKED);
  }
  if (cb_all_dmg_lifelink != NULL) {
    has_lifelink = lv_obj_has_state(cb_all_dmg_lifelink, LV_STATE_CHECKED);
  }

  for (i = 0; i < track && i < MAX_DISPLAY_PLAYERS; i++) {
    if (player_eliminated[i]) continue;
    if (i == menu_player) {
      if (include_myself) hit_count++;
      continue;
    }
    hit_count++;
    apply_life_delta(i, -all_damage_value);
  }

  /* Apply caster's self-damage and lifelink simultaneously per MTG rules */
  if (menu_player >= 0 && menu_player < MAX_DISPLAY_PLAYERS && !player_eliminated[menu_player]) {
    int self_delta = 0;
    if (include_myself) self_delta -= all_damage_value;
    if (has_lifelink && hit_count > 0) self_delta += (all_damage_value * hit_count);
    if (self_delta != 0) {
      apply_life_delta(menu_player, self_delta);
    }
  }

  refresh_player_ui();
  back_to_main();
}

static void event_checkbox_toggle(lv_event_t *e) {
  (void)e;
  refresh_all_damage_ui();
}

static void event_counter_apply(lv_event_t *e) {
  (void)e;
  apply_counter_edit();
  refresh_counter_edit_ui();
  refresh_player_ui();
  back_to_main();
}

// ---------- per-player color ----------
static lv_obj_t *color_picker_swatch = NULL;
static lv_obj_t *color_picker_name_label = NULL;
static lv_obj_t *color_picker_title_label = NULL;
static int color_picker_index = 0;

static void event_menu_color(lv_event_t *e) {
  (void)e;
  load_screen_if_needed(screen_player_color_menu);
}

static void event_color_default(lv_event_t *e) {
  (void)e;
  if (menu_player < 0 || menu_player >= MAX_DISPLAY_PLAYERS)
    return;
  player_has_override[menu_player] = false;
  player_life_color[menu_player] = false;
  refresh_player_ui();
  back_to_main();
}

static void event_close_player_menu_btn(lv_event_t *e) {
  (void)e;
  back_to_main();
}

static void event_color_custom(lv_event_t *e) {
  char title_buf[32];
  (void)e;
  if (menu_player < 0 || menu_player >= MAX_DISPLAY_PLAYERS)
    return;
  color_picker_index = player_color_index[menu_player];
  if (color_picker_title_label != NULL) {
    snprintf(title_buf, sizeof(title_buf), "%s\nColor",
             player_names[menu_player]);
    lv_label_set_text(color_picker_title_label, title_buf);
  }
  if (color_picker_swatch != NULL)
    lv_obj_set_style_bg_color(
        color_picker_swatch,
        get_custom_color_vib(color_picker_index, LIFE_VIB_MID), 0);
  if (color_picker_name_label != NULL)
    lv_label_set_text(color_picker_name_label,
                      get_custom_color_name(color_picker_index));
  load_screen_if_needed(screen_player_color_picker);
}

void change_player_color(int delta) {
  color_picker_index += delta;
  if (color_picker_index < 0)
    color_picker_index = CUSTOM_COLOR_COUNT - 1;
  if (color_picker_index >= CUSTOM_COLOR_COUNT)
    color_picker_index = 0;

  if (color_picker_swatch != NULL)
    lv_obj_set_style_bg_color(
        color_picker_swatch,
        get_custom_color_vib(color_picker_index, LIFE_VIB_MID), 0);
  if (color_picker_name_label != NULL)
    lv_label_set_text(color_picker_name_label,
                      get_custom_color_name(color_picker_index));
}

void commit_player_color(void) {
  if (menu_player < 0 || menu_player >= MAX_DISPLAY_PLAYERS)
    return;
  player_has_override[menu_player] = true;
  player_color_index[menu_player] = color_picker_index;
  player_life_color[menu_player] = false;
  refresh_player_ui();
}

static void event_color_apply(lv_event_t *e) {
  (void)e;
  commit_player_color();
  back_to_main();
}

// ---------- screen builders ----------
void build_player_menu_screen(void) {
  quad_item_t items[4] = {
      {"Name/\nColor",      event_menu_color,      true, LV_EVENT_CLICKED,       LV_SYMBOL_EDIT,  NULL, NULL},
      {"Commander\nDamage", event_menu_cmd_damage, true, LV_EVENT_CLICKED,       "\xEE\xA7\x86", &mana_counter_icons_16, NULL},
      {"All\nDamage",       event_menu_all_damage, true, LV_EVENT_CLICKED,       "\xEE\x98\x98", &mana_poison_icon_bold_16, NULL},
      {"Counters",          event_menu_counters,   true, LV_EVENT_SHORT_CLICKED, "\xEE\xA4\x80", &mana_counter_icons_16, NULL},
  };
  build_quad_screen(&screen_player_menu, items);

  /* Long-press Counters to manually eliminate */
  lv_obj_t *counters_btn = lv_obj_get_child(screen_player_menu, 3);
  lv_obj_add_event_cb(counters_btn, event_menu_eliminate, LV_EVENT_LONG_PRESSED,
                      NULL);

  /* Center hub button shows Close (X) icon and exits straight back to match */
  lv_obj_t *hub = lv_obj_get_child(screen_player_menu, 4);
  if (hub != NULL) {
    lv_obj_add_event_cb(hub, event_close_player_menu_btn, LV_EVENT_CLICKED, NULL);
    lv_obj_t *hlbl = lv_obj_get_child(hub, 0);
    if (hlbl != NULL) lv_label_set_text(hlbl, LV_SYMBOL_CLOSE);
  }
}

void build_eliminated_player_menu_screen(void) {
  screen_eliminated_player_menu = lv_obj_create(NULL);
  lv_obj_set_size(screen_eliminated_player_menu, 360, 360);
  ff6_style_screen(screen_eliminated_player_menu);
  lv_obj_set_style_border_width(screen_eliminated_player_menu, 0, 0);
  lv_obj_set_scrollbar_mode(screen_eliminated_player_menu,
                            LV_SCROLLBAR_MODE_OFF);

  lv_obj_t *title = lv_label_create(screen_eliminated_player_menu);
  lv_label_set_text(title, "Undo elimination");
  lv_obj_set_style_text_color(title, lv_color_white(), 0);
  lv_obj_set_style_text_font(title, &lv_font_montserrat_22, 0);
  lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 40);

  lv_obj_t *hint = lv_label_create(screen_eliminated_player_menu);
  lv_label_set_text(hint, "Restore the action that eliminated this player");
  lv_obj_set_style_text_color(hint, lv_color_hex(0x7A7A7A), 0);
  lv_obj_set_style_text_font(hint, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(hint, LV_ALIGN_CENTER, 0, 0);

  lv_obj_t *btn = make_button(screen_eliminated_player_menu, "Undo", 120, 46,
                              event_eliminated_undo);
  lv_obj_align(btn, LV_ALIGN_BOTTOM_MID, 0, -46);

  make_top_back_btn(screen_eliminated_player_menu);
}

static lv_obj_t *make_grid_tile(lv_obj_t *parent, const char *text,
                                uint32_t accent_hex, lv_coord_t x, lv_coord_t y,
                                lv_event_cb_t cb, void *user_data,
                                lv_obj_t **label_out, lv_obj_t **badge_out) {
  lv_obj_t *btn = lv_btn_create(parent);
  lv_obj_remove_style_all(btn);
  lv_obj_set_size(btn, 112, 50);
  lv_obj_set_pos(btn, x, y);
  lv_obj_set_style_radius(btn, 14, 0);
  lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
  ff6_style_btn(btn, 8);
  lv_obj_set_style_border_width(btn, 1, 0);
  lv_obj_set_style_border_color(btn, lv_color_hex(0x38383A), 0);
  lv_obj_set_style_bg_color(btn, lv_color_hex(FF6_WIN_PRESS_TOP), LV_STATE_PRESSED);
  lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, user_data);

  /* Colored left accent bar */
  lv_obj_t *bar = make_plain_box(btn, 4, 28);
  lv_obj_set_style_radius(bar, 2, 0);
  lv_obj_set_style_bg_color(bar, lv_color_hex(accent_hex), 0);
  lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
  lv_obj_align(bar, LV_ALIGN_LEFT_MID, 6, 0);

  lv_obj_t *lbl = lv_label_create(btn);
  lv_label_set_text(lbl, text);
  lv_obj_set_style_text_color(lbl, lv_color_white(), 0);
  lv_obj_set_style_text_font(lbl, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_align(lbl, LV_TEXT_ALIGN_LEFT, 0);
  lv_obj_align(lbl, LV_ALIGN_LEFT_MID, 15, 0);

  if (badge_out != NULL) {
    lv_obj_t *val_lbl = lv_label_create(btn);
    lv_label_set_text(val_lbl, "0");
    lv_obj_set_style_text_color(val_lbl, lv_color_hex(0x30D158), 0);
    lv_obj_set_style_text_font(val_lbl, &lv_font_montserrat_14, 0);
    lv_obj_align(val_lbl, LV_ALIGN_RIGHT_MID, -8, 0);
    lv_obj_add_flag(val_lbl, LV_OBJ_FLAG_HIDDEN);
    *badge_out = val_lbl;
  }

  if (label_out != NULL) *label_out = lbl;
  return btn;
}

void build_counter_menu_screen(void) {
  int i;
  const lv_coord_t col_x[2] = {2, 122};
  const lv_coord_t row_h = 56;

  screen_counter_menu = lv_obj_create(NULL);
  lv_obj_set_size(screen_counter_menu, 360, 360);
  ff6_style_screen(screen_counter_menu);
  lv_obj_set_style_border_width(screen_counter_menu, 0, 0);
  lv_obj_set_scrollbar_mode(screen_counter_menu, LV_SCROLLBAR_MODE_OFF);

  lv_obj_t *title = lv_label_create(screen_counter_menu);
  lv_label_set_text(title, "Counters & Status");
  lv_obj_set_style_text_color(title, lv_color_white(), 0);
  lv_obj_set_style_text_font(title, &lv_font_montserrat_22, 0);
  lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 24);

  lv_obj_t *grid = lv_obj_create(screen_counter_menu);
  lv_obj_set_size(grid, 238, 254);
  lv_obj_align(grid, LV_ALIGN_CENTER, 0, 18);
  lv_obj_set_style_bg_opa(grid, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(grid, 0, 0);
  lv_obj_set_style_pad_all(grid, 0, 0);
  lv_obj_set_scrollbar_mode(grid, LV_SCROLLBAR_MODE_AUTO);

  /* 9 Commander counters with live count pills */
  for (i = 0; i < COUNTER_TYPE_COUNT; i++) {
    const counter_definition_t *def = get_counter_definition((counter_type_t)i);
    int col = i % 2;
    int row = i / 2;
    make_grid_tile(grid, def->menu_label, def->accent_color,
                   col_x[col], (lv_coord_t)(row * row_h),
                   event_counter_select, (void *)(intptr_t)i,
                   NULL, &lbl_counter_tile_val[i]);
  }

  /* Commander table & player status toggles */
  int status_start_row = (COUNTER_TYPE_COUNT + 1) / 2;
  btn_status_monarch = make_grid_tile(
      grid, "Monarch", 0xD4AF37, col_x[0], (lv_coord_t)(status_start_row * row_h),
      event_toggle_monarch, NULL, NULL, NULL);
  btn_status_initiative = make_grid_tile(
      grid, "Initiative", 0x00897B, col_x[1], (lv_coord_t)(status_start_row * row_h),
      event_toggle_initiative, NULL, NULL, NULL);
  btn_status_day_night = make_grid_tile(
      grid, "Day/Night", 0xF9A825, col_x[0], (lv_coord_t)((status_start_row + 1) * row_h),
      event_cycle_day_night, NULL, &lbl_status_day_night, NULL);

  make_top_back_btn(screen_counter_menu);
}

void build_all_damage_screen(void) {
  screen_player_all_damage = lv_obj_create(NULL);
  lv_obj_set_size(screen_player_all_damage, 360, 360);
  ff6_style_screen(screen_player_all_damage);
  lv_obj_set_style_border_width(screen_player_all_damage, 0, 0);
  lv_obj_set_scrollbar_mode(screen_player_all_damage, LV_SCROLLBAR_MODE_OFF);

  label_all_damage_title = lv_label_create(screen_player_all_damage);
  lv_obj_set_style_text_color(label_all_damage_title, lv_color_white(), 0);
  lv_obj_set_style_text_font(label_all_damage_title, &lv_font_montserrat_16, 0);
  lv_obj_align(label_all_damage_title, LV_ALIGN_TOP_MID, 18, 30);

  label_all_damage_value = lv_label_create(screen_player_all_damage);
  lv_obj_set_style_text_color(label_all_damage_value, lv_color_white(), 0);
  lv_obj_set_style_text_font(label_all_damage_value, &lv_font_montserrat_32, 0);
  lv_obj_align(label_all_damage_value, LV_ALIGN_CENTER, 0, -68);

  label_all_damage_hint = lv_label_create(screen_player_all_damage);
  lv_label_set_text(label_all_damage_hint, "Turn knob, then apply");
  lv_obj_set_style_text_color(label_all_damage_hint, lv_color_hex(0x7A7A7A), 0);
  lv_obj_set_style_text_font(label_all_damage_hint, &lv_font_montserrat_14, 0);
  lv_obj_align(label_all_damage_hint, LV_ALIGN_CENTER, 0, -34);

  cb_include_myself = lv_checkbox_create(screen_player_all_damage);
  lv_checkbox_set_text(cb_include_myself, "Include myself");
  lv_obj_set_style_text_color(cb_include_myself, lv_color_white(), 0);
  lv_obj_set_style_text_font(cb_include_myself, &lv_font_montserrat_16, 0);
  lv_obj_set_style_width(cb_include_myself, 24, LV_PART_INDICATOR);
  lv_obj_set_style_height(cb_include_myself, 24, LV_PART_INDICATOR);
  lv_obj_set_style_pad_all(cb_include_myself, 8, 0);
  lv_obj_set_style_pad_column(cb_include_myself, 10, 0);
  lv_obj_align(cb_include_myself, LV_ALIGN_CENTER, 0, 8);
  lv_obj_add_event_cb(cb_include_myself, event_checkbox_toggle, LV_EVENT_VALUE_CHANGED, NULL);

  cb_all_dmg_lifelink = lv_checkbox_create(screen_player_all_damage);
  lv_checkbox_set_text(cb_all_dmg_lifelink, "Lifelink");
  lv_obj_set_style_text_color(cb_all_dmg_lifelink, lv_color_white(), 0);
  lv_obj_set_style_text_font(cb_all_dmg_lifelink, &lv_font_montserrat_16, 0);
  lv_obj_set_style_width(cb_all_dmg_lifelink, 24, LV_PART_INDICATOR);
  lv_obj_set_style_height(cb_all_dmg_lifelink, 24, LV_PART_INDICATOR);
  lv_obj_set_style_bg_color(cb_all_dmg_lifelink, lv_color_hex(0x30D158), LV_PART_INDICATOR | LV_STATE_CHECKED);
  lv_obj_set_style_border_color(cb_all_dmg_lifelink, lv_color_hex(0x30D158), LV_PART_INDICATOR | LV_STATE_CHECKED);
  lv_obj_set_style_pad_all(cb_all_dmg_lifelink, 8, 0);
  lv_obj_set_style_pad_column(cb_all_dmg_lifelink, 10, 0);
  lv_obj_align(cb_all_dmg_lifelink, LV_ALIGN_CENTER, 0, 52);
  lv_obj_add_event_cb(cb_all_dmg_lifelink, event_checkbox_toggle, LV_EVENT_VALUE_CHANGED, NULL);

  lv_obj_t *btn = make_button(screen_player_all_damage, "Apply", 124, 44,
                              event_all_damage_apply);
  lv_obj_align(btn, LV_ALIGN_BOTTOM_MID, 0, -28);

  make_top_back_btn(screen_player_all_damage);
}

void build_counter_edit_screen(void) {
  lv_obj_t *btn;

  screen_counter_edit = lv_obj_create(NULL);
  lv_obj_set_size(screen_counter_edit, 360, 360);
  ff6_style_screen(screen_counter_edit);
  lv_obj_set_style_border_width(screen_counter_edit, 0, 0);
  lv_obj_set_scrollbar_mode(screen_counter_edit, LV_SCROLLBAR_MODE_OFF);

  label_counter_edit_icon = lv_label_create(screen_counter_edit);
  lv_label_set_text(label_counter_edit_icon, "");
  lv_obj_set_style_text_color(label_counter_edit_icon, lv_color_white(), 0);
  lv_obj_set_style_text_font(label_counter_edit_icon, &mana_counter_icons_16,
                             0);
  lv_obj_align(label_counter_edit_icon, LV_ALIGN_TOP_MID, 0, 12);

  label_counter_edit_title = lv_label_create(screen_counter_edit);
  lv_label_set_text(label_counter_edit_title, "P1\nCommander Tax");
  lv_obj_set_style_text_color(label_counter_edit_title, lv_color_white(), 0);
  lv_obj_set_style_text_font(label_counter_edit_title, &lv_font_montserrat_22,
                             0);
  lv_obj_set_style_text_align(label_counter_edit_title, LV_TEXT_ALIGN_CENTER,
                              0);
  lv_obj_align(label_counter_edit_title, LV_ALIGN_TOP_MID, 0, 42);

  label_counter_edit_value = lv_label_create(screen_counter_edit);
  lv_label_set_text(label_counter_edit_value, "0");
  lv_obj_set_style_text_color(label_counter_edit_value, lv_color_white(), 0);
  lv_obj_set_style_text_font(label_counter_edit_value, &lv_font_montserrat_32,
                             0);
  lv_obj_align(label_counter_edit_value, LV_ALIGN_CENTER, 0, -4);

  label_counter_edit_hint = lv_label_create(screen_counter_edit);
  lv_label_set_text(label_counter_edit_hint, "Turn knob, then apply");
  lv_obj_set_style_text_color(label_counter_edit_hint, lv_color_hex(0x7A7A7A),
                              0);
  lv_obj_set_style_text_font(label_counter_edit_hint, &lv_font_montserrat_14,
                             0);
  lv_obj_align(label_counter_edit_hint, LV_ALIGN_CENTER, 0, 34);

  /* Pending knob delta, annotated above the running count */
  label_counter_edit_delta = lv_label_create(screen_counter_edit);
  lv_label_set_text(label_counter_edit_delta, "");
  lv_obj_set_style_text_color(label_counter_edit_delta, lv_color_white(), 0);
  lv_obj_set_style_text_font(label_counter_edit_delta, &lv_font_montserrat_32,
                             0);
  lv_obj_align(label_counter_edit_delta, LV_ALIGN_CENTER, 0, -44);
  lv_obj_add_flag(label_counter_edit_delta, LV_OBJ_FLAG_HIDDEN);

  btn = make_button(screen_counter_edit, "Apply", 120, 46, event_counter_apply);
  lv_obj_align(btn, LV_ALIGN_BOTTOM_MID, 0, -46);

  make_top_back_btn(screen_counter_edit);
}

// ---------- per-player color screens ----------
static void event_open_profiles_click(lv_event_t *e) {
  (void)e;
  open_profiles_menu();
}

void build_player_color_menu_screen(void) {
  quad_item_t items[4] = {
      {"Rename",           event_menu_rename,         true, LV_EVENT_SHORT_CLICKED, LV_SYMBOL_EDIT,    NULL, NULL},
      {"Profile /\nCmdr",  event_open_profiles_click, true, LV_EVENT_CLICKED,       "\xEE\xA7\x86",   &mana_counter_icons_16, NULL},
      {"Custom\nColor",   event_color_custom,        true, LV_EVENT_CLICKED,       LV_SYMBOL_TINT,    NULL, NULL},
      {"Default\nColor",  event_color_default,       true, LV_EVENT_CLICKED,       LV_SYMBOL_REFRESH, NULL, NULL},
  };
  build_quad_screen(&screen_player_color_menu, items);

  /* Long-press Rename to rename all players sequentially */
  lv_obj_t *name_btn = lv_obj_get_child(screen_player_color_menu, 0);
  lv_obj_add_event_cb(name_btn, event_menu_rename_all, LV_EVENT_LONG_PRESSED,
                      NULL);
}

void build_player_color_picker_screen(void) {
  lv_obj_t *hint;

  screen_player_color_picker = lv_obj_create(NULL);
  lv_obj_set_size(screen_player_color_picker, 360, 360);
  ff6_style_screen(screen_player_color_picker);
  lv_obj_set_style_border_width(screen_player_color_picker, 0, 0);
  lv_obj_set_scrollbar_mode(screen_player_color_picker, LV_SCROLLBAR_MODE_OFF);

  color_picker_title_label = lv_label_create(screen_player_color_picker);
  lv_label_set_text(color_picker_title_label, "Color");
  lv_obj_set_style_text_color(color_picker_title_label, lv_color_white(), 0);
  lv_obj_set_style_text_font(color_picker_title_label, &lv_font_montserrat_22,
                             0);
  lv_obj_set_style_text_align(color_picker_title_label, LV_TEXT_ALIGN_CENTER,
                              0);
  lv_obj_align(color_picker_title_label, LV_ALIGN_TOP_MID, 0, 20);

  color_picker_swatch = lv_obj_create(screen_player_color_picker);
  lv_obj_remove_style_all(color_picker_swatch);
  lv_obj_set_size(color_picker_swatch, 120, 120);
  lv_obj_align(color_picker_swatch, LV_ALIGN_CENTER, 0, -15);
  lv_obj_set_style_radius(color_picker_swatch, 12, 0);
  lv_obj_set_style_bg_opa(color_picker_swatch, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(color_picker_swatch,
                            get_custom_color_vib(0, LIFE_VIB_MID), 0);
  lv_obj_clear_flag(color_picker_swatch,
                    LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

  color_picker_name_label = lv_label_create(screen_player_color_picker);
  lv_label_set_text(color_picker_name_label, get_custom_color_name(0));
  lv_obj_set_style_text_color(color_picker_name_label, lv_color_white(), 0);
  lv_obj_set_style_text_font(color_picker_name_label, &lv_font_montserrat_16,
                             0);
  lv_obj_align(color_picker_name_label, LV_ALIGN_CENTER, 0, 54);

  hint = lv_label_create(screen_player_color_picker);
  lv_label_set_text(hint, "Turn knob, then apply");
  lv_obj_set_style_text_color(hint, lv_color_hex(0x7A7A7A), 0);
  lv_obj_set_style_text_font(hint, &lv_font_montserrat_14, 0);
  lv_obj_align(hint, LV_ALIGN_CENTER, 0, 73);

  lv_obj_t *btn = make_button(screen_player_color_picker, "Apply", 120, 46,
                              event_color_apply);
  lv_obj_align(btn, LV_ALIGN_BOTTOM_MID, 0, -46);

  make_top_back_btn(screen_player_color_picker);
}
