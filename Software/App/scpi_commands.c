#include "scpi_commands.h"
#include "acquisition.h"
#include "adc_units.h"
#include "cmsis_os2.h"
#include "ethernet.h"
#include "main.h"
#include "meter.h"
#include "meter_task.h"
#include "rf_calibration.h"
#include "scpi/expression.h"
#include "scpi_engine.h"
#include "usb_scpi.h"
#include <float.h>
#include <math.h>
#include <stdio.h>

enum {
    DETECTOR_TIMEOUT_MS = 1000,
    DETECTOR_POLL_TICKS = 5,
};

enum {
    FREQUENCY_MINIMUM,
    FREQUENCY_MAXIMUM,
    FREQUENCY_DEFAULT,
};

static const double frequency_presets_hz[] = {
    [FREQUENCY_MINIMUM] = RF_TABLE_MIN_HZ,
    [FREQUENCY_MAXIMUM] = RF_TABLE_MAX_HZ,
    [FREQUENCY_DEFAULT] = METER_FREQ_DEFAULT_HZ,
};

static ScpiSession calibration_owner;

const scpi_unit_def_t scpi_meter_units[] = {
    {"HZ",  SCPI_UNIT_HERTZ, 1.0},
    {"KHZ", SCPI_UNIT_HERTZ, 1.0e3},
    {"MHZ", SCPI_UNIT_HERTZ, 1.0e6},
    {"GHZ", SCPI_UNIT_HERTZ, 1.0e9},
    {"W",   SCPI_UNIT_WATT, 1.0},
    {"MW",  SCPI_UNIT_WATT, 1.0e-3},
    {"UW",  SCPI_UNIT_WATT, 1.0e-6},
    {"NW",  SCPI_UNIT_WATT, 1.0e-9},
    {"PW",  SCPI_UNIT_WATT, 1.0e-12},
    {"DBM", SCPI_UNIT_DBM,  1.0},
    {"DB",  SCPI_UNIT_DECIBEL, 1.0},
    {"PCT", SCPI_UNIT_UNITLESS, 1.0},
    SCPI_UNITS_LIST_END,
};

static const scpi_choice_def_t frequency_limits[] = {
    {"MINimum", FREQUENCY_MINIMUM},
    {"MAXimum", FREQUENCY_MAXIMUM},
    SCPI_CHOICE_LIST_END,
};

static const scpi_choice_def_t frequency_special_values[] = {
    {"MINimum", FREQUENCY_MINIMUM},
    {"MAXimum", FREQUENCY_MAXIMUM},
    {"DEFault", FREQUENCY_DEFAULT},
    SCPI_CHOICE_LIST_END,
};

static const scpi_choice_def_t power_unit_choices[] = {
    {"DBM", METER_UNIT_DBM},
    {"W", METER_UNIT_WATTS},
    SCPI_CHOICE_LIST_END,
};

static const scpi_choice_def_t ratio_unit_choices[] = {
    {"DB", METER_UNIT_DB},
    {"PCT", METER_UNIT_PERCENT},
    SCPI_CHOICE_LIST_END,
};

static const scpi_choice_def_t gain_presets[] = {
    {"MINimum", METER_GAIN_MIN_DB}, {"MAXimum", METER_GAIN_MAX_DB}, {"DEFault", 0},
    SCPI_CHOICE_LIST_END,
};

static const scpi_choice_def_t measurement_defaults[] = {
    {"DEFault", 0},
    SCPI_CHOICE_LIST_END,
};

static scpi_result_t command_error(scpi_t *context, int16_t code)
{
    SCPI_ErrorPush(context, code);
    return SCPI_RES_ERR;
}

static scpi_result_t setting_result(scpi_t *context, MeterChangeResult result)
{
    switch (result) {
    case METER_CHANGE_OK: return SCPI_RES_OK;
    case METER_CHANGE_OUT_OF_RANGE: return command_error(context, SCPI_ERROR_DATA_OUT_OF_RANGE);
    case METER_CHANGE_UNIT_CONFLICT: return command_error(context, SCPI_ERROR_INVALID_SUFFIX);
    case METER_CHANGE_NO_SAMPLE: return command_error(context, SCPI_ERROR_DATA_CORRUPT);
    default: return command_error(context, SCPI_ERROR_EXECUTION_ERROR);
    }
}

static scpi_result_t apply_setting(scpi_t *context, MeterSetting setting, double value)
{
    return setting_result(context, meter_task_change((MeterChange){ .setting = setting, .data.value = value }));
}

static bool no_more_parameters(scpi_t *context)
{
    scpi_parameter_t extra;
    if (SCPI_Parameter(context, &extra, FALSE)) {
        SCPI_ErrorPush(context, SCPI_ERROR_PARAMETER_NOT_ALLOWED);
        return false;
    }
    return !SCPI_ParamErrorOccurred(context);
}

static bool primary_channel(scpi_t *context)
{
    int32_t channel = 1;
    SCPI_CommandNumbers(context, &channel, 1, 1);
    if (channel != 1) {
        SCPI_ErrorPush(context, SCPI_ERROR_HEADER_SUFFIX_OUTOFRANGE);
        return false;
    }
    return true;
}

static scpi_result_t identify(scpi_t *context)
{
    return no_more_parameters(context) ? SCPI_CoreIdnQ(context) : SCPI_RES_ERR;
}

static scpi_result_t clear_status(scpi_t *context)
{
    return no_more_parameters(context) ? SCPI_CoreCls(context) : SCPI_RES_ERR;
}

