#include "st7789.h"
#include "main.h"
#include "cmsis_os2.h"
#include "spi.h"
#include "tim.h"

enum {
    ST7789_SLEEP_OUT = 0x11,
    ST7789_NORMAL_ON = 0x13,
    ST7789_INVERSION_ON = 0x21,
    ST7789_DISPLAY_ON = 0x29,
    ST7789_COLUMN_ADDRESS = 0x2A,
    ST7789_ROW_ADDRESS = 0x2B,
    ST7789_WRITE_MEMORY = 0x2C,
    ST7789_MEMORY_ACCESS = 0x36,
    ST7789_PIXEL_FORMAT = 0x3A,
    ST7789_LANDSCAPE = 0x60, /* MADCTL: MX | MV, flipped for the mounted panel. */
    ST7789_RGB565 = 0x05,
    PIXEL_TX_DONE = 1U,
    PIXEL_TX_ERROR = 2U,
    SPI_TIMEOUT_MS = 50,
};

typedef struct {
    uint8_t command;
    uint8_t length;
    uint8_t data[14];
} PanelSetting;

/* ZJY28010 panel timing and gamma, from the module's non-touch example. */
static const PanelSetting panel_settings[] = {
    { ST7789_MEMORY_ACCESS, 1, { ST7789_LANDSCAPE } },
    { ST7789_PIXEL_FORMAT, 1, { ST7789_RGB565 } },
    { 0xB2, 5, { 0x0C, 0x0C, 0x00, 0x33, 0x33 } },
    { 0xB7, 1, { 0x71 } },
    { 0xBB, 1, { 0x3B } },
    { 0xC0, 1, { 0x2C } },
    { 0xC2, 1, { 0x01 } },
    { 0xC3, 1, { 0x13 } },
    { 0xC4, 1, { 0x20 } },
    { 0xC6, 1, { 0x0F } },
    { 0xD0, 2, { 0xA4, 0xA1 } },
    { 0xD6, 1, { 0xA1 } },
    { 0xE0, 14, { 0xD0, 0x08, 0x0A, 0x0D, 0x0B, 0x07, 0x21,
                    0x33, 0x39, 0x39, 0x16, 0x16, 0x1F, 0x3C } },
    { 0xE1, 14, { 0xD0, 0x00, 0x03, 0x01, 0x00, 0x10, 0x21,
                    0x32, 0x38, 0x16, 0x14, 0x14, 0x20, 0x3D } },
};

static osThreadId_t display_task;

static void write_bytes(const uint8_t *data, uint16_t length)
{
    if (HAL_SPI_Transmit(&hspi2, data, length, SPI_TIMEOUT_MS) != HAL_OK) {
        Error_Handler();
    }
}

/* Chip select is managed by the caller so RAMWR and pixels share one transaction. */
static void write_command(uint8_t command, const uint8_t *parameters, uint16_t length)
{
    HAL_GPIO_WritePin(DISP_DC_GPIO_Port, DISP_DC_Pin, GPIO_PIN_RESET);
    write_bytes(&command, 1);
    HAL_GPIO_WritePin(DISP_DC_GPIO_Port, DISP_DC_Pin, GPIO_PIN_SET);
    if (length != 0) {
        write_bytes(parameters, length);
    }
}

static void select_panel(GPIO_PinState level)
{
    HAL_GPIO_WritePin(DISP_CS_GPIO_Port, DISP_CS_Pin, level);
}

void st7789_init(void)
{
    display_task = osThreadGetId();
    if (HAL_TIM_PWM_Start(&htim4, TIM_CHANNEL_1) != HAL_OK) {
        Error_Handler();
    }

    HAL_GPIO_WritePin(DISP_RST_GPIO_Port, DISP_RST_Pin, GPIO_PIN_RESET);
    osDelay(20);
    HAL_GPIO_WritePin(DISP_RST_GPIO_Port, DISP_RST_Pin, GPIO_PIN_SET);
    osDelay(120);

    select_panel(GPIO_PIN_RESET);
    write_command(ST7789_SLEEP_OUT, NULL, 0);
    select_panel(GPIO_PIN_SET);
    osDelay(120);

    select_panel(GPIO_PIN_RESET);
    for (unsigned i = 0; i < sizeof(panel_settings) / sizeof(panel_settings[0]); ++i) {
        const PanelSetting *setting = &panel_settings[i];
        write_command(setting->command, setting->data, setting->length);
    }
    write_command(ST7789_INVERSION_ON, NULL, 0);
    write_command(ST7789_NORMAL_ON, NULL, 0);
    write_command(ST7789_DISPLAY_ON, NULL, 0);
    select_panel(GPIO_PIN_SET);
}

void st7789_set_backlight(uint8_t percent)
{
    uint32_t period = __HAL_TIM_GET_AUTORELOAD(&htim4) + 1U;
    __HAL_TIM_SET_COMPARE(&htim4, TIM_CHANNEL_1, period * percent / 100U);
}

void st7789_write_rect(uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2,
                       const void *pixels)
{
    const uint8_t columns[] = { x1 >> 8, x1 & 0xFF, x2 >> 8, x2 & 0xFF };
    const uint8_t rows[] = { y1 >> 8, y1 & 0xFF, y2 >> 8, y2 & 0xFF };
    uint16_t bytes = (uint16_t)((x2 - x1 + 1U) * (y2 - y1 + 1U) * 2U);

    select_panel(GPIO_PIN_RESET);
    write_command(ST7789_COLUMN_ADDRESS, columns, sizeof(columns));
    write_command(ST7789_ROW_ADDRESS, rows, sizeof(rows));
    write_command(ST7789_WRITE_MEMORY, NULL, 0);

    if (HAL_SPI_Transmit_DMA(&hspi2, pixels, bytes) != HAL_OK) {
        select_panel(GPIO_PIN_SET);
        Error_Handler();
    }
    const uint32_t flags = osThreadFlagsWait(PIXEL_TX_DONE | PIXEL_TX_ERROR,
                                             osFlagsWaitAny, SPI_TIMEOUT_MS);
    select_panel(GPIO_PIN_SET);
    if (flags != PIXEL_TX_DONE) {
        Error_Handler();
    }
}

void HAL_SPI_TxCpltCallback(SPI_HandleTypeDef *spi)
{
    if (spi == &hspi2) {
        osThreadFlagsSet(display_task, PIXEL_TX_DONE);
    }
}

void HAL_SPI_ErrorCallback(SPI_HandleTypeDef *spi)
{
    if (spi == &hspi2) {
        osThreadFlagsSet(display_task, PIXEL_TX_ERROR);
    }
}
