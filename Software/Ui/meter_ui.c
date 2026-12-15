#include "meter_ui.h"
#include "meter.h"
#include "meter_dialog.h"
#include "st7789.h"
#include "ui_widgets.h"
#include <math.h>
#include <stdio.h>

enum {
    HEADER_HEIGHT = 26,
    MAIN_BOTTOM = 164,
    STRIP_BOTTOM = 200,
    BAR_SEGMENTS = METER_RANGE_MAX_DBM - METER_RANGE_MIN_DBM,
    BAR_FIRST_X = 4,
    BAR_PITCH = 9,
    BAR_SEGMENT_WIDTH = 7,
    BAR_PEAK_WIDTH = 2,
    BATTERY_CELLS = 4,
    BATTERY_CELL_WIDTH = 5,
    BATTERY_CELL_GAP = 1,
    BATTERY_CELL_INSET = 3,
    BATTERY_BODY_WIDTH = 2 * BATTERY_CELL_INSET + BATTERY_CELLS * BATTERY_CELL_WIDTH
                         + (BATTERY_CELLS - 1) * BATTERY_CELL_GAP,
    BATTERY_TERMINAL_WIDTH = 3,
    BATTERY_ICON_WIDTH = BATTERY_BODY_WIDTH + BATTERY_TERMINAL_WIDTH,
    BATTERY_ICON_HEIGHT = 16,
    BATTERY_RIGHT_PAD = 5,
    HEADER_BATTERY_GAP = 8,
    TOAST_MS = 1100,
    SPLASH_MS = 420,
    OVERLOAD_BG = 0xD92B2B,
    OVERLOAD_FG = 0xFF3B3B,
    TILE_BG = 0x1A1A1A,
    DIVIDER = 0x262626,
};

typedef struct {
    const char *unit;
    float scale;
} LinearRange;

typedef enum { BATTERY_MARK_NONE, BATTERY_MARK_UNKNOWN, BATTERY_MARK_CHARGING } BatteryMark;

typedef struct {
    uint32_t outline;
    uint32_t cell_color;
    unsigned filled_cells;
    BatteryMark mark;
} BatteryIcon;

static const LinearRange linear_ranges[] = {
    { "pW", 1.0e-12f }, { "nW", 1.0e-9f }, { "uW", 1.0e-6f },
    { "mW", 1.0e-3f }, { "W", 1.0f },
};

static struct {
    lv_obj_t *header;
    lv_obj_t *badge;
    lv_obj_t *frequency;
    lv_obj_t *header_settings;
    lv_obj_t *battery;
    BatteryIcon battery_icon;
    lv_obj_t *primary;
    lv_obj_t *unit;
    lv_obj_t *secondary;
    lv_obj_t *bar;
    lv_obj_t *trend;
    lv_obj_t *chart;
    lv_chart_series_t *series;
    lv_obj_t *minimum;
    lv_obj_t *maximum;
    lv_obj_t *temperature;
    lv_obj_t *toast;
    lv_obj_t *toast_text;
    lv_timer_t *toast_timer;
    lv_obj_t *splash;
    unsigned primary_range;
    unsigned secondary_range;
    unsigned min_range;
    unsigned max_range;
    bool show_trend;
    bool range_readout;
} ui;

static float bound_to_meter_range(float dbm)
{
    if (dbm < METER_RANGE_MIN_DBM) {
        return METER_RANGE_MIN_DBM;
    }
    if (dbm > METER_RANGE_MAX_DBM) {
        return METER_RANGE_MAX_DBM;
    }
    return dbm;
}

static void format_linear(char *text, size_t size, float dbm, unsigned *index, bool with_unit)
{
    const float watts = powf(10.0f, (dbm - 30.0f) / 10.0f);
    while (*index + 1 < sizeof(linear_ranges) / sizeof(linear_ranges[0]) &&
           watts >= 1000.0f * linear_ranges[*index].scale) {
        ++*index;
    }
    while (*index > 0 && watts < 0.980f * linear_ranges[*index].scale) {
        --*index;
    }
    const LinearRange *range = &linear_ranges[*index];
    const float value = watts / range->scale;
    const int decimals = value >= 1000.0f ? 0 : value >= 100.0f ? 1 : value >= 10.0f ? 2 : 3;
    if (with_unit) {
        snprintf(text, size, "%.*f %s", decimals, (double)value, range->unit);
    } else {
        snprintf(text, size, "%.*f", decimals, (double)value);
    }
}