static scpi_result_t read_event_enable(scpi_t *context)
{
    return no_more_parameters(context) ? SCPI_CoreEseQ(context) : SCPI_RES_ERR;
}

static scpi_result_t read_event_status(scpi_t *context)
{
    return no_more_parameters(context) ? SCPI_CoreEsrQ(context) : SCPI_RES_ERR;
}

static scpi_result_t mark_operation_complete(scpi_t *context)
{
    return no_more_parameters(context) ? SCPI_CoreOpc(context) : SCPI_RES_ERR;
}

static scpi_result_t read_operation_complete(scpi_t *context)
{
    return no_more_parameters(context) ? SCPI_CoreOpcQ(context) : SCPI_RES_ERR;
}

static scpi_result_t read_service_enable(scpi_t *context)
{
    return no_more_parameters(context) ? SCPI_CoreSreQ(context) : SCPI_RES_ERR;
}

static scpi_result_t set_event_enable(scpi_t *context)
{
    uint32_t value;
    if (!SCPI_ParamUInt32(context, &value, TRUE) || !no_more_parameters(context)) {
        return SCPI_RES_ERR;
    }
    if (value > UINT8_MAX) {
        return command_error(context, SCPI_ERROR_DATA_OUT_OF_RANGE);
    }
    SCPI_RegSet(context, SCPI_REG_ESE, (scpi_reg_val_t)value);
    return SCPI_RES_OK;
}

static scpi_result_t set_service_enable(scpi_t *context)
{
    uint32_t value;
    if (!SCPI_ParamUInt32(context, &value, TRUE) || !no_more_parameters(context)) {
        return SCPI_RES_ERR;
    }
    if (value > UINT8_MAX) {
        return command_error(context, SCPI_ERROR_DATA_OUT_OF_RANGE);
    }
    SCPI_RegSet(context, SCPI_REG_SRE, (scpi_reg_val_t)(value & ~STB_SRQ));
    return SCPI_RES_OK;
}

static scpi_result_t read_status_byte(scpi_t *context)
{
    if (!no_more_parameters(context)) {
        return SCPI_RES_ERR;
    }
    scpi_engine_sync_status(context);
    SCPI_ResultUInt32(context, scpi_status_byte(false).byte);
    return SCPI_RES_OK;
}

static scpi_result_t read_error(scpi_t *context)
{
    if (!no_more_parameters(context)) {
        return SCPI_RES_ERR;
    }
    if (SCPI_ErrorCount(context) == 0) {
        static const char empty[] = "+0,\"No error\"";
        SCPI_ResultCharacters(context, empty, sizeof(empty) - 1);
        return SCPI_RES_OK;
    }
    return SCPI_SystemErrorNextQ(context);
}

static scpi_result_t set_frequency(scpi_t *context)
{
    scpi_number_t number;
    if (!primary_channel(context) ||
        !SCPI_ParamNumber(context, frequency_special_values, &number, TRUE) ||
        !no_more_parameters(context)) {
        return SCPI_RES_ERR;
    }

    double frequency_hz;
    if (number.special) {
        frequency_hz = frequency_presets_hz[number.content.tag];
    } else {
        if (number.unit != SCPI_UNIT_NONE && number.unit != SCPI_UNIT_HERTZ) {
            return command_error(context, SCPI_ERROR_INVALID_SUFFIX);
        }
        frequency_hz = number.content.value;
        if (!(frequency_hz >= RF_TABLE_MIN_HZ && frequency_hz <= RF_TABLE_MAX_HZ)) {
            return command_error(context, SCPI_ERROR_DATA_OUT_OF_RANGE);
        }
    }
    return apply_setting(context, METER_SET_FREQUENCY, frequency_hz);
}

static scpi_result_t read_frequency(scpi_t *context)
{
    if (!primary_channel(context)) {
        return SCPI_RES_ERR;
    }

    int32_t limit;
    double frequency_hz;
    if (SCPI_ParamChoice(context, frequency_limits, &limit, FALSE)) {
        frequency_hz = frequency_presets_hz[limit];
    } else {
        if (SCPI_ParamErrorOccurred(context)) {
            return SCPI_RES_ERR;
        }
        MeterSettings settings;
        if (!meter_task_get_settings(&settings)) {
            return command_error(context, SCPI_ERROR_EXECUTION_ERROR);
        }
        frequency_hz = settings.frequency_hz;
    }
    if (!no_more_parameters(context)) {
        return SCPI_RES_ERR;
    }
    /* Preserve the configured double across an ASCII round trip. */
    char text[32];
    const int length = snprintf(text, sizeof(text), "%.17g", frequency_hz);
    SCPI_ResultCharacters(context, text, (size_t)length);
    return SCPI_RES_OK;
}

static scpi_result_t read_temperature(scpi_t *context)
{
    if (!primary_channel(context) || !no_more_parameters(context)) {
        return SCPI_RES_ERR;
    }
    const AcquisitionTemperature temperature = acquisition_temperature();
    if (!temperature.valid) {
        return command_error(context, SCPI_ERROR_DATA_CORRUPT);
    }
    SCPI_ResultDouble(context, temperature.millicelsius / 1000.0);
    return SCPI_RES_OK;
}

