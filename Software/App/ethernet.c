#include "ethernet.h"
#include "FreeRTOS.h"
#include "auto_ip.h"
#include "cmsis_os2.h"
#include "dhcp.h"
#include "main.h"
#include "scpi_tcp.h"
#include "task.h"
#include "vxi11.h"
#include "w5500_port.h"
#include <string.h>

enum {
    DHCP_SOCKET_NUMBER = 7,
    DHCP_BUFFER_BYTES = 548,
    DHCP_STARTUP_MS = 15000,
    DHCP_POLL_TICKS = 25,
    LINK_POLL_TICKS = 100,
    SCPI_POLL_TICKS = 5,
};

static uint32_t dhcp_buffer[DHCP_BUFFER_BYTES / sizeof(uint32_t)];
static EthernetConfig configuration = {
    .mode = ETHERNET_ADDRESS_DHCP,
    .ip = {192, 168, 77, 2},
    .subnet = {255, 255, 255, 0},
};
static EthernetStatus status;
static bool configuration_pending;

EthernetConfig ethernet_config(void)
{
    taskENTER_CRITICAL();
    const EthernetConfig snapshot = configuration;
    taskEXIT_CRITICAL();
    return snapshot;
}

bool ethernet_config_equal(const EthernetConfig *a, const EthernetConfig *b)
{
    return a->mode == b->mode &&
           memcmp(a->ip, b->ip, sizeof(a->ip)) == 0 &&
           memcmp(a->subnet, b->subnet, sizeof(a->subnet)) == 0 &&
           memcmp(a->gateway, b->gateway, sizeof(a->gateway)) == 0;
}

void ethernet_set_config(const EthernetConfig *settings)
{
    taskENTER_CRITICAL();
    if (!ethernet_config_equal(&configuration, settings)) {
        configuration = *settings;
        configuration_pending = true;
    }
    taskEXIT_CRITICAL();
}

EthernetStatus ethernet_status(void)
{
    taskENTER_CRITICAL();
    EthernetStatus snapshot = status;
    snapshot.applying = configuration_pending;
    taskEXIT_CRITICAL();
    return snapshot;
}

static EthernetConfig take_config(void)
{
    taskENTER_CRITICAL();
    const EthernetConfig settings = configuration;
    configuration_pending = false;
    taskEXIT_CRITICAL();
    return settings;
}

static bool config_pending(void)
{
    taskENTER_CRITICAL();
    const bool pending = configuration_pending;
    taskEXIT_CRITICAL();
    return pending;
}

static void publish_status(EthernetAddressStatus address_status, const wiz_NetInfo *settings)
{
    EthernetStatus next = { .address_status = address_status };
    if (settings != NULL) {
        memcpy(next.ip, settings->ip, sizeof(next.ip));
        memcpy(next.subnet, settings->sn, sizeof(next.subnet));
        memcpy(next.gateway, settings->gw, sizeof(next.gateway));
    }
    taskENTER_CRITICAL();
    status = next;
    taskEXIT_CRITICAL();
}

static bool link_up(void)
{
    return (getPHYCFGR() & PHYCFGR_LNK_ON) != 0;
}

static bool service_session(void)
{
    if (config_pending() || !link_up()) {
        return false;
    }
    switch (status.address_status) {
    case ETHERNET_DHCP_ACTIVE:
    case ETHERNET_AUTO_IP_ACTIVE:
    case ETHERNET_STATIC_ACTIVE:
        scpi_tcp_poll();
        /* Auto IP retains socket 0 for ARP. DHCP retains socket 7 for renewal. */
        vxi11_poll(status.address_status == ETHERNET_AUTO_IP_ACTIVE ? DHCP_SOCKET_NUMBER : 0);
        break;
    default:
        break;
    }
    return true;
}

static void apply_address(wiz_NetInfo *settings, EthernetAddressStatus address_status)
{
    scpi_tcp_stop();
    vxi11_stop();
    getSHAR(settings->mac);
    wizchip_setnetinfo(settings);
    publish_status(address_status, settings);
}