static void draw_charge_mark(lv_draw_ctx_t *draw, const lv_area_t *body, uint32_t foreground)
{
    /* Montserrat charge glyph stretched vertically, with one alpha nibble per pixel. */
    static const uint8_t pixels[] = {
        0x01, 0xBB, 0xBA, 0x10, 0x00,
        0x05, 0xFF, 0xFE, 0x10, 0x00,
        0x07, 0xFF, 0xFC, 0x00, 0x00,
        0x08, 0xFF, 0xF8, 0x00, 0x00,
        0x0A, 0xFF, 0xFB, 0x99, 0x30,
        0x0C, 0xFF, 0xFF, 0xFF, 0x40,
        0x0E, 0xFF, 0xFF, 0xFD, 0x10,
        0x0B, 0xBB, 0xEF, 0xF6, 0x00,
        0x00, 0x00, 0xCF, 0xD0, 0x00,
        0x00, 0x00, 0xFF, 0x50, 0x00,
        0x00, 0x03, 0xFC, 0x00, 0x00,
        0x00, 0x06, 0xF5, 0x00, 0x00,
        0x00, 0x09, 0xB1, 0x00, 0x00,
        0x00, 0x05, 0x40, 0x00, 0x00,
    };
    static const lv_img_dsc_t glyph = {
        .header = { .cf = LV_IMG_CF_ALPHA_4BIT, .w = 9, .h = 14 },
        .data_size = sizeof(pixels),
        .data = pixels,
    };
    static const lv_point_t outline_offsets[] = { {-1, 0}, {1, 0}, {0, -1}, {0, 1} };
    const lv_coord_t x = body->x1 + (BATTERY_BODY_WIDTH - glyph.header.w) / 2;
    const lv_coord_t y = body->y1 + (BATTERY_ICON_HEIGHT - glyph.header.h) / 2;
    const lv_area_t mark = { x, y, x + glyph.header.w - 1, y + glyph.header.h - 1 };
    lv_draw_img_dsc_t image;
    lv_draw_img_dsc_init(&image);
    image.recolor = lv_color_hex(foreground == UI_BLACK ? 0xFFD447 : UI_BLACK);
    for (unsigned i = 0; i < sizeof(outline_offsets) / sizeof(outline_offsets[0]); ++i) {
        lv_area_t outline = mark;
        lv_area_move(&outline, outline_offsets[i].x, outline_offsets[i].y);
        lv_draw_img(draw, &image, &outline, &glyph);
    }
    image.recolor = lv_color_hex(foreground);
    lv_draw_img(draw, &image, &mark, &glyph);
}

static void draw_battery(lv_event_t *event)
{
    const BatteryIcon *icon = &ui.battery_icon;
    lv_draw_ctx_t *draw = lv_event_get_draw_ctx(event);
    lv_area_t bounds;
    lv_obj_get_coords(lv_event_get_target(event), &bounds);

    lv_draw_rect_dsc_t rect;
    lv_draw_rect_dsc_init(&rect);
    const lv_area_t body = {
        bounds.x1, bounds.y1, bounds.x1 + BATTERY_BODY_WIDTH - 1, bounds.y2,
    };
    rect.bg_opa = LV_OPA_TRANSP;
    rect.border_width = 2;
    rect.border_color = lv_color_hex(icon->outline);
    lv_draw_rect(draw, &rect, &body);

    const lv_area_t terminal = { body.x2 + 1, bounds.y1 + 5, bounds.x2, bounds.y2 - 5 };
    rect.border_width = 0;
    rect.bg_opa = LV_OPA_COVER;
    rect.bg_color = rect.border_color;
    lv_draw_rect(draw, &rect, &terminal);

    rect.bg_color = lv_color_hex(icon->cell_color);
    for (unsigned cell = 0; cell < BATTERY_CELLS; ++cell) {
        const lv_coord_t x = body.x1 + BATTERY_CELL_INSET + cell * (BATTERY_CELL_WIDTH + BATTERY_CELL_GAP);
        const lv_area_t area = { x, body.y1 + 3, x + BATTERY_CELL_WIDTH - 1, body.y2 - 3 };
        rect.bg_opa = cell < icon->filled_cells ? LV_OPA_COVER : LV_OPA_20;
        lv_draw_rect(draw, &rect, &area);
    }

    if (icon->mark == BATTERY_MARK_CHARGING) {
        draw_charge_mark(draw, &body, icon->outline);
    } else if (icon->mark == BATTERY_MARK_UNKNOWN) {
        lv_draw_label_dsc_t label;
        lv_draw_label_dsc_init(&label);
        label.font = &lv_font_montserrat_12;
        label.align = LV_TEXT_ALIGN_CENTER;
        label.color = rect.border_color;
        const lv_coord_t y = body.y1 + (BATTERY_ICON_HEIGHT - label.font->line_height) / 2;
        const lv_area_t mark_area = { body.x1 + 2, y, body.x2 - 2, body.y2 };
        lv_draw_label(draw, &label, &mark_area, "--", NULL);
    }
}

