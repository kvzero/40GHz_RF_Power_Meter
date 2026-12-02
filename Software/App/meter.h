#ifndef METER_H
#define METER_H

#include "rf_table.h"
#include <stdbool.h>
#include <stdint.h>

enum {
    METER_FREQ_STEP_KHZ = 10000,
    METER_FREQ_MIN_10MHZ = RF_TABLE_MIN_KHZ / METER_FREQ_STEP_KHZ,
    METER_FREQ_MAX_10MHZ = RF_TABLE_MAX_KHZ / METER_FREQ_STEP_KHZ,
    METER_FREQ_DEFAULT_10MHZ = 1000,
    METER_TREND_CAPACITY = 104,
    METER_RANGE_MIN_DBM = -35,
    METER_RANGE_MAX_DBM = 0,
};

typedef enum { METER_UNIT_DBM, METER_UNIT_WATTS } MeterUnit;

typedef struct {
    RfPowerReading reading;
    float min_probe_dbm;
    float max_probe_dbm;
    int8_t offset_db;
    uint16_t frequency_10mhz;
    MeterUnit unit;
    bool hold;
    bool stats_valid;
    uint8_t trend_count;
} MeterStatus;

void meter_init(void);
const MeterStatus *meter_status(void);

/** Accept calibrated detector power before user offset. HOLD freezes the visible sample. */
void meter_accept_sample(RfPowerReading reading);

/** Read a trend point in chronological order, before user offset. */
float meter_trend_at(unsigned index);

void meter_toggle_hold(void);
void meter_clear_stats(void);
void meter_set_unit(MeterUnit unit);
void meter_toggle_unit(void);
void meter_set_offset(int offset_db);
bool meter_set_frequency(uint16_t frequency_10mhz);

#endif
