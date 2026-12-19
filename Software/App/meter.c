#include "meter.h"
#include <math.h>

static MeterStatus status;
static float history[METER_TREND_CAPACITY];
static unsigned history_next;
static uint32_t settings_revision;

MeterScale meter_default_scale(bool relative)
{
    return relative ? (MeterScale){ -20, 20 } : (MeterScale){ -35, 0 };
}

MeterSettings meter_default_settings(void)
{
    return (MeterSettings){
        .frequency_hz = METER_FREQ_DEFAULT_HZ,
        .expected_dbm = METER_EXPECTED_DEFAULT_DBM,
        .resolution = METER_RESOLUTION_DEFAULT,
        .power_unit = METER_UNIT_DBM,
        .ratio_unit = METER_UNIT_DB,
        .power_scale = meter_default_scale(false),
        .relative_scale = meter_default_scale(true),
    };
}

void meter_init(MeterSettings settings)
{
    status = (MeterStatus){ .settings = settings };
    history_next = 0;
    ++settings_revision;
}

const MeterStatus *meter_status(void)
{
    return &status;
}

void meter_accept_sample(RfPowerReading reading)
{
    if (status.hold) {
        return;
    }

    status.reading = reading;
    if (reading.status != RF_POWER_VALID) {
        return;
    }
    if (!status.stats_valid || reading.dbm < status.min_probe_dbm) {
        status.min_probe_dbm = reading.dbm;
    }
    if (!status.stats_valid || reading.dbm > status.max_probe_dbm) {
        status.max_probe_dbm = reading.dbm;
    }
    status.stats_valid = true;

    history[history_next] = reading.dbm;
    history_next = (history_next + 1U) % METER_TREND_CAPACITY;
    if (status.trend_count < METER_TREND_CAPACITY) {
        ++status.trend_count;
    }
}

float meter_trend_at(unsigned index)
{
    unsigned first = (history_next + METER_TREND_CAPACITY - status.trend_count)
                     % METER_TREND_CAPACITY;
    return history[(first + index) % METER_TREND_CAPACITY];
}

void meter_toggle_hold(void)
{
    status.hold = !status.hold;
}

void meter_clear_stats(void)
{
    status.stats_valid = status.reading.status == RF_POWER_VALID;
    status.min_probe_dbm = status.reading.dbm;
    status.max_probe_dbm = status.reading.dbm;
}

uint32_t meter_settings_revision(void)
{
    return settings_revision;
}

MeterUnit meter_display_unit(const MeterSettings *settings)
{
    return settings->relative_enabled ? settings->ratio_unit : settings->power_unit;
}

MeterScale meter_display_scale(const MeterSettings *settings)
{
    return settings->relative_enabled ? settings->relative_scale : settings->power_scale;
}

const char *meter_unit_symbol(MeterUnit unit)
{
    static const char *const symbols[] = { "dBm", "W", "dB", "%" };
    return symbols[unit];
}

double meter_corrected_level(const MeterSettings *settings, double probe_dbm, bool relative)
{
    const double absolute = probe_dbm + (settings->gain_enabled ? settings->gain_db : 0.0);
    return relative ? absolute - settings->reference_dbm : absolute;
}

double meter_value_from_log(double level, MeterUnit unit)
{
    switch (unit) {
    case METER_UNIT_WATTS: return pow(10.0, level / 10.0 - 3.0);
    case METER_UNIT_PERCENT: return pow(10.0, level / 10.0 + 2.0);
    default: return level;
    }
}

double meter_value_to_log(double value, MeterUnit unit)
{
    switch (unit) {
    case METER_UNIT_WATTS: return 10.0 * (log10(value) + 3.0);
    case METER_UNIT_PERCENT: return 10.0 * (log10(value) - 2.0);
    default: return value;
    }
}

double meter_scale_fraction(MeterScale scale, double level)
{
    if (level <= scale.lower) {
        return 0.0;
    }
    if (level >= scale.upper) {
        return 1.0;
    }
    if (scale.lower == -INFINITY) {
        return pow(10.0, (level - scale.upper) / 10.0);
    }
    /* The halved form also handles a span larger than DBL_MAX. */
    return (level / 2.0 - scale.lower / 2.0) / (scale.upper / 2.0 - scale.lower / 2.0);
}

