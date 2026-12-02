#include "meter_task.h"
#include "acquisition.h"
#include "adc_units.h"
#include "battery.h"
#include "board.h"
#include "cmsis_os2.h"
#include "lvgl.h"
#include "lvgl_port.h"
#include "main.h"
#include "meter.h"
#include "meter_ui.h"
#include "rf_calibration.h"
#include "st7789.h"

enum {
    METER_TASK_STACK_BYTES = 4096,
    KEY_SCAN_MS = 5,
    SAMPLE_PERIOD_MS = 166,
    DEFAULT_BACKLIGHT_PERCENT = 80,
};

typedef enum {
    GET_FREQUENCY, SET_FREQUENCY, GET_UNIT, SET_UNIT, FETCH_POWER,
} MeterRequestType;

typedef struct {
    MeterRequestType type;
    union {
        uint16_t frequency;
        MeterUnit unit;
    } value;
} MeterRequest;

typedef union {
    uint16_t frequency;
    MeterUnit unit;
    MeterPowerSample power;
} MeterReply;

static osMessageQueueId_t meter_requests;
static osMessageQueueId_t meter_replies;
static volatile bool remote_panel;

static struct {
    uint32_t calibration_sequence;
    uint32_t detector_sequence;
    bool awaiting_sample;
} live_power;

void meter_task_set_remote(bool remote)
{
    remote_panel = remote;
}

bool meter_task_remote(void)
{
    return remote_panel;
}

static bool request_meter(MeterRequest request, MeterReply *reply)
{
    return osMessageQueuePut(meter_requests, &request, 0, osWaitForever) == osOK &&
           osMessageQueueGet(meter_replies, reply, NULL, osWaitForever) == osOK;
}

bool meter_task_get_frequency(uint16_t *frequency_10mhz)
{
    MeterReply reply;
    if (!request_meter((MeterRequest){ .type = GET_FREQUENCY }, &reply)) {
        return false;
    }
    *frequency_10mhz = reply.frequency;
    return true;
}

bool meter_task_set_frequency(uint16_t frequency_10mhz)
{
    MeterReply reply;
    return request_meter((MeterRequest){ .type = SET_FREQUENCY, .value.frequency = frequency_10mhz },
                         &reply) && reply.frequency == frequency_10mhz;
}

bool meter_task_get_unit(MeterUnit *unit)
{
    MeterReply reply;
    if (!request_meter((MeterRequest){ .type = GET_UNIT }, &reply)) {
        return false;
    }
    *unit = reply.unit;
    return true;
}

bool meter_task_set_unit(MeterUnit unit)
{
    MeterReply reply;
    return request_meter((MeterRequest){ .type = SET_UNIT, .value.unit = unit }, &reply) &&
           reply.unit == unit;
}

bool meter_task_fetch_power(MeterPowerSample *sample)
{
    MeterReply reply;
    if (!request_meter((MeterRequest){ .type = FETCH_POWER }, &reply)) {
        return false;
    }
    *sample = reply.power;
    return true;
}

static void invalidate_live_power(void)
{
    /* A completed ADC sample predating a setting change belongs to the previous measurement. */
    live_power.detector_sequence = acquisition_detector().sequence;
    live_power.awaiting_sample = true;
}

static void update_calibration_generation(void)
{
    const uint32_t sequence = rf_calibration_sequence();
    if (sequence != live_power.calibration_sequence) {
        live_power.calibration_sequence = sequence;
        invalidate_live_power();
    }
}

static RfPowerReading detector_power(AcquisitionDetector sample, uint16_t frequency)
{
    const uint32_t frequency_khz = (uint32_t)frequency * METER_FREQ_STEP_KHZ;
    return sample.valid ?
        rf_calibration_read(frequency_khz, adc_detector_microvolts(sample.code)) :
        (RfPowerReading){ .status = RF_POWER_UNAVAILABLE };
}

