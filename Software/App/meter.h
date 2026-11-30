#ifndef METER_H
#define METER_H

#include <stdbool.h>
#include <stdint.h>

enum {
    METER_FREQ_MIN_10MHZ = 1,
    METER_FREQ_MAX_10MHZ = 4000,
    METER_TREND_CAPACITY = 104,
    METER_RANGE_MIN_DBM = -35,
    METER_RANGE_MAX_DBM = 0,
};

typedef enum { METER_UNIT_DBM, METER_UNIT_WATTS } MeterUnit;

typedef enum {
    METER_AVERAGE_AUTO,
    METER_AVERAGE_1X,
    METER_AVERAGE_4X,
    METER_AVERAGE_16X,
    METER_AVERAGE_COUNT
} MeterAverage;

typedef struct {
    float probe_dbm;
    float temperature_c;
    float min_probe_dbm;
    float max_probe_dbm;
    int8_t offset_db;
    uint16_t frequency_10mhz;
    MeterUnit unit;
    MeterAverage average;
    bool hold;
    uint8_t trend_count;
} MeterStatus;

void meter_init(float probe_dbm, float temperature_c);
const MeterStatus *meter_status(void);

/** Accept calibrated detector power before user offset. HOLD freezes the visible sample. */
void meter_accept_sample(float probe_dbm, float temperature_c);

/** Read a trend point in chronological order, before user offset. */
float meter_trend_at(unsigned index);

void meter_toggle_hold(void);
void meter_clear_stats(void);
void meter_toggle_unit(void);
void meter_set_offset(int offset_db);
void meter_step_average(int direction);
void meter_set_frequency(uint16_t frequency_10mhz);

#endif
