#ifndef ADC_UNITS_H
#define ADC_UNITS_H

#include <stdbool.h>
#include <stdint.h>

int32_t adc_detector_microvolts(int32_t code);
int32_t adc_rtd_milliohms(int32_t code);

/** Convert nominal IEC 60751 Pt1000 resistance. Return false for clipped or implausibly low codes. */
bool adc_rtd_millicelsius(int32_t code, int32_t *temperature);

#endif