static scpi_result_t read_raw_detector(scpi_t *context)
{
    if (!primary_channel(context) || !no_more_parameters(context)) {
        return SCPI_RES_ERR;
    }

    const uint32_t started_ms = HAL_GetTick();
    /* The first result after the query may come from a conversion already in progress.
       Use its data-ready edge as the boundary and return a later detector result. */
    bool boundary_seen = false;
    uint32_t boundary_sequence = 0;
    do {
        if (scpi_request_cancelled()) {
            return SCPI_RES_OK;
        }
        const AcquisitionDetector sample = acquisition_detector();
        if (sample.valid && (int32_t)(sample.timestamp_ms - started_ms) > 0) {
            if (boundary_seen && sample.sequence != boundary_sequence) {
                /* This instrument encodes detector voltage as a signed integer in microvolts. */
                SCPI_ResultInt32(context, adc_detector_microvolts(sample.code));
                return SCPI_RES_OK;
            }
            boundary_seen = true;
            boundary_sequence = sample.sequence;
        }
        osDelay(DETECTOR_POLL_TICKS);
    } while (HAL_GetTick() - started_ms < DETECTOR_TIMEOUT_MS);

    return command_error(context, SCPI_ERROR_TIME_OUT);
}

static scpi_result_t reset_measurement(scpi_t *context)
{
    return no_more_parameters(context) ? apply_setting(context, METER_RESET, 0.0) : SCPI_RES_ERR;
}

static scpi_result_t set_unit(scpi_t *context, bool ratio)
{
    int32_t unit;
    if (!primary_channel(context) ||
        !SCPI_ParamChoice(context, ratio ? ratio_unit_choices : power_unit_choices, &unit, TRUE) ||
        !no_more_parameters(context)) {
        return SCPI_RES_ERR;
    }
    return apply_setting(context, ratio ? METER_SET_RATIO_UNIT : METER_SET_POWER_UNIT, unit);
}

static scpi_result_t read_unit(scpi_t *context, bool ratio)
{
    if (!primary_channel(context) || !no_more_parameters(context)) {
        return SCPI_RES_ERR;
    }
    MeterSettings settings;
    if (!meter_task_get_settings(&settings)) {
        return command_error(context, SCPI_ERROR_EXECUTION_ERROR);
    }
    static const char *const units[] = { "DBM", "W", "DB", "PCT" };
    SCPI_ResultMnemonic(context, units[ratio ? settings.ratio_unit : settings.power_unit]);
    return SCPI_RES_OK;
}

static scpi_result_t set_power_unit(scpi_t *context) { return set_unit(context, false); }
static scpi_result_t read_power_unit(scpi_t *context) { return read_unit(context, false); }
static scpi_result_t set_ratio_unit(scpi_t *context) { return set_unit(context, true); }
static scpi_result_t read_ratio_unit(scpi_t *context) { return read_unit(context, true); }

static scpi_result_t set_gain(scpi_t *context)
{
    scpi_number_t number;
    if (!primary_channel(context) || !SCPI_ParamNumber(context, gain_presets, &number, TRUE) ||
        !no_more_parameters(context)) {
        return SCPI_RES_ERR;
    }
    if (!number.special && number.unit != SCPI_UNIT_NONE && number.unit != SCPI_UNIT_DECIBEL) {
        return command_error(context, SCPI_ERROR_INVALID_SUFFIX);
    }
    return apply_setting(context, METER_SET_GAIN, number.special ? number.content.tag :
                         number.content.value);
}

static scpi_result_t read_gain(scpi_t *context)
{
    if (!primary_channel(context) || !no_more_parameters(context)) {
        return SCPI_RES_ERR;
    }
    MeterSettings settings;
    if (!meter_task_get_settings(&settings)) {
        return command_error(context, SCPI_ERROR_EXECUTION_ERROR);
    }
    SCPI_ResultDouble(context, settings.gain_db);
    return SCPI_RES_OK;
}

static scpi_result_t set_enabled(scpi_t *context, MeterSetting setting)
{
    scpi_bool_t enabled;
    if (!primary_channel(context) || !SCPI_ParamBool(context, &enabled, TRUE) ||
        !no_more_parameters(context)) {
        return SCPI_RES_ERR;
    }
    return apply_setting(context, setting, enabled);
}

static scpi_result_t read_enabled(scpi_t *context, bool relative)
{
    if (!primary_channel(context) || !no_more_parameters(context)) {
        return SCPI_RES_ERR;
    }
    MeterSettings settings;
    if (!meter_task_get_settings(&settings)) {
        return command_error(context, SCPI_ERROR_EXECUTION_ERROR);
    }
    SCPI_ResultBool(context, relative ? settings.relative_enabled : settings.gain_enabled);
    return SCPI_RES_OK;
}

static scpi_result_t set_gain_enabled(scpi_t *context)
{
    return set_enabled(context, METER_SET_GAIN_ENABLED);
}

static scpi_result_t read_gain_enabled(scpi_t *context) { return read_enabled(context, false); }

static scpi_result_t set_relative_enabled(scpi_t *context)
{
    return set_enabled(context, METER_SET_RELATIVE_ENABLED);
}

static scpi_result_t read_relative_enabled(scpi_t *context) { return read_enabled(context, true); }

static scpi_result_t relative_auto(scpi_t *context)
{
    static const scpi_choice_def_t choices[] = {
        {"OFF", 0}, {"ON", 1}, {"ONCE", 2}, SCPI_CHOICE_LIST_END,
    };
    if (!primary_channel(context)) {
        return SCPI_RES_ERR;
    }
    scpi_parameter_t parameter;
    if (!SCPI_Parameter(context, &parameter, TRUE) || !no_more_parameters(context)) {
        return SCPI_RES_ERR;
    }
    if (parameter.type == SCPI_TOKEN_PROGRAM_MNEMONIC) {
        int32_t option;
        if (!SCPI_ParamToChoice(context, &parameter, choices, &option)) {
            return SCPI_RES_ERR;
        }
        if (option == 2) {
            return apply_setting(context, METER_CAPTURE_REFERENCE, 0.0);
        }
        if (option == 0) {
            return apply_setting(context, METER_SET_RELATIVE_ENABLED, 0.0);
        }
    } else {
        double option;
        if (!SCPI_ParamToDouble(context, &parameter, &option)) {
            return SCPI_RES_ERR;
        }
        if (option == 0.0) {
            return apply_setting(context, METER_SET_RELATIVE_ENABLED, 0.0);
        }
    }
    return command_error(context, SCPI_ERROR_ILLEGAL_PARAMETER_VALUE);
}

