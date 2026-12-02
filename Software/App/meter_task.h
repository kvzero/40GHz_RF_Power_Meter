#ifndef METER_TASK_H
#define METER_TASK_H

#include "meter.h"

typedef struct {
    RfPowerReading reading;
    MeterUnit unit;
    int8_t offset_db;
    bool awaiting_sample;
} MeterPowerSample;

void meter_task_create(void);

/**
 * These blocking control APIs share a reply queue and require a single caller
 * (the SCPI worker). Frequencies are in 10 MHz steps.
 */
bool meter_task_get_frequency(uint16_t *frequency_10mhz);

/** Set the frequency through the meter task, which also handles panel edits. */
bool meter_task_set_frequency(uint16_t frequency_10mhz);
bool meter_task_get_unit(MeterUnit *unit);
bool meter_task_set_unit(MeterUnit unit);

/** Return the live detector result and its display settings without applying HOLD. */
bool meter_task_fetch_power(MeterPowerSample *sample);

/** Set or read the instrument's remote panel lockout. */
void meter_task_set_remote(bool remote);
bool meter_task_remote(void);

#endif
