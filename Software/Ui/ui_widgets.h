#ifndef UI_WIDGETS_H
#define UI_WIDGETS_H

#include "lvgl.h"
#include "board.h"

enum {
    UI_BLACK = 0x000000,
    UI_AMBER = 0xF5A623,
    UI_TEXT = 0xF2F2F2,
    UI_MUTED = 0x969696,
    UI_MENU_BG = 0x132639,
    UI_MENU_HEADER = 0x214561,
    UI_MENU_EDGE = 0x386785,
    UI_MENU_ROW = 0x1A3249,
    UI_MENU_FOCUS = 0x2D5777,
    UI_MENU_VALUE = 0xC0D5E5,
};

lv_obj_t *ui_box(lv_obj_t *parent, lv_coord_t x, lv_coord_t y,
                 lv_coord_t width, lv_coord_t height, uint32_t color);
lv_obj_t *ui_label(lv_obj_t *parent, const char *text, const lv_font_t *font, uint32_t color);
void ui_text(lv_obj_t *label, const char *text);
void ui_background(lv_obj_t *obj, uint32_t rgb);
void ui_foreground(lv_obj_t *obj, uint32_t rgb);
void ui_show(lv_obj_t *obj, bool visible);

typedef struct {
    lv_obj_t *box;
    const lv_font_t *font;
    char text[16];
    unsigned cursor;
    lv_coord_t cell_width;
    lv_coord_t dot_width;
} UiDigitStrip;

/** Dots occupy space but are skipped by the cursor. */
void ui_digit_strip_init(UiDigitStrip *strip, lv_obj_t *parent, const char *text,
                         const lv_font_t *font, lv_coord_t cell_width, lv_coord_t dot_width,
                         lv_coord_t height);
void ui_digit_strip_set(UiDigitStrip *strip, const char *text, unsigned cursor);
/** Move a list editor's cursor. LEFT on the first digit cancels the edit. */
bool ui_digit_move(unsigned *cursor, unsigned count, BoardKey key);
const char *ui_value_edit_hint(void);
const char *ui_digit_edit_hint(unsigned cursor);

#endif