static void add_header(lv_obj_t *screen)
{
    ui.header = ui_box(screen, 0, 0, ST7789_WIDTH, HEADER_HEIGHT, UI_AMBER);
    ui.badge = ui_label(ui.header, "RUN", &lv_font_montserrat_12, UI_AMBER);
    lv_obj_set_style_bg_color(ui.badge, lv_color_hex(UI_BLACK), 0);
    lv_obj_set_style_bg_opa(ui.badge, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(ui.badge, 4, 0);
    lv_obj_set_style_pad_ver(ui.badge, 2, 0);
    lv_obj_align(ui.badge, LV_ALIGN_LEFT_MID, 4, 0);
    ui.frequency = ui_label(ui.header, "", &lv_font_montserrat_14, UI_BLACK);
    lv_obj_align(ui.frequency, LV_ALIGN_LEFT_MID, 54, 0);
    ui.header_settings = ui_label(ui.header, "", &lv_font_montserrat_12, UI_BLACK);
    lv_obj_align(ui.header_settings, LV_ALIGN_RIGHT_MID,
                 -(BATTERY_ICON_WIDTH + BATTERY_RIGHT_PAD + HEADER_BATTERY_GAP), 0);
    ui.battery = ui_box(ui.header, 0, 0, BATTERY_ICON_WIDTH, BATTERY_ICON_HEIGHT, UI_BLACK);
    lv_obj_set_style_bg_opa(ui.battery, LV_OPA_TRANSP, 0);
    lv_obj_align(ui.battery, LV_ALIGN_RIGHT_MID, -BATTERY_RIGHT_PAD, 0);
    lv_obj_add_event_cb(ui.battery, draw_battery, LV_EVENT_DRAW_MAIN, NULL);
}

static void add_readout(lv_obj_t *screen)
{
    lv_obj_t *readout = ui_box(screen, 0, 53, ST7789_WIDTH, 62, UI_BLACK);
    lv_obj_set_flex_flow(readout, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(readout, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(readout, 7, 0);
    ui.primary = ui_label(readout, "", &lv_font_montserrat_48, UI_TEXT);
    ui.unit = ui_label(readout, "", &lv_font_montserrat_22, UI_AMBER);
    lv_obj_set_style_pad_bottom(ui.unit, 5, 0);

    ui.secondary = ui_label(screen, "", &lv_font_montserrat_18, 0xC8C8C8);
    lv_obj_align(ui.secondary, LV_ALIGN_TOP_MID, 0, 123);
}

static void draw_bar_segments(lv_event_t *event)
{
    const MeterStatus *meter = meter_status();
    const RfPowerReading reading = meter->reading;
    const unsigned lit = reading.status == RF_POWER_VALID || reading.status == RF_POWER_ABOVE ?
        (unsigned)(bound_to_meter_range(reading.dbm) - METER_RANGE_MIN_DBM) : 0;
    lv_draw_ctx_t *draw = lv_event_get_draw_ctx(event);
    lv_draw_rect_dsc_t rectangle;
    lv_draw_rect_dsc_init(&rectangle);
    lv_area_t bounds;
    lv_obj_get_coords(lv_event_get_target(event), &bounds);

    for (unsigned index = 0; index < BAR_SEGMENTS; ++index) {
        uint32_t color = 0x1B1B1B;
        if (index < lit) {
            color = meter->hold ? 0x5A5A5A : index < 24 ? 0x58C975 : index < 31 ? UI_AMBER : 0xE03C3C;
        }
        const lv_coord_t x = bounds.x1 + BAR_FIRST_X + index * BAR_PITCH;
        const lv_area_t segment = { x, bounds.y1 + 4, x + BAR_SEGMENT_WIDTH - 1, bounds.y1 + 16 };
        rectangle.bg_color = lv_color_hex(color);
        lv_draw_rect(draw, &rectangle, &segment);
    }

    if (meter->stats_valid) {
        const float peak = bound_to_meter_range(meter->max_probe_dbm) - METER_RANGE_MIN_DBM;
        const int travel = (BAR_SEGMENTS - 1) * BAR_PITCH + BAR_SEGMENT_WIDTH - BAR_PEAK_WIDTH;
        const lv_coord_t x = bounds.x1 + BAR_FIRST_X + (lv_coord_t)(peak * travel / BAR_SEGMENTS);
        const lv_area_t marker = { x, bounds.y1 + 2, x + BAR_PEAK_WIDTH - 1, bounds.y1 + 18 };
        rectangle.bg_color = lv_color_white();
        lv_draw_rect(draw, &rectangle, &marker);
    }
}

static void add_bar(lv_obj_t *strip)
{
    ui.bar = ui_box(strip, 0, 0, ST7789_WIDTH, STRIP_BOTTOM - MAIN_BOTTOM, UI_BLACK);
    lv_obj_add_event_cb(ui.bar, draw_bar_segments, LV_EVENT_DRAW_MAIN, NULL);
    static const char *const scale[] = { "-35", "-25", "-15", "-5", "0" };
    static const lv_coord_t positions[] = { 4, 88, 177, 269, 307 };
    for (unsigned index = 0; index < sizeof(scale) / sizeof(scale[0]); ++index) {
        lv_obj_t *tick = ui_label(ui.bar, scale[index], &lv_font_montserrat_12, UI_MUTED);
        lv_obj_set_pos(tick, positions[index], 20);
    }
}

static void add_trend(lv_obj_t *strip)
{
    ui.trend = ui_box(strip, 0, 0, ST7789_WIDTH, STRIP_BOTTOM - MAIN_BOTTOM, UI_BLACK);
    ui.chart = lv_chart_create(ui.trend);
    lv_obj_remove_style_all(ui.chart);
    lv_obj_clear_flag(ui.chart, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(ui.chart, 4, 3);
    lv_obj_set_size(ui.chart, ST7789_WIDTH - 8, 30);
    lv_obj_set_style_line_color(ui.chart, lv_color_hex(0x242424), LV_PART_MAIN);
    lv_obj_set_style_line_width(ui.chart, 1, LV_PART_MAIN);
    lv_obj_set_style_line_width(ui.chart, 1, LV_PART_ITEMS);
    lv_obj_set_style_size(ui.chart, 0, LV_PART_INDICATOR);
    lv_chart_set_type(ui.chart, LV_CHART_TYPE_LINE);
    lv_chart_set_range(ui.chart, LV_CHART_AXIS_PRIMARY_Y, METER_RANGE_MIN_DBM * 10,
                       METER_RANGE_MAX_DBM * 10);
    lv_chart_set_div_line_count(ui.chart, 3, 5);
    lv_chart_set_point_count(ui.chart, METER_TREND_CAPACITY);
    ui.series = lv_chart_add_series(ui.chart, lv_color_hex(UI_AMBER), LV_CHART_AXIS_PRIMARY_Y);

    lv_obj_set_pos(ui_label(ui.trend, "0", &lv_font_montserrat_12, UI_MUTED), 6, 1);
    lv_obj_set_pos(ui_label(ui.trend, "-35", &lv_font_montserrat_12, UI_MUTED), 6, 21);
    lv_obj_align(ui_label(ui.trend, "TREND", &lv_font_montserrat_12, UI_MUTED), LV_ALIGN_TOP_RIGHT, -6, 1);
    ui_show(ui.trend, false);
}

static lv_obj_t *add_tile(lv_obj_t *screen, lv_coord_t x, lv_coord_t width, const char *name)
{
    lv_obj_t *tile = ui_box(screen, x, STRIP_BOTTOM + 1, width, ST7789_HEIGHT - STRIP_BOTTOM - 1, TILE_BG);
    lv_obj_set_pos(ui_label(tile, name, &lv_font_montserrat_12, UI_MUTED), 6, 2);
    lv_obj_t *value = ui_label(tile, "", &lv_font_montserrat_14, UI_TEXT);
    lv_obj_align(value, LV_ALIGN_BOTTOM_LEFT, 6, -4);
    return value;
}

static void hide_toast(lv_timer_t *timer)
{
    ui_show(ui.toast, false);
    lv_timer_pause(timer);
}

static void hide_splash(lv_timer_t *timer)
{
    (void)timer;
    lv_obj_del(ui.splash);
    ui.splash = NULL;
}

void meter_ui_init(void)
{
    lv_obj_t *screen = lv_scr_act();
    lv_obj_set_style_bg_color(screen, lv_color_hex(UI_BLACK), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_clear_flag(screen, LV_OBJ_FLAG_SCROLLABLE);

    add_header(screen);
    add_readout(screen);
    ui_box(screen, 0, MAIN_BOTTOM - 1, ST7789_WIDTH, 1, DIVIDER);
    lv_obj_t *strip = ui_box(screen, 0, MAIN_BOTTOM, ST7789_WIDTH, STRIP_BOTTOM - MAIN_BOTTOM, UI_BLACK);
    add_bar(strip);
    add_trend(strip);
    ui_box(screen, 0, STRIP_BOTTOM, ST7789_WIDTH, 1, DIVIDER);
    ui.minimum = add_tile(screen, 0, 107, "MIN");
    ui.maximum = add_tile(screen, 108, 107, "MAX");
    ui.temperature = add_tile(screen, 216, 104, "TEMP");

    ui.toast = ui_box(screen, 43, 142, 234, 20, 0x303030);
    ui.toast_text = ui_label(ui.toast, "", &lv_font_montserrat_12, UI_TEXT);
    lv_obj_center(ui.toast_text);
    ui.toast_timer = lv_timer_create(hide_toast, TOAST_MS, NULL);
    hide_toast(ui.toast_timer);
    meter_dialog_init(screen);

    ui.splash = ui_box(screen, 0, 0, ST7789_WIDTH, ST7789_HEIGHT, UI_BLACK);
    lv_obj_align(ui_label(ui.splash, "40 GHz RMS DETECTOR", &lv_font_montserrat_14, UI_AMBER),
                 LV_ALIGN_CENTER, 0, -30);
    lv_obj_center(ui_label(ui.splash, "RF POWER METER", &lv_font_montserrat_22, UI_TEXT));
    lv_obj_align(ui_label(ui.splash, "SIMULATED INPUT", &lv_font_montserrat_12, UI_MUTED),
                 LV_ALIGN_CENTER, 0, 28);
    lv_timer_set_repeat_count(lv_timer_create(hide_splash, SPLASH_MS, NULL), 1);
}

static void render_battery(BatteryStatus battery, uint32_t outline)
{
    /* Approximate loaded-voltage thresholds for a single 4.2 V LiPo cell. */
    static const uint16_t min_cell_mv[BATTERY_CELLS] = { 3550, 3700, 3800, 3950 };
    BatteryIcon icon = {
        .outline = outline,
        .cell_color = outline,
        .mark = battery.voltage_valid ? BATTERY_MARK_NONE : BATTERY_MARK_UNKNOWN,
    };

    if (battery.voltage_valid) {
        while (icon.filled_cells < BATTERY_CELLS &&
               battery.millivolts >= min_cell_mv[icon.filled_cells]) {
            ++icon.filled_cells;
        }
    }
    if (battery.external_power) {
        icon.cell_color = outline == UI_BLACK ? 0x176C36 : 0x82E694;
        if (battery.charging) {
            icon.mark = BATTERY_MARK_CHARGING;
        }
    }

    const BatteryIcon *previous = &ui.battery_icon;
    if (icon.outline != previous->outline || icon.cell_color != previous->cell_color ||
        icon.filled_cells != previous->filled_cells || icon.mark != previous->mark) {
        ui.battery_icon = icon;
        lv_obj_invalidate(ui.battery);
    }
}

static void render_header(const MeterStatus *meter, bool overload, BatteryStatus battery)
{
    char text[32];
    const uint32_t background = overload ? OVERLOAD_BG : meter->hold ? 0x141414 : UI_AMBER;
    const uint32_t foreground = overload || meter->hold ? UI_TEXT : UI_BLACK;
    ui_background(ui.header, background);
    ui_foreground(ui.badge, overload || meter->hold ? UI_TEXT : UI_AMBER);
    ui_foreground(ui.frequency, foreground);
    ui_foreground(ui.header_settings, foreground);
    render_battery(battery, foreground);
    ui_text(ui.badge, overload ? "OVLD" : meter->hold ? "HOLD" : "RUN");

    const unsigned frequency_mhz = (unsigned)(meter->frequency_hz / 1.0e6 + 0.5);
    if (frequency_mhz % 10 == 0) {
        snprintf(text, sizeof(text), "%u.%02u GHz", frequency_mhz / 1000, frequency_mhz / 10 % 100);
    } else {
        snprintf(text, sizeof(text), "%u.%03u GHz", frequency_mhz / 1000, frequency_mhz % 1000);
    }
    ui_text(ui.frequency, text);
    if (meter->offset_db == 0) {
        ui_text(ui.header_settings, meter->reading.typical ? "TYP" : "");
    } else {
        snprintf(text, sizeof(text), "OFFS %+d.0%s", meter->offset_db,
                 meter->reading.typical ? "  TYP" : "");
        ui_text(ui.header_settings, text);
    }
}

static void render_readout(const MeterStatus *meter, bool overload)
{
    char text[32];
    char alternate[24];
    const RfPowerReading reading = meter->reading;
    const float dbm = reading.dbm + meter->offset_db;
    const bool below = reading.status == RF_POWER_BELOW;
    const bool above = reading.status == RF_POWER_ABOVE;
    const bool range = below || above;
    if (ui.range_readout != range) {
        ui.range_readout = range;
        lv_obj_set_style_text_font(ui.primary,
            range ? &lv_font_montserrat_36 : &lv_font_montserrat_48, 0);
        ui_show(ui.unit, !range);
    }
    const uint32_t color = overload ? OVERLOAD_FG : UI_TEXT;
    ui_foreground(ui.primary, color);
    ui_foreground(ui.unit, overload ? OVERLOAD_FG : UI_AMBER);
    if (reading.status == RF_POWER_UNAVAILABLE || overload) {
        ui_text(ui.primary, "--");
        ui_text(ui.unit, meter->unit == METER_UNIT_DBM ? "dBm" : "W");
        ui_text(ui.secondary, "");
        return;
    }
    if (range) {
        const char *bound = below ? "< " : "> ";
        ui_text(ui.primary, below ? "UNDER RANGE" : "OVER RANGE");
        if (meter->unit == METER_UNIT_DBM) {
            snprintf(text, sizeof(text), "%s%+.2f dBm", bound, (double)dbm);
        } else {
            format_linear(alternate, sizeof(alternate), dbm, &ui.primary_range, true);
            snprintf(text, sizeof(text), "%s%s", bound, alternate);
        }
        ui_text(ui.secondary, text);
        return;
    }
    if (meter->unit == METER_UNIT_DBM) {
        snprintf(text, sizeof(text), "%+.2f", (double)dbm);
        ui_text(ui.primary, text);
        ui_text(ui.unit, "dBm");
        format_linear(alternate, sizeof(alternate), dbm, &ui.secondary_range, true);
        snprintf(text, sizeof(text), "LIN  %s", alternate);
    } else {
        format_linear(text, sizeof(text), dbm, &ui.primary_range, false);
        ui_text(ui.primary, text);
        ui_text(ui.unit, linear_ranges[ui.primary_range].unit);
        snprintf(text, sizeof(text), "LOG  %+.2f dBm", (double)dbm);
    }
    ui_text(ui.secondary, text);
}

static void render_tiles(const MeterStatus *meter, AcquisitionTemperature temperature)
{
    char text[24];
    const float minimum = meter->min_probe_dbm + meter->offset_db;
    const float maximum = meter->max_probe_dbm + meter->offset_db;
    if (!meter->stats_valid) {
        ui_text(ui.minimum, "--");
        ui_text(ui.maximum, "--");
    } else if (meter->unit == METER_UNIT_DBM) {
        snprintf(text, sizeof(text), "%+.2f dBm", (double)minimum);
        ui_text(ui.minimum, text);
        snprintf(text, sizeof(text), "%+.2f dBm", (double)maximum);
        ui_text(ui.maximum, text);
    } else {
        format_linear(text, sizeof(text), minimum, &ui.min_range, true);
        ui_text(ui.minimum, text);
        format_linear(text, sizeof(text), maximum, &ui.max_range, true);
        ui_text(ui.maximum, text);
    }
    if (temperature.valid) {
        snprintf(text, sizeof(text), "%.1f \xC2\xB0" "C", temperature.millicelsius / 1000.0);
        ui_text(ui.temperature, text);
    } else {
        ui_text(ui.temperature, "--");
    }
}

static void render_trend(const MeterStatus *meter, bool overload)
{
    lv_coord_t *points = lv_chart_get_y_array(ui.chart, ui.series);
    const unsigned first = METER_TREND_CAPACITY - meter->trend_count;
    bool changed = false;
    for (unsigned index = 0; index < METER_TREND_CAPACITY; ++index) {
        const lv_coord_t point = index < first ? LV_CHART_POINT_NONE :
                                 (lv_coord_t)(bound_to_meter_range(meter_trend_at(index - first)) * 10.0f);
        if (points[index] != point) {
            points[index] = point;
            changed = true;
        }
    }
    const lv_color_t color = lv_color_hex(overload ? OVERLOAD_FG : meter->hold ? 0x787878 : UI_AMBER);
    if (ui.series->color.full != color.full) {
        lv_chart_set_series_color(ui.chart, ui.series, color);
    } else if (changed) {
        lv_chart_refresh(ui.chart);
    }
}

void meter_ui_render(AcquisitionTemperature temperature, BatteryStatus battery)
{
    const MeterStatus *meter = meter_status();
    const bool overload = meter->reading.status == RF_POWER_OVERLOAD;
    render_header(meter, overload, battery);
    render_readout(meter, overload);
    render_tiles(meter, temperature);
    meter_dialog_update();

    if (ui.show_trend) {
        render_trend(meter, overload);
    } else {
        lv_area_t bar_pixels;
        lv_obj_get_coords(ui.bar, &bar_pixels);
        bar_pixels.y2 = bar_pixels.y1 + 18;
        lv_obj_invalidate_area(ui.bar, &bar_pixels);
    }
}

MeterUiAction meter_ui_handle_key(BoardKey key)
{
    MeterUiAction action = METER_UI_NONE;
    if (ui.splash != NULL || meter_dialog_handle_key(key, &action)) {
        return action;
    }

    switch (key) {
    case BOARD_KEY_HOLD:
        meter_toggle_hold();
        break;
    case BOARD_KEY_LEFT:
    case BOARD_KEY_RIGHT:
        ui.show_trend = !ui.show_trend;
        ui_show(ui.bar, !ui.show_trend);
        ui_show(ui.trend, ui.show_trend);
        break;
    case BOARD_KEY_ENTER:
        meter_clear_stats();
        meter_ui_show_message("MIN / MAX RESET", TOAST_MS);
        break;
    default:
        break;
    }
    return action;
}

void meter_ui_show_message(const char *message, uint32_t duration_ms)
{
    ui_text(ui.toast_text, message);
    ui_show(ui.toast, true);
    lv_timer_set_period(ui.toast_timer, duration_ms);
    lv_timer_reset(ui.toast_timer);
    lv_timer_resume(ui.toast_timer);
}
