#include "meter_dialog.h"
#include "meter.h"
#include "ui_widgets.h"
#include <stdio.h>

enum {
    DIALOG_MAGENTA = 0x9B1D64,
    DIALOG_MAGENTA_EDGE = 0xC23585,
    DIALOG_MAGENTA_INACTIVE = 0x721248,
    DIALOG_BLUE = 0x124676,
    DIALOG_BLUE_EDGE = 0x297CB9,
    DIALOG_BLUE_INACTIVE = 0x0A3158,
    FREQUENCY_DIGITS = 4,
};

typedef enum { DIALOG_NONE, DIALOG_FREQ, DIALOG_MENU, DIALOG_SHUTDOWN } DialogType;
typedef enum { MENU_UNIT, MENU_ZERO, MENU_OFFSET, MENU_AVERAGE, MENU_CLEAR, MENU_COUNT } MenuItem;

typedef struct {
    lv_obj_t *box;
    lv_obj_t *label;
} Choice;

static struct {
    lv_obj_t *overlay;
    lv_obj_t *panels[DIALOG_SHUTDOWN + 1];
    Choice digits[FREQUENCY_DIGITS];
    Choice menu[MENU_COUNT];
    Choice shutdown[2];
    DialogType active;
    uint16_t frequency_draft;
    unsigned frequency_cursor;
    MenuItem menu_focus;
    bool shutdown_yes;
} dialog;

static const uint16_t digit_place[FREQUENCY_DIGITS] = { 1000, 100, 10, 1 };
static const char *const average_names[] = { "AUTO", "1x", "4x", "16x" };

static lv_obj_t *panel(DialogType type, lv_coord_t width, lv_coord_t height, uint32_t fill,
                       uint32_t edge, const char *title)
{
    lv_obj_t *box = ui_box(dialog.overlay, 0, 0, width, height, fill);
    lv_obj_center(box);
    lv_obj_set_style_border_width(box, 2, 0);
    lv_obj_set_style_border_color(box, lv_color_hex(edge), 0);
    lv_obj_align(ui_label(box, title, &lv_font_montserrat_18, UI_TEXT), LV_ALIGN_TOP_MID, 0, 7);
    dialog.panels[type] = box;
    ui_show(box, false);
    return box;
}

static Choice add_choice(lv_obj_t *parent, int x, int y, int width, int height,
                         const char *text, const lv_font_t *font)
{
    lv_obj_t *box = ui_box(parent, x, y, width, height, DIALOG_MAGENTA_INACTIVE);
    lv_obj_t *label = ui_label(box, text, font, UI_TEXT);
    lv_obj_center(label);
    return (Choice){ box, label };
}

static void refresh_frequency(void)
{
    for (unsigned index = 0; index < FREQUENCY_DIGITS; ++index) {
        const Choice *choice = &dialog.digits[index];
        char digit[] = { (char)('0' + dialog.frequency_draft / digit_place[index] % 10), 0 };
        const bool selected = index == dialog.frequency_cursor;
        ui_text(choice->label, digit);
        ui_background(choice->box, selected ? UI_TEXT : DIALOG_MAGENTA_INACTIVE);
        ui_foreground(choice->label, selected ? DIALOG_MAGENTA_INACTIVE : UI_TEXT);
    }
}

static void refresh_menu(void)
{
    const MeterStatus *meter = meter_status();
    char offset[16];
    snprintf(offset, sizeof(offset), "%+.1f dB", (double)meter->offset_db);
    const char *values[MENU_COUNT] = {
        meter->unit == METER_UNIT_DBM ? "dBm" : "W", "EXEC", offset,
        average_names[meter->average], "RESET",
    };
    for (MenuItem item = MENU_UNIT; item < MENU_COUNT; ++item) {
        ui_background(dialog.menu[item].box, item == dialog.menu_focus ? 0x367CB2 : DIALOG_BLUE_INACTIVE);
        ui_text(dialog.menu[item].label, values[item]);
    }
}

static void refresh_shutdown(void)
{
    for (unsigned choice = 0; choice < 2; ++choice) {
        const bool selected = choice == (dialog.shutdown_yes ? 0U : 1U);
        ui_background(dialog.shutdown[choice].box, selected ? UI_TEXT : DIALOG_MAGENTA_INACTIVE);
        ui_foreground(dialog.shutdown[choice].label, selected ? DIALOG_MAGENTA_INACTIVE : UI_TEXT);
    }
}

