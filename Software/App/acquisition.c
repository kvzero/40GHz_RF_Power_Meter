#include "acquisition.h"
#include "adc_units.h"
#include "ads1220.h"
#include "cmsis_os2.h"
#include "main.h"
#include "FreeRTOS.h"
#include "task.h"

enum {
    ACQUISITION_STACK_BYTES = 2048,
    EVENT_QUEUE_DEPTH = 16,
    DRDY_FLAG = 1U,
    DRDY_TIMEOUT_TICKS = 100,
    RTD_INTERVAL_MS = 5000,
    TEMPERATURE_MAX_AGE_MS = 2 * RTD_INTERVAL_MS,
    RTD_SETTLE_TICKS = 6,
    RETRY_DELAY_TICKS = 500,
};

typedef struct {
    uint32_t edges_consumed;
    uint32_t event_sequence;
    uint32_t missed_conversions;
    uint32_t dropped_events;
} AcquisitionState;

static osThreadId_t acquisition_task;
static osMessageQueueId_t events;
static volatile uint32_t ready_edges;
static volatile uint32_t ready_timestamp_ms;

static struct {
    AcquisitionTemperature value;
    uint32_t timestamp_ms;
} latest_temperature;
static AcquisitionDetector latest_detector;

void HAL_GPIO_EXTI_Callback(uint16_t pin)
{
    if (pin == ADC_DRDY_Pin && acquisition_task != NULL) {
        ready_timestamp_ms = HAL_GetTick();
        ++ready_edges;
        osThreadFlagsSet(acquisition_task, DRDY_FLAG);
    }
}

static void publish(AcquisitionState *state, AcquisitionEventKind kind, int32_t code,
                    uint32_t timestamp_ms)
{
    AcquisitionEvent event = {
        .kind = kind,
        .timestamp_ms = timestamp_ms,
        .sequence = ++state->event_sequence,
        .code = code,
        .missed_conversions = state->missed_conversions,
        .dropped_events = state->dropped_events,
    };

    if (kind == ACQUISITION_RTD) {
        event.temperature.valid = adc_rtd_millicelsius(code, &event.temperature.millicelsius);

        taskENTER_CRITICAL();
        latest_temperature.value = event.temperature;
        latest_temperature.timestamp_ms = timestamp_ms;
        taskEXIT_CRITICAL();
    } else {
        taskENTER_CRITICAL();
        if (kind == ACQUISITION_DETECTOR) {
            latest_detector = (AcquisitionDetector){timestamp_ms, event.sequence, code, true};
        } else {
            latest_detector.valid = false;
        }
        taskEXIT_CRITICAL();
    }

    /* A stalled diagnostic consumer must never delay the next ADC read. */
    if (osMessageQueuePut(events, &event, 0, 0) != osOK) {
        ++state->dropped_events;
    }
}

static bool start_conversion(AcquisitionState *state)
{
    HAL_NVIC_DisableIRQ(ADC_DRDY_EXTI_IRQn);
    osThreadFlagsClear(DRDY_FLAG);
    const bool started = ads1220_start();

    /* WREG can start conversions before the analog inputs have settled. */
    __HAL_GPIO_EXTI_CLEAR_IT(ADC_DRDY_Pin);
    HAL_NVIC_ClearPendingIRQ(ADC_DRDY_EXTI_IRQn);
    state->edges_consumed = ready_edges;
    HAL_NVIC_EnableIRQ(ADC_DRDY_EXTI_IRQn);
    return started;
}

