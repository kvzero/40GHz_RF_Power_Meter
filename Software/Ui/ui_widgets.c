#include "ui_widgets.h"
#include <string.h>

lv_obj_t *ui_box(lv_obj_t *parent, lv_coord_t x, lv_coord_t y,
                 lv_coord_t width, lv_coord_t height, uint32_t color)
{
    lv_obj_t *box = lv_obj_create(parent);
    lv_obj_remove_style_all(box);
    lv_obj_clear_flag(box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(box, x, y);
    lv_obj_set_size(box, width, height);
    lv_obj_set_style_bg_color(box, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    return box;
}

lv_obj_t *ui_label(lv_obj_t *parent, const char *text, const lv_font_t *font, uint32_t color)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
    lv_label_set_text_static(label, text);
    return label;
}

void ui_text(lv_obj_t *label, const char *text)
{
    if (strcmp(lv_label_get_text(label), text) != 0) {
        lv_label_set_text(label, text);
    }
}

void ui_background(lv_obj_t *obj, uint32_t rgb)
{
    lv_color_t color = lv_color_hex(rgb);
    if (lv_obj_get_style_bg_color(obj, LV_PART_MAIN).full != color.full) {
        lv_obj_set_style_bg_color(obj, color, 0);
    }
}

void ui_foreground(lv_obj_t *obj, uint32_t rgb)
{
    lv_color_t color = lv_color_hex(rgb);
    if (lv_obj_get_style_text_color(obj, LV_PART_MAIN).full != color.full) {
        lv_obj_set_style_text_color(obj, color, 0);
    }
}

void ui_show(lv_obj_t *obj, bool visible)
{
    if (visible == lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) {
        if (visible) {
            lv_obj_clear_flag(obj, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
        }
    }
}