static void show_dialog(DialogType type)
{
    if (dialog.active != DIALOG_NONE) {
        ui_show(dialog.panels[dialog.active], false);
    }

    dialog.active = type;
    if (type != DIALOG_NONE) {
        ui_show(dialog.panels[type], true);
    }
    ui_show(dialog.overlay, type != DIALOG_NONE);
}

static void open_frequency(void)
{
    dialog.frequency_draft = meter_status()->frequency_10mhz;
    dialog.frequency_cursor = 0;
    refresh_frequency();
    show_dialog(DIALOG_FREQ);
}

static void add_frequency_panel(void)
{
    lv_obj_t *box = panel(DIALOG_FREQ, 256, 116, DIALOG_MAGENTA, DIALOG_MAGENTA_EDGE, "SET FREQ (GHz)");
    static const int positions[] = { 27, 64, 116, 153 };
    for (unsigned index = 0; index < FREQUENCY_DIGITS; ++index) {
        dialog.digits[index] = add_choice(box, positions[index], 37, 32, 40, "0", &lv_font_montserrat_22);
    }
    lv_obj_set_pos(ui_label(box, ".", &lv_font_montserrat_22, UI_TEXT), 102, 50);
    lv_obj_set_pos(ui_label(box, "GHz", &lv_font_montserrat_12, UI_TEXT), 196, 50);
    lv_obj_align(ui_label(box, "<> SEL   ^v VAL   ENT SAVE   FRQ ESC", &lv_font_montserrat_12, UI_TEXT),
                 LV_ALIGN_BOTTOM_MID, 0, -9);
}

static void add_menu_panel(void)
{
    lv_obj_t *box = panel(DIALOG_MENU, 258, 172, DIALOG_BLUE, DIALOG_BLUE_EDGE, "SYSTEM MENU");
    static const char *const labels[] = { "MAIN UNIT", "ZERO CAL", "ATTEN OFFSET", "AVERAGE", "CLEAR STATS" };

    for (MenuItem item = MENU_UNIT; item < MENU_COUNT; ++item) {
        lv_obj_t *row = ui_box(box, 8, 38 + item * 24, 238, 22, DIALOG_BLUE_INACTIVE);
        lv_obj_align(ui_label(row, labels[item], &lv_font_montserrat_14, UI_TEXT), LV_ALIGN_LEFT_MID, 8, 0);
        lv_obj_t *value = ui_label(row, "", &lv_font_montserrat_14, UI_TEXT);
        lv_obj_align(value, LV_ALIGN_RIGHT_MID, -8, 0);
        dialog.menu[item] = (Choice){ row, value };
    }
}

static void add_shutdown_panel(void)
{
    lv_obj_t *box = panel(DIALOG_SHUTDOWN, 244, 116, DIALOG_MAGENTA, DIALOG_MAGENTA_EDGE,
                          "SHUTDOWN METER?");
    dialog.shutdown[0] = add_choice(box, 20, 38, 94, 38, "YES", &lv_font_montserrat_18);
    dialog.shutdown[1] = add_choice(box, 126, 38, 94, 38, "NO", &lv_font_montserrat_18);
    lv_obj_align(ui_label(box, "<> SELECT    ENTER CONFIRM", &lv_font_montserrat_12, UI_TEXT),
                 LV_ALIGN_BOTTOM_MID, 0, -9);
}

void meter_dialog_init(lv_obj_t *screen)
{
    dialog.overlay = ui_box(screen, 0, 0, lv_pct(100), lv_pct(100), UI_BLACK);
    lv_obj_set_style_bg_opa(dialog.overlay, LV_OPA_60, 0);
    add_frequency_panel();
    add_menu_panel();
    add_shutdown_panel();
    ui_show(dialog.overlay, false);
}

static void frequency_key(BoardKey key)
{
    if (key == BOARD_KEY_LEFT || key == BOARD_KEY_RIGHT) {
        const unsigned step = key == BOARD_KEY_LEFT ? FREQUENCY_DIGITS - 1 : 1;
        dialog.frequency_cursor = (dialog.frequency_cursor + step) % FREQUENCY_DIGITS;
    } else if (key == BOARD_KEY_UP || key == BOARD_KEY_DOWN) {
        const unsigned place = digit_place[dialog.frequency_cursor];
        const int digit_count = dialog.frequency_cursor == 0 ? 5 : 10;
        const int digit = dialog.frequency_draft / place % 10;
        const int step = key == BOARD_KEY_UP ? 1 : -1;
        const int next = (digit + step + digit_count) % digit_count;
        int draft = dialog.frequency_draft + (next - digit) * (int)place;
        if (draft > METER_FREQ_MAX_10MHZ) {
            draft = METER_FREQ_MAX_10MHZ;
        }
        if (draft < METER_FREQ_MIN_10MHZ) {
            draft = METER_FREQ_MIN_10MHZ;
        }
        dialog.frequency_draft = (uint16_t)draft;
    } else if (key == BOARD_KEY_ENTER) {
        meter_set_frequency(dialog.frequency_draft);
        show_dialog(DIALOG_NONE);
        meter_ui_show_message("FREQUENCY SAVED", 1100);
        return;
    } else if (key == BOARD_KEY_FREQ || key == BOARD_KEY_MENU) {
        show_dialog(DIALOG_NONE);
        return;
    }
    refresh_frequency();
}

