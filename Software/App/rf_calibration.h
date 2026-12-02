#ifndef RF_CALIBRATION_H
#define RF_CALIBRATION_H

#include "rf_table.h"

enum { RF_CALIBRATION_CHUNK_BYTES = 384 };

typedef enum {
    RF_CALIBRATION_OK,
    RF_CALIBRATION_INVALID,
    RF_CALIBRATION_INCOMPLETE,
    RF_CALIBRATION_BAD_TABLE,
    RF_CALIBRATION_STORAGE_ERROR,
} RfCalibrationResult;

/** Initialize the active Flash view before starting the meter and SCPI tasks. */
void rf_calibration_init(void);
RfPowerReading rf_calibration_read(uint32_t frequency_khz, int32_t voltage_uv);
/** Zero identifies the built-in TYP table. */
uint32_t rf_calibration_sequence(void);

/** The SCPI worker is the only writer. Measurement can continue using the active slot. */
RfCalibrationResult rf_calibration_begin(uint32_t format, uint32_t strategy,
                                         uint32_t length, uint32_t crc);
RfCalibrationResult rf_calibration_write(uint32_t offset, const uint8_t *bytes, uint32_t length);
RfCalibrationResult rf_calibration_commit(void);

#endif
