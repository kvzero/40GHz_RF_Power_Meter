#include "eeprom.h"
#include "cmsis_os2.h"
#include "i2c.h"

/* U10 has A0, A1, A2 and WP tied low. HAL expects the shifted address. */
enum { DEVICE_ADDRESS = 0x50 << 1, IO_TIMEOUT_MS = 10, WRITE_WAIT_TICKS = 6 };

bool eeprom_read(uint8_t address, uint8_t *data, size_t size)
{
    return HAL_I2C_Mem_Read(&hi2c1, DEVICE_ADDRESS, address, I2C_MEMADD_SIZE_8BIT,
                            data, (uint16_t)size, IO_TIMEOUT_MS) == HAL_OK;
}

bool eeprom_write_page(uint8_t address, const uint8_t data[EEPROM_PAGE_BYTES])
{
    if (HAL_I2C_Mem_Write(&hi2c1, DEVICE_ADDRESS, address, I2C_MEMADD_SIZE_8BIT,
                          (uint8_t *)data, EEPROM_PAGE_BYTES, IO_TIMEOUT_MS) != HAL_OK) {
        return false;
    }
    osDelay(WRITE_WAIT_TICKS);
    return HAL_I2C_IsDeviceReady(&hi2c1, DEVICE_ADDRESS, 1, IO_TIMEOUT_MS) == HAL_OK;
}