static int next_offset_preset(void)
{
    static const int presets[] = { 0, 10, 20, 30, -10 };
    const int offset = meter_status()->offset_db;
    const unsigned count = sizeof(presets) / sizeof(presets[0]);
    for (unsigned index = 0; index < count; ++index) {
        if (offset == presets[index]) {
            return presets[(index + 1U) % count];
        }
    }
    return presets[0];
}

static void menu_key(BoardKey key, MeterUiAction *action)
{
    if (key == BOARD_KEY_UP || key == BOARD_KEY_DOWN) {
        const int step = key == BOARD_KEY_UP ? -1 : 1;
        dialog.menu_focus = (MenuItem)((dialog.menu_focus + MENU_COUNT + step) % MENU_COUNT);
    } else if (key == BOARD_KEY_MENU) {
        show_dialog(DIALOG_NONE);
        return;
    } else if (key == BOARD_KEY_FREQ) {
        open_frequency();
        return;
    } else if (key == BOARD_KEY_LEFT || key == BOARD_KEY_RIGHT || key == BOARD_KEY_ENTER) {
        const bool enter = key == BOARD_KEY_ENTER;
        const int step = key == BOARD_KEY_LEFT ? -1 : 1;
        switch (dialog.menu_focus) {
        case MENU_UNIT:
            meter_toggle_unit();
            break;
        case MENU_ZERO:
            if (enter) {
                show_dialog(DIALOG_NONE);
                *action = METER_UI_ZERO_CAL;
                return;
            }
            break;
        case MENU_OFFSET:
            meter_set_offset(enter ? next_offset_preset() : meter_status()->offset_db + step);
            break;
        case MENU_AVERAGE:
            meter_step_average(step);
            break;
        case MENU_CLEAR:
            if (enter) {
                show_dialog(DIALOG_NONE);
                meter_clear_stats();
                meter_ui_show_message("STATS CLEARED", 1100);
                return;
            }
            break;
        case MENU_COUNT:
            break;
        }
    }
    refresh_menu();
}

static void shutdown_key(BoardKey key, MeterUiAction *action)
{
    if (key == BOARD_KEY_LEFT || key == BOARD_KEY_RIGHT ||
        key == BOARD_KEY_UP || key == BOARD_KEY_DOWN) {
        dialog.shutdown_yes = !dialog.shutdown_yes;
        refresh_shutdown();
    } else if (key == BOARD_KEY_ENTER) {
        show_dialog(DIALOG_NONE);
        if (dialog.shutdown_yes) {
            *action = METER_UI_SHUTDOWN;
        }
    } else if (key == BOARD_KEY_MENU || key == BOARD_KEY_FREQ) {
        show_dialog(DIALOG_NONE);
    }
}

bool meter_dialog_handle_key(BoardKey key, MeterUiAction *action)
{
    if (key == BOARD_KEY_POWER) {
        if (dialog.active == DIALOG_SHUTDOWN) {
            show_dialog(DIALOG_NONE);
        } else {
            dialog.shutdown_yes = true;
            refresh_shutdown();
            show_dialog(DIALOG_SHUTDOWN);
        }
        return true;
    }

    switch (dialog.active) {
    case DIALOG_FREQ:
        frequency_key(key);
        return true;
    case DIALOG_MENU:
        menu_key(key, action);
        return true;
    case DIALOG_SHUTDOWN:
        shutdown_key(key, action);
        return true;
    case DIALOG_NONE:
        if (key == BOARD_KEY_FREQ) {
            open_frequency();
            return true;
        }
        if (key == BOARD_KEY_MENU) {
            refresh_menu();
            show_dialog(DIALOG_MENU);
            return true;
        }
        return false;
    }
    return false;
}
