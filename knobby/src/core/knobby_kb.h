#ifndef _KNOBBY_KB_H
#define _KNOBBY_KB_H

#include "types.h"

typedef void (*knobby_kb_char_cb_t)(char ch, void *user_data);
typedef void (*knobby_kb_void_cb_t)(void *user_data);

#define KNOBBY_KB_ROWS      3
#define KNOBBY_KB_MAX_COLS 10

typedef struct {
    lv_obj_t *root;
    lv_obj_t *top_bar;
    lv_obj_t *ta_preview;
    lv_obj_t *btn_clear;
    lv_obj_t *lbl_mode_hint;
    lv_obj_t *key_btns[KNOBBY_KB_ROWS][KNOBBY_KB_MAX_COLS];
    lv_obj_t *key_lbls[KNOBBY_KB_ROWS][KNOBBY_KB_MAX_COLS];
    lv_obj_t *btn_space;
    lv_obj_t *lbl_space;
    lv_obj_t *btn_action;
    lv_obj_t *lbl_action;
    lv_obj_t *btn_minimize;
    int mode;      /* 0 = letters (all 26), 1 = numbers, 2 = symbols */
    bool caps;     /* false = lowercase, true = CAPS LOCK */
    bool space_held;
    bool space_sliding;
    bool suppress_space_click;
    lv_coord_t space_anchor_x;
    uint32_t space_press_tick;
    char placeholder[28];
    knobby_kb_char_cb_t on_char;
    knobby_kb_void_cb_t on_bksp;
    knobby_kb_void_cb_t on_clear;
    knobby_kb_void_cb_t on_action;
    knobby_kb_void_cb_t on_minimize;
    void *user_data;
} knobby_kb_t;

/* Creates an almost full-screen (360x360) gesture-driven FFVI keyboard overlay inside `parent`.
   - Top bar displays an interactive single-line text area with a visible typing cursor
     and an 'X' button on the right to clear all text.
   - Press & hold the Space bar and slide left/right to move the typing cursor.
   - All 26 letters fit on one single QWERTY keyboard (10 + 9 + 7 keys).
   - Swipe RIGHT anywhere on the keyboard to cycle: Letters -> Numbers -> Symbols -> Letters.
   - Swipe UP anywhere on the keyboard to toggle Caps Lock on/off.
   - Bottom button minimizes/hides the keyboard. */
knobby_kb_t *knobby_kb_create(lv_obj_t *parent, lv_coord_t y_offset,
                              const char *action_label,
                              knobby_kb_char_cb_t on_char,
                              knobby_kb_void_cb_t on_bksp,
                              knobby_kb_void_cb_t on_action,
                              void *user_data);

void knobby_kb_set_callbacks(knobby_kb_t *kb,
                             knobby_kb_void_cb_t on_clear,
                             knobby_kb_void_cb_t on_minimize);

void knobby_kb_set_text(knobby_kb_t *kb, const char *text);
void knobby_kb_set_placeholder(knobby_kb_t *kb, const char *placeholder);
void knobby_kb_set_action_label(knobby_kb_t *kb, const char *label);
void knobby_kb_set_visible(knobby_kb_t *kb, bool visible);
bool knobby_kb_is_visible(const knobby_kb_t *kb);

/* Cursor helpers for inserting/deleting at the active cursor position */
int  knobby_kb_get_cursor(const knobby_kb_t *kb);
void knobby_kb_set_cursor(knobby_kb_t *kb, int pos);
bool knobby_kb_insert_char(knobby_kb_t *kb, char *buf, size_t cap, char ch);
bool knobby_kb_backspace(knobby_kb_t *kb, char *buf);

/* Moves the active visible keyboard's cursor left/right on rotary dial turn.
   Returns true if an on-screen keyboard is currently active and consumed the turn. */
bool knobby_kb_handle_knob(int dir);

#endif /* _KNOBBY_KB_H */
