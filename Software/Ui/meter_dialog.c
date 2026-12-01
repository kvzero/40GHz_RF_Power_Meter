#include "meter_dialog.h"
#include "lan_settings.h"
#include "meter.h"
#include "meter_task.h"
#include "ui_widgets.h"
#include "usb_scpi.h"
#include <stdio.h>

enum {
    DIALOG_MAGENTA = 0x9B1D64,
    DIALOG_MAGENTA_EDGE = 0xC23585,
    DIALOG_MAGENTA_INACTIVE = 0x721248,
    FREQUENCY_DIGITS = 4,
    SYSTEM_MENU_WIDTH = 268,
    LAN_MENU_WIDTH = 280,
    MENU_VISIBLE_ROWS = 5,
    MENU_ROW_TOP = 29,
    MENU_ROW_PITCH = 25,
    MENU_ROW_HEIGHT = 23,
    MENU_SCROLL_HEIGHT = MENU_VISIBLE_ROWS * MENU_ROW_PITCH - 2,
};

typedef enum {
    DIALOG_NONE, DIALOG_FREQ, DIALOG_MENU, DIALOG_LAN, DIALOG_LAN_EXIT,
    DIALOG_USB_MODE, DIALOG_USB_CONFIRM, DIALOG_SHUTDOWN
} DialogType;
typedef enum {
    MENU_UNIT, MENU_ZERO, MENU_OFFSET, MENU_AVERAGE, MENU_CLEAR, MENU_LAN, MENU_USB, MENU_COUNT
} MenuItem;

typedef struct {
    lv_obj_t *box;
    lv_obj_t *label;
} Choice;

static struct {
    lv_obj_t *overlay;
    lv_obj_t *panels[DIALOG_SHUTDOWN + 1];
    Choice digits[FREQUENCY_DIGITS];
    Choice menu[MENU_VISIBLE_ROWS];
    lv_obj_t *menu_names[MENU_VISIBLE_ROWS];
    lv_obj_t *menu_scroll_thumb;
    Choice lan_exit[2];
    Choice usb_mode[2];
    Choice usb_confirm[2];
    Choice shutdown[2];
    DialogType active;
    uint16_t frequency_draft;
    unsigned frequency_cursor;
    MenuItem menu_focus;
    unsigned menu_top;
    bool lan_exit_yes;
    UsbScpiMode usb_draft;
    bool usb_confirm_yes;
    bool shutdown_yes;
} dialog;

static const uint16_t digit_place[FREQUENCY_DIGITS] = { 1000, 100, 10, 1 };
static const char *const average_names[] = { "AUTO", "1x", "4x", "16x" };
static const char *const menu_names[MENU_COUNT] = {
    "MAIN UNIT", "ZERO CAL", "ATTEN OFFSET", "AVERAGE", "CLEAR STATS", "LAN SETTINGS", "USB MODE",
};
static const char *const usb_mode_names[] = { "CDC", "USBTMC" };

static lv_obj_t *panel(DialogType type, lv_coord_t width, lv_coord_t height, uint32_t fill,
                       uint32_t edge, const char *title)
{
    lv_obj_t *box = ui_box(dialog.overlay, 0, 0, width, height, fill);
    lv_obj_center(box);
    lv_obj_set_style_border_width(box, 2, 0);
    lv_obj_set_style_border_color(box, lv_color_hex(edge), 0);
    if (title != NULL) {
        lv_obj_align(ui_label(box, title, &lv_font_montserrat_18, UI_TEXT), LV_ALIGN_TOP_MID, 0, 7);
    }
    dialog.panels[type] = box;
    ui_show(box, false);
    return box;
}

static Choice add_choice(lv_obj_t *parent, int x, int y, int width, int height,
                         const char *text, const lv_font_t *font, uint32_t fill)
{
    lv_obj_t *box = ui_box(parent, x, y, width, height, fill);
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
        ui_background(choice->box, selected ? UI_MENU_FOCUS : UI_MENU_ROW);
    }
}

