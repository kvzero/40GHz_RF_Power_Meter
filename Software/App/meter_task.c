#include "meter_task.h"
#include "acquisition.h"
#include "battery.h"
#include "board.h"
#include "cmsis_os2.h"
#include "lvgl.h"
#include "lvgl_port.h"
#include "main.h"
#include "meter.h"
#include "meter_demo.h"
#include "meter_ui.h"
#include "st7789.h"

enum {
    METER_TASK_STACK_BYTES = 4096,
    KEY_SCAN_MS = 5,
    SAMPLE_PERIOD_MS = 166,
    ZERO_CAL_MS = 420,
    DEFAULT_BACKLIGHT_PERCENT = 80,
};

typedef struct {
    bool set;
    uint16_t value;
} FrequencyRequest;

static osMessageQueueId_t frequency_requests;
static osMessageQueueId_t frequency_replies;
static volatile bool remote_panel;

void meter_task_set_remote(bool remote)
{
    remote_panel = remote;
}

bool meter_task_remote(void)
{
    return remote_panel;
}

static bool request_frequency(FrequencyRequest request, uint16_t *actual)
{
    return osMessageQueuePut(frequency_requests, &request, 0, osWaitForever) == osOK &&
           osMessageQueueGet(frequency_replies, actual, NULL, osWaitForever) == osOK;
}

bool meter_task_get_frequency(uint16_t *frequency_10mhz)
{
    return request_frequency((FrequencyRequest){0}, frequency_10mhz);
}

bool meter_task_set_frequency(uint16_t frequency_10mhz)
{
    uint16_t actual;
    return request_frequency((FrequencyRequest){true, frequency_10mhz}, &actual) &&
           actual == frequency_10mhz;
}

static bool handle_frequency_request(void)
{
    FrequencyRequest request;
    if (osMessageQueueGet(frequency_requests, &request, NULL, 0) != osOK) {
        return false;
    }

    const uint16_t previous = meter_status()->frequency_10mhz;
    if (request.set) {
        meter_set_frequency(request.value);
    }
    const uint16_t actual = meter_status()->frequency_10mhz;
    osMessageQueuePut(frequency_replies, &actual, 0, 0);
    return actual != previous;
}

static void run_meter(void *argument)
{
    (void)argument;
    board_keys_init(HAL_GetTick());
    st7789_init();
    meter_demo_init();
    lvgl_port_init();
    meter_ui_init();
    meter_ui_render(acquisition_temperature(), battery_poll(HAL_GetTick()));
    lv_refr_now(NULL);
    st7789_set_backlight(DEFAULT_BACKLIGHT_PERCENT);

    uint32_t last_sample_ms = HAL_GetTick();
    uint32_t zero_started_ms = 0;
    bool zero_pending = false;

    for (;;) {
        const uint32_t now_ms = HAL_GetTick();
        const uint16_t pressed = board_keys_pressed(now_ms);
        const BatteryStatus battery = battery_poll(now_ms);
        for (BoardKey key = BOARD_KEY_UP; key < BOARD_KEY_COUNT; ++key) {
            if ((pressed & (1U << key)) == 0) {
                continue;
            }

            switch (meter_ui_handle_key(key)) {
            case METER_UI_NONE:
                break;
            case METER_UI_DEMO_UP:
                meter_demo_step_input(1);
                break;
            case METER_UI_DEMO_DOWN:
                meter_demo_step_input(-1);
                break;
            case METER_UI_ZERO_CAL:
                zero_started_ms = now_ms;
                zero_pending = true;
                meter_ui_show_message("ZEROING DETECTOR...", ZERO_CAL_MS);
                break;
            case METER_UI_SHUTDOWN:
                st7789_set_backlight(0);
                board_power_off();
                osThreadExit();
                break;
            }
        }

        const bool sample_due = now_ms - last_sample_ms >= SAMPLE_PERIOD_MS;
        if (sample_due) {
            last_sample_ms = now_ms;
            meter_demo_sample();
        }
        const bool zero_completed = zero_pending && now_ms - zero_started_ms >= ZERO_CAL_MS;
        if (zero_completed) {
            zero_pending = false;
            meter_demo_zero();
            meter_ui_show_message("ZERO CAL COMPLETE", 1100);
        }
        const bool frequency_changed = handle_frequency_request();
        if (pressed != 0 || sample_due || zero_completed || frequency_changed) {
            meter_ui_render(acquisition_temperature(), battery);
        }
        lv_timer_handler();
        osDelay(KEY_SCAN_MS);
    }
}

void meter_task_create(void)
{
    static const osThreadAttr_t attributes = {
        .name = "meter",
        .stack_size = METER_TASK_STACK_BYTES,
        .priority = osPriorityNormal,
    };
    frequency_requests = osMessageQueueNew(1, sizeof(FrequencyRequest), NULL);
    frequency_replies = osMessageQueueNew(1, sizeof(uint16_t), NULL);
    if (frequency_requests == NULL || frequency_replies == NULL) {
        Error_Handler();
    }
    if (osThreadNew(run_meter, NULL, &attributes) == NULL) {
        Error_Handler();
    }
}