double meter_scale_level(MeterScale scale, double fraction)
{
    if (fraction <= 0.0) {
        return scale.lower;
    }
    if (fraction >= 1.0) {
        return scale.upper;
    }
    return scale.lower == -INFINITY ? scale.upper + 10.0 * log10(fraction) :
           (1.0 - fraction) * scale.lower + fraction * scale.upper;
}

MeterChangeResult meter_apply_change(MeterChange change)
{
    MeterSettings *settings = &status.settings;
    switch (change.setting) {
    case METER_SET_FREQUENCY:
        if (!(change.data.value >= RF_TABLE_MIN_HZ && change.data.value <= RF_TABLE_MAX_HZ)) {
            return METER_CHANGE_OUT_OF_RANGE;
        }
        settings->frequency_hz = change.data.value;
        break;
    case METER_SET_POWER_UNIT:
        settings->power_unit = (MeterUnit)change.data.value;
        break;
    case METER_SET_RATIO_UNIT:
        settings->ratio_unit = (MeterUnit)change.data.value;
        break;
    case METER_SET_GAIN:
    case METER_SET_GAIN_VALUE:
        if (!(change.data.value >= METER_GAIN_MIN_DB && change.data.value <= METER_GAIN_MAX_DB)) {
            return METER_CHANGE_OUT_OF_RANGE;
        }
        settings->gain_db = change.data.value;
        if (change.setting == METER_SET_GAIN) {
            settings->gain_enabled = true;
        }
        break;
    case METER_SET_GAIN_ENABLED:
        settings->gain_enabled = change.data.value != 0.0;
        break;
    case METER_SET_RELATIVE_ENABLED:
        settings->relative_enabled = change.data.value != 0.0;
        break;
    case METER_CAPTURE_REFERENCE:
        settings->reference_dbm = meter_corrected_level(settings, change.data.value, false);
        settings->reference_valid = true;
        settings->relative_enabled = true;
        break;
    case METER_SET_SCALE_LOWER:
    case METER_SET_SCALE_UPPER: {
        const bool relative = change.data.scale.bank == METER_SCALE_ACTIVE ?
                              settings->relative_enabled : change.data.scale.bank == METER_SCALE_RELATIVE;
        const MeterUnit unit = change.data.scale.unit == METER_UNIT_CURRENT ?
                               (relative ? settings->ratio_unit : settings->power_unit) :
                               change.data.scale.unit;
        if ((unit == METER_UNIT_DB || unit == METER_UNIT_PERCENT) != relative) {
            return METER_CHANGE_UNIT_CONFLICT;
        }
        if (!isfinite(change.data.scale.value) ||
            ((unit == METER_UNIT_WATTS || unit == METER_UNIT_PERCENT) && change.data.scale.value < 0.0)) {
            return METER_CHANGE_OUT_OF_RANGE;
        }
        const double limit = meter_value_to_log(change.data.scale.value, unit);
        MeterScale *scale = relative ? &settings->relative_scale : &settings->power_scale;
        if (change.setting == METER_SET_SCALE_LOWER) {
            if (!(limit < scale->upper)) {
                return METER_CHANGE_OUT_OF_RANGE;
            }
            scale->lower = limit;
        } else {
            if (!isfinite(limit) || !(limit > scale->lower)) {
                return METER_CHANGE_OUT_OF_RANGE;
            }
            scale->upper = limit;
        }
        break;
    }
    case METER_CONFIGURE:
        if (change.data.configuration.has_expected) {
            settings->expected_dbm = change.data.configuration.expected_dbm;
        }
        if (change.data.configuration.resolution != 0) {
            settings->resolution = change.data.configuration.resolution;
        }
        settings->relative_enabled = change.data.configuration.relative;
        break;
    case METER_RESET:
        meter_init(meter_default_settings());
        return METER_CHANGE_OK;
    }
    ++settings_revision;
    return METER_CHANGE_OK;
}
