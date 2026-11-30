#ifndef UI_WIDGETS_H
#define UI_WIDGETS_H

#include "lvgl.h"

enum {
    UI_BLACK = 0x000000,
    UI_AMBER = 0xF5A623,
    UI_TEXT = 0xF2F2F2,
    UI_MUTED = 0x969696,
    UI_MENU_BG = 0x124676,
    UI_MENU_EDGE = 0x297CB9,
    UI_MENU_ROW = 0x0A3158,
    UI_MENU_FOCUS = 0x367CB2,
};

lv_obj_t *ui_box(lv_obj_t *parent, lv_coord_t x, lv_coord_t y,
                 lv_coord_t width, lv_coord_t height, uint32_t color);
lv_obj_t *ui_label(lv_obj_t *parent, const char *text, const lv_font_t *font, uint32_t color);
void ui_text(lv_obj_t *label, const char *text);
void ui_background(lv_obj_t *obj, uint32_t rgb);
void ui_foreground(lv_obj_t *obj, uint32_t rgb);
void ui_show(lv_obj_t *obj, bool visible);

#endif
