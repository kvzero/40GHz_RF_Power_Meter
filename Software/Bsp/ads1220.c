#include "ads1220.h"
#include "cmsis_os2.h"
#include "main.h"
#include "spi.h"
#include <string.h>

enum {
    COMMAND_RESET = 0x06,
    COMMAND_START = 0x08,
    COMMAND_RDATA = 0x10,
    COMMAND_RREG = 0x20,
    COMMAND_WREG = 0x40,

    REG_INPUT = 0,
    REG_MODE = 1,
    REG_REFERENCE = 2,
    REG_IDAC_ROUTE = 3,
    REGISTER_COUNT = 4,

    INPUT_DETECTOR = (8U << 4) | 1U,
    INPUT_RTD = (3U << 4) | (ADS1220_RTD_GAIN_CODE << 1),
    NORMAL_20_SPS_SINGLE = 0,
    NORMAL_20_SPS_CONTINUOUS = 1U << 2,
    REFERENCE_INTERNAL = 0,
    REFERENCE_EXTERNAL_0 = 1U << 6,
    REJECT_50_AND_60_HZ = 1U << 4,
    IDAC_OFF = 0,
    IDAC_250_UA = 4,
    IDAC1_TO_AIN3 = 4U << 5,
    SPI_TIMEOUT_MS = 10,
    RESET_AND_IDAC_DELAY_TICKS = 2,
};

static const uint8_t detector_config[REGISTER_COUNT] = {
    [REG_INPUT] = INPUT_DETECTOR,
    [REG_MODE] = NORMAL_20_SPS_CONTINUOUS,
    [REG_REFERENCE] = REFERENCE_INTERNAL | REJECT_50_AND_60_HZ | IDAC_OFF,
    [REG_IDAC_ROUTE] = IDAC_OFF,
};

static const uint8_t rtd_config[REGISTER_COUNT] = {
    [REG_INPUT] = INPUT_RTD,
    [REG_MODE] = NORMAL_20_SPS_SINGLE,
    [REG_REFERENCE] = REFERENCE_EXTERNAL_0 | REJECT_50_AND_60_HZ | IDAC_250_UA,
    [REG_IDAC_ROUTE] = IDAC1_TO_AIN3,
};

static bool transfer(const uint8_t *tx, uint8_t *rx, uint16_t length)
{
    HAL_GPIO_WritePin(ADC_CS_GPIO_Port, ADC_CS_Pin, GPIO_PIN_RESET);
    const HAL_StatusTypeDef result = HAL_SPI_TransmitReceive(&hspi1, tx, rx, length, SPI_TIMEOUT_MS);
    HAL_GPIO_WritePin(ADC_CS_GPIO_Port, ADC_CS_Pin, GPIO_PIN_SET);
    return result == HAL_OK;
}

static bool send_command(uint8_t command)
{
    uint8_t ignored;
    return transfer(&command, &ignored, 1);
}

static bool write_config(const uint8_t registers[REGISTER_COUNT])
{
    uint8_t tx[1 + REGISTER_COUNT] = { COMMAND_WREG | (REGISTER_COUNT - 1U) };
    uint8_t ignored[sizeof(tx)];
    memcpy(&tx[1], registers, REGISTER_COUNT);
    return transfer(tx, ignored, sizeof(tx));
}

static bool check_config(const uint8_t expected[REGISTER_COUNT])
{
    const uint8_t tx[1 + REGISTER_COUNT] = { COMMAND_RREG | (REGISTER_COUNT - 1U) };
    uint8_t rx[sizeof(tx)];
    return transfer(tx, rx, sizeof(tx)) && memcmp(&rx[1], expected, REGISTER_COUNT) == 0;
}

bool ads1220_reset(void)
{
    if (!send_command(COMMAND_RESET)) {
        return false;
    }
    osDelay(RESET_AND_IDAC_DELAY_TICKS);
    return true;
}

bool ads1220_configure_detector(void)
{
    return write_config(detector_config) && check_config(detector_config);
}

bool ads1220_configure_rtd(void)
{
    uint8_t unrouted[REGISTER_COUNT];
    memcpy(unrouted, rtd_config, sizeof(unrouted));
    unrouted[REG_IDAC_ROUTE] = IDAC_OFF;
    if (!write_config(unrouted)) {
        return false;
    }

    /* Let the current source start up before connecting it to the RTD. */
    osDelay(RESET_AND_IDAC_DELAY_TICKS);
    const uint8_t tx[] = { COMMAND_WREG | (REG_IDAC_ROUTE << 2), IDAC1_TO_AIN3 };
    uint8_t ignored[sizeof(tx)];
    return transfer(tx, ignored, sizeof(tx)) && check_config(rtd_config);
}

bool ads1220_start(void)
{
    return send_command(COMMAND_START);
}

bool ads1220_read_code(int32_t *code)
{
    const uint8_t tx[] = { COMMAND_RDATA, 0, 0, 0 };
    uint8_t rx[sizeof(tx)];
    if (!transfer(tx, rx, sizeof(tx))) {
        return false;
    }

    const int32_t raw = ((int32_t)rx[1] << 16) | ((int32_t)rx[2] << 8) | rx[3];
    *code = raw >= ADS1220_CODE_SCALE ? raw - 2L * ADS1220_CODE_SCALE : raw;
    return true;
}
