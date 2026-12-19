#include "meter_dialog.h"
#include "lan_settings.h"
#include "meter_task.h"
#include "ui_widgets.h"
#include "usb_scpi.h"
#include <math.h>
#include <stdio.h>

enum {
    DIALOG_MAGENTA = 0x9B1D64,
    DIALOG_MAGENTA_EDGE = 0xC23585,
    DIALOG_MAGENTA_INACTIVE = 0x721248,
    FREQUENCY_DIGITS = 5,
    FREQUENCY_MIN_MHZ = RF_TABLE_MIN_KHZ / 1000,
    FREQUENCY_MAX_MHZ = RF_TABLE_MAX_KHZ / 1000,
    OFFSET_DIGITS = 6,
    CENTIDB_PER_DB = 100,
    OFFSET_MAX_CDB = METER_GAIN_MAX_DB * CENTIDB_PER_DB,
    MENU_WIDTH = 268,
    LAN_MENU_WIDTH = 280,
    MENU_ROWS = 5,
    MENU_ROW_TOP = 29,
    MENU_ROW_PITCH = 25,
    MENU_ROW_HEIGHT = 23,
    MENU_FOOTER_HEIGHT = 28,
    MENU_RIGHT_INSET = 8,
    MENU_ARROW_SPACE = 16,
};

typedef enum {
    DIALOG_NONE, DIALOG_FREQ, DIALOG_MENU, DIALOG_LAN,
    DIALOG_LAN_CONFIRM, DIALOG_SHUTDOWN,
} DialogType;

typedef enum { MENU_ROOT, MENU_RELATIVE, MENU_OFFSET, MENU_SCALE, MENU_INTERFACE, MENU_COUNT } MenuPage;
typedef enum { MENU_OPEN, MENU_VALUE, MENU_DIGITS, MENU_ACTION } MenuInput;
typedef enum {
    ITEM_UNIT, ITEM_RELATIVE, ITEM_OFFSET, ITEM_SCALE, ITEM_INTERFACE,
    ITEM_SET_REF, ITEM_REL_MODE, ITEM_REL_UNIT, ITEM_OFFSET_STATE, ITEM_OFFSET_VALUE,
    ITEM_PWR_LOW, ITEM_PWR_HIGH, ITEM_REL_LOW, ITEM_REL_HIGH, ITEM_LAN, ITEM_USB,
} MenuItem;

typedef struct {
    const char *name;
    MenuItem item;
    MenuInput input;
} MenuRow;

typedef struct {
    const char *title;
    const MenuRow *rows;
    unsigned count;
} MenuDefinition;

typedef struct {
    lv_obj_t *box;
    lv_obj_t *name;
    lv_obj_t *value;
    lv_obj_t *arrow;
} MenuWidgets;

typedef struct {
    lv_obj_t *box[2];
    lv_obj_t *label[2];
    bool yes;
} Confirmation;

static struct {
    lv_obj_t *overlay;
    lv_obj_t *panels[DIALOG_SHUTDOWN + 1];
    lv_obj_t *title;
    lv_obj_t *help;
    MenuWidgets rows[MENU_ROWS];
    UiDigitStrip frequency_digits;
    UiDigitStrip offset_digits;
    lv_obj_t *offset_editor;
    Confirmation confirmations[DIALOG_SHUTDOWN - DIALOG_LAN_CONFIRM + 1];
    DialogType active;
    DialogType menu_surface;
    DialogType lan_exit_target;
    DialogType shutdown_return;
    MenuPage page;
    unsigned focus[MENU_COUNT];
    unsigned cursor;
    uint16_t frequency_initial_mhz;
    uint16_t frequency_draft_mhz;
    int32_t offset_cdb;
    double value_initial;
    double value_draft;
    bool offset_negative;
    bool editing;
    bool reference_hint_on_exit;
} dialog;

static const MenuRow root_rows[] = {
    { "UNIT", ITEM_UNIT, MENU_VALUE },
    { "RELATIVE", ITEM_RELATIVE, MENU_OPEN },
    { "OFFSET", ITEM_OFFSET, MENU_OPEN },
    { "SCALE", ITEM_SCALE, MENU_OPEN },
    { "INTERFACE", ITEM_INTERFACE, MENU_OPEN },
};