static bool read_and_publish(AcquisitionState *state, AcquisitionEventKind channel)
{
    for (;;) {
        const uint32_t flags = osThreadFlagsWait(DRDY_FLAG, osFlagsWaitAny, DRDY_TIMEOUT_TICKS);
        if (flags != DRDY_FLAG) {
            publish(state, ACQUISITION_READY_TIMEOUT, 0, HAL_GetTick());
            return false;
        }

        HAL_NVIC_DisableIRQ(ADC_DRDY_EXTI_IRQn);
        const uint32_t edges = ready_edges;
        const uint32_t timestamp_ms = ready_timestamp_ms;
        osThreadFlagsClear(DRDY_FLAG);
        HAL_NVIC_EnableIRQ(ADC_DRDY_EXTI_IRQn);
        state->missed_conversions += edges - state->edges_consumed - 1U;
        state->edges_consumed = edges;

        int32_t code;
        if (!ads1220_read_code(&code)) {
            publish(state, ACQUISITION_READ_ERROR, 0, timestamp_ms);
            return false;
        }
        if (ready_edges != edges) {
            /* RDATA may have returned either result when a new conversion arrived mid-read. */
            ++state->missed_conversions;
            continue;
        }
        publish(state, channel, code, timestamp_ms);
        return true;
    }
}

static bool start_detector(AcquisitionState *state)
{
    if (ads1220_configure_detector() && start_conversion(state)) {
        return true;
    }
    publish(state, ACQUISITION_CONFIG_ERROR, 0, HAL_GetTick());
    return false;
}

static bool measure_rtd(AcquisitionState *state)
{
    if (!ads1220_configure_rtd()) {
        publish(state, ACQUISITION_CONFIG_ERROR, 0, HAL_GetTick());
        return false;
    }

    /* Allow the switched RTD input and reference filters to settle. */
    osDelay(RTD_SETTLE_TICKS);
    if (!start_conversion(state)) {
        publish(state, ACQUISITION_CONFIG_ERROR, 0, HAL_GetTick());
        return false;
    }

    return read_and_publish(state, ACQUISITION_RTD) && start_detector(state);
}

static void acquire(AcquisitionState *state)
{
    if (!ads1220_reset()) {
        publish(state, ACQUISITION_CONFIG_ERROR, 0, HAL_GetTick());
        return;
    }
    /* Prime the temperature reading before delivering detector samples. */
    if (!measure_rtd(state)) {
        return;
    }

    uint32_t last_rtd_ms = HAL_GetTick();
    while (read_and_publish(state, ACQUISITION_DETECTOR)) {
        const uint32_t now_ms = HAL_GetTick();
        if (now_ms - last_rtd_ms >= RTD_INTERVAL_MS) {
            last_rtd_ms = now_ms;
            if (!measure_rtd(state)) {
                return;
            }
        }
    }
}

static void run_acquisition(void *argument)
{
    (void)argument;
    AcquisitionState state = { 0 };

    for (;;) {
        acquire(&state);
        /* Reset also turns off the excitation if the RTD transaction failed. */
        ads1220_reset();
        osDelay(RETRY_DELAY_TICKS);
    }
}

void acquisition_task_create(void)
{
    static const osThreadAttr_t attributes = {
        .name = "acquisition",
        .stack_size = ACQUISITION_STACK_BYTES,
        .priority = osPriorityAboveNormal,
    };

    events = osMessageQueueNew(EVENT_QUEUE_DEPTH, sizeof(AcquisitionEvent), NULL);
    if (events == NULL) {
        Error_Handler();
    }

    acquisition_task = osThreadNew(run_acquisition, NULL, &attributes);
    if (acquisition_task == NULL) {
        Error_Handler();
    }
}

void acquisition_next_event(AcquisitionEvent *event)
{
    osMessageQueueGet(events, event, NULL, osWaitForever);
}

AcquisitionTemperature acquisition_temperature(void)
{
    taskENTER_CRITICAL();
    AcquisitionTemperature temperature = latest_temperature.value;
    const uint32_t timestamp_ms = latest_temperature.timestamp_ms;
    taskEXIT_CRITICAL();

    if (HAL_GetTick() - timestamp_ms > TEMPERATURE_MAX_AGE_MS) {
        temperature.valid = false;
    }
    return temperature;
}

AcquisitionDetector acquisition_detector(void)
{
    taskENTER_CRITICAL();
    const AcquisitionDetector sample = latest_detector;
    taskEXIT_CRITICAL();
    return sample;
}
