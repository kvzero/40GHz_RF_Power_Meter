#include "battery.h"
#include "adc.h"
#include "cmsis_os2.h"
#include "main.h"

enum {
    VOLTAGE_PERIOD_MS = 1000,
    CHARGE_ASSERT_MS = 500,
    DIVIDER_SETTLE_TICKS = 2,
    ADC_TIMEOUT_MS = 2,
    ADC_SAMPLES = 4,
    ADC_FULL_SCALE = 4095,
    ADC_REFERENCE_MV = 3300,
    BATTERY_DIVIDER_RATIO = 2,
    BATTERY_MIN_VALID_MV = 2000,
    BATTERY_MAX_VALID_MV = 4500,
};

static BatteryStatus status;
static uint32_t last_voltage_ms;
static uint32_t charge_asserted_ms;
static bool voltage_sampled;
static bool charge_asserted;

static void sample_voltage(void)
{
    HAL_GPIO_WritePin(VBAT_SENSE_EN_GPIO_Port, VBAT_SENSE_EN_Pin, GPIO_PIN_SET);
    osDelay(DIVIDER_SETTLE_TICKS);

    uint32_t sum = 0;
    unsigned samples = 0;
    for (; samples < ADC_SAMPLES; ++samples) {
        if (HAL_ADC_Start(&hadc1) != HAL_OK ||
            HAL_ADC_PollForConversion(&hadc1, ADC_TIMEOUT_MS) != HAL_OK) {
            break;
        }
        sum += HAL_ADC_GetValue(&hadc1);
    }
    HAL_ADC_Stop(&hadc1);
    HAL_GPIO_WritePin(VBAT_SENSE_EN_GPIO_Port, VBAT_SENSE_EN_Pin, GPIO_PIN_RESET);

    if (samples != ADC_SAMPLES) {
        status.voltage_valid = false;
        return;
    }

    const uint32_t scale = ADC_SAMPLES * ADC_FULL_SCALE;
    status.millivolts = (uint16_t)((sum * ADC_REFERENCE_MV * BATTERY_DIVIDER_RATIO + scale / 2U)
                                  / scale);
    status.voltage_valid = status.millivolts >= BATTERY_MIN_VALID_MV &&
                           status.millivolts <= BATTERY_MAX_VALID_MV;
}

BatteryStatus battery_poll(uint32_t now_ms)
{
    if (!voltage_sampled || now_ms - last_voltage_ms >= VOLTAGE_PERIOD_MS) {
        last_voltage_ms = now_ms;
        voltage_sampled = true;
        sample_voltage();
    }

    status.external_power = HAL_GPIO_ReadPin(BQ24072_PGOOD_GPIO_Port,
                                             BQ24072_PGOOD_Pin) == GPIO_PIN_RESET;
    const bool asserted = status.external_power &&
        HAL_GPIO_ReadPin(BQ24072_CHG_GPIO_Port, BQ24072_CHG_Pin) == GPIO_PIN_RESET;
    if (asserted != charge_asserted) {
        charge_asserted = asserted;
        charge_asserted_ms = now_ms;
    }

    /* A safety-timer fault flashes CHG at about 2 Hz. */
    status.charging = charge_asserted && now_ms - charge_asserted_ms >= CHARGE_ASSERT_MS;
    return status;
}