static const MenuRow relative_rows[] = {
    { "SET REF", ITEM_SET_REF, MENU_ACTION },
    { "REL MODE", ITEM_REL_MODE, MENU_VALUE },
    { "REL UNIT", ITEM_REL_UNIT, MENU_VALUE },
};

static const MenuRow offset_rows[] = {
    { "STATE", ITEM_OFFSET_STATE, MENU_VALUE },
    { "VALUE", ITEM_OFFSET_VALUE, MENU_DIGITS },
};

static const MenuRow scale_rows[] = {
    { "PWR LOW", ITEM_PWR_LOW, MENU_VALUE },
    { "PWR HIGH", ITEM_PWR_HIGH, MENU_VALUE },
    { "REL LOW", ITEM_REL_LOW, MENU_VALUE },
    { "REL HIGH", ITEM_REL_HIGH, MENU_VALUE },
};

static const MenuRow interface_rows[] = {
    { "LAN", ITEM_LAN, MENU_OPEN },
    { "USB", ITEM_USB, MENU_VALUE },
};

#define MENU_PAGE(title, rows) { title, rows, sizeof(rows) / sizeof((rows)[0]) }
static const MenuDefinition menus[MENU_COUNT] = {
    [MENU_ROOT] = MENU_PAGE("MENU", root_rows),
    [MENU_RELATIVE] = MENU_PAGE("RELATIVE", relative_rows),
    [MENU_OFFSET] = MENU_PAGE("OFFSET", offset_rows),
    [MENU_SCALE] = MENU_PAGE("SCALE", scale_rows),
    [MENU_INTERFACE] = MENU_PAGE("INTERFACE", interface_rows),
};
#undef MENU_PAGE

static const char *on_off(bool enabled)
{
    return enabled ? "ON" : "OFF";
}

static const char *usb_name(UsbScpiMode mode)
{
    return mode == USB_SCPI_TMC ? "USBTMC" : "CDC";
}

static lv_obj_t *panel(DialogType type, lv_coord_t width, lv_coord_t height,
                       uint32_t fill, uint32_t edge, const char *title)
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

static lv_obj_t *menu_header(lv_obj_t *box, lv_coord_t width, const char *title)
{
    lv_obj_t *header = ui_box(box, 0, 0, width - 4, 23, UI_MENU_HEADER);
    lv_obj_align(ui_label(header, title, &lv_font_montserrat_14, UI_TEXT), LV_ALIGN_LEFT_MID, 8, 0);
    return header;
}

static void show_dialog(DialogType type)
{
    if (dialog.active != DIALOG_NONE) {
        ui_show(dialog.panels[dialog.active], false);
    }
    dialog.active = type;
    if (type == DIALOG_MENU || type == DIALOG_LAN) {
        dialog.menu_surface = type;
    }
    if (type == DIALOG_NONE) {
        if (dialog.reference_hint_on_exit && meter_status()->settings.relative_enabled) {
            meter_ui_show_reference_hint();
        }
        dialog.reference_hint_on_exit = false;
    } else {
        ui_show(dialog.panels[type], true);
    }
    ui_show(dialog.overlay, type != DIALOG_NONE);
}

static bool relative_scale(MenuItem item)
{
    return item == ITEM_REL_LOW || item == ITEM_REL_HIGH;
}

static bool upper_scale(MenuItem item)
{
    return item == ITEM_PWR_HIGH || item == ITEM_REL_HIGH;
}

static MeterScale scale_for(MenuItem item, const MeterSettings *settings)
{
    return relative_scale(item) ? settings->relative_scale : settings->power_scale;
}

static double editable_value(MenuItem item)
{
    const MeterSettings *settings = &meter_status()->settings;
    switch (item) {
    case ITEM_UNIT: return settings->power_unit;
    case ITEM_REL_MODE: return settings->relative_enabled;
    case ITEM_REL_UNIT: return settings->ratio_unit;
    case ITEM_OFFSET_STATE: return settings->gain_enabled;
    case ITEM_USB: return usb_scpi_mode();
    default: {
        const MeterScale scale = scale_for(item, settings);
        return upper_scale(item) ? scale.upper : scale.lower;
    }
    }
}