static scpi_result_t read_relative_auto(scpi_t *context)
{
    if (!primary_channel(context) || !no_more_parameters(context)) {
        return SCPI_RES_ERR;
    }
    SCPI_ResultMnemonic(context, "OFF");
    return SCPI_RES_OK;
}

static scpi_result_t set_scale(scpi_t *context, MeterSetting setting)
{
    scpi_number_t number;
    if (!primary_channel(context) || !SCPI_ParamNumber(context, NULL, &number, TRUE) ||
        !no_more_parameters(context)) {
        return SCPI_RES_ERR;
    }
    MeterUnit unit;
    switch (number.unit) {
    case SCPI_UNIT_NONE: unit = METER_UNIT_CURRENT; break;
    case SCPI_UNIT_DBM: unit = METER_UNIT_DBM; break;
    case SCPI_UNIT_WATT: unit = METER_UNIT_WATTS; break;
    case SCPI_UNIT_DECIBEL: unit = METER_UNIT_DB; break;
    case SCPI_UNIT_UNITLESS: unit = METER_UNIT_PERCENT; break;
    default: return command_error(context, SCPI_ERROR_INVALID_SUFFIX);
    }
    return setting_result(context, meter_task_change((MeterChange){
        .setting = setting, .data.scale = { number.content.value, unit, METER_SCALE_ACTIVE },
    }));
}

static scpi_result_t read_scale(scpi_t *context, bool upper)
{
    if (!primary_channel(context) || !no_more_parameters(context)) {
        return SCPI_RES_ERR;
    }
    MeterSettings settings;
    if (!meter_task_get_settings(&settings)) {
        return command_error(context, SCPI_ERROR_EXECUTION_ERROR);
    }
    const MeterScale scale = meter_display_scale(&settings);
    const double value = meter_value_from_log(upper ? scale.upper : scale.lower,
                                              meter_display_unit(&settings));
    if (isinf(value)) {
        SCPI_ResultMnemonic(context, value < 0.0 ? "-INF" : "INF");
    } else {
        SCPI_ResultDouble(context, value);
    }
    return SCPI_RES_OK;
}

static scpi_result_t set_scale_lower(scpi_t *context) { return set_scale(context, METER_SET_SCALE_LOWER); }
static scpi_result_t set_scale_upper(scpi_t *context) { return set_scale(context, METER_SET_SCALE_UPPER); }
static scpi_result_t read_scale_lower(scpi_t *context) { return read_scale(context, false); }
static scpi_result_t read_scale_upper(scpi_t *context) { return read_scale(context, true); }

static bool resolution_argument(scpi_t *context, unsigned *resolution)
{
    scpi_number_t number;
    if (!SCPI_ParamNumber(context, measurement_defaults, &number, FALSE)) {
        return !SCPI_ParamErrorOccurred(context);
    }
    if (number.special) {
        return true;
    }
    if (number.unit != SCPI_UNIT_NONE) {
        SCPI_ErrorPush(context, SCPI_ERROR_INVALID_SUFFIX);
        return false;
    }
    const double value = number.content.value;
    if (value >= 1.0 && value <= 4.0 && floor(value) == value) {
        *resolution = (unsigned)value;
    } else if (value == 0.1 || value == 0.01 || value == 0.001) {
        *resolution = value == 0.1 ? 2U : value == 0.01 ? 3U : 4U;
    } else {
        SCPI_ErrorPush(context, SCPI_ERROR_DATA_OUT_OF_RANGE);
        return false;
    }
    return true;
}

static bool measurement_parameters(scpi_t *context, MeterConfiguration *configuration)
{
    scpi_number_t expected;
    if (!SCPI_ParamNumber(context, measurement_defaults, &expected, FALSE)) {
        return no_more_parameters(context);
    }
    if (!expected.special) {
        MeterUnit unit = METER_UNIT_DBM;
        if (expected.unit == SCPI_UNIT_NONE) {
            MeterSettings settings;
            if (!meter_task_get_settings(&settings)) {
                SCPI_ErrorPush(context, SCPI_ERROR_EXECUTION_ERROR);
                return false;
            }
            unit = settings.power_unit;
        } else if (expected.unit == SCPI_UNIT_WATT) {
            unit = METER_UNIT_WATTS;
        } else if (expected.unit != SCPI_UNIT_DBM) {
            SCPI_ErrorPush(context, SCPI_ERROR_INVALID_SUFFIX);
            return false;
        }
        const double dbm = meter_value_to_log(expected.content.value, unit);
        if (!isfinite(dbm)) {
            SCPI_ErrorPush(context, SCPI_ERROR_DATA_OUT_OF_RANGE);
            return false;
        }
        configuration->has_expected = true;
        configuration->expected_dbm = dbm;
    }
    if (!resolution_argument(context, &configuration->resolution)) {
        return false;
    }

    scpi_parameter_t sources;
    if (SCPI_Parameter(context, &sources, FALSE)) {
        scpi_bool_t range;
        int32_t first, last;
        size_t dimensions;
        if (SCPI_ExprChannelListEntry(context, &sources, 0, &range, &first, &last,
                                      1, &dimensions) != SCPI_EXPR_OK) {
            return false;
        }
        if (range || dimensions != 1 || first != 1 ||
            SCPI_ExprChannelListEntry(context, &sources, 1, &range, &first, &last,
                                      1, &dimensions) != SCPI_EXPR_NO_MORE) {
            SCPI_ErrorPush(context, SCPI_ERROR_DATA_OUT_OF_RANGE);
            return false;
        }
    }
    return no_more_parameters(context);
}