static void refresh_menu(void)
{
    const MeterStatus *meter = meter_status();
    char offset[16];
    snprintf(offset, sizeof(offset), "%+.1f dB", (double)meter->offset_db);
    const char *values[MENU_COUNT] = {
        meter->unit == METER_UNIT_DBM ? "dBm" : "W", "EXEC", offset,
        average_names[meter->average], "RESET", ">", usb_mode_names[usb_scpi_mode()],
    };
    if (dialog.menu_focus < dialog.menu_top) {
        dialog.menu_top = dialog.menu_focus;
    } else if (dialog.menu_focus >= dialog.menu_top + MENU_VISIBLE_ROWS) {
        dialog.menu_top = dialog.menu_focus - MENU_VISIBLE_ROWS + 1;
    }
    for (unsigned row = 0; row < MENU_VISIBLE_ROWS; ++row) {
        const unsigned item = dialog.menu_top + row;
        ui_background(dialog.menu[row].box, item == dialog.menu_focus ? UI_MENU_FOCUS : UI_MENU_ROW);
        ui_text(dialog.menu_names[row], menu_names[item]);
        ui_text(dialog.menu[row].label, values[item]);
    }
    lv_obj_set_y(dialog.menu_scroll_thumb, (lv_coord_t)(MENU_SCROLL_HEIGHT * dialog.menu_top / MENU_COUNT));
}