static void menu_row_value(MenuItem item, MenuItem focused, char *text, size_t size)
{
    const MeterSettings *settings = &meter_status()->settings;
    const bool editing = dialog.editing && item == focused;
    switch (item) {
    case ITEM_UNIT:
    case ITEM_REL_UNIT:
        snprintf(text, size, "%s", meter_unit_symbol((MeterUnit)(editing ? dialog.value_draft :
                                                               editable_value(item))));
        break;
    case ITEM_RELATIVE:
    case ITEM_REL_MODE:
        snprintf(text, size, "%s", on_off(editing ? dialog.value_draft != 0.0 :
                                                     settings->relative_enabled));
        break;
    case ITEM_SET_REF:
        if (settings->reference_valid) {
            snprintf(text, size, "%+.2f dBm", settings->reference_dbm);
        } else {
            snprintf(text, size, "--");
        }
        break;
    case ITEM_OFFSET:
        if (settings->gain_enabled) {
            snprintf(text, size, "%+.2f dB", settings->gain_db);
        } else {
            snprintf(text, size, "OFF");
        }
        break;
    case ITEM_OFFSET_STATE:
        snprintf(text, size, "%s", on_off(editing ? dialog.value_draft != 0.0 :
                                                     settings->gain_enabled));
        break;
    case ITEM_OFFSET_VALUE:
        snprintf(text, size, "%+.2f dB", settings->gain_db);
        break;
    case ITEM_PWR_LOW:
    case ITEM_PWR_HIGH:
    case ITEM_REL_LOW:
    case ITEM_REL_HIGH: {
        const MeterUnit unit = relative_scale(item) ? settings->ratio_unit : settings->power_unit;
        MeterScale scale = scale_for(item, settings);
        if (dialog.editing && relative_scale(item) == relative_scale(focused)) {
            if (upper_scale(focused)) {
                scale.upper = dialog.value_draft;
            } else {
                scale.lower = dialog.value_draft;
            }
        }
        MeterScaleText bounds;
        meter_ui_format_scale(scale, unit, &bounds);
        snprintf(text, size, "%s", upper_scale(item) ? bounds.upper : bounds.lower);
        break;
    }
    case ITEM_USB:
        snprintf(text, size, "%s", usb_name(editing ? (UsbScpiMode)dialog.value_draft : usb_scpi_mode()));
        break;
    default:
        text[0] = '\0';
        break;
    }
}

static void refresh_menu(void)
{
    const MenuDefinition *menu = &menus[dialog.page];
    const unsigned focus = dialog.focus[dialog.page];
    const MenuRow *focused = &menu->rows[focus];
    const MenuInput input = focused->input;
    const bool editing_offset = dialog.editing && input == MENU_DIGITS;

    lv_obj_set_height(dialog.panels[DIALOG_MENU],
                      MENU_ROW_TOP + menu->count * MENU_ROW_PITCH + MENU_FOOTER_HEIGHT);
    ui_text(dialog.title, menu->title);
    const char *hint = input == MENU_ACTION ? "^v SEL  ENT SET  < BACK  MENU EXIT" :
                                            "^v SEL  >/ENT OPEN  < BACK  MENU EXIT";
    if (dialog.editing) {
        hint = editing_offset ? ui_digit_edit_hint(dialog.cursor) : ui_value_edit_hint();
    }
    ui_text(dialog.help, hint);

    for (unsigned i = 0; i < MENU_ROWS; ++i) {
        const MenuWidgets *widgets = &dialog.rows[i];
        ui_show(widgets->box, i < menu->count);
        if (i < menu->count) {
            const MenuRow *row = &menu->rows[i];
            const bool selected = i == focus;
            const bool editing = selected && dialog.editing;
            const bool opens_page = row->input == MENU_OPEN;
            const lv_coord_t value_x = -MENU_RIGHT_INSET - (opens_page ? MENU_ARROW_SPACE : 0);
            char value[28];
            menu_row_value(row->item, focused->item, value, sizeof(value));
            ui_background(widgets->box, selected ? UI_MENU_FOCUS : UI_MENU_ROW);
            ui_text(widgets->name, row->name);
            ui_text(widgets->value, value);
            ui_show(widgets->value, !(editing && input == MENU_DIGITS));
            ui_foreground(widgets->value, editing ? UI_AMBER : UI_MENU_VALUE);
            if (lv_obj_get_style_x(widgets->value, LV_PART_MAIN) != value_x) {
                lv_obj_set_x(widgets->value, value_x);
            }
            ui_show(widgets->arrow, opens_page);
        }
    }

    ui_show(dialog.offset_editor, editing_offset);
    if (editing_offset) {
        char text[8];
        snprintf(text, sizeof(text), "%c%03u.%02u", dialog.offset_negative ? '-' : '+',
                 (unsigned)(dialog.offset_cdb / CENTIDB_PER_DB),
                 (unsigned)(dialog.offset_cdb % CENTIDB_PER_DB));
        ui_digit_strip_set(&dialog.offset_digits, text, dialog.cursor);
    }
}