static scpi_result_t configure_mode(scpi_t *context, bool relative)
{
    MeterConfiguration config = { .relative = relative };
    if (!primary_channel(context) || !measurement_parameters(context, &config)) {
        return SCPI_RES_ERR;
    }
    return setting_result(context, meter_task_change((MeterChange){
        .setting = METER_CONFIGURE, .data.configuration = config,
    }));
}

static scpi_result_t configure_absolute(scpi_t *context) { return configure_mode(context, false); }
static scpi_result_t configure_relative(scpi_t *context) { return configure_mode(context, true); }

static scpi_result_t read_configuration(scpi_t *context)
{
    if (!primary_channel(context) || !no_more_parameters(context)) {
        return SCPI_RES_ERR;
    }
    MeterSettings settings;
    if (!meter_task_get_settings(&settings)) {
        return command_error(context, SCPI_ERROR_EXECUTION_ERROR);
    }
    char text[80];
    snprintf(text, sizeof(text), ":POW:AC%s %.17gDBM,%u,(@1)",
             settings.relative_enabled ? ":REL" : "", settings.expected_dbm, settings.resolution);
    SCPI_ResultText(context, text);
    return SCPI_RES_OK;
}

typedef enum { POWER_FETCH, POWER_READ, POWER_MEASURE } PowerQuery;

static scpi_result_t query_power(scpi_t *context, PowerQuery query, bool relative)
{
    MeterConfiguration config = { .relative = relative };
    if (!primary_channel(context) || !measurement_parameters(context, &config)) {
        return SCPI_RES_ERR;
    }
    if (query == POWER_MEASURE &&
        setting_result(context, meter_task_change((MeterChange){
            .setting = METER_CONFIGURE, .data.configuration = config,
        })) != SCPI_RES_OK) {
        return SCPI_RES_ERR;
    }

    MeterPowerSample sample;
    const uint32_t started = HAL_GetTick();
    uint32_t boundary_sequence = 0;
    bool boundary_seen = false;
    for (;;) {
        if (scpi_request_cancelled()) {
            return SCPI_RES_OK;
        }
        if (!meter_task_fetch_power(&sample)) {
            return command_error(context, SCPI_ERROR_EXECUTION_ERROR);
        }
        if ((config.has_expected &&
             fabs(config.expected_dbm - sample.settings.expected_dbm) >
                 16.0 * DBL_EPSILON * fmax(1.0, fabs(config.expected_dbm))) ||
            (config.resolution != 0 && config.resolution != sample.settings.resolution) ||
            (relative && !sample.settings.reference_valid)) {
            return command_error(context, SCPI_ERROR_SETTINGS_CONFLICT);
        }
        if (query == POWER_FETCH) {
            if (!sample.awaiting_sample) {
                break;
            }
        } else if (sample.detector_valid && (int32_t)(sample.detector_timestamp_ms - started) > 0) {
            /* The next data-ready edge ends any conversion already in progress. */
            if (boundary_seen && sample.detector_sequence != boundary_sequence &&
                !sample.awaiting_sample) {
                break;
            }
            boundary_seen = true;
            boundary_sequence = sample.detector_sequence;
        }
        if (HAL_GetTick() - started >= DETECTOR_TIMEOUT_MS) {
            return command_error(context, query == POWER_FETCH ? SCPI_ERROR_DATA_CORRUPT :
                                                                SCPI_ERROR_TIME_OUT);
        }
        osDelay(DETECTOR_POLL_TICKS);
    }

    if (sample.reading.status != RF_POWER_VALID) {
        return command_error(context, SCPI_ERROR_DATA_CORRUPT);
    }
    const double level = meter_corrected_level(&sample.settings, sample.reading.dbm, relative);
    const MeterUnit unit = relative ? sample.settings.ratio_unit : sample.settings.power_unit;
    char text[32];
    const int length = snprintf(text, sizeof(text), "%+.9E", meter_value_from_log(level, unit));
    SCPI_ResultCharacters(context, text, (size_t)length);
    return SCPI_RES_OK;
}

static scpi_result_t fetch_power(scpi_t *context) { return query_power(context, POWER_FETCH, false); }
static scpi_result_t fetch_relative(scpi_t *context) { return query_power(context, POWER_FETCH, true); }
static scpi_result_t read_power(scpi_t *context) { return query_power(context, POWER_READ, false); }
static scpi_result_t read_relative(scpi_t *context) { return query_power(context, POWER_READ, true); }
static scpi_result_t measure_power(scpi_t *context) { return query_power(context, POWER_MEASURE, false); }
static scpi_result_t measure_relative(scpi_t *context) { return query_power(context, POWER_MEASURE, true); }

static scpi_result_t set_lan_protocol(scpi_t *context, EthernetAddressMode protocol)
{
    scpi_bool_t enabled;
    if (!SCPI_ParamBool(context, &enabled, TRUE) || !no_more_parameters(context)) {
        return SCPI_RES_ERR;
    }
    ethernet_stage_protocol(protocol, enabled);
    return SCPI_RES_OK;
}

