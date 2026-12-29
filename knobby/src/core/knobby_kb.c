#include "knobby_kb.h"
#include "ff6_theme.h"
#include "../../knobby_haptics.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* All 26 letters on ONE single QWERTY keyboard (10 + 9 + 7 = 26).
   Swipe RIGHT cycles Letters -> Numbers -> Symbols -> Letters.
   Swipe UP toggles Caps Lock.
   Press & hold Spacebar and slide left/right to move the typing cursor. */

#define KB_SPACE_HOLD_MS     220
#define KB_SPACE_STEP_PX      12
#define KB_CURSOR_BLINK_MS   550

static const int kb_row_counts[KNOBBY_KB_ROWS] = {10, 9, 7};

static const char * const kb_letters_lower[KNOBBY_KB_ROWS] = {
    "qwertyuiop",
    "asdfghjkl",
    "zxcvbnm"
};

static const char * const kb_letters_upper[KNOBBY_KB_ROWS] = {
    "QWERTYUIOP",
    "ASDFGHJKL",
    "ZXCVBNM"
};

static const char * const kb_numbers[KNOBBY_KB_ROWS] = {
    "1234567890",
    "-/:;()$&@",
    ".,?!'\"#"
};

static const char * const kb_symbols[KNOBBY_KB_ROWS] = {
    "[]{}#%^*+=",
    "_\\|~<>@$-",
    ".,?!'\":;"
};

static void kb_set_cursor_style(knobby_kb_t *kb, uint32_t blink_ms, uint32_t color_hex)
{
    if (kb == NULL || kb->ta_preview == NULL) return;
    lv_obj_set_style_border_color(kb->ta_preview, lv_color_hex(color_hex), LV_PART_CURSOR);
    lv_obj_set_style_anim_time(kb->ta_preview, blink_ms, LV_PART_CURSOR);
    lv_event_send(kb->ta_preview, LV_EVENT_FOCUSED, NULL);
}

static lv_obj_t *make_kb_btn(lv_obj_t *parent, lv_coord_t w, lv_coord_t h,
                             lv_coord_t x, lv_coord_t y,
                             lv_event_cb_t cb, void *user_data)
{
    lv_obj_t *btn = lv_btn_create(parent);
    lv_obj_remove_style_all(btn);
    lv_obj_clear_flag(btn, LV_OBJ_FLAG_PRESS_LOCK);
    lv_obj_add_flag(btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_size(btn, w, h);
    lv_obj_set_pos(btn, x, y);
    ff6_style_btn(btn, 3);
    lv_obj_set_style_border_width(btn, 1, 0);
    if (cb != NULL) {
        lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, user_data);
    }
    return btn;
}

static const char *kb_get_row(const knobby_kb_t *kb, int r)
{
    if (r < 0 || r >= KNOBBY_KB_ROWS) return "";
    if (kb->mode == 0) {
        return kb->caps ? kb_letters_upper[r] : kb_letters_lower[r];
    } else if (kb->mode == 1) {
        return kb_numbers[r];
    } else {
        return kb_symbols[r];
    }
}

static void kb_refresh(knobby_kb_t *kb)
{
    if (kb == NULL) return;
    for (int r = 0; r < KNOBBY_KB_ROWS; r++) {
        const char *row = kb_get_row(kb, r);
        int cols = kb_row_counts[r];
        for (int c = 0; c < cols; c++) {
            if (kb->key_lbls[r][c] == NULL) continue;
            char ks[2] = {row[c], '\0'};
            lv_label_set_text(kb->key_lbls[r][c], ks);
            if (kb->mode == 0 && kb->caps) {
                lv_obj_set_style_text_color(kb->key_lbls[r][c], lv_color_hex(FF6_GOLD), 0);
            } else {
                lv_obj_set_style_text_color(kb->key_lbls[r][c], lv_color_hex(FF6_TEXT), 0);
            }
        }
    }

    if (kb->lbl_mode_hint != NULL && !kb->space_sliding) {
        if (kb->mode == 0) {
            lv_label_set_text(kb->lbl_mode_hint,
                              kb->caps ? "CAPS LOCK  |  Swipe -> 123"
                                       : "abc  |  Swipe -> 123  ^ CAPS");
            lv_obj_set_style_text_color(kb->lbl_mode_hint,
                                        lv_color_hex(kb->caps ? FF6_GOLD : FF6_SUBTEXT), 0);
        } else if (kb->mode == 1) {
            lv_label_set_text(kb->lbl_mode_hint, "123  |  Swipe -> #+=  ^ ABC");
            lv_obj_set_style_text_color(kb->lbl_mode_hint, lv_color_hex(FF6_CYAN), 0);
        } else {
            lv_label_set_text(kb->lbl_mode_hint, "#+=  |  Swipe -> abc  ^ ABC");
            lv_obj_set_style_text_color(kb->lbl_mode_hint, lv_color_hex(FF6_GOLD), 0);
        }
    }
}

