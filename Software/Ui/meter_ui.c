#include "meter_ui.h"
#include "meter.h"
#include "meter_dialog.h"
#include "meter_runtime.h"
#include "st7789.h"
#include "ui_widgets.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

enum {
    HEADER_HEIGHT = 26,
    MAIN_BOTTOM = 164,
    STRIP_BOTTOM = 200,
    BAR_SEGMENTS = 35,
    TREND_SCALE = 1000,
    BAR_FIRST_X = 4,
    BAR_PITCH = 9,
    BAR_SEGMENT_WIDTH = 7,
    BAR_LAST_X = BAR_FIRST_X + (BAR_SEGMENTS - 1) * BAR_PITCH + BAR_SEGMENT_WIDTH - 1,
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
    DISPLAY_DECIMAL_PLACES = 8,
};

typedef struct {
    const char *unit;
    double scale;
} LinearRange;

typedef enum { BATTERY_MARK_NONE, BATTERY_MARK_UNKNOWN, BATTERY_MARK_CHARGING } BatteryMark;

typedef struct {
    uint32_t outline;
    uint32_t cell_color;
    unsigned filled_cells;
    BatteryMark mark;
} BatteryIcon;

static const LinearRange linear_ranges[] = {
    { "aW", 1.0e-18 }, { "fW", 1.0e-15 }, { "pW", 1.0e-12 },
    { "nW", 1.0e-9 }, { "uW", 1.0e-6 }, { "mW", 1.0e-3 },
    { "W", 1.0 }, { "kW", 1.0e3 }, { "MW", 1.0e6 },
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
    lv_obj_t *bar_lower;
    lv_obj_t *bar_upper;
    lv_obj_t *trend;
    lv_obj_t *trend_lower;
    lv_obj_t *trend_upper;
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
} ui;

static unsigned linear_range_for(double watts, unsigned index)
{
    while (index + 1 < sizeof(linear_ranges) / sizeof(linear_ranges[0]) &&
           watts >= linear_ranges[index + 1].scale) {
        ++index;
    }
    while (index > 0 && watts < 0.980 * linear_ranges[index].scale) {
        --index;
    }
    return index;
}

static int decimal_places(double value, int digits)
{
    return value != 0.0 && isfinite(value) ? digits - 1 - (int)floor(log10(fabs(value))) : 0;
}

static void group_decimal(char *text, size_t size, const char *number)
{
    char grouped[28];
    char *write = grouped;
    if (*number == '-') {
        *write++ = *number++;
    }
    const char *point = strchr(number, '.');
    const size_t whole_digits = point != NULL ? (size_t)(point - number) : strlen(number);
    for (size_t i = 0; i < whole_digits; ++i) {
        if (i != 0 && (whole_digits - i) % 3 == 0) {
            *write++ = ',';
        }
        *write++ = number[i];
    }
    snprintf(write, sizeof(grouped) - (size_t)(write - grouped), "%s", point != NULL ? point : "");
    snprintf(text, size, "%s", grouped);
}

static void format_decimal(char *text, size_t size, double value, int decimals, bool trim)
{
    const double magnitude = fabs(value);
    /* These bounds limit the displayed digits only. */
    if (magnitude > 999999999.0) {
        snprintf(text, size, "%s", value < 0.0 ? "<-999,999,999" : ">999,999,999");
        return;
    }
    if (decimals > DISPLAY_DECIMAL_PLACES && magnitude > 0.0 && magnitude < 1.0e-8) {
        snprintf(text, size, "%s", value < 0.0 ? ">-0.00000001" : "<0.00000001");
        return;
    }
    if (decimals < 0) {
        const double step = pow(10.0, -decimals);
        value = round(value / step) * step;
        decimals = 0;
    }
    char number[24];
    snprintf(number, sizeof(number), "%.*f", LV_MIN(decimals, DISPLAY_DECIMAL_PLACES), value);
    if (trim && decimals > 0) {
        char *point = strchr(number, '.');
        if (point != NULL) {
            char *end = number + strlen(number);
            while (end > point + 1 && end[-1] == '0') {
                --end;
            }
            *(end == point + 1 ? point : end) = '\0';
        }
    }
    group_decimal(text, size, number);
}

