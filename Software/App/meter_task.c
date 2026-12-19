#include "meter_task.h"
#include "battery.h"
#include "board.h"
#include "cmsis_os2.h"
#include "lvgl.h"
#include "lvgl_port.h"
#include "main.h"
#include "meter.h"
#include "rf_calibration.h"
#include "settings_store.h"
#include "st7789.h"

enum {
    METER_TASK_STACK_BYTES = 4096,
    KEY_SCAN_MS = 5,
    DEFAULT_BACKLIGHT_PERCENT = 80,
};

typedef enum {
    GET_SETTINGS, CHANGE_SETTINGS, FETCH_POWER,
} MeterRequestType;

typedef struct {
    MeterRequestType type;
    MeterChange change;
} MeterRequest;

typedef union {
    MeterSettings settings;
    MeterChangeResult change_result;
    MeterPowerSample power;
} MeterReply;

static osMessageQueueId_t meter_requests;
static osMessageQueueId_t meter_replies;
static volatile bool remote_panel;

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

bool meter_task_get_settings(MeterSettings *settings)
{
    MeterReply reply;
    if (!request_meter((MeterRequest){ .type = GET_SETTINGS }, &reply)) {
        return false;
    }
    *settings = reply.settings;
    return true;
}

MeterChangeResult meter_task_change(MeterChange change)
{
    MeterReply reply;
    return request_meter((MeterRequest){ .type = CHANGE_SETTINGS, .change = change }, &reply) ?
           reply.change_result : METER_CHANGE_IO_ERROR;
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

static void handle_meter_request(void)
{
    MeterRequest request;
    if (osMessageQueueGet(meter_requests, &request, NULL, 0) != osOK) {
        return;
    }

    MeterReply reply = {0};
    switch (request.type) {
    case GET_SETTINGS:
        reply.settings = meter_status()->settings;
        break;
    case CHANGE_SETTINGS:
        reply.change_result = meter_runtime_change(request.change);
        break;
    case FETCH_POWER:
        reply.power = meter_runtime_fetch_power();
        break;
    }
    osMessageQueuePut(meter_replies, &reply, 0, 0);
}

static void run_meter(void *argument)
{
    (void)argument;
    board_keys_init(HAL_GetTick());
    st7789_init();
    lvgl_port_init();
    const uint32_t started_ms = HAL_GetTick();
    meter_runtime_init(started_ms, battery_poll(started_ms));
    lv_refr_now(NULL);
    st7789_set_backlight(DEFAULT_BACKLIGHT_PERCENT);

    for (;;) {
        const uint32_t now_ms = HAL_GetTick();
        const BoardKeyEvents keys = board_keys_poll(now_ms);
        const BatteryStatus battery = battery_poll(now_ms);
        if (meter_runtime_handle_keys(keys) == METER_UI_SHUTDOWN) {
            settings_store_flush();
            st7789_set_backlight(0);
            board_power_off();
            osThreadExit();
        }
        handle_meter_request();
        meter_runtime_update(now_ms, keys.pressed != 0 || keys.enter_long, battery);
        lv_timer_handler();
        settings_store_poll(now_ms);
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
