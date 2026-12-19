#ifndef METER_H
#define METER_H

#include "rf_table.h"
#include <stdbool.h>
#include <stdint.h>

#define METER_FREQ_DEFAULT_HZ 10000000000.0
#define METER_EXPECTED_DEFAULT_DBM 20.0

enum {
    METER_TREND_CAPACITY = 104,
    METER_GAIN_MIN_DB = -100,
    METER_GAIN_MAX_DB = 100,
    METER_RESOLUTION_DEFAULT = 3,
};

typedef enum {
    METER_UNIT_DBM, METER_UNIT_WATTS, METER_UNIT_DB, METER_UNIT_PERCENT, METER_UNIT_CURRENT,
} MeterUnit;

typedef struct {
    double lower;
    double upper;
} MeterScale;

typedef enum { METER_SCALE_ACTIVE, METER_SCALE_POWER, METER_SCALE_RELATIVE } MeterScaleBank;

typedef struct {
    double frequency_hz;
    double expected_dbm;
    double gain_db;
    double reference_dbm;
    MeterScale power_scale;     /**< Logarithmic units (dBm). */
    MeterScale relative_scale;  /**< Logarithmic units (dB). */
    MeterUnit power_unit;
    MeterUnit ratio_unit;
    unsigned resolution;
    bool gain_enabled;
    bool relative_enabled;
    bool reference_valid;
} MeterSettings;

typedef struct {
    double expected_dbm;
    unsigned resolution; /**< Zero keeps the current setting. */
    bool has_expected;
    bool relative;
} MeterConfiguration;

typedef enum {
    METER_SET_FREQUENCY, METER_SET_POWER_UNIT, METER_SET_RATIO_UNIT,
    METER_SET_GAIN, METER_SET_GAIN_VALUE, METER_SET_GAIN_ENABLED, METER_SET_RELATIVE_ENABLED,
    METER_CAPTURE_REFERENCE, METER_SET_SCALE_LOWER, METER_SET_SCALE_UPPER,
    METER_CONFIGURE, METER_RESET,
} MeterSetting;

typedef struct {
    MeterSetting setting;
    union {
        double value;
        MeterConfiguration configuration;
        struct {
            double value;
            MeterUnit unit;
            MeterScaleBank bank;
        } scale;
    } data;
} MeterChange;

typedef enum {
    METER_CHANGE_OK, METER_CHANGE_OUT_OF_RANGE, METER_CHANGE_NO_SAMPLE,
    METER_CHANGE_UNIT_CONFLICT, METER_CHANGE_IO_ERROR,
} MeterChangeResult;

typedef struct {
    RfPowerReading reading;
    float min_probe_dbm;
    float max_probe_dbm;
    MeterSettings settings;
    bool hold;
    bool stats_valid;
    uint8_t trend_count;
} MeterStatus;

MeterSettings meter_default_settings(void);
void meter_init(MeterSettings settings);
const MeterStatus *meter_status(void);

/** Accept calibrated detector power before user offset. HOLD freezes the visible sample. */
void meter_accept_sample(RfPowerReading reading);

/** Read a trend point in chronological order, before user offset. */
float meter_trend_at(unsigned index);

void meter_toggle_hold(void);
void meter_clear_stats(void);
/** Reference capture takes the latest valid live probe reading in dBm. */
MeterChangeResult meter_apply_change(MeterChange change);
/** Changes to settings that require repainting the front panel. */
uint32_t meter_settings_revision(void);

MeterUnit meter_display_unit(const MeterSettings *settings);
const char *meter_unit_symbol(MeterUnit unit);
MeterScale meter_display_scale(const MeterSettings *settings);
MeterScale meter_default_scale(bool relative);
double meter_corrected_level(const MeterSettings *settings, double probe_dbm, bool relative);
double meter_value_from_log(double level, MeterUnit unit);
double meter_value_to_log(double value, MeterUnit unit);
double meter_scale_fraction(MeterScale scale, double level);
double meter_scale_level(MeterScale scale, double fraction);

#endif
