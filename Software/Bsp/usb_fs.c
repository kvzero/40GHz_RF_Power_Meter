#include "usb_fs.h"
#include "main.h"
#include "tusb.h"

void usb_fs_init(void)
{
    __HAL_RCC_GPIOA_CLK_ENABLE();
    GPIO_InitTypeDef pins = {
        .Pin = GPIO_PIN_11 | GPIO_PIN_12,
        .Mode = GPIO_MODE_AF_PP,
        .Pull = GPIO_NOPULL,
        .Speed = GPIO_SPEED_FREQ_VERY_HIGH,
        .Alternate = GPIO_AF10_OTG_FS,
    };
    HAL_GPIO_Init(GPIOA, &pins);

    /* This self-powered board senses the divided USB VBUS on PA9. */
    pins.Pin = GPIO_PIN_9;
    pins.Mode = GPIO_MODE_INPUT;
    HAL_GPIO_Init(GPIOA, &pins);

    __HAL_RCC_USB_OTG_FS_CLK_ENABLE();
    HAL_NVIC_SetPriority(OTG_FS_IRQn, 6, 0);
}

void usb_fs_reset(void)
{
    /* TinyUSB masks the IRQ on deinit. Reset the controller before attaching again. */
    __HAL_RCC_USB_OTG_FS_FORCE_RESET();
    __HAL_RCC_USB_OTG_FS_RELEASE_RESET();
    HAL_NVIC_ClearPendingIRQ(OTG_FS_IRQn);
}

bool usb_fs_vbus_present(void)
{
    return HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_9) == GPIO_PIN_SET;
}

/* The TinyUSB BSP provides the vector independently of CubeMX's HAL PCD. */
void OTG_FS_IRQHandler(void)
{
    tud_int_handler(0);
}
