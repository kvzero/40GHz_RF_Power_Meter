#ifndef METER_TASK_H
#define METER_TASK_H

#include "meter_runtime.h"

void meter_task_create(void);

/**
 * These blocking control APIs share a reply queue and require a single caller
 * (the SCPI worker). Frequencies are in Hz.
 */
bool meter_task_get_settings(MeterSettings *settings);
MeterChangeResult meter_task_change(MeterChange change);

/** Return the live detector result and its display settings without applying HOLD. */
bool meter_task_fetch_power(MeterPowerSample *sample);

/** Set or read the instrument's remote panel lockout. */
void meter_task_set_remote(bool remote);
bool meter_task_remote(void);

#endif
