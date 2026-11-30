#include "ethernet.h"
#include "auto_ip.h"
#include "cmsis_os2.h"
#include "dhcp.h"
#include "main.h"
#include "w5500_port.h"

enum {
    DHCP_SOCKET_NUMBER = 7,
    DHCP_BUFFER_BYTES = 548,
    DHCP_STARTUP_MS = 15000,
    DHCP_POLL_TICKS = 25,
    LINK_POLL_TICKS = 100,
};

static uint32_t dhcp_buffer[DHCP_BUFFER_BYTES / sizeof(uint32_t)];
static const wiz_NetInfo bench_network = {
    .ip = {192, 168, 77, 2},
    .sn = {255, 255, 255, 0},
    .dhcp = NETINFO_STATIC,
};

static bool link_up(void)
{
    return (getPHYCFGR() & PHYCFGR_LNK_ON) != 0;
}

static void apply_dhcp_address(void)
{
    wiz_NetInfo settings = { .dhcp = NETINFO_DHCP };
    getSHAR(settings.mac);
    getIPfromDHCP(settings.ip);
    getSNfromDHCP(settings.sn);
    getGWfromDHCP(settings.gw);
    getDNSfromDHCP(settings.dns);
    wizchip_setnetinfo(&settings);
}

static void clear_ipv4(void)
{
    uint8_t zero[4] = {0};
    setSIPR(zero);
    setGAR(zero);
    setSUBR(zero);
}

static void run_dhcp(void)
{
    uint32_t started = HAL_GetTick();
    uint32_t last_second = started;
    bool leased = false;
    DHCP_init(DHCP_SOCKET_NUMBER, (uint8_t *)dhcp_buffer);
    reg_dhcp_cbfunc(apply_dhcp_address, apply_dhcp_address, clear_ipv4);

    while (link_up()) {
        const uint32_t now = HAL_GetTick();
        while (now - last_second >= 1000U) {
            last_second += 1000U;
            DHCP_time_handler();
        }

        const uint8_t status = DHCP_run();
        const bool has_address = status == DHCP_IP_LEASED || status == DHCP_IP_CHANGED ||
                                 status == DHCP_IP_ASSIGN;
        if (leased && !has_address) {
            clear_ipv4();
            DHCP_stop();
            DHCP_init(DHCP_SOCKET_NUMBER, (uint8_t *)dhcp_buffer);
            started = now;
            last_second = now;
        }
        leased = has_address;
        if (!leased && now - started >= DHCP_STARTUP_MS) {
            break;
        }
        osDelay(DHCP_POLL_TICKS);
    }
    DHCP_stop();
    clear_ipv4();
}

void ethernet_run(EthernetAddressMode mode)
{
    const wiz_NetInfo unassigned = { .dhcp = NETINFO_DHCP };
    const wiz_NetInfo *settings = mode == ETHERNET_ADDRESS_STATIC ? &bench_network : &unassigned;
    if (!w5500_port_start(settings) || mode == ETHERNET_ADDRESS_STATIC) {
        return;
    }

    uint8_t mac[6];
    getSHAR(mac);
    for (;;) {
        while (!link_up()) {
            osDelay(LINK_POLL_TICKS);
        }
        if (mode == ETHERNET_ADDRESS_DHCP) {
            run_dhcp();
        }
        if (link_up()) {
            auto_ip_run(mac);
            clear_ipv4();
            osDelay(LINK_POLL_TICKS);
        }
    }
}
