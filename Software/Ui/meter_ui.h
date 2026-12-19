#ifndef METER_UI_H
#define METER_UI_H

#include "acquisition.h"
#include "battery.h"
#include "board.h"
#include "meter.h"

typedef enum {
    METER_UI_NONE,
    METER_UI_SHUTDOWN,
} MeterUiAction;

typedef struct {
    char lower[28];
    char upper[28];
} MeterScaleText;

void meter_ui_format_scale(MeterScale scale, MeterUnit unit, MeterScaleText *text);
void meter_ui_init(void);
void meter_ui_render(AcquisitionTemperature temperature, BatteryStatus battery);
MeterUiAction meter_ui_handle_key(BoardKey key, bool long_press);
void meter_ui_show_message(const char *message);
void meter_ui_show_reference_hint(void);
bool meter_ui_capture_reference(void);

#endif
