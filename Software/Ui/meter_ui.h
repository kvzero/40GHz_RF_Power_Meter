#ifndef METER_UI_H
#define METER_UI_H

#include "acquisition.h"
#include "battery.h"
#include "board.h"

typedef enum {
    METER_UI_NONE,
    METER_UI_DEMO_UP,
    METER_UI_DEMO_DOWN,
    METER_UI_ZERO_CAL,
    METER_UI_SHUTDOWN,
} MeterUiAction;

void meter_ui_init(void);
void meter_ui_render(AcquisitionTemperature temperature, BatteryStatus battery);
MeterUiAction meter_ui_handle_key(BoardKey key);
void meter_ui_show_message(const char *message, uint32_t duration_ms);

#endif
