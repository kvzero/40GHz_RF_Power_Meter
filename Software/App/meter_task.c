#include "meter_task.h"
#include "acquisition.h"
#include "battery.h"
#include "board.h"
#include "cmsis_os2.h"
#include "lvgl.h"
#include "lvgl_port.h"
#include "main.h"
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
        if (pressed != 0 || sample_due || zero_completed) {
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
    if (osThreadNew(run_meter, NULL, &attributes) == NULL) {
        Error_Handler();
    }
}
