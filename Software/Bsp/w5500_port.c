#include "w5500_port.h"
#include "cmsis_os2.h"
#include "main.h"
#include "spi.h"
#include <string.h>

enum {
    W5500_VERSION = 0x04,
    RESET_PULSE_TICKS = 2,
    RESET_SETTLE_TICKS = 10,
    SPI_TIMEOUT_MS = 10,
};

static bool spi_failed;

static void select_chip(void)
{
    HAL_GPIO_WritePin(ETH_CS_GPIO_Port, ETH_CS_Pin, GPIO_PIN_RESET);
}

static void deselect_chip(void)
{
    HAL_GPIO_WritePin(ETH_CS_GPIO_Port, ETH_CS_Pin, GPIO_PIN_SET);
}

static void read_spi(uint8_t *data, uint16_t length)
{
    /* STM32 master receive clocks the bytes already in the receive buffer. */
    memset(data, 0, length);
    if (HAL_SPI_Receive(&hspi3, data, length, SPI_TIMEOUT_MS) != HAL_OK) {
        spi_failed = true;
    }
}

static void write_spi(uint8_t *data, uint16_t length)
{
    if (HAL_SPI_Transmit(&hspi3, data, length, SPI_TIMEOUT_MS) != HAL_OK) {
        spi_failed = true;
    }
}

static uint8_t read_spi_byte(void)
{
    uint8_t byte;
    read_spi(&byte, 1);
    return byte;
}

static void write_spi_byte(uint8_t byte)
{
    write_spi(&byte, 1);
}

static void make_board_mac(uint8_t mac[6])
{
    const uint32_t uid[] = { HAL_GetUIDw0(), HAL_GetUIDw1(), HAL_GetUIDw2() };
    uint64_t hash = UINT64_C(14695981039346656037);
    for (unsigned i = 0; i < sizeof(uid) / sizeof(uid[0]); ++i) {
        hash = (hash ^ uid[i]) * UINT64_C(1099511628211);
    }

    mac[0] = 0x02;  /* Locally administered unicast. */
    for (unsigned i = 1; i < 6; ++i) {
        mac[i] = (uint8_t)hash;
        hash >>= 8;
    }
}

bool w5500_port_start(const wiz_NetInfo *network)
{
    deselect_chip();
    HAL_GPIO_WritePin(ETH_RSTN_GPIO_Port, ETH_RSTN_Pin, GPIO_PIN_RESET);
    osDelay(RESET_PULSE_TICKS);
    HAL_GPIO_WritePin(ETH_RSTN_GPIO_Port, ETH_RSTN_Pin, GPIO_PIN_SET);
    osDelay(RESET_SETTLE_TICKS);

    spi_failed = false;
    reg_wizchip_cs_cbfunc(select_chip, deselect_chip);
    reg_wizchip_spi_cbfunc(read_spi_byte, write_spi_byte);
    reg_wizchip_spiburst_cbfunc(read_spi, write_spi);
    const uint8_t version = getVERSIONR();
    if (spi_failed || version != W5500_VERSION) {
        return false;
    }

    /* Hardware reset provides the default 2 KiB TX and RX buffers per socket. */
    wiz_NetInfo settings = *network;
    make_board_mac(settings.mac);
    wizchip_setnetinfo(&settings);

    wiz_NetInfo readback;
    wizchip_getnetinfo(&readback);
    return !spi_failed &&
           memcmp(readback.mac, settings.mac, sizeof(settings.mac)) == 0 &&
           memcmp(readback.ip, settings.ip, sizeof(settings.ip)) == 0 &&
           memcmp(readback.sn, settings.sn, sizeof(settings.sn)) == 0 &&
           memcmp(readback.gw, settings.gw, sizeof(settings.gw)) == 0;
}