static void add_menu_panel(void)
{
    lv_obj_t *box = panel(DIALOG_MENU, MENU_WIDTH, 182, UI_MENU_BG, UI_MENU_EDGE, NULL);
    dialog.title = lv_obj_get_child(menu_header(box, MENU_WIDTH, "MENU"), 0);
    for (unsigned i = 0; i < MENU_ROWS; ++i) {
        MenuWidgets *row = &dialog.rows[i];
        row->box = ui_box(box, 6, MENU_ROW_TOP + i * MENU_ROW_PITCH,
                          MENU_WIDTH - 16, MENU_ROW_HEIGHT, UI_MENU_ROW);
        row->name = ui_label(row->box, "", &lv_font_montserrat_14, UI_TEXT);
        row->value = ui_label(row->box, "", &lv_font_montserrat_14, UI_MENU_VALUE);
        row->arrow = ui_label(row->box, LV_SYMBOL_RIGHT, &lv_font_montserrat_12, UI_MENU_VALUE);
        lv_obj_align(row->name, LV_ALIGN_LEFT_MID, 8, 0);
        lv_obj_align(row->value, LV_ALIGN_RIGHT_MID, -MENU_RIGHT_INSET, 0);
        lv_obj_align(row->arrow, LV_ALIGN_RIGHT_MID, -MENU_RIGHT_INSET, 0);
    }
    dialog.offset_editor = ui_box(dialog.rows[1].box, 0, 0, 125, 21, UI_MENU_ROW);
    lv_obj_set_style_bg_opa(dialog.offset_editor, LV_OPA_TRANSP, 0);
    lv_obj_align(dialog.offset_editor, LV_ALIGN_RIGHT_MID, -MENU_RIGHT_INSET, 0);
    ui_digit_strip_init(&dialog.offset_digits, dialog.offset_editor, "+000.00",
                        &lv_font_montserrat_14, 16, 5, 19);
    lv_obj_align(dialog.offset_digits.box, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_align(ui_label(dialog.offset_editor, "dB", &lv_font_montserrat_12, UI_TEXT),
                 LV_ALIGN_RIGHT_MID, 0, 0);
    dialog.help = ui_label(box, "", &lv_font_montserrat_12, UI_MENU_VALUE);
    lv_obj_align(dialog.help, LV_ALIGN_BOTTOM_MID, 0, -8);
}

static void refresh_frequency(void)
{
    char text[7];
    snprintf(text, sizeof(text), "%02u.%03u", dialog.frequency_draft_mhz / 1000U,
             dialog.frequency_draft_mhz % 1000U);
    ui_digit_strip_set(&dialog.frequency_digits, text, dialog.cursor);
}

static void open_menu(void)
{
    if (dialog.menu_surface == DIALOG_LAN) {
        lan_settings_open();
    }
    show_dialog(dialog.menu_surface);
}

static void open_frequency(void)
{
    dialog.frequency_initial_mhz = (uint16_t)(meter_status()->settings.frequency_hz / 1.0e6 + 0.5);
    dialog.frequency_draft_mhz = dialog.frequency_initial_mhz;
    dialog.cursor = 0;
    refresh_frequency();
    show_dialog(DIALOG_FREQ);
}

static void add_frequency_panel(void)
{
    lv_obj_t *box = panel(DIALOG_FREQ, 272, 116, UI_MENU_BG, UI_MENU_EDGE, "SET FREQ");
    ui_digit_strip_init(&dialog.frequency_digits, box, "00.000", &lv_font_montserrat_22, 36, 12, 40);
    lv_obj_set_pos(dialog.frequency_digits.box, 22, 37);
    lv_obj_set_pos(ui_label(box, "GHz", &lv_font_montserrat_12, UI_TEXT), 225, 50);
    lv_obj_align(ui_label(box, "<> DIGIT  ^v VAL  ENTER/MENU SAVE", &lv_font_montserrat_12, UI_TEXT),
                 LV_ALIGN_BOTTOM_MID, 0, -9);
}

static void frequency_key(BoardKey key)
{
    if (key == BOARD_KEY_LEFT || key == BOARD_KEY_RIGHT) {
        const unsigned step = key == BOARD_KEY_LEFT ? FREQUENCY_DIGITS - 1 : 1;
        dialog.cursor = (dialog.cursor + step) % FREQUENCY_DIGITS;
    } else if (key == BOARD_KEY_UP || key == BOARD_KEY_DOWN) {
        static const uint16_t places[FREQUENCY_DIGITS] = { 10000, 1000, 100, 10, 1 };
        const unsigned place = places[dialog.cursor];
        const int count = dialog.cursor == 0 ? 5 : 10;
        const int digit = dialog.frequency_draft_mhz / place % 10;
        const int next = (digit + (key == BOARD_KEY_UP ? 1 : -1) + count) % count;
        int draft = dialog.frequency_draft_mhz + (next - digit) * (int)place;
        if (draft > FREQUENCY_MAX_MHZ) {
            draft = FREQUENCY_MAX_MHZ;
        } else if (draft < FREQUENCY_MIN_MHZ) {
            draft = FREQUENCY_MIN_MHZ;
        }
        dialog.frequency_draft_mhz = (uint16_t)draft;
    } else if (key == BOARD_KEY_ENTER || key == BOARD_KEY_FREQ || key == BOARD_KEY_MENU) {
        if (dialog.frequency_draft_mhz != dialog.frequency_initial_mhz) {
            meter_runtime_panel_change((MeterChange){ .setting = METER_SET_FREQUENCY,
                .data.value = dialog.frequency_draft_mhz * 1.0e6 });
        }
        if (key == BOARD_KEY_MENU) {
            open_menu();
        } else {
            show_dialog(DIALOG_NONE);
        }
        return;
    }
    refresh_frequency();
}

static Confirmation *confirmation_for(DialogType type)
{
    return &dialog.confirmations[type - DIALOG_LAN_CONFIRM];
}

static void add_confirmation(DialogType type, const char *title)
{
    const bool shutdown = type == DIALOG_SHUTDOWN;
    lv_obj_t *box = panel(type, 258, 130,
                         shutdown ? DIALOG_MAGENTA : UI_MENU_BG,
                         shutdown ? DIALOG_MAGENTA_EDGE : UI_MENU_EDGE, title);
    Confirmation *choices = confirmation_for(type);
    for (unsigned i = 0; i < 2; ++i) {
        choices->box[i] = ui_box(box, 12, 36 + i * 28, 230, 25, UI_MENU_ROW);
        choices->label[i] = ui_label(choices->box[i], i == 0 ? "YES" : "NO",
                                     &lv_font_montserrat_14, UI_TEXT);
        lv_obj_center(choices->label[i]);
    }
    const char *hint = shutdown ? "^v SEL  ENT OK  </POWER CANCEL" :
                                  "^v SEL  ENT OK  </MENU BACK";
    lv_obj_align(ui_label(box, hint, &lv_font_montserrat_12, UI_TEXT), LV_ALIGN_BOTTOM_MID, 0, -9);
}

static void refresh_confirmation(void)
{
    const bool shutdown = dialog.active == DIALOG_SHUTDOWN;
    const Confirmation *choices = confirmation_for(dialog.active);
    for (unsigned i = 0; i < 2; ++i) {
        const bool selected = i == (choices->yes ? 0U : 1U);
        ui_background(choices->box[i], shutdown ? (selected ? UI_TEXT : DIALOG_MAGENTA_INACTIVE) :
                                                   (selected ? UI_MENU_FOCUS : UI_MENU_ROW));
        ui_foreground(choices->label[i], shutdown && selected ? DIALOG_MAGENTA_INACTIVE : UI_TEXT);
    }
}

static void open_confirmation(DialogType type)
{
    confirmation_for(type)->yes = type == DIALOG_SHUTDOWN;
    show_dialog(type);
    refresh_confirmation();
}

void meter_dialog_init(lv_obj_t *screen)
{
    dialog.overlay = ui_box(screen, 0, 0, lv_pct(100), lv_pct(100), UI_BLACK);
    lv_obj_set_style_bg_opa(dialog.overlay, LV_OPA_60, 0);
    add_menu_panel();
    add_frequency_panel();
    lv_obj_t *lan = panel(DIALOG_LAN, LAN_MENU_WIDTH, 182, UI_MENU_BG, UI_MENU_EDGE, NULL);
    lan_settings_init(lan, menu_header(lan, LAN_MENU_WIDTH, "LAN SETTINGS"), LAN_MENU_WIDTH);
    add_confirmation(DIALOG_LAN_CONFIRM, "APPLY LAN CHANGES?");
    add_confirmation(DIALOG_SHUTDOWN, "SHUTDOWN METER?");
    dialog.menu_surface = DIALOG_MENU;
    ui_show(dialog.overlay, false);
}

void meter_dialog_update(void)
{
    if (dialog.active == DIALOG_MENU) {
        refresh_menu();
    } else if (dialog.active == DIALOG_LAN) {
        lan_settings_render();
    }
}

static void open_menu_row(MenuItem item)
{
    switch (item) {
    case ITEM_RELATIVE: dialog.page = MENU_RELATIVE; break;
    case ITEM_OFFSET: dialog.page = MENU_OFFSET; break;
    case ITEM_SCALE: dialog.page = MENU_SCALE; break;
    case ITEM_INTERFACE: dialog.page = MENU_INTERFACE; break;
    case ITEM_LAN:
        lan_settings_open();
        show_dialog(DIALOG_LAN);
        break;
    default: break;
    }
}

static void begin_edit(const MenuRow *row)
{
    dialog.editing = true;
    dialog.cursor = 0;
    if (row->input == MENU_DIGITS) {
        const int32_t gain = (int32_t)lround(meter_status()->settings.gain_db * CENTIDB_PER_DB);
        dialog.offset_negative = gain < 0;
        dialog.offset_cdb = gain < 0 ? -gain : gain;
        dialog.value_initial = gain;
    } else {
        dialog.value_initial = editable_value(row->item);
        dialog.value_draft = dialog.value_initial;
    }
}

static void step_value(MenuItem item, int step)
{
    switch (item) {
    case ITEM_UNIT:
        dialog.value_draft = dialog.value_draft == METER_UNIT_DBM ? METER_UNIT_WATTS : METER_UNIT_DBM;
        break;
    case ITEM_REL_UNIT:
        dialog.value_draft = dialog.value_draft == METER_UNIT_DB ? METER_UNIT_PERCENT : METER_UNIT_DB;
        break;
    case ITEM_REL_MODE:
    case ITEM_OFFSET_STATE:
        dialog.value_draft = dialog.value_draft == 0.0;
        break;
    case ITEM_USB:
        dialog.value_draft = dialog.value_draft == USB_SCPI_TMC ? USB_SCPI_CDC : USB_SCPI_TMC;
        break;
    default: {
        const MeterScale scale = scale_for(item, &meter_status()->settings);
        const bool upper = upper_scale(item);
        double value = dialog.value_draft;
        if (isfinite(value)) {
            value += step;
        } else if (step > 0) {
            const MeterScale defaults = meter_default_scale(relative_scale(item));
            value = scale.upper - (defaults.upper - defaults.lower);
        }
        if (upper ? value > scale.lower : value < scale.upper) {
            dialog.value_draft = value;
        } else {
            meter_ui_show_message("LOWER MUST BE BELOW UPPER");
        }
        break;
    }
    }
}

static void step_offset(int step)
{
    if (dialog.cursor == 0) {
        dialog.offset_negative = !dialog.offset_negative;
    } else {
        static const int32_t places[] = { 10000, 1000, 100, 10, 1 };
        const int32_t place = places[dialog.cursor - 1];
        const int32_t digit = dialog.offset_cdb / place % 10;
        const int32_t next = (digit + step + 10) % 10;
        const int32_t value = dialog.offset_cdb + (next - digit) * place;
        dialog.offset_cdb = value <= OFFSET_MAX_CDB ? value : OFFSET_MAX_CDB;
    }
}

static bool finish_edit(MenuItem item)
{
    const double value = item == ITEM_OFFSET_VALUE ?
        (dialog.offset_negative ? -dialog.offset_cdb : dialog.offset_cdb) : dialog.value_draft;
    if (value == dialog.value_initial) {
        dialog.editing = false;
        return true;
    }

    MeterChange change = { .data.value = value };
    switch (item) {
    case ITEM_UNIT: change.setting = METER_SET_POWER_UNIT; break;
    case ITEM_REL_UNIT: change.setting = METER_SET_RATIO_UNIT; break;
    case ITEM_REL_MODE: change.setting = METER_SET_RELATIVE_ENABLED; break;
    case ITEM_OFFSET_STATE: change.setting = METER_SET_GAIN_ENABLED; break;
    case ITEM_OFFSET_VALUE:
        change.setting = METER_SET_GAIN_VALUE;
        change.data.value /= CENTIDB_PER_DB;
        break;
    case ITEM_USB:
        dialog.editing = false;
        usb_scpi_set_mode((UsbScpiMode)value, (ScpiReplyFence){0});
        return true;
    default: {
        const bool relative = relative_scale(item);
        change = (MeterChange){
            .setting = upper_scale(item) ? METER_SET_SCALE_UPPER : METER_SET_SCALE_LOWER,
            .data.scale = { value, relative ? METER_UNIT_DB : METER_UNIT_DBM,
                            relative ? METER_SCALE_RELATIVE : METER_SCALE_POWER },
        };
        break;
    }
    }

    const bool suggest_reference = item == ITEM_REL_MODE && value != 0.0 &&
                                   !meter_status()->settings.relative_enabled;
    if (meter_runtime_panel_change(change) != METER_CHANGE_OK) {
        /* SCPI may have moved the other limit while this value was being edited. */
        dialog.value_initial = editable_value(item);
        dialog.value_draft = dialog.value_initial;
        meter_ui_show_message("LOWER MUST BE BELOW UPPER");
        return false;
    }
    dialog.editing = false;
    dialog.reference_hint_on_exit |= suggest_reference;
    return true;
}

static void menu_edit_key(const MenuRow *row, BoardKey key)
{
    if (key == BOARD_KEY_ENTER) {
        finish_edit(row->item);
    } else if (key == BOARD_KEY_UP || key == BOARD_KEY_DOWN) {
        const int step = key == BOARD_KEY_UP ? 1 : -1;
        if (row->input == MENU_DIGITS) {
            step_offset(step);
        } else {
            step_value(row->item, step);
        }
    } else if (key == BOARD_KEY_LEFT || key == BOARD_KEY_RIGHT) {
        if (row->input == MENU_DIGITS ? !ui_digit_move(&dialog.cursor, OFFSET_DIGITS, key) :
                                      key == BOARD_KEY_LEFT) {
            finish_edit(row->item);
        }
    }
}

static void menu_key(BoardKey key)
{
    const MenuDefinition *menu = &menus[dialog.page];
    unsigned *focus = &dialog.focus[dialog.page];
    const MenuRow *row = &menu->rows[*focus];
    if (key == BOARD_KEY_MENU || key == BOARD_KEY_FREQ) {
        if (dialog.editing && !finish_edit(row->item)) {
            return;
        }
        if (key == BOARD_KEY_FREQ) {
            open_frequency();
        } else {
            show_dialog(DIALOG_NONE);
        }
    } else if (dialog.editing) {
        menu_edit_key(row, key);
    } else if (key == BOARD_KEY_UP || key == BOARD_KEY_DOWN) {
        *focus = (*focus + (key == BOARD_KEY_UP ? menu->count - 1 : 1)) % menu->count;
    } else if (key == BOARD_KEY_LEFT) {
        if (dialog.page == MENU_ROOT) {
            show_dialog(DIALOG_NONE);
        } else {
            dialog.page = MENU_ROOT;
        }
    } else if (key == BOARD_KEY_ENTER || key == BOARD_KEY_RIGHT) {
        if (row->input == MENU_OPEN) {
            open_menu_row(row->item);
        } else if (row->input != MENU_ACTION) {
            begin_edit(row);
        } else if (key == BOARD_KEY_ENTER && meter_ui_capture_reference()) {
            dialog.reference_hint_on_exit = false;
            show_dialog(DIALOG_NONE);
        }
    }
}

static void leave_lan(DialogType target)
{
    if (target == DIALOG_FREQ) {
        open_frequency();
    } else {
        show_dialog(target);
    }
}

static void lan_key(BoardKey key)
{
    const LanSettingsAction action = lan_settings_handle_key(key);
    const DialogType target = key == BOARD_KEY_MENU ? DIALOG_NONE :
                              key == BOARD_KEY_FREQ ? DIALOG_FREQ : DIALOG_MENU;
    if (action == LAN_SETTINGS_BACK) {
        leave_lan(target);
    } else if (action == LAN_SETTINGS_CONFIRM_EXIT) {
        dialog.lan_exit_target = target;
        open_confirmation(DIALOG_LAN_CONFIRM);
    }
}

static void confirm_key(BoardKey key, MeterUiAction *action)
{
    const DialogType type = dialog.active;
    Confirmation *choices = confirmation_for(type);
    if (key == BOARD_KEY_UP || key == BOARD_KEY_DOWN) {
        choices->yes = !choices->yes;
        refresh_confirmation();
    } else if (key == BOARD_KEY_LEFT || (key == BOARD_KEY_MENU && type != DIALOG_SHUTDOWN)) {
        show_dialog(type == DIALOG_LAN_CONFIRM ? DIALOG_LAN : dialog.shutdown_return);
    } else if (key == BOARD_KEY_ENTER) {
        if (type == DIALOG_LAN_CONFIRM) {
            if (!choices->yes || lan_settings_apply()) {
                leave_lan(dialog.lan_exit_target);
            } else {
                show_dialog(DIALOG_LAN);
            }
        } else if (choices->yes) {
            show_dialog(DIALOG_NONE);
            *action = METER_UI_SHUTDOWN;
        } else {
            show_dialog(dialog.shutdown_return);
        }
    }
}

bool meter_dialog_handle_key(BoardKey key, bool long_press, MeterUiAction *action)
{
    if (key == BOARD_KEY_POWER) {
        if (dialog.active == DIALOG_SHUTDOWN) {
            show_dialog(dialog.shutdown_return);
        } else {
            dialog.shutdown_return = dialog.active;
            open_confirmation(DIALOG_SHUTDOWN);
        }
        return true;
    }
    if (meter_task_remote() && dialog.active != DIALOG_SHUTDOWN) {
        return true;
    }
    if (long_press) {
        return dialog.active != DIALOG_NONE;
    }
    if (key == BOARD_KEY_FREQ && dialog.active == DIALOG_NONE) {
        open_frequency();
        return true;
    }

    switch (dialog.active) {
    case DIALOG_NONE:
        if (key != BOARD_KEY_MENU) {
            return false;
        }
        open_menu();
        break;
    case DIALOG_FREQ:
        frequency_key(key);
        break;
    case DIALOG_MENU:
        menu_key(key);
        break;
    case DIALOG_LAN:
        lan_key(key);
        break;
    case DIALOG_LAN_CONFIRM:
    case DIALOG_SHUTDOWN:
        confirm_key(key, action);
        break;
    }
    return true;
}
