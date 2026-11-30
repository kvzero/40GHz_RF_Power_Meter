#ifndef BATTERY_H
#define BATTERY_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint16_t millivolts;
    bool voltage_valid;
    bool external_power;
    bool charging;
} BatteryStatus;

/** Update the charger status and periodically sample the switched battery divider. */
BatteryStatus battery_poll(uint32_t now_ms);

#endif
