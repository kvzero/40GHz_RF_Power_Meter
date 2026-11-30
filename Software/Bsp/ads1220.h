#ifndef ADS1220_H
#define ADS1220_H

#include <stdbool.h>
#include <stdint.h>

enum {
    ADS1220_CODE_SCALE = 1L << 23,
    ADS1220_DETECTOR_REFERENCE_UV = 2048000,
    ADS1220_RTD_REFERENCE_MILLIOHM = 6650000,
    ADS1220_RTD_GAIN_CODE = 2,
    ADS1220_RTD_GAIN = 1U << ADS1220_RTD_GAIN_CODE,
};

bool ads1220_reset(void);

/** Select AIN0/AVSS with the internal reference and no RTD excitation. */
bool ads1220_configure_detector(void);

/** Select AIN1/AIN2 and enable ratiometric excitation on AIN3. */
bool ads1220_configure_rtd(void);

bool ads1220_start(void);

/** Read one signed conversion after its dedicated DRDY falling edge. */
bool ads1220_read_code(int32_t *code);

#endif
