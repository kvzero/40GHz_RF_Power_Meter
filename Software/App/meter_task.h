#ifndef METER_TASK_H
#define METER_TASK_H

#include <stdbool.h>
#include <stdint.h>

void meter_task_create(void);

/**
 * Read the selected frequency in 10 MHz steps from the meter task.
 * These blocking frequency APIs share a reply queue and require a single caller
 * (the SCPI worker).
 */
bool meter_task_get_frequency(uint16_t *frequency_10mhz);

/** Set the frequency through the meter task, which also handles panel edits. */
bool meter_task_set_frequency(uint16_t frequency_10mhz);

/** Set or read the instrument's remote panel lockout. */
void meter_task_set_remote(bool remote);
bool meter_task_remote(void);

#endif
