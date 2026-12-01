#include "scpi_commands.h"
#include "acquisition.h"
#include "adc_units.h"
#include "cmsis_os2.h"
#include "main.h"
#include "meter.h"
#include "meter_task.h"
#include "scpi_engine.h"
#include <float.h>
#include <math.h>

enum {
    FREQUENCY_STEP_HZ = 10000000,
    DETECTOR_TIMEOUT_MS = 1000,
    DETECTOR_POLL_TICKS = 5,
};

const scpi_unit_def_t scpi_meter_units[] = {
    {"HZ",  SCPI_UNIT_HERTZ, 1.0},
    {"KHZ", SCPI_UNIT_HERTZ, 1.0e3},
    {"MHZ", SCPI_UNIT_HERTZ, 1.0e6},
    {"GHZ", SCPI_UNIT_HERTZ, 1.0e9},
    SCPI_UNITS_LIST_END,
};

static const scpi_choice_def_t frequency_limits[] = {
    {"MINimum", METER_FREQ_MIN_10MHZ},
    {"MAXimum", METER_FREQ_MAX_10MHZ},
    SCPI_CHOICE_LIST_END,
};

static const scpi_choice_def_t frequency_special_values[] = {
    {"MINimum", METER_FREQ_MIN_10MHZ},
    {"MAXimum", METER_FREQ_MAX_10MHZ},
    {"DEFault", METER_FREQ_DEFAULT_10MHZ},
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

    uint16_t frequency;
    if (number.special) {
        frequency = (uint16_t)number.content.tag;
    } else {
        const double hertz = number.content.value;
        const double steps = hertz / FREQUENCY_STEP_HZ;
        if (!(steps >= METER_FREQ_MIN_10MHZ && steps <= METER_FREQ_MAX_10MHZ)) {
            return command_error(context, SCPI_ERROR_DATA_OUT_OF_RANGE);
        }
        frequency = (uint16_t)(steps + 0.5);
        /* Permit the binary rounding from an SI suffix, but require the panel's frequency grid. */
        if (fabs(hertz - (double)frequency * FREQUENCY_STEP_HZ) > 4.0 * DBL_EPSILON * hertz) {
            return command_error(context, SCPI_ERROR_DATA_OUT_OF_RANGE);
        }
    }
    return meter_task_set_frequency(frequency) ? SCPI_RES_OK :
           command_error(context, SCPI_ERROR_EXECUTION_ERROR);
}

static scpi_result_t read_frequency(scpi_t *context)
{
    if (!primary_channel(context)) {
        return SCPI_RES_ERR;
    }

    int32_t limit;
    uint16_t frequency;
    if (SCPI_ParamChoice(context, frequency_limits, &limit, FALSE)) {
        frequency = (uint16_t)limit;
    } else {
        if (SCPI_ParamErrorOccurred(context)) {
            return SCPI_RES_ERR;
        }
        if (!meter_task_get_frequency(&frequency)) {
            return command_error(context, SCPI_ERROR_EXECUTION_ERROR);
        }
    }
    if (!no_more_parameters(context)) {
        return SCPI_RES_ERR;
    }
    SCPI_ResultUInt64(context, (uint64_t)frequency * FREQUENCY_STEP_HZ);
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
    SCPI_CMD_LIST_END
};