static void kb_space_enter_slide(knobby_kb_t *kb, lv_coord_t cur_x)
{
    if (kb == NULL || kb->space_sliding) return;
    kb->space_sliding = true;
    kb->suppress_space_click = true;
    kb->space_anchor_x = cur_x;
    knobby_haptics_play(HAPTIC_TICK_FIRM);

    if (kb->lbl_space != NULL) {
        lv_label_set_text(kb->lbl_space, "< Cursor >");
        lv_obj_set_style_text_color(kb->lbl_space, lv_color_hex(FF6_CYAN), 0);
    }
    if (kb->btn_space != NULL) {
        lv_obj_set_style_border_color(kb->btn_space, lv_color_hex(FF6_CYAN), 0);
        lv_obj_set_style_border_width(kb->btn_space, 2, 0);
    }
    if (kb->lbl_mode_hint != NULL) {
        lv_label_set_text(kb->lbl_mode_hint, "Slide Space left / right");
        lv_obj_set_style_text_color(kb->lbl_mode_hint, lv_color_hex(FF6_CYAN), 0);
    }
    /* Keep cursor solid gold while sliding so it never blinks out mid-drag */
    kb_set_cursor_style(kb, 0, FF6_GOLD);
}

static void kb_space_end_slide(knobby_kb_t *kb)
{
    if (kb == NULL) return;
    kb->space_held = false;
    if (!kb->space_sliding) return;
    kb->space_sliding = false;

    if (kb->lbl_space != NULL) {
        lv_label_set_text(kb->lbl_space, "Space");
        lv_obj_set_style_text_color(kb->lbl_space, lv_color_hex(FF6_TEXT), 0);
    }
    if (kb->btn_space != NULL) {
        lv_obj_set_style_border_color(kb->btn_space, lv_color_hex(FF6_BORDER_SILVER), 0);
        lv_obj_set_style_border_width(kb->btn_space, 1, 0);
    }
    kb_refresh(kb);
    if (knobby_kb_is_visible(kb)) {
        kb_set_cursor_style(kb, KB_CURSOR_BLINK_MS, FF6_CYAN);
    } else {
        kb_set_cursor_style(kb, 0, FF6_CYAN);
    }
}

static void cb_kb_space_event(lv_event_t *e)
{
    knobby_kb_t *kb = (knobby_kb_t *)lv_event_get_user_data(e);
    if (kb == NULL) return;
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *indev = lv_indev_get_act();

    if (code == LV_EVENT_PRESSED) {
        kb->space_held = true;
        kb->space_sliding = false;
        kb->suppress_space_click = false;
        kb->space_press_tick = lv_tick_get();
        if (indev != NULL) {
            lv_point_t pt;
            lv_indev_get_point(indev, &pt);
            kb->space_anchor_x = pt.x;
        }
    } else if (code == LV_EVENT_LONG_PRESSED) {
        if (kb->space_held && !kb->space_sliding) {
            lv_coord_t cx = kb->space_anchor_x;
            if (indev != NULL) {
                lv_point_t pt;
                lv_indev_get_point(indev, &pt);
                cx = pt.x;
            }
            kb_space_enter_slide(kb, cx);
        }
    } else if (code == LV_EVENT_PRESSING) {
        if (!kb->space_held || indev == NULL) return;
        lv_point_t pt;
        lv_indev_get_point(indev, &pt);

        if (!kb->space_sliding) {
            if (lv_tick_elaps(kb->space_press_tick) >= KB_SPACE_HOLD_MS) {
                kb_space_enter_slide(kb, pt.x);
            }
            return;
        }

        if (kb->ta_preview == NULL) return;
        int dx = (int)(pt.x - kb->space_anchor_x);
        while (dx >= KB_SPACE_STEP_PX) {
            uint32_t prev = lv_textarea_get_cursor_pos(kb->ta_preview);
            lv_textarea_cursor_right(kb->ta_preview);
            if (lv_textarea_get_cursor_pos(kb->ta_preview) != prev) {
                knobby_haptics_play(HAPTIC_TICK);
            }
            kb->space_anchor_x += KB_SPACE_STEP_PX;
            dx -= KB_SPACE_STEP_PX;
        }
        while (dx <= -KB_SPACE_STEP_PX) {
            uint32_t prev = lv_textarea_get_cursor_pos(kb->ta_preview);
            lv_textarea_cursor_left(kb->ta_preview);
            if (lv_textarea_get_cursor_pos(kb->ta_preview) != prev) {
                knobby_haptics_play(HAPTIC_TICK);
            }
            kb->space_anchor_x -= KB_SPACE_STEP_PX;
            dx += KB_SPACE_STEP_PX;
        }
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        kb_space_end_slide(kb);
    } else if (code == LV_EVENT_CLICKED) {
        if (kb->suppress_space_click) {
            kb->suppress_space_click = false;
            return;
        }
        if (kb->on_char != NULL) {
            kb->on_char(' ', kb->user_data);
        }
    }
}

