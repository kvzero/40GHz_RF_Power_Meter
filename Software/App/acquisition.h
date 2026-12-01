#ifndef ACQUISITION_H
#define ACQUISITION_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    ACQUISITION_DETECTOR,
    ACQUISITION_RTD,
    ACQUISITION_CONFIG_ERROR,
    ACQUISITION_READ_ERROR,
    ACQUISITION_READY_TIMEOUT,
} AcquisitionEventKind;

typedef struct {
    int32_t millicelsius;
    bool valid;
} AcquisitionTemperature;

typedef struct {
    uint32_t timestamp_ms;
    uint32_t sequence;
    int32_t code;
    bool valid;
} AcquisitionDetector;

typedef struct {
    AcquisitionEventKind kind;
    uint32_t timestamp_ms;
    uint32_t sequence;
    int32_t code;
    uint32_t missed_conversions;
    uint32_t dropped_events;
    AcquisitionTemperature temperature;
} AcquisitionEvent;

void acquisition_task_create(void);

/** Return a copy of the latest temperature. Invalid until measured and after expiry. */
AcquisitionTemperature acquisition_temperature(void);

/**
 * Return the latest detector conversion with its data-ready timestamp.
 * RTD conversions leave this snapshot intact. ADC faults invalidate it.
 */
AcquisitionDetector acquisition_detector(void);

/** Block until the next diagnostic event from the acquisition task. */
void acquisition_next_event(AcquisitionEvent *event);

#endif