static void apply_dhcp_address(void)
{
    wiz_NetInfo settings = { .dhcp = NETINFO_DHCP };
    getIPfromDHCP(settings.ip);
    getSNfromDHCP(settings.sn);
    getGWfromDHCP(settings.gw);
    getDNSfromDHCP(settings.dns);
    apply_address(&settings, ETHERNET_DHCP_ACTIVE);
}

static void clear_ipv4(void)
{
    scpi_tcp_stop();
    vxi11_stop();
    uint8_t zero[4] = {0};
    setSIPR(zero);
    setGAR(zero);
    setSUBR(zero);
}

static void request_dhcp_address(void)
{
    clear_ipv4();
    publish_status(ETHERNET_DHCP_REQUESTING, NULL);
}

static void run_dhcp(void)
{
    uint32_t started = HAL_GetTick();
    uint32_t last_second = started;
    bool leased = false;
    publish_status(ETHERNET_DHCP_REQUESTING, NULL);
    DHCP_init(DHCP_SOCKET_NUMBER, (uint8_t *)dhcp_buffer);
    reg_dhcp_cbfunc(apply_dhcp_address, apply_dhcp_address, request_dhcp_address);

    while (service_session()) {
        const uint32_t now = HAL_GetTick();
        while (now - last_second >= 1000U) {
            last_second += 1000U;
            DHCP_time_handler();
        }

        const uint8_t result = DHCP_run();
        const bool has_address = result == DHCP_IP_LEASED || result == DHCP_IP_CHANGED ||
                                 result == DHCP_IP_ASSIGN;
        if (leased && !has_address) {
            request_dhcp_address();
            DHCP_stop();
            DHCP_init(DHCP_SOCKET_NUMBER, (uint8_t *)dhcp_buffer);
            started = now;
            last_second = now;
        }
        leased = has_address;
        if (!leased && now - started >= DHCP_STARTUP_MS) {
            break;
        }
        osDelay(leased ? SCPI_POLL_TICKS : DHCP_POLL_TICKS);
    }
    vxi11_stop();
    DHCP_stop();
}

static void apply_auto_ip(const uint8_t ip[4])
{
    if (ip == NULL) {
        clear_ipv4();
        publish_status(ETHERNET_AUTO_IP_PROBING, NULL);
        return;
    }
    wiz_NetInfo settings = { .sn = {255, 255, 0, 0}, .dhcp = NETINFO_STATIC };
    memcpy(settings.ip, ip, sizeof(settings.ip));
    apply_address(&settings, ETHERNET_AUTO_IP_ACTIVE);
}

static void run_static(const EthernetConfig *config)
{
    wiz_NetInfo settings = { .dhcp = NETINFO_STATIC };
    memcpy(settings.ip, config->ip, sizeof(settings.ip));
    memcpy(settings.sn, config->subnet, sizeof(settings.sn));
    memcpy(settings.gw, config->gateway, sizeof(settings.gw));
    apply_address(&settings, ETHERNET_STATIC_ACTIVE);
    while (service_session()) {
        osDelay(SCPI_POLL_TICKS);
    }
}

void ethernet_run(void)
{
    const wiz_NetInfo unassigned = { .dhcp = NETINFO_DHCP };
    if (!w5500_port_start(&unassigned)) {
        publish_status(ETHERNET_UNAVAILABLE, NULL);
        return;
    }

    uint8_t mac[6];
    getSHAR(mac);
    const AutoIpSession auto_ip = { mac, service_session, apply_auto_ip };
    for (;;) {
        const EthernetConfig config = take_config();
        if (!link_up()) {
            publish_status(ETHERNET_LINK_DOWN, NULL);
            while (!link_up() && !config_pending()) {
                osDelay(LINK_POLL_TICKS);
            }
        }
        if (config_pending()) {
            continue;
        }

        if (config.mode == ETHERNET_ADDRESS_STATIC) {
            run_static(&config);
        } else {
            if (config.mode == ETHERNET_ADDRESS_DHCP) {
                run_dhcp();
            }
            if (service_session()) {
                auto_ip_run(&auto_ip);
            }
        }
        clear_ipv4();
        osDelay(LINK_POLL_TICKS);
    }
}