static void cb_kb_gesture(lv_event_t *e)
{
    knobby_kb_t *kb = (knobby_kb_t *)lv_event_get_user_data(e);
    if (kb == NULL || kb->space_held || kb->space_sliding) return;
    lv_indev_t *indev = lv_indev_get_act();
    if (indev == NULL) return;
    lv_dir_t dir = lv_indev_get_gesture_dir(indev);

    if (dir == LV_DIR_RIGHT) {
        kb->mode = (kb->mode + 1) % 3; /* Letters -> Numbers -> Symbols -> Letters */
        kb_refresh(kb);
        lv_indev_wait_release(indev);
    } else if (dir == LV_DIR_TOP) {
        if (kb->mode != 0) {
            kb->mode = 0;
            kb->caps = true;
        } else {
            kb->caps = !kb->caps;
        }
        kb_refresh(kb);
        lv_indev_wait_release(indev);
    }
}

static void cb_kb_char(lv_event_t *e)
{
    knobby_kb_t *kb = (knobby_kb_t *)lv_event_get_user_data(e);
    lv_obj_t *btn = lv_event_get_target(e);
    int code = (int)(intptr_t)lv_obj_get_user_data(btn);
    if (kb == NULL || kb->on_char == NULL) return;

    int r = code / KNOBBY_KB_MAX_COLS;
    int c = code % KNOBBY_KB_MAX_COLS;
    if (r < 0 || r >= KNOBBY_KB_ROWS || c < 0 || c >= kb_row_counts[r]) return;
    char ch = kb_get_row(kb, r)[c];
    if (ch != '\0') {
        kb->on_char(ch, kb->user_data);
    }
}

static void cb_kb_bksp(lv_event_t *e)
{
    knobby_kb_t *kb = (knobby_kb_t *)lv_event_get_user_data(e);
    if (kb != NULL && kb->on_bksp != NULL) kb->on_bksp(kb->user_data);
}

static void cb_kb_clear(lv_event_t *e)
{
    knobby_kb_t *kb = (knobby_kb_t *)lv_event_get_user_data(e);
    if (kb == NULL) return;
    if (kb->on_clear != NULL) {
        kb->on_clear(kb->user_data);
    } else if (kb->on_bksp != NULL) {
        /* Fallback if caller didn't register on_clear */
        knobby_kb_set_cursor(kb, LV_TEXTAREA_CURSOR_LAST);
        for (int i = 0; i < 64; i++) kb->on_bksp(kb->user_data);
    }
    knobby_kb_set_text(kb, "");
}

static void cb_kb_action(lv_event_t *e)
{
    knobby_kb_t *kb = (knobby_kb_t *)lv_event_get_user_data(e);
    if (kb != NULL && kb->on_action != NULL) kb->on_action(kb->user_data);
}

static void cb_kb_minimize(lv_event_t *e)
{
    knobby_kb_t *kb = (knobby_kb_t *)lv_event_get_user_data(e);
    if (kb == NULL) return;
    if (kb->on_minimize != NULL) {
        kb->on_minimize(kb->user_data);
    } else {
        knobby_kb_set_visible(kb, false);
    }
}

