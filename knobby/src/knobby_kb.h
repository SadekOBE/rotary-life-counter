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
    lv_obj_t *lbl_preview;
    lv_obj_t *btn_clear;
    lv_obj_t *lbl_mode_hint;
    lv_obj_t *key_btns[KNOBBY_KB_ROWS][KNOBBY_KB_MAX_COLS];
    lv_obj_t *key_lbls[KNOBBY_KB_ROWS][KNOBBY_KB_MAX_COLS];
    lv_obj_t *btn_action;
    lv_obj_t *lbl_action;
    lv_obj_t *btn_minimize;
    int mode;      /* 0 = letters (all 26), 1 = numbers, 2 = symbols */
    bool caps;     /* false = lowercase, true = CAPS LOCK */
    char placeholder[28];
    knobby_kb_char_cb_t on_char;
    knobby_kb_void_cb_t on_bksp;
    knobby_kb_void_cb_t on_clear;
    knobby_kb_void_cb_t on_action;
    knobby_kb_void_cb_t on_minimize;
    void *user_data;
} knobby_kb_t;

/* Creates an almost full-screen (360x360) gesture-driven FFVI keyboard overlay inside `parent`.
   - Top bar displays the currently typed text with an 'X' button on the right to clear all text.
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

#endif /* _KNOBBY_KB_H */
