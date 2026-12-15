#include "scpi_commands.h"
#include "acquisition.h"
#include "adc_units.h"
#include "cmsis_os2.h"
#include "main.h"
#include "meter.h"
#include "meter_task.h"
#include "rf_calibration.h"
#include "scpi/expression.h"
#include "scpi_engine.h"
#include <float.h>
#include <math.h>
#include <stdio.h>

enum {
    DETECTOR_TIMEOUT_MS = 1000,
    DETECTOR_POLL_TICKS = 5,
    FETCH_DISPLAY_RESOLUTION = 3,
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
    {"DBM", SCPI_UNIT_DBM,  1.0},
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

static const scpi_choice_def_t measurement_defaults[] = {
    {"DEFault", 0},
    SCPI_CHOICE_LIST_END,
};

static scpi_result_t command_error(scpi_t *context, int16_t code)
{
    SCPI_ErrorPush(context, code);
    return SCPI_RES_ERR;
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
    return meter_task_set_frequency(frequency_hz) ? SCPI_RES_OK :
           command_error(context, SCPI_ERROR_EXECUTION_ERROR);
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
        if (!meter_task_get_frequency(&frequency_hz)) {
            return command_error(context, SCPI_ERROR_EXECUTION_ERROR);
        }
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

static scpi_result_t set_power_unit(scpi_t *context)
{
    int32_t unit;
    if (!primary_channel(context) || !SCPI_ParamChoice(context, power_unit_choices, &unit, TRUE) ||
        !no_more_parameters(context)) {
        return SCPI_RES_ERR;
    }
    return meter_task_set_unit((MeterUnit)unit) ? SCPI_RES_OK :
           command_error(context, SCPI_ERROR_EXECUTION_ERROR);
}

static scpi_result_t read_power_unit(scpi_t *context)
{
    if (!primary_channel(context) || !no_more_parameters(context)) {
        return SCPI_RES_ERR;
    }
    MeterUnit unit;
    if (!meter_task_get_unit(&unit)) {
        return command_error(context, SCPI_ERROR_EXECUTION_ERROR);
    }
    SCPI_ResultMnemonic(context, unit == METER_UNIT_DBM ? "DBM" : "W");
    return SCPI_RES_OK;
}

static bool fetch_parameters(scpi_t *context, scpi_number_t *expected)
{
    if (!SCPI_ParamNumber(context, measurement_defaults, expected, FALSE)) {
        expected->special = TRUE;
        return no_more_parameters(context);
    }

    scpi_number_t resolution;
    if (!SCPI_ParamNumber(context, measurement_defaults, &resolution, FALSE)) {
        return no_more_parameters(context);
    }
    if (!resolution.special &&
        (resolution.unit != SCPI_UNIT_NONE ||
         (resolution.content.value != FETCH_DISPLAY_RESOLUTION && resolution.content.value != 0.01))) {
        SCPI_ErrorPush(context, SCPI_ERROR_SETTINGS_CONFLICT);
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

static scpi_result_t fetch_power(scpi_t *context)
{
    scpi_number_t expected;
    if (!primary_channel(context) || !fetch_parameters(context, &expected)) {
        return SCPI_RES_ERR;
    }

    MeterPowerSample sample;
    const uint32_t started = HAL_GetTick();
    do {
        if (scpi_request_cancelled()) {
            return SCPI_RES_OK;
        }
        if (!meter_task_fetch_power(&sample)) {
            return command_error(context, SCPI_ERROR_EXECUTION_ERROR);
        }
        if (!sample.awaiting_sample) {
            break;
        }
        osDelay(DETECTOR_POLL_TICKS);
    } while (HAL_GetTick() - started < DETECTOR_TIMEOUT_MS);

    if (!expected.special) {
        if (expected.unit != SCPI_UNIT_NONE && expected.unit != SCPI_UNIT_DBM &&
            expected.unit != SCPI_UNIT_WATT) {
            return command_error(context, SCPI_ERROR_INVALID_SUFFIX);
        }
        /* Without CONFigure, the N1911A default expected level is +20 dBm (0.1 W). */
        const bool watts = expected.unit == SCPI_UNIT_WATT ||
                           (expected.unit == SCPI_UNIT_NONE && sample.unit == METER_UNIT_WATTS);
        const double configured = watts ? 0.1 : 20.0;
        if (fabs(expected.content.value - configured) > 4.0 * DBL_EPSILON * configured) {
            return command_error(context, SCPI_ERROR_SETTINGS_CONFLICT);
        }
    }
    if (sample.reading.status != RF_POWER_VALID) {
        return command_error(context, SCPI_ERROR_DATA_CORRUPT);
    }

    const double dbm = (double)sample.reading.dbm + sample.offset_db;
    const double value = sample.unit == METER_UNIT_WATTS ? pow(10.0, (dbm - 30.0) / 10.0) : dbm;
    if (!isfinite(value)) {
        return command_error(context, SCPI_ERROR_DATA_CORRUPT);
    }
    char text[32];
    const int length = snprintf(text, sizeof(text), "%+.9E", value);
    SCPI_ResultCharacters(context, text, (size_t)length);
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
    { "*CLS", SCPI_CoreCls },
    { "*ESE", set_event_enable },
    { "*ESE?", SCPI_CoreEseQ },
    { "*ESR?", SCPI_CoreEsrQ },
    { "*OPC", SCPI_CoreOpc },
    { "*OPC?", SCPI_CoreOpcQ },
    { "*SRE", set_service_enable },
    { "*SRE?", SCPI_CoreSreQ },
    { "*STB?", read_status_byte },
    { "*WAI", SCPI_CoreWai },
    { "SYSTem:ERRor?", read_error },
    { "[:SENSe#]:FREQuency[:CW]", set_frequency },
    { "[:SENSe#]:FREQuency[:CW]?", read_frequency },
    { "[:SENSe#]:FREQuency:FIXed", set_frequency },
    { "[:SENSe#]:FREQuency:FIXed?", read_frequency },
    { "[:SENSe#]:TEMPerature?", read_temperature },
    { "SERVice:SENSor#:RADC?", read_raw_detector },
    { "FETCh#[:SCALar][:POWer:AC]?", fetch_power },
    { "UNIT#:POWer", set_power_unit },
    { "UNIT#:POWer?", read_power_unit },
    { "CALCulate:CORRection:TABLe:BEGin", begin_calibration },
    { "CALCulate:CORRection:TABLe:DATA", write_calibration },
    { "CALCulate:CORRection:TABLe:COMMit", commit_calibration },
    { "CALCulate:CORRection:TABLe:STATus?", read_calibration_status },
    SCPI_CMD_LIST_END
};