static scpi_result_t read_lan_protocol(scpi_t *context, EthernetAddressMode protocol)
{
    if (!no_more_parameters(context)) {
        return SCPI_RES_ERR;
    }
    SCPI_ResultBool(context, (ethernet_config().mode & protocol) != 0);
    return SCPI_RES_OK;
}

static scpi_result_t set_lan_dhcp(scpi_t *context)
{
    return set_lan_protocol(context, ETHERNET_ADDRESS_DHCP_ONLY);
}

static scpi_result_t read_lan_dhcp(scpi_t *context)
{
    return read_lan_protocol(context, ETHERNET_ADDRESS_DHCP_ONLY);
}

static scpi_result_t set_lan_aip(scpi_t *context) { return set_lan_protocol(context, ETHERNET_ADDRESS_AUTO_IP); }
static scpi_result_t read_lan_aip(scpi_t *context) { return read_lan_protocol(context, ETHERNET_ADDRESS_AUTO_IP); }

static bool parse_ipv4(const char *text, size_t length, uint8_t address[4])
{
    size_t pos = 0;
    for (unsigned octet = 0; octet < 4; ++octet) {
        unsigned digits = 0;
        unsigned value = 0;
        while (pos < length && text[pos] >= '0' && text[pos] <= '9') {
            value = value * 10U + (unsigned)(text[pos++] - '0');
            if (++digits > 3 || value > 255) {
                return false;
            }
        }
        if (digits == 0) {
            return false;
        }
        address[octet] = (uint8_t)value;
        if (octet < 3 && (pos == length || text[pos++] != '.')) {
            return false;
        }
    }
    return pos == length;
}

static scpi_result_t set_lan_address(scpi_t *context, EthernetField field)
{
    const char *text;
    size_t length;
    if (!SCPI_ParamCharacters(context, &text, &length, TRUE) || !no_more_parameters(context)) {
        return SCPI_RES_ERR;
    }
    uint8_t address[4];
    if (!parse_ipv4(text, length, address)) {
        return command_error(context, SCPI_ERROR_ILLEGAL_PARAMETER_VALUE);
    }
    return ethernet_stage_address(field, address) == ETHERNET_CONFIG_OK ?
           SCPI_RES_OK : command_error(context, SCPI_ERROR_DATA_OUT_OF_RANGE);
}

static scpi_result_t read_lan_address(scpi_t *context, EthernetField field, bool live)
{
    if (!no_more_parameters(context)) {
        return SCPI_RES_ERR;
    }
    const EthernetConfig configured = ethernet_config();
    const EthernetStatus status = ethernet_status();
    const uint8_t *address;
    switch (field) {
    case ETHERNET_IP_ADDRESS: address = live ? status.ip : configured.ip; break;
    case ETHERNET_SUBNET_MASK: address = live ? status.subnet : configured.subnet; break;
    default: address = live ? status.gateway : configured.gateway; break;
    }
    char text[16];
    snprintf(text, sizeof(text), "%u.%u.%u.%u", (unsigned)address[0], (unsigned)address[1],
             (unsigned)address[2], (unsigned)address[3]);
    SCPI_ResultText(context, text);
    return SCPI_RES_OK;
}

static scpi_result_t set_lan_ip(scpi_t *c) { return set_lan_address(c, ETHERNET_IP_ADDRESS); }
static scpi_result_t set_lan_mask(scpi_t *c) { return set_lan_address(c, ETHERNET_SUBNET_MASK); }
static scpi_result_t set_lan_gateway(scpi_t *c) { return set_lan_address(c, ETHERNET_DEFAULT_GATEWAY); }
static scpi_result_t read_lan_ip(scpi_t *c) { return read_lan_address(c, ETHERNET_IP_ADDRESS, false); }
static scpi_result_t read_lan_mask(scpi_t *c) { return read_lan_address(c, ETHERNET_SUBNET_MASK, false); }
static scpi_result_t read_lan_gateway(scpi_t *c) { return read_lan_address(c, ETHERNET_DEFAULT_GATEWAY, false); }
static scpi_result_t read_current_ip(scpi_t *c) { return read_lan_address(c, ETHERNET_IP_ADDRESS, true); }
static scpi_result_t read_current_mask(scpi_t *c) { return read_lan_address(c, ETHERNET_SUBNET_MASK, true); }
static scpi_result_t read_current_gateway(scpi_t *c) { return read_lan_address(c, ETHERNET_DEFAULT_GATEWAY, true); }

static scpi_result_t read_lan_mac(scpi_t *context)
{
    if (!no_more_parameters(context)) {
        return SCPI_RES_ERR;
    }
    uint8_t mac[6];
    ethernet_mac(mac);
    char text[18];
    snprintf(text, sizeof(text), "%02X:%02X:%02X:%02X:%02X:%02X", (unsigned)mac[0],
             (unsigned)mac[1], (unsigned)mac[2], (unsigned)mac[3], (unsigned)mac[4], (unsigned)mac[5]);
    SCPI_ResultText(context, text);
    return SCPI_RES_OK;
}

static scpi_result_t restart_lan(scpi_t *context)
{
    if (!no_more_parameters(context)) {
        return SCPI_RES_ERR;
    }
    return ethernet_restart(scpi_request_reply_fence()) == ETHERNET_CONFIG_OK ?
           SCPI_RES_OK : command_error(context, SCPI_ERROR_SETTINGS_CONFLICT);
}