static MeterPowerSample fetch_power(void)
{
    update_calibration_generation();
    const AcquisitionDetector sample = acquisition_detector();
    const MeterStatus *status = meter_status();
    if (sample.valid && sample.sequence != live_power.detector_sequence) {
        live_power.awaiting_sample = false;
    }
    return (MeterPowerSample){
        .reading = live_power.awaiting_sample ? (RfPowerReading){ .status = RF_POWER_UNAVAILABLE } :
                                               detector_power(sample, status->frequency_10mhz),
        .unit = status->unit,
        .offset_db = status->offset_db,
        .awaiting_sample = live_power.awaiting_sample,
    };
}

static void handle_meter_request(void)
{
    MeterRequest request;
    if (osMessageQueueGet(meter_requests, &request, NULL, 0) != osOK) {
        return;
    }

    MeterReply reply = {0};
    const MeterStatus *status = meter_status();
    switch (request.type) {
    case SET_FREQUENCY:
        if (request.value.frequency != status->frequency_10mhz &&
            meter_set_frequency(request.value.frequency)) {
            invalidate_live_power();
        }
        reply.frequency = status->frequency_10mhz;
        break;
    case GET_FREQUENCY:
        reply.frequency = status->frequency_10mhz;
        break;
    case SET_UNIT:
        meter_set_unit(request.value.unit);
        reply.unit = status->unit;
        break;
    case GET_UNIT:
        reply.unit = status->unit;
        break;
    case FETCH_POWER:
        reply.power = fetch_power();
        break;
    }
    osMessageQueuePut(meter_replies, &reply, 0, 0);
}

static void run_meter(void *argument)
{
    (void)argument;
    board_keys_init(HAL_GetTick());
    st7789_init();
    meter_init();
    live_power.calibration_sequence = rf_calibration_sequence();
    lvgl_port_init();
    meter_ui_init();
    meter_ui_render(acquisition_temperature(), battery_poll(HAL_GetTick()));
    lv_refr_now(NULL);
    st7789_set_backlight(DEFAULT_BACKLIGHT_PERCENT);

    uint32_t last_sample_ms = HAL_GetTick();

    for (;;) {
        const uint32_t now_ms = HAL_GetTick();
        const uint16_t pressed = board_keys_pressed(now_ms);
        const BatteryStatus battery = battery_poll(now_ms);
        const uint16_t previous_frequency = meter_status()->frequency_10mhz;
        const MeterUnit previous_unit = meter_status()->unit;
        for (BoardKey key = BOARD_KEY_UP; key < BOARD_KEY_COUNT; ++key) {
            if ((pressed & (1U << key)) == 0) {
                continue;
            }

            switch (meter_ui_handle_key(key)) {
            case METER_UI_NONE:
                break;
            case METER_UI_SHUTDOWN:
                st7789_set_backlight(0);
                board_power_off();
                osThreadExit();
                break;
            }
        }

        if (meter_status()->frequency_10mhz != previous_frequency) {
            invalidate_live_power();
        }
        handle_meter_request();
        const bool frequency_changed = meter_status()->frequency_10mhz != previous_frequency;
        const bool sample_due = now_ms - last_sample_ms >= SAMPLE_PERIOD_MS;
        if (sample_due || frequency_changed) {
            last_sample_ms = now_ms;
            update_calibration_generation();
            meter_accept_sample(detector_power(acquisition_detector(), meter_status()->frequency_10mhz));
        }
        if (pressed != 0 || sample_due || frequency_changed || meter_status()->unit != previous_unit) {
            meter_ui_render(acquisition_temperature(), battery);
        }
        lv_timer_handler();
        osDelay(KEY_SCAN_MS);
    }
}

void meter_task_create(void)
{
    rf_calibration_init();
    static const osThreadAttr_t attributes = {
        .name = "meter",
        .stack_size = METER_TASK_STACK_BYTES,
        .priority = osPriorityNormal,
    };
    meter_requests = osMessageQueueNew(1, sizeof(MeterRequest), NULL);
    meter_replies = osMessageQueueNew(1, sizeof(MeterReply), NULL);
    if (meter_requests == NULL || meter_replies == NULL) {
        Error_Handler();
    }
    if (osThreadNew(run_meter, NULL, &attributes) == NULL) {
        Error_Handler();
    }
}