knobby_kb_t *knobby_kb_create(lv_obj_t *parent, lv_coord_t y_offset,
                              const char *action_label,
                              knobby_kb_char_cb_t on_char,
                              knobby_kb_void_cb_t on_bksp,
                              knobby_kb_void_cb_t on_action,
                              void *user_data)
{
    (void)y_offset; /* Full-screen overlay covers 360x360 */
    knobby_kb_t *kb = (knobby_kb_t *)calloc(1, sizeof(knobby_kb_t));
    if (kb == NULL) return NULL;

    kb->on_char = on_char;
    kb->on_bksp = on_bksp;
    kb->on_action = on_action;
    kb->user_data = user_data;
    snprintf(kb->placeholder, sizeof(kb->placeholder), "Type here...");

    /* Almost full-screen 360x360 FFVI modal keyboard overlay */
    kb->root = lv_obj_create(parent);
    lv_obj_remove_style_all(kb->root);
    lv_obj_set_size(kb->root, 360, 360);
    lv_obj_set_pos(kb->root, 0, 0);
    ff6_style_screen(kb->root);
    lv_obj_add_flag(kb->root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(kb->root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(kb->root, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(kb->root, cb_kb_gesture, LV_EVENT_GESTURE, kb);

    /* Top text preview bar (y=40, w=228, h=38) with live cursor textarea + 'X' clear button */
    kb->top_bar = lv_obj_create(kb->root);
    lv_obj_remove_style_all(kb->top_bar);
    lv_obj_set_size(kb->top_bar, 228, 38);
    lv_obj_set_pos(kb->top_bar, 66, 40);
    ff6_style_window(kb->top_bar, 4);
    lv_obj_clear_flag(kb->top_bar, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(kb->top_bar, LV_OBJ_FLAG_GESTURE_BUBBLE);

    kb->ta_preview = lv_textarea_create(kb->top_bar);
    lv_obj_remove_style_all(kb->ta_preview);
    lv_textarea_set_one_line(kb->ta_preview, true);
    lv_textarea_set_cursor_click_pos(kb->ta_preview, true);
    lv_textarea_set_placeholder_text(kb->ta_preview, kb->placeholder);
    lv_textarea_set_text(kb->ta_preview, "");
    lv_obj_set_size(kb->ta_preview, 184, 30);
    lv_obj_align(kb->ta_preview, LV_ALIGN_LEFT_MID, 6, 0);
    lv_obj_set_style_bg_opa(kb->ta_preview, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(kb->ta_preview, 0, 0);
    lv_obj_set_style_pad_left(kb->ta_preview, 5, 0);
    lv_obj_set_style_pad_right(kb->ta_preview, 4, 0);
    lv_obj_set_style_pad_top(kb->ta_preview, 5, 0);
    lv_obj_set_style_pad_bottom(kb->ta_preview, 4, 0);
    lv_obj_set_style_text_color(kb->ta_preview, lv_color_hex(FF6_TEXT), 0);
    lv_obj_set_style_text_font(kb->ta_preview, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(kb->ta_preview, lv_color_hex(FF6_SUBTEXT), LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_style_text_font(kb->ta_preview, &lv_font_montserrat_16, LV_PART_TEXTAREA_PLACEHOLDER);
    /* Crisp vertical cyan cursor bar (blink enabled only while keyboard is visible) */
    lv_obj_set_style_bg_opa(kb->ta_preview, LV_OPA_TRANSP, LV_PART_CURSOR);
    lv_obj_set_style_border_side(kb->ta_preview, LV_BORDER_SIDE_LEFT, LV_PART_CURSOR);
    lv_obj_set_style_border_width(kb->ta_preview, 2, LV_PART_CURSOR);
    lv_obj_set_style_border_color(kb->ta_preview, lv_color_hex(FF6_CYAN), LV_PART_CURSOR);
    lv_obj_set_style_border_opa(kb->ta_preview, LV_OPA_COVER, LV_PART_CURSOR);
    lv_obj_set_style_pad_all(kb->ta_preview, 0, LV_PART_CURSOR);
    lv_obj_set_style_pad_left(kb->ta_preview, -1, LV_PART_CURSOR);
    lv_obj_set_scrollbar_mode(kb->ta_preview, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_flag(kb->ta_preview, LV_OBJ_FLAG_GESTURE_BUBBLE);
    kb_set_cursor_style(kb, 0, FF6_CYAN);

    kb->btn_clear = lv_btn_create(kb->top_bar);
    lv_obj_remove_style_all(kb->btn_clear);
    lv_obj_clear_flag(kb->btn_clear, LV_OBJ_FLAG_PRESS_LOCK);
    lv_obj_set_size(kb->btn_clear, 30, 28);
    lv_obj_align(kb->btn_clear, LV_ALIGN_RIGHT_MID, -4, 0);
    ff6_style_danger_btn(kb->btn_clear, 3);
    lv_obj_set_style_border_width(kb->btn_clear, 1, 0);
    lv_obj_add_event_cb(kb->btn_clear, cb_kb_clear, LV_EVENT_CLICKED, kb);
    {
        lv_obj_t *lx = lv_label_create(kb->btn_clear);
        lv_label_set_text(lx, "X");
        lv_obj_set_style_text_color(lx, lv_color_hex(FF6_TEXT), 0);
        lv_obj_set_style_text_font(lx, &lv_font_montserrat_14, 0);
        lv_obj_center(lx);
    }

    /* Subtle mode + gesture hint strip (y=84) */
    kb->lbl_mode_hint = lv_label_create(kb->root);
    lv_label_set_text(kb->lbl_mode_hint, "abc  |  Swipe -> 123  ^ CAPS");
    lv_obj_set_style_text_color(kb->lbl_mode_hint, lv_color_hex(FF6_SUBTEXT), 0);
    lv_obj_set_style_text_font(kb->lbl_mode_hint, &lv_font_montserrat_12, 0);
    lv_obj_align(kb->lbl_mode_hint, LV_ALIGN_TOP_MID, 0, 84);

    /* Main 3-row QWERTY key grid (all 26 letters on one screen: 10 + 9 + 7)
       Row 0 (y=106): 10 keys x 29px + 9 x 3px = 317px (fits 330px chord)
       Row 1 (y=150):  9 keys x 32px + 8 x 3px = 312px (fits 355px chord)
       Row 2 (y=194):  7 keys x 36px + 6 x 4px = 276px (fits 342px chord) */
    {
        const int row_kw[KNOBBY_KB_ROWS]  = {29, 32, 36};
        const int row_gap[KNOBBY_KB_ROWS] = { 3,  3,  4};
        const int row_y[KNOBBY_KB_ROWS]   = {106, 150, 194};
        const int kh = 40;

        for (int r = 0; r < KNOBBY_KB_ROWS; r++) {
            int cols = kb_row_counts[r];
            int kw = row_kw[r];
            int gap = row_gap[r];
            int total_w = cols * kw + (cols - 1) * gap;
            int start_x = (360 - total_w) / 2;

            for (int c = 0; c < cols; c++) {
                lv_obj_t *kbtn = make_kb_btn(kb->root, (lv_coord_t)kw, (lv_coord_t)kh,
                                             (lv_coord_t)(start_x + c * (kw + gap)),
                                             (lv_coord_t)row_y[r], cb_kb_char, kb);
                lv_obj_set_user_data(kbtn, (void *)(intptr_t)(r * KNOBBY_KB_MAX_COLS + c));
                lv_obj_t *kl = lv_label_create(kbtn);
                lv_label_set_text(kl, "a");
                lv_obj_set_style_text_color(kl, lv_color_hex(FF6_TEXT), 0);
                lv_obj_set_style_text_font(kl, &lv_font_montserrat_16, 0);
                lv_obj_center(kl);
                kb->key_btns[r][c] = kbtn;
                kb->key_lbls[r][c] = kl;
            }
        }
    }

    /* Row 4 (y=242): [Space (Hold+Slide)] [Bksp] [Action] */
    {
        lv_coord_t y4 = 242;
        lv_obj_t *l;

        /* Keep PRESS_LOCK enabled & disable GESTURE_BUBBLE on Spacebar so holding
           and sliding horizontally smoothly moves the cursor across the whole width
           without accidentally triggering the Swipe -> 123 mode gesture. */
        kb->btn_space = lv_btn_create(kb->root);
        lv_obj_remove_style_all(kb->btn_space);
        lv_obj_add_flag(kb->btn_space, LV_OBJ_FLAG_PRESS_LOCK);
        lv_obj_clear_flag(kb->btn_space, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_size(kb->btn_space, 106, 36);
        lv_obj_set_pos(kb->btn_space, 57, y4);
        ff6_style_btn(kb->btn_space, 3);
        lv_obj_set_style_border_width(kb->btn_space, 1, 0);
        lv_obj_add_event_cb(kb->btn_space, cb_kb_space_event, LV_EVENT_PRESSED, kb);
        lv_obj_add_event_cb(kb->btn_space, cb_kb_space_event, LV_EVENT_LONG_PRESSED, kb);
        lv_obj_add_event_cb(kb->btn_space, cb_kb_space_event, LV_EVENT_PRESSING, kb);
        lv_obj_add_event_cb(kb->btn_space, cb_kb_space_event, LV_EVENT_RELEASED, kb);
        lv_obj_add_event_cb(kb->btn_space, cb_kb_space_event, LV_EVENT_PRESS_LOST, kb);
        lv_obj_add_event_cb(kb->btn_space, cb_kb_space_event, LV_EVENT_CLICKED, kb);

        kb->lbl_space = lv_label_create(kb->btn_space);
        lv_label_set_text(kb->lbl_space, "Space");
        lv_obj_set_style_text_color(kb->lbl_space, lv_color_hex(FF6_TEXT), 0);
        lv_obj_set_style_text_font(kb->lbl_space, &lv_font_montserrat_14, 0);
        lv_obj_center(kb->lbl_space);

        lv_obj_t *bbk = make_kb_btn(kb->root, 52, 36, 169, y4, cb_kb_bksp, kb);
        l = lv_label_create(bbk);
        lv_label_set_text(l, LV_SYMBOL_BACKSPACE);
        lv_obj_set_style_text_color(l, lv_color_hex(FF6_GOLD), 0);
        lv_obj_set_style_text_font(l, &lv_font_montserrat_16, 0);
        lv_obj_center(l);

        kb->btn_action = make_kb_btn(kb->root, 76, 36, 227, y4, cb_kb_action, kb);
        lv_obj_set_style_bg_color(kb->btn_action, lv_color_hex(FF6_WIN_ELEV_TOP), 0);
        lv_obj_set_style_bg_grad_color(kb->btn_action, lv_color_hex(FF6_WIN_ELEV_BOT), 0);
        lv_obj_set_style_border_color(kb->btn_action, lv_color_hex(FF6_CYAN), 0);
        kb->lbl_action = lv_label_create(kb->btn_action);
        lv_label_set_text(kb->lbl_action, (action_label != NULL) ? action_label : "OK");
        lv_obj_set_style_text_color(kb->lbl_action, lv_color_hex(FF6_TEXT), 0);
        lv_obj_set_style_text_font(kb->lbl_action, &lv_font_montserrat_14, 0);
        lv_obj_center(kb->lbl_action);
    }

    /* Bottom Minimize button (y=286, centered, 118x34 — fits cleanly inside 226px chord) */
    kb->btn_minimize = make_kb_btn(kb->root, 118, 34, 121, 286, cb_kb_minimize, kb);
    {
        lv_obj_t *lm = lv_label_create(kb->btn_minimize);
        lv_label_set_text(lm, LV_SYMBOL_DOWN " Hide");
        lv_obj_set_style_text_color(lm, lv_color_hex(FF6_GOLD), 0);
        lv_obj_set_style_text_font(lm, &lv_font_montserrat_14, 0);
        lv_obj_center(lm);
    }

    kb_refresh(kb);
    return kb;
}

void knobby_kb_set_callbacks(knobby_kb_t *kb,
                             knobby_kb_void_cb_t on_clear,
                             knobby_kb_void_cb_t on_minimize)
{
    if (kb == NULL) return;
    kb->on_clear = on_clear;
    kb->on_minimize = on_minimize;
}

void knobby_kb_set_text(knobby_kb_t *kb, const char *text)
{
    if (kb == NULL || kb->ta_preview == NULL) return;
    const char *safe = (text != NULL) ? text : "";
    const char *cur = lv_textarea_get_text(kb->ta_preview);
    if (cur != NULL && strcmp(cur, safe) == 0) {
        return; /* Preserve existing cursor position when text is unchanged */
    }
    lv_textarea_set_text(kb->ta_preview, safe);
    lv_textarea_set_cursor_pos(kb->ta_preview, LV_TEXTAREA_CURSOR_LAST);
}

void knobby_kb_set_placeholder(knobby_kb_t *kb, const char *placeholder)
{
    if (kb == NULL || placeholder == NULL) return;
    snprintf(kb->placeholder, sizeof(kb->placeholder), "%s", placeholder);
    if (kb->ta_preview != NULL) {
        lv_textarea_set_placeholder_text(kb->ta_preview, kb->placeholder);
    }
}

void knobby_kb_set_action_label(knobby_kb_t *kb, const char *label)
{
    if (kb == NULL || kb->lbl_action == NULL || label == NULL) return;
    lv_label_set_text(kb->lbl_action, label);
}

static knobby_kb_t *active_kb = NULL;

void knobby_kb_set_visible(knobby_kb_t *kb, bool visible)
{
    if (kb == NULL || kb->root == NULL) return;
    if (visible) {
        active_kb = kb;
        lv_obj_clear_flag(kb->root, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(kb->root);
        kb_set_cursor_style(kb, KB_CURSOR_BLINK_MS, FF6_CYAN);
    } else {
        if (active_kb == kb) active_kb = NULL;
        kb_space_end_slide(kb);
        kb->suppress_space_click = false;
        lv_obj_add_flag(kb->root, LV_OBJ_FLAG_HIDDEN);
        /* Stop cursor blink animation while hidden so light-sleep isn't woken */
        kb_set_cursor_style(kb, 0, FF6_CYAN);
    }
}

bool knobby_kb_is_visible(const knobby_kb_t *kb)
{
    if (kb == NULL || kb->root == NULL) return false;
    return !lv_obj_has_flag(kb->root, LV_OBJ_FLAG_HIDDEN);
}

int knobby_kb_get_cursor(const knobby_kb_t *kb)
{
    if (kb == NULL || kb->ta_preview == NULL) return 0;
    return (int)lv_textarea_get_cursor_pos(kb->ta_preview);
}

void knobby_kb_set_cursor(knobby_kb_t *kb, int pos)
{
    if (kb == NULL || kb->ta_preview == NULL) return;
    lv_textarea_set_cursor_pos(kb->ta_preview, (int32_t)pos);
}

bool knobby_kb_insert_char(knobby_kb_t *kb, char *buf, size_t cap, char ch)
{
    if (buf == NULL || cap < 2) return false;
    size_t len = strlen(buf);
    if (len + 1 >= cap) return false;

    int cur = (kb != NULL) ? knobby_kb_get_cursor(kb) : (int)len;
    if (cur < 0) cur = 0;
    if ((size_t)cur > len) cur = (int)len;

    memmove(buf + cur + 1, buf + cur, len - (size_t)cur + 1);
    buf[cur] = ch;

    if (kb != NULL && kb->ta_preview != NULL) {
        lv_textarea_set_text(kb->ta_preview, buf);
        lv_textarea_set_cursor_pos(kb->ta_preview, (int32_t)(cur + 1));
    }
    return true;
}

bool knobby_kb_backspace(knobby_kb_t *kb, char *buf)
{
    if (buf == NULL) return false;
    size_t len = strlen(buf);
    if (len == 0) return false;

    int cur = (kb != NULL) ? knobby_kb_get_cursor(kb) : (int)len;
    if (cur <= 0) return false;
    if ((size_t)cur > len) cur = (int)len;

    memmove(buf + cur - 1, buf + cur, len - (size_t)cur + 1);

    if (kb != NULL && kb->ta_preview != NULL) {
        lv_textarea_set_text(kb->ta_preview, buf);
        lv_textarea_set_cursor_pos(kb->ta_preview, (int32_t)(cur - 1));
    }
    return true;
}

bool knobby_kb_handle_knob(int dir)
{
    if (active_kb == NULL || active_kb->root == NULL || active_kb->ta_preview == NULL) {
        return false;
    }
    if (lv_obj_has_flag(active_kb->root, LV_OBJ_FLAG_HIDDEN)) {
        return false;
    }
    if (lv_obj_get_screen(active_kb->root) != lv_scr_act()) {
        return false;
    }
    if (dir < 0) {
        lv_textarea_cursor_left(active_kb->ta_preview);
        kb_set_cursor_style(active_kb, KB_CURSOR_BLINK_MS, FF6_CYAN);
    } else if (dir > 0) {
        lv_textarea_cursor_right(active_kb->ta_preview);
        kb_set_cursor_style(active_kb, KB_CURSOR_BLINK_MS, FF6_CYAN);
    }
    return true;
}