static scpi_result_t set_usb_class(scpi_t *context)
{
    static const scpi_choice_def_t classes[] = {
        {"CDC", USB_SCPI_CDC}, {"USBTMC", USB_SCPI_TMC}, SCPI_CHOICE_LIST_END,
    };
    int32_t value;
    if (!SCPI_ParamChoice(context, classes, &value, TRUE) || !no_more_parameters(context)) {
        return SCPI_RES_ERR;
    }
    usb_scpi_set_mode((UsbScpiMode)value, scpi_request_reply_fence());
    return SCPI_RES_OK;
}

static scpi_result_t read_usb_class(scpi_t *context)
{
    if (!no_more_parameters(context)) {
        return SCPI_RES_ERR;
    }
    SCPI_ResultMnemonic(context, usb_scpi_mode() == USB_SCPI_TMC ? "USBTMC" : "CDC");
    return SCPI_RES_OK;
}

static scpi_result_t calibration_result(scpi_t *context, RfCalibrationResult result)
{
    switch (result) {
    case RF_CALIBRATION_OK:
        return SCPI_RES_OK;
    case RF_CALIBRATION_INVALID:
        return command_error(context, SCPI_ERROR_DATA_OUT_OF_RANGE);
    case RF_CALIBRATION_INCOMPLETE:
        return command_error(context, SCPI_ERROR_SETTINGS_CONFLICT);
    case RF_CALIBRATION_BAD_TABLE:
        return command_error(context, SCPI_ERROR_DATA_CORRUPT);
    case RF_CALIBRATION_STORAGE_ERROR:
        return command_error(context, SCPI_ERROR_EXECUTION_ERROR);
    }
    return SCPI_RES_ERR;
}

static bool owns_calibration(ScpiSession session)
{
    return session.endpoint == calibration_owner.endpoint &&
           session.generation == calibration_owner.generation;
}

static scpi_result_t begin_calibration(scpi_t *context)
{
    uint32_t format, strategy, length, crc;
    if (!SCPI_ParamUInt32(context, &format, TRUE) ||
        !SCPI_ParamUInt32(context, &strategy, TRUE) ||
        !SCPI_ParamUInt32(context, &length, TRUE) ||
        !SCPI_ParamUInt32(context, &crc, TRUE) || !no_more_parameters(context)) {
        return SCPI_RES_ERR;
    }

    const ScpiSession session = scpi_request_session();
    if (scpi_session_is_open(calibration_owner) && !owns_calibration(session)) {
        return command_error(context, SCPI_ERROR_SETTINGS_CONFLICT);
    }
    const RfCalibrationResult result = rf_calibration_begin(format, strategy, length, crc);
    if (result == RF_CALIBRATION_OK) {
        calibration_owner = session;
    } else if (result == RF_CALIBRATION_STORAGE_ERROR) {
        calibration_owner = (ScpiSession){0};
    }
    return calibration_result(context, result);
}

static int hex_digit(char digit)
{
    if (digit >= '0' && digit <= '9') {
        return digit - '0';
    }
    if (digit >= 'A' && digit <= 'F') {
        return digit - 'A' + 10;
    }
    if (digit >= 'a' && digit <= 'f') {
        return digit - 'a' + 10;
    }
    return -1;
}

static scpi_result_t write_calibration(scpi_t *context)
{
    uint32_t offset;
    const char *hex;
    size_t length;
    if (!SCPI_ParamUInt32(context, &offset, TRUE) ||
        !SCPI_ParamCharacters(context, &hex, &length, TRUE) || !no_more_parameters(context)) {
        return SCPI_RES_ERR;
    }
    if (!owns_calibration(scpi_request_session())) {
        return command_error(context, SCPI_ERROR_SETTINGS_CONFLICT);
    }
    uint8_t chunk[RF_CALIBRATION_CHUNK_BYTES];
    if (length == 0 || length > 2U * sizeof(chunk) || length % 8 != 0) {
        return command_error(context, SCPI_ERROR_DATA_OUT_OF_RANGE);
    }
    for (size_t index = 0; index < length / 2; ++index) {
        const int high = hex_digit(hex[index * 2]);
        const int low = hex_digit(hex[index * 2 + 1]);
        if (high < 0 || low < 0) {
            return command_error(context, SCPI_ERROR_INVALID_STRING_DATA);
        }
        chunk[index] = (uint8_t)((high << 4) | low);
    }
    const RfCalibrationResult result = rf_calibration_write(offset, chunk, (uint32_t)(length / 2));
    if (result == RF_CALIBRATION_STORAGE_ERROR) {
        calibration_owner = (ScpiSession){0};
    }
    return calibration_result(context, result);
}

static scpi_result_t commit_calibration(scpi_t *context)
{
    if (!no_more_parameters(context)) {
        return SCPI_RES_ERR;
    }
    if (!owns_calibration(scpi_request_session())) {
        return command_error(context, SCPI_ERROR_SETTINGS_CONFLICT);
    }
    const RfCalibrationResult result = rf_calibration_commit();
    if (result != RF_CALIBRATION_INCOMPLETE) {
        calibration_owner = (ScpiSession){0};
    }
    return calibration_result(context, result);
}

static scpi_result_t read_calibration_status(scpi_t *context)
{
    if (!no_more_parameters(context)) {
        return SCPI_RES_ERR;
    }
    const uint32_t sequence = rf_calibration_sequence();
    if (sequence == 0) {
        SCPI_ResultCharacters(context, "TYP", 3);
    } else {
        SCPI_ResultCharacters(context, "FLASH", 5);
    }
    SCPI_ResultUInt32(context, sequence);
    SCPI_ResultUInt32(context, RF_TABLE_FORMAT_VERSION);
    SCPI_ResultUInt32(context, RF_TABLE_STRATEGY_VERSION);
    return SCPI_RES_OK;
}

