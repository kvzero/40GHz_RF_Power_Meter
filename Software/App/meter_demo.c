#include "meter_demo.h"
#include "meter.h"

enum { DEMO_INPUT_MAX_DBM = 8 };

static const float demo_temperature_c = 28.4f;
static float input_dbm;
static float zero_drift_db;
static uint32_t noise_state;

void meter_demo_init(void)
{
    input_dbm = -12.45f;
    zero_drift_db = 0.035f;
    noise_state = 0x1245U;
    meter_init(input_dbm, demo_temperature_c);
}

void meter_demo_sample(void)
{
    static const float noise_amplitudes[] = { 0.025f, 0.055f, 0.026f, 0.011f };
    MeterAverage average = meter_status()->average;
    float amplitude = noise_amplitudes[average];
    if (average == METER_AVERAGE_AUTO && input_dbm < -25.0f) {
        amplitude = 0.015f;
    }

    /* Repeatable demo traces make the panel behavior easy to reproduce. */
    noise_state = noise_state * 1664525U + 1013904223U;
    float noise = ((float)(noise_state >> 16) / 32767.5f - 1.0f) * amplitude;
    meter_accept_sample(input_dbm + zero_drift_db + noise, demo_temperature_c);
}

void meter_demo_step_input(int direction)
{
    input_dbm += (float)direction * 0.5f;
    if (input_dbm < METER_RANGE_MIN_DBM) {
        input_dbm = METER_RANGE_MIN_DBM;
    }
    if (input_dbm > DEMO_INPUT_MAX_DBM) {
        input_dbm = DEMO_INPUT_MAX_DBM;
    }
}

void meter_demo_zero(void)
{
    zero_drift_db = 0.0f;
    meter_demo_sample();
    meter_clear_stats();
}