static void refresh_lan_exit(void)
{
    for (unsigned i = 0; i < 2; ++i) {
        const bool selected = i == (dialog.lan_exit_yes ? 0U : 1U);
        ui_background(dialog.lan_exit[i].box, selected ? UI_MENU_FOCUS : UI_MENU_ROW);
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

static void refresh_usb_choices(const Choice *choices, unsigned selected)
{
    for (unsigned i = 0; i < 2; ++i) {
        ui_background(choices[i].box, i == selected ? UI_MENU_FOCUS : UI_MENU_ROW);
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
    lv_obj_t *box = panel(DIALOG_FREQ, 256, 116, UI_MENU_BG, UI_MENU_EDGE, "SET FREQ (GHz)");
    static const int positions[] = { 27, 64, 116, 153 };
    for (unsigned index = 0; index < FREQUENCY_DIGITS; ++index) {
        dialog.digits[index] = add_choice(box, positions[index], 37, 32, 40,
                                          "0", &lv_font_montserrat_22, UI_MENU_ROW);
    }
    lv_obj_set_pos(ui_label(box, ".", &lv_font_montserrat_22, UI_TEXT), 102, 50);
    lv_obj_set_pos(ui_label(box, "GHz", &lv_font_montserrat_12, UI_TEXT), 196, 50);
    lv_obj_align(ui_label(box, "<> SEL   ^v VAL   ENT SAVE   FRQ ESC", &lv_font_montserrat_12, UI_TEXT),
                 LV_ALIGN_BOTTOM_MID, 0, -9);
}

static lv_obj_t *menu_header(lv_obj_t *box, lv_coord_t width, const char *title)
{
    lv_obj_t *header = ui_box(box, 0, 0, width - 4, 23, UI_MENU_EDGE);
    lv_obj_align(ui_label(header, title, &lv_font_montserrat_14, UI_TEXT), LV_ALIGN_LEFT_MID, 8, 0);
    return header;
}

static void add_menu_panel(void)
{
    lv_obj_t *box = panel(DIALOG_MENU, SYSTEM_MENU_WIDTH, 182, UI_MENU_BG, UI_MENU_EDGE, NULL);
    menu_header(box, SYSTEM_MENU_WIDTH, "SYSTEM MENU");
    for (unsigned i = 0; i < MENU_VISIBLE_ROWS; ++i) {
        lv_obj_t *row = ui_box(box, 6, MENU_ROW_TOP + i * MENU_ROW_PITCH,
                               SYSTEM_MENU_WIDTH - 21, MENU_ROW_HEIGHT, UI_MENU_ROW);
        dialog.menu_names[i] = ui_label(row, "", &lv_font_montserrat_14, UI_TEXT);
        lv_obj_align(dialog.menu_names[i], LV_ALIGN_LEFT_MID, 8, 0);
        lv_obj_t *value = ui_label(row, "", &lv_font_montserrat_14, UI_TEXT);
        lv_obj_align(value, LV_ALIGN_RIGHT_MID, -8, 0);
        dialog.menu[i] = (Choice){ row, value };
    }
    lv_obj_t *track = ui_box(box, SYSTEM_MENU_WIDTH - 11, MENU_ROW_TOP, 4, MENU_SCROLL_HEIGHT, UI_MENU_ROW);
    dialog.menu_scroll_thumb = ui_box(track, 0, 0, 4, MENU_SCROLL_HEIGHT * MENU_VISIBLE_ROWS / MENU_COUNT,
                                     UI_MENU_EDGE);
    lv_obj_align(ui_label(box, "^v SELECT   <> EDIT   MENU EXIT", &lv_font_montserrat_12, UI_TEXT),
                 LV_ALIGN_BOTTOM_MID, 0, -8);
}

static void add_lan_panels(void)
{
    lv_obj_t *box = panel(DIALOG_LAN, LAN_MENU_WIDTH, 182, UI_MENU_BG, UI_MENU_EDGE, NULL);
    lv_obj_t *header = menu_header(box, LAN_MENU_WIDTH, "< LAN SETTINGS");
    lan_settings_init(box, header, LAN_MENU_WIDTH);

    box = panel(DIALOG_LAN_EXIT, 258, 130, UI_MENU_BG, UI_MENU_EDGE, "APPLY LAN CHANGES?");
    dialog.lan_exit[0] = add_choice(box, 12, 36, 230, 25, "YES", &lv_font_montserrat_14, UI_MENU_ROW);
    dialog.lan_exit[1] = add_choice(box, 12, 64, 230, 25, "NO", &lv_font_montserrat_14, UI_MENU_ROW);
    lv_obj_align(ui_label(box, "^v SELECT   ENTER OK   < BACK", &lv_font_montserrat_12, UI_TEXT),
                 LV_ALIGN_BOTTOM_MID, 0, -10);
}

static void add_usb_panels(void)
{
    lv_obj_t *box = panel(DIALOG_USB_MODE, 258, 130, UI_MENU_BG, UI_MENU_EDGE, "USB MODE");
    for (unsigned i = 0; i < 2; ++i) {
        dialog.usb_mode[i] = add_choice(box, 12, 36 + i * 28, 230, 25, usb_mode_names[i],
                                        &lv_font_montserrat_14, UI_MENU_ROW);
    }
    lv_obj_align(ui_label(box, "^v SELECT   ENTER OK   < BACK", &lv_font_montserrat_12, UI_TEXT),
                 LV_ALIGN_BOTTOM_MID, 0, -10);

    box = panel(DIALOG_USB_CONFIRM, 258, 148, UI_MENU_BG, UI_MENU_EDGE, "APPLY USB MODE?");
    lv_obj_align(ui_label(box, "USB WILL RECONNECT", &lv_font_montserrat_12, UI_TEXT),
                 LV_ALIGN_TOP_MID, 0, 32);
    dialog.usb_confirm[0] = add_choice(box, 12, 52, 230, 25, "YES", &lv_font_montserrat_14, UI_MENU_ROW);
    dialog.usb_confirm[1] = add_choice(box, 12, 80, 230, 25, "NO", &lv_font_montserrat_14, UI_MENU_ROW);
    lv_obj_align(ui_label(box, "^v SELECT   ENTER OK   < BACK", &lv_font_montserrat_12, UI_TEXT),
                 LV_ALIGN_BOTTOM_MID, 0, -10);
}

static void add_shutdown_panel(void)
{
    lv_obj_t *box = panel(DIALOG_SHUTDOWN, 244, 116, DIALOG_MAGENTA, DIALOG_MAGENTA_EDGE,
                          "SHUTDOWN METER?");
    dialog.shutdown[0] = add_choice(box, 20, 38, 94, 38, "YES", &lv_font_montserrat_18,
                                    DIALOG_MAGENTA_INACTIVE);
    dialog.shutdown[1] = add_choice(box, 126, 38, 94, 38, "NO", &lv_font_montserrat_18,
                                    DIALOG_MAGENTA_INACTIVE);
    lv_obj_align(ui_label(box, "<> SELECT    ENTER CONFIRM", &lv_font_montserrat_12, UI_TEXT),
                 LV_ALIGN_BOTTOM_MID, 0, -9);
}

void meter_dialog_init(lv_obj_t *screen)
{
    dialog.overlay = ui_box(screen, 0, 0, lv_pct(100), lv_pct(100), UI_BLACK);
    lv_obj_set_style_bg_opa(dialog.overlay, LV_OPA_60, 0);
    add_frequency_panel();
    add_menu_panel();
    add_lan_panels();
    add_usb_panels();
    add_shutdown_panel();
    ui_show(dialog.overlay, false);
}

void meter_dialog_update(void)
{
    if (dialog.active == DIALOG_LAN) {
        lan_settings_render();
    }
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
        case MENU_LAN:
            if (enter || key == BOARD_KEY_RIGHT) {
                lan_settings_open();
                show_dialog(DIALOG_LAN);
                return;
            }
            break;
        case MENU_USB:
            if (enter || key == BOARD_KEY_RIGHT) {
                dialog.usb_draft = usb_scpi_mode();
                refresh_usb_choices(dialog.usb_mode, dialog.usb_draft);
                show_dialog(DIALOG_USB_MODE);
                return;
            }
            break;
        case MENU_COUNT:
            break;
        }
    }
    refresh_menu();
}

static void lan_key(BoardKey key)
{
    switch (lan_settings_handle_key(key)) {
    case LAN_SETTINGS_BACK:
        show_dialog(DIALOG_MENU);
        break;
    case LAN_SETTINGS_CONFIRM_EXIT:
        dialog.lan_exit_yes = false;
        refresh_lan_exit();
        show_dialog(DIALOG_LAN_EXIT);
        break;
    case LAN_SETTINGS_STAY:
        break;
    }
}

static void lan_exit_key(BoardKey key)
{
    if (key == BOARD_KEY_UP || key == BOARD_KEY_DOWN) {
        dialog.lan_exit_yes = !dialog.lan_exit_yes;
        refresh_lan_exit();
    } else if (key == BOARD_KEY_LEFT) {
        show_dialog(DIALOG_LAN);
    } else if (key == BOARD_KEY_ENTER) {
        const bool leave = !dialog.lan_exit_yes || lan_settings_apply();
        show_dialog(leave ? DIALOG_MENU : DIALOG_LAN);
    }
}

static void usb_mode_key(BoardKey key)
{
    if (key == BOARD_KEY_UP || key == BOARD_KEY_DOWN) {
        dialog.usb_draft = dialog.usb_draft == USB_SCPI_CDC ? USB_SCPI_TMC : USB_SCPI_CDC;
        refresh_usb_choices(dialog.usb_mode, dialog.usb_draft);
    } else if (key == BOARD_KEY_LEFT || key == BOARD_KEY_MENU) {
        show_dialog(DIALOG_MENU);
    } else if (key == BOARD_KEY_ENTER || key == BOARD_KEY_RIGHT) {
        if (dialog.usb_draft == usb_scpi_mode()) {
            show_dialog(DIALOG_MENU);
        } else {
            dialog.usb_confirm_yes = false;
            refresh_usb_choices(dialog.usb_confirm, 1);
            show_dialog(DIALOG_USB_CONFIRM);
        }
    }
}

static void usb_confirm_key(BoardKey key)
{
    if (key == BOARD_KEY_UP || key == BOARD_KEY_DOWN) {
        dialog.usb_confirm_yes = !dialog.usb_confirm_yes;
        refresh_usb_choices(dialog.usb_confirm, dialog.usb_confirm_yes ? 0 : 1);
    } else if (key == BOARD_KEY_LEFT || key == BOARD_KEY_MENU) {
        show_dialog(DIALOG_USB_MODE);
    } else if (key == BOARD_KEY_ENTER) {
        if (dialog.usb_confirm_yes) {
            usb_scpi_set_mode(dialog.usb_draft);
            refresh_menu();
            show_dialog(DIALOG_MENU);
        } else {
            show_dialog(DIALOG_USB_MODE);
        }
    }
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

    if (meter_task_remote() && dialog.active != DIALOG_SHUTDOWN) {
        return true;
    }

    switch (dialog.active) {
    case DIALOG_FREQ:
        frequency_key(key);
        return true;
    case DIALOG_MENU:
        menu_key(key, action);
        return true;
    case DIALOG_LAN:
        lan_key(key);
        return true;
    case DIALOG_LAN_EXIT:
        lan_exit_key(key);
        return true;
    case DIALOG_USB_MODE:
        usb_mode_key(key);
        return true;
    case DIALOG_USB_CONFIRM:
        usb_confirm_key(key);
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
