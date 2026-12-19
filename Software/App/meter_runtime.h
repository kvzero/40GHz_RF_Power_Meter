#ifndef METER_RUNTIME_H
#define METER_RUNTIME_H

#include "meter.h"
#include "meter_ui.h"

typedef struct {
    RfPowerReading reading;
    MeterSettings settings;
    uint32_t detector_sequence;
    uint32_t detector_timestamp_ms;
    bool detector_valid;
    bool awaiting_sample;
} MeterPowerSample;

/** Call these functions from the context that owns the meter state and LVGL. */
void meter_runtime_init(uint32_t now_ms, BatteryStatus battery);
MeterUiAction meter_runtime_handle_keys(BoardKeyEvents events);
void meter_runtime_update(uint32_t now_ms, bool keys_pressed, BatteryStatus battery);

/** Return the live measurement and its settings, independently of panel HOLD. */
MeterPowerSample meter_runtime_fetch_power(void);
MeterChangeResult meter_runtime_change(MeterChange change);
/** Apply a confirmed panel edit and update its startup value where appropriate. */
MeterChangeResult meter_runtime_panel_change(MeterChange change);

#endif