static void format_reading(char *text, size_t size, double level, MeterUnit unit,
                           unsigned *linear_range, unsigned resolution, bool with_unit)
{
    char number[24];
    const char *symbol = meter_unit_symbol(unit);
    if (unit == METER_UNIT_WATTS) {
        const double watts = meter_value_from_log(level, unit);
        *linear_range = linear_range_for(watts, *linear_range);
        const LinearRange *range = &linear_ranges[*linear_range];
        const double value = watts / range->scale;
        format_decimal(number, sizeof(number), value, decimal_places(value, resolution), false);
        symbol = range->unit;
    } else if (unit == METER_UNIT_PERCENT) {
        const double percent = meter_value_from_log(level, unit);
        format_decimal(number, sizeof(number), percent, decimal_places(percent, resolution), true);
    } else {
        snprintf(number, sizeof(number), "%+.*f", (int)resolution - 1, level);
    }
    snprintf(text, size, "%s%s%s", number, with_unit ? " " : "", with_unit ? symbol : "");
}

static lv_coord_t text_width(const char *text, const lv_font_t *font)
{
    return lv_txt_get_width(text, strlen(text), font, 0, LV_TEXT_FLAG_NONE);
}

static void set_text_font(lv_obj_t *label, const lv_font_t *font)
{
    if (lv_obj_get_style_text_font(label, LV_PART_MAIN) != font) {
        lv_obj_set_style_text_font(label, font, 0);
    }
}

