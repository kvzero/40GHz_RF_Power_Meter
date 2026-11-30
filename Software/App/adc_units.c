#include "adc_units.h"
#include "ads1220.h"

int32_t adc_detector_microvolts(int32_t code)
{
    return (int32_t)((int64_t)code * ADS1220_DETECTOR_REFERENCE_UV / ADS1220_CODE_SCALE);
}

int32_t adc_rtd_milliohms(int32_t code)
{
    return (int32_t)((int64_t)code * ADS1220_RTD_REFERENCE_MILLIOHM /
                     (ADS1220_CODE_SCALE * ADS1220_RTD_GAIN));
}

bool adc_rtd_millicelsius(int32_t code, int32_t *temperature)
{
    enum { PT1000_MILLIOHMS_AT_ZERO = 1000000, PT1000_MIN_MILLIOHMS = 185200 };
    const int32_t resistance = adc_rtd_milliohms(code);
    if (resistance < PT1000_MIN_MILLIOHMS || code == ADS1220_CODE_SCALE - 1) {
        return false;
    }

    /* Invert the Callendar-Van Dusen curve over the resistance range of this channel. */
    const float a = 3.9083e-3f;
    const float b = -5.775e-7f;
    const float c = -4.183e-12f;
    const float ratio = (float)resistance / PT1000_MILLIOHMS_AT_ZERO - 1.0f;
    float t = ratio / a;

    for (unsigned iteration = 0; iteration < 5; ++iteration) {
        const float squared = t * t;
        float error = a * t + b * squared - ratio;
        float slope = a + 2.0f * b * t;
        if (t < 0.0f) {
            error += c * (t - 100.0f) * squared * t;
            slope += c * squared * (4.0f * t - 300.0f);
        }
        t -= error / slope;
    }

    const float millicelsius = t * 1000.0f;
    *temperature = (int32_t)(millicelsius + (t < 0.0f ? -0.5f : 0.5f));
    return true;
}