const scpi_command_t scpi_commands[] = {
    { "*IDN?", identify },
    { "*RST", reset_measurement },
    { "*CLS", clear_status },
    { "*ESE", set_event_enable },
    { "*ESE?", read_event_enable },
    { "*ESR?", read_event_status },
    { "*OPC", mark_operation_complete },
    { "*OPC?", read_operation_complete },
    { "*SRE", set_service_enable },
    { "*SRE?", read_service_enable },
    { "*STB?", read_status_byte },
    { "*WAI", SCPI_CoreWai },
    { "SYSTem:ERRor?", read_error },
    { "SYSTem:VERSion?", SCPI_SystemVersionQ },
    { "SYSTem:COMMunicate:LAN:DHCP[:STATe]", set_lan_dhcp },
    { "SYSTem:COMMunicate:LAN:DHCP[:STATe]?", read_lan_dhcp },
    { "SYSTem:COMMunicate:LAN:AIP[:STATe]", set_lan_aip },
    { "SYSTem:COMMunicate:LAN:AIP[:STATe]?", read_lan_aip },
    { "SYSTem:COMMunicate:LAN:ADDRess", set_lan_ip },
    { "SYSTem:COMMunicate:LAN:ADDRess?", read_lan_ip },
    { "SYSTem:COMMunicate:LAN:SMASk", set_lan_mask },
    { "SYSTem:COMMunicate:LAN:SMASk?", read_lan_mask },
    { "SYSTem:COMMunicate:LAN:DGATeway", set_lan_gateway },
    { "SYSTem:COMMunicate:LAN:DGATeway?", read_lan_gateway },
    { "SYSTem:COMMunicate:LAN:CURRent:ADDRess?", read_current_ip },
    { "SYSTem:COMMunicate:LAN:CURRent:SMASk?", read_current_mask },
    { "SYSTem:COMMunicate:LAN:CURRent:DGATeway?", read_current_gateway },
    { "SYSTem:COMMunicate:LAN:MAC?", read_lan_mac },
    { "SYSTem:COMMunicate:LAN:RESTart", restart_lan },
    { "SYSTem:COMMunicate:USB:CLASs", set_usb_class },
    { "SYSTem:COMMunicate:USB:CLASs?", read_usb_class },
    { "[:SENSe#]:FREQuency[:CW]", set_frequency },
    { "[:SENSe#]:FREQuency[:CW]?", read_frequency },
    { "[:SENSe#]:FREQuency:FIXed", set_frequency },
    { "[:SENSe#]:FREQuency:FIXed?", read_frequency },
    { "[:SENSe#]:TEMPerature?", read_temperature },
    { "SERVice:SENSor#:RADC?", read_raw_detector },
    { "CONFigure#?", read_configuration },
    { "CONFigure#[:SCALar][:POWer:AC]", configure_absolute },
    { "CONFigure#[:SCALar]:RELative", configure_relative },
    { "CONFigure#[:SCALar]:POWer:AC:RELative", configure_relative },
    { "FETCh#[:SCALar][:POWer:AC]?", fetch_power },
    { "FETCh#[:SCALar]:RELative?", fetch_relative },
    { "FETCh#[:SCALar]:POWer:AC:RELative?", fetch_relative },
    { "READ#[:SCALar][:POWer:AC]?", read_power },
    { "READ#[:SCALar]:RELative?", read_relative },
    { "READ#[:SCALar]:POWer:AC:RELative?", read_relative },
    { "MEASure#[:SCALar][:POWer:AC]?", measure_power },
    { "MEASure#[:SCALar]:RELative?", measure_relative },
    { "MEASure#[:SCALar]:POWer:AC:RELative?", measure_relative },
    { "UNIT#:POWer", set_power_unit },
    { "UNIT#:POWer?", read_power_unit },
    { "UNIT#:POWer:RATio", set_ratio_unit },
    { "UNIT#:POWer:RATio?", read_ratio_unit },
    { "CALCulate#:GAIN[:MAGNitude]", set_gain },
    { "CALCulate#:GAIN[:MAGNitude]?", read_gain },
    { "CALCulate#:GAIN:STATe", set_gain_enabled },
    { "CALCulate#:GAIN:STATe?", read_gain_enabled },
    { "CALCulate#:RELative[:MAGNitude]:AUTO", relative_auto },
    { "CALCulate#:RELative[:MAGNitude]:AUTO?", read_relative_auto },
    { "CALCulate#:RELative:STATe", set_relative_enabled },
    { "CALCulate#:RELative:STATe?", read_relative_enabled },
    { "DISPlay[:WINDow#]:ANALog:LOWer", set_scale_lower },
    { "DISPlay[:WINDow#]:ANALog:LOWer?", read_scale_lower },
    { "DISPlay[:WINDow#]:ANALog:UPPer", set_scale_upper },
    { "DISPlay[:WINDow#]:ANALog:UPPer?", read_scale_upper },
    { "CALCulate:CORRection:TABLe:BEGin", begin_calibration },
    { "CALCulate:CORRection:TABLe:DATA", write_calibration },
    { "CALCulate:CORRection:TABLe:COMMit", commit_calibration },
    { "CALCulate:CORRection:TABLe:STATus?", read_calibration_status },
    SCPI_CMD_LIST_END
};