static double scale_position(const MeterSettings *settings, double probe_dbm)
{
    return meter_scale_fraction(meter_display_scale(settings),
                                meter_corrected_level(settings, probe_dbm, settings->relative_enabled));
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

static int relative_bar_segment(MeterScale scale, double level)
{
    if (level < scale.lower) {
        return -1;
    }
    if (level > scale.upper) {
        return BAR_SEGMENTS;
    }
    return (int)lround(meter_scale_fraction(scale, level) * (BAR_SEGMENTS - 1));
}

static void draw_bar_segments(lv_event_t *event)
{
    const MeterStatus *meter = meter_status();
    const MeterSettings *settings = &meter->settings;
    const RfPowerReading reading = meter->reading;
    const bool relative = settings->relative_enabled;
    const bool referenced = !relative || settings->reference_valid;
    const MeterScale scale = meter_display_scale(settings);
    const double level = meter_corrected_level(settings, reading.dbm, relative);
    const bool valid = referenced && reading.status == RF_POWER_VALID;
    const int reference = relative && referenced ? relative_bar_segment(scale, 0.0) : -1;
    int first_lit = 0;
    int past_lit = 0;
    if (relative && valid) {
        const int sample = relative_bar_segment(scale, level);
        if (sample < reference) {
            first_lit = sample;
            past_lit = reference;
        } else {
            first_lit = reference + 1;
            past_lit = sample + 1;
        }
    } else if (!relative && (valid || reading.status == RF_POWER_ABOVE)) {
        past_lit = (int)(meter_scale_fraction(scale, level) * BAR_SEGMENTS);
    }
    lv_draw_ctx_t *draw = lv_event_get_draw_ctx(event);
    lv_draw_rect_dsc_t rectangle;
    lv_draw_rect_dsc_init(&rectangle);
    lv_area_t bounds;
    lv_obj_get_coords(lv_event_get_target(event), &bounds);

    for (int index = 0; index < BAR_SEGMENTS; ++index) {
        uint32_t color = 0x1B1B1B;
        if (index >= first_lit && index < past_lit) {
            if (meter->hold) {
                color = 0x5A5A5A;
            } else if (relative || index < 24) {
                color = 0x58C975;
            } else {
                color = index < 31 ? UI_AMBER : 0xE03C3C;
            }
        }
        const lv_coord_t x = bounds.x1 + BAR_FIRST_X + index * BAR_PITCH;
        const lv_area_t segment = { x, bounds.y1 + 4, x + BAR_SEGMENT_WIDTH - 1, bounds.y1 + 16 };
        rectangle.bg_color = lv_color_hex(color);
        lv_draw_rect(draw, &rectangle, &segment);
    }

    const int travel = BAR_LAST_X - BAR_FIRST_X + 1 - BAR_PEAK_WIDTH;
    if (reference >= 0 && reference < BAR_SEGMENTS) {
        const double position = meter_scale_fraction(scale, 0.0);
        const lv_coord_t x = bounds.x1 + BAR_FIRST_X + (lv_coord_t)(position * travel);
        const lv_area_t marker = { x, bounds.y1 + 3, x, bounds.y1 + 17 };
        rectangle.bg_color = lv_color_hex(UI_MUTED);
        lv_draw_rect(draw, &rectangle, &marker);
    }

    if (meter->stats_valid && referenced) {
        const double peak = scale_position(settings, meter->max_probe_dbm);
        const lv_coord_t x = bounds.x1 + BAR_FIRST_X + (lv_coord_t)(peak * travel);
        const lv_area_t marker = { x, bounds.y1 + 2, x + BAR_PEAK_WIDTH - 1, bounds.y1 + 18 };
        rectangle.bg_color = lv_color_white();
        lv_draw_rect(draw, &rectangle, &marker);
    }

    if (valid && (level < scale.lower || level > scale.upper)) {
        const bool below = level < scale.lower;
        const lv_coord_t tip = bounds.x1 + (below ? BAR_FIRST_X : BAR_LAST_X);
        const lv_coord_t base = tip + (below ? 6 : -6);
        const lv_point_t arrow[] = {
            { tip, bounds.y1 + 19 }, { base, bounds.y1 + 17 }, { base, bounds.y1 + 21 },
        };
        rectangle.bg_color = lv_color_hex(UI_AMBER);
        lv_draw_triangle(draw, &rectangle, arrow);
    }
}

static void add_bar(lv_obj_t *strip)
{
    ui.bar = ui_box(strip, 0, 0, ST7789_WIDTH, STRIP_BOTTOM - MAIN_BOTTOM, UI_BLACK);
    lv_obj_add_event_cb(ui.bar, draw_bar_segments, LV_EVENT_DRAW_MAIN, NULL);
    ui.bar_lower = ui_label(ui.bar, "", &lv_font_montserrat_12, UI_MUTED);
    ui.bar_upper = ui_label(ui.bar, "", &lv_font_montserrat_12, UI_MUTED);
    lv_obj_align(ui.bar_lower, LV_ALIGN_TOP_LEFT, BAR_FIRST_X, 21);
    lv_obj_align(ui.bar_upper, LV_ALIGN_TOP_RIGHT, BAR_LAST_X + 1 - ST7789_WIDTH, 21);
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
    lv_chart_set_range(ui.chart, LV_CHART_AXIS_PRIMARY_Y, 0, TREND_SCALE);
    lv_chart_set_div_line_count(ui.chart, 3, 5);
    lv_chart_set_point_count(ui.chart, METER_TREND_CAPACITY);
    ui.series = lv_chart_add_series(ui.chart, lv_color_hex(UI_AMBER), LV_CHART_AXIS_PRIMARY_Y);

    ui.trend_upper = ui_label(ui.trend, "", &lv_font_montserrat_12, UI_MUTED);
    ui.trend_lower = ui_label(ui.trend, "", &lv_font_montserrat_12, UI_MUTED);
    lv_obj_set_pos(ui.trend_upper, 6, 1);
    lv_obj_set_pos(ui.trend_lower, 6, 21);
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
    const MeterSettings *settings = &meter->settings;
    const uint32_t background = overload ? OVERLOAD_BG : meter->hold ? 0x141414 : UI_AMBER;
    const uint32_t foreground = overload || meter->hold ? UI_TEXT : UI_BLACK;
    const bool hold_badge = meter->hold && !overload;
    ui_background(ui.header, background);
    ui_background(ui.badge, hold_badge ? UI_AMBER : UI_BLACK);
    ui_foreground(ui.badge, hold_badge ? UI_BLACK : overload ? UI_TEXT : UI_AMBER);
    ui_foreground(ui.frequency, foreground);
    ui_foreground(ui.header_settings, foreground);
    render_battery(battery, foreground);
    ui_text(ui.badge, overload ? "OVLD" : meter->hold ? "HOLD" : "RUN");

    const unsigned frequency_mhz = (unsigned)(settings->frequency_hz / 1.0e6 + 0.5);
    if (frequency_mhz % 10 == 0) {
        snprintf(text, sizeof(text), "%u.%02u GHz", frequency_mhz / 1000, frequency_mhz / 10 % 100);
    } else {
        snprintf(text, sizeof(text), "%u.%03u GHz", frequency_mhz / 1000, frequency_mhz % 1000);
    }
    ui_text(ui.frequency, text);
    const char *relative = settings->relative_enabled ? "REL " : "";
    const char *typical = meter->reading.typical ? "TYP" : "";
    if (settings->gain_enabled) {
        char gain[16];
        format_decimal(gain, sizeof(gain), fabs(settings->gain_db), 2, true);
        snprintf(text, sizeof(text), "%sOFFS %c%s%s%s", relative,
                 settings->gain_db < 0.0 ? '-' : '+', gain, *typical != '\0' ? " " : "", typical);
    } else {
        snprintf(text, sizeof(text), "%s%s", relative, typical);
    }
    ui_text(ui.header_settings, text);
}

static void render_readout(const MeterStatus *meter, bool overload)
{
    char text[36];
    char alternate[28];
    const RfPowerReading reading = meter->reading;
    const MeterSettings *settings = &meter->settings;
    const bool relative = settings->relative_enabled;
    const bool missing_reference = relative && !settings->reference_valid;
    const MeterUnit unit = meter_display_unit(settings);
    const double level = meter_corrected_level(settings, reading.dbm, relative);
    const bool below = reading.status == RF_POWER_BELOW;
    const bool above = reading.status == RF_POWER_ABOVE;
    const bool range = below || above;
    const lv_font_t *font = range ? &lv_font_montserrat_36 : &lv_font_montserrat_48;
    ui_show(ui.unit, !range);
    ui_foreground(ui.primary, overload ? OVERLOAD_FG : UI_TEXT);
    ui_foreground(ui.unit, overload ? OVERLOAD_FG : UI_AMBER);
    if (range) {
        ui_text(ui.primary, below ? "UNDER RANGE" : "OVER RANGE");
        const MeterUnit bound_unit = missing_reference ? settings->power_unit : unit;
        const double bound_level = missing_reference ?
            meter_corrected_level(settings, reading.dbm, false) : level;
        format_reading(alternate, sizeof(alternate), bound_level, bound_unit, &ui.primary_range,
                       settings->resolution, true);
        if (alternate[0] == '<' || alternate[0] == '>') {
            const MeterUnit log_unit = bound_unit == METER_UNIT_PERCENT ? METER_UNIT_DB : METER_UNIT_DBM;
            format_reading(alternate, sizeof(alternate), bound_level, log_unit, &ui.primary_range,
                           settings->resolution, true);
        }
        snprintf(text, sizeof(text), "%s %s", below ? "<" : ">", alternate);
    } else if (reading.status == RF_POWER_UNAVAILABLE || overload || missing_reference) {
        ui_text(ui.primary, "--");
        ui_text(ui.unit, meter_unit_symbol(unit));
        snprintf(text, sizeof(text), "%s", missing_reference ? "SET REL REFERENCE" : "");
    } else {
        format_reading(text, sizeof(text), level, unit, &ui.primary_range, settings->resolution, false);
        const char *symbol = unit == METER_UNIT_WATTS ? linear_ranges[ui.primary_range].unit :
                                                       meter_unit_symbol(unit);
        const lv_coord_t available = ST7789_WIDTH - 23 - text_width(symbol, &lv_font_montserrat_22);
        if (text_width(text, font) > available) {
            font = &lv_font_montserrat_36;
            if (text_width(text, font) > available) {
                font = &lv_font_montserrat_22;
            }
        }
        ui_text(ui.primary, text);
        ui_text(ui.unit, symbol);
        const bool logarithmic = unit == METER_UNIT_DBM || unit == METER_UNIT_DB;
        const MeterUnit alternate_unit = relative ?
            (logarithmic ? METER_UNIT_PERCENT : METER_UNIT_DB) :
            (logarithmic ? METER_UNIT_WATTS : METER_UNIT_DBM);
        format_reading(alternate, sizeof(alternate), level, alternate_unit, &ui.secondary_range,
                       settings->resolution, true);
        snprintf(text, sizeof(text), "%s  %s", logarithmic ? "LIN" : "LOG", alternate);
    }
    set_text_font(ui.primary, font);
    ui_text(ui.secondary, text);
}

static void render_stat_value(lv_obj_t *label, const char *text)
{
    const lv_coord_t width = lv_obj_get_style_width(lv_obj_get_parent(label), LV_PART_MAIN) - 12;
    const lv_font_t *font = text_width(text, &lv_font_montserrat_14) <= width ?
                            &lv_font_montserrat_14 : &lv_font_montserrat_12;
    set_text_font(label, font);
    ui_text(label, text);
}

static void render_tiles(const MeterStatus *meter, AcquisitionTemperature temperature)
{
    char text[28];
    const MeterSettings *settings = &meter->settings;
    const bool relative = settings->relative_enabled;
    if (!meter->stats_valid || (relative && !settings->reference_valid)) {
        render_stat_value(ui.minimum, "--");
        render_stat_value(ui.maximum, "--");
    } else {
        const MeterUnit unit = meter_display_unit(settings);
        format_reading(text, sizeof(text), meter_corrected_level(settings, meter->min_probe_dbm, relative),
                       unit, &ui.min_range, settings->resolution, true);
        render_stat_value(ui.minimum, text);
        format_reading(text, sizeof(text), meter_corrected_level(settings, meter->max_probe_dbm, relative),
                       unit, &ui.max_range, settings->resolution, true);
        render_stat_value(ui.maximum, text);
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
    const MeterSettings *settings = &meter->settings;
    MeterScaleText scale;
    meter_ui_format_scale(meter_display_scale(settings), meter_display_unit(settings), &scale);
    ui_text(ui.trend_lower, scale.lower);
    ui_text(ui.trend_upper, scale.upper);
    const lv_coord_t lower_width = text_width(scale.lower, &lv_font_montserrat_12);
    const lv_coord_t upper_width = text_width(scale.upper, &lv_font_montserrat_12);
    const lv_coord_t chart_x = 14 + LV_MAX(lower_width, upper_width);
    if (lv_obj_get_x(ui.chart) != chart_x) {
        lv_obj_set_x(ui.chart, chart_x);
        lv_obj_set_width(ui.chart, ST7789_WIDTH - chart_x - 4);
    }

    lv_coord_t *points = lv_chart_get_y_array(ui.chart, ui.series);
    const unsigned first = METER_TREND_CAPACITY - meter->trend_count;
    const bool referenced = !settings->relative_enabled || settings->reference_valid;
    bool changed = false;
    for (unsigned index = 0; index < METER_TREND_CAPACITY; ++index) {
        const lv_coord_t point = index < first || !referenced ? LV_CHART_POINT_NONE :
            (lv_coord_t)(scale_position(settings, meter_trend_at(index - first)) * TREND_SCALE);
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

static void format_scale_endpoint(char *text, size_t size, double value, const char *unit, int digits)
{
    char number[24];
    format_decimal(number, sizeof(number), value, LV_MAX(0, decimal_places(value, digits)), true);
    snprintf(text, size, "%s %s", number, unit);
}

void meter_ui_format_scale(MeterScale scale, MeterUnit unit, MeterScaleText *text)
{
    double lower = meter_value_from_log(scale.lower, unit);
    double upper = meter_value_from_log(scale.upper, unit);
    const char *lower_unit = meter_unit_symbol(unit);
    const char *upper_unit = lower_unit;
    if (unit == METER_UNIT_WATTS) {
        const LinearRange *upper_range = &linear_ranges[linear_range_for(upper, 0)];
        const LinearRange *lower_range = lower == 0.0 || lower >= 0.1 * upper_range->scale ?
                                         upper_range : &linear_ranges[linear_range_for(lower, 0)];
        lower /= lower_range->scale;
        upper /= upper_range->scale;
        lower_unit = lower_range->unit;
        upper_unit = upper_range->unit;
    }
    format_scale_endpoint(text->lower, sizeof(text->lower), lower, lower_unit, 3);
    format_scale_endpoint(text->upper, sizeof(text->upper), upper, upper_unit, 3);
    if (upper > lower && strcmp(text->lower, text->upper) == 0) {
        const double magnitude = fmax(fabs(lower), fabs(upper));
        const double span = upper - lower;
        const int digits = 2 + (int)fmin(10.0, ceil(log10(magnitude / span)));
        format_scale_endpoint(text->lower, sizeof(text->lower), lower, lower_unit, digits);
        format_scale_endpoint(text->upper, sizeof(text->upper), upper, upper_unit, digits);
    }
}

static void render_bar(const MeterSettings *settings)
{
    MeterScaleText scale;
    meter_ui_format_scale(meter_display_scale(settings), meter_display_unit(settings), &scale);
    ui_text(ui.bar_lower, scale.lower);
    ui_text(ui.bar_upper, scale.upper);
    lv_area_t bar_pixels;
    lv_obj_get_coords(ui.bar, &bar_pixels);
    bar_pixels.y2 = bar_pixels.y1 + 21;
    lv_obj_invalidate_area(ui.bar, &bar_pixels);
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
        render_bar(&meter->settings);
    }
}

MeterUiAction meter_ui_handle_key(BoardKey key, bool long_press)
{
    MeterUiAction action = METER_UI_NONE;
    if (ui.splash != NULL || meter_dialog_handle_key(key, long_press, &action)) {
        return action;
    }

    const MeterSettings *settings = &meter_status()->settings;
    switch (key) {
    case BOARD_KEY_UP:
    case BOARD_KEY_DOWN:
        if (settings->relative_enabled) {
            meter_runtime_panel_change((MeterChange){ .setting = METER_SET_RATIO_UNIT,
                .data.value = settings->ratio_unit == METER_UNIT_DB ? METER_UNIT_PERCENT : METER_UNIT_DB });
            meter_ui_show_reference_hint();
        } else {
            meter_runtime_panel_change((MeterChange){ .setting = METER_SET_POWER_UNIT,
                .data.value = settings->power_unit == METER_UNIT_DBM ? METER_UNIT_WATTS : METER_UNIT_DBM });
        }
        break;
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
        if (long_press) {
            meter_clear_stats();
            meter_ui_show_message("MIN / MAX RESET");
        } else if (settings->relative_enabled) {
            meter_ui_capture_reference();
        } else {
            meter_ui_show_message("Long-press to reset MIN/MAX");
        }
        break;
    default:
        break;
    }
    return action;
}

void meter_ui_show_message(const char *message)
{
    ui_text(ui.toast_text, message);
    lv_obj_move_foreground(ui.toast);
    ui_show(ui.toast, true);
    lv_timer_reset(ui.toast_timer);
    lv_timer_resume(ui.toast_timer);
}

void meter_ui_show_reference_hint(void)
{
    meter_ui_show_message("Press ENTER to set reference");
}

bool meter_ui_capture_reference(void)
{
    const bool captured = meter_runtime_change((MeterChange){ .setting = METER_CAPTURE_REFERENCE }) ==
                          METER_CHANGE_OK;
    meter_ui_show_message(captured ? "REL REFERENCE SET" : "NO VALID LIVE READING");
    return captured;
}
