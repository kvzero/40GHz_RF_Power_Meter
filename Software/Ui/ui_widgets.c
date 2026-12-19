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

static void draw_digit_strip(lv_event_t *event)
{
    const UiDigitStrip *strip = lv_event_get_user_data(event);
    lv_draw_ctx_t *draw = lv_event_get_draw_ctx(event);
    lv_area_t bounds;
    lv_obj_get_coords(strip->box, &bounds);
    lv_draw_rect_dsc_t rectangle;
    lv_draw_rect_dsc_init(&rectangle);
    lv_draw_label_dsc_t label;
    lv_draw_label_dsc_init(&label);
    label.font = strip->font;
    label.align = LV_TEXT_ALIGN_CENTER;

    lv_coord_t x = bounds.x1;
    const lv_coord_t y = bounds.y1 + (lv_area_get_height(&bounds) - strip->font->line_height) / 2;
    unsigned index = 0;
    for (const char *digit = strip->text; *digit != '\0'; ++digit) {
        const bool dot = *digit == '.';
        const lv_coord_t width = dot ? strip->dot_width : strip->cell_width;
        const bool selected = !dot && index == strip->cursor;
        if (!dot) {
            const lv_area_t cell = { x, bounds.y1, x + width - 2, bounds.y2 };
            rectangle.bg_color = lv_color_hex(selected ? UI_AMBER : UI_MENU_ROW);
            lv_draw_rect(draw, &rectangle, &cell);
            ++index;
        }
        const lv_area_t text_area = { x, y, x + width - (dot ? 1 : 2), bounds.y2 };
        const char glyph[] = { *digit, '\0' };
        label.color = lv_color_hex(selected ? UI_BLACK : UI_TEXT);
        lv_draw_label(draw, &label, &text_area, glyph, NULL);
        x += width;
    }
}

void ui_digit_strip_init(UiDigitStrip *strip, lv_obj_t *parent, const char *text,
                         const lv_font_t *font, lv_coord_t cell_width, lv_coord_t dot_width,
                         lv_coord_t height)
{
    lv_coord_t width = 0;
    for (const char *digit = text; *digit != '\0'; ++digit) {
        width += *digit == '.' ? dot_width : cell_width;
    }
    strip->font = font;
    strip->cell_width = cell_width;
    strip->dot_width = dot_width;
    strip->box = ui_box(parent, 0, 0, width, height, UI_BLACK);
    lv_obj_set_style_bg_opa(strip->box, LV_OPA_TRANSP, 0);
    lv_obj_add_event_cb(strip->box, draw_digit_strip, LV_EVENT_DRAW_MAIN, strip);
    ui_digit_strip_set(strip, text, 0);
}

void ui_digit_strip_set(UiDigitStrip *strip, const char *text, unsigned cursor)
{
    if (cursor != strip->cursor || strcmp(strip->text, text) != 0) {
        strcpy(strip->text, text);
        strip->cursor = cursor;
        lv_obj_invalidate(strip->box);
    }
}

bool ui_digit_move(unsigned *cursor, unsigned count, BoardKey key)
{
    if (key == BOARD_KEY_LEFT) {
        if (*cursor == 0) {
            return false;
        }
        --*cursor;
    } else if (*cursor + 1 < count) {
        ++*cursor;
    }
    return true;
}

const char *ui_value_edit_hint(void)
{
    return "^v VAL  </ENT SAVE  MENU SAVE+EXIT";
}

const char *ui_digit_edit_hint(unsigned cursor)
{
    return cursor == 0 ? "^v VAL  > NEXT  </ENT SAVE" : "<> DIGIT  ^v VAL  ENT SAVE";
}
