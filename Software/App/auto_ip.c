#include "auto_ip.h"
#include "cmsis_os2.h"
#include "main.h"
#include "socket.h"
#include <stdbool.h>
#include <string.h>

enum {
    ARP_SOCKET = 0,
    ETHERNET_MIN_FRAME = 60,
    ETHERNET_MAX_FRAME = 1514,
    ARP_FRAME_SIZE = 42,
    ARP_SENDER_MAC = 22,
    ARP_SENDER_IP = 28,
    ARP_TARGET_IP = 38,
    PROBE_COUNT = 3,
    ANNOUNCE_COUNT = 2,
    ANNOUNCE_MS = 2000,
    DEFEND_INTERVAL_MS = 10000,
    CONFLICT_LIMIT = 10,
    RATE_LIMIT_MS = 60000,
    POLL_TICKS = 10,
    RECEIVE_BUDGET = 8,
};

typedef enum {
    ARP_WAIT_COMPLETE,
    ARP_CONFLICT,
    ARP_LINK_DOWN,
    ARP_SOCKET_ERROR,
} ArpResult;

static uint8_t rx_frame[ETHERNET_MAX_FRAME];
static const uint8_t arp_header[] = {0x08, 0x06, 0, 1, 0x08, 0, 6, 4};
static const uint8_t zero_ip[4] = {0};

static uint32_t random_next(uint32_t *state)
{
    *state = *state * UINT32_C(1664525) + UINT32_C(1013904223);
    return *state;
}

static bool send_arp(const uint8_t mac[6], const uint8_t ip[4], bool probe)
{
    uint8_t frame[ETHERNET_MIN_FRAME] = {0};
    memset(frame, 0xff, 6);
    memcpy(frame + 6, mac, 6);
    memcpy(frame + 12, arp_header, sizeof(arp_header));
    frame[21] = 1;    /* ARP request. */
    memcpy(frame + ARP_SENDER_MAC, mac, 6);
    memcpy(frame + ARP_TARGET_IP, ip, 4);
    if (!probe) {
        memcpy(frame + ARP_SENDER_IP, ip, 4);
    }
    uint8_t unused_address[4] = {0};
    return sendto(ARP_SOCKET, frame, sizeof(frame), unused_address, 0) == sizeof(frame);
}

static bool is_conflict(int32_t length, const uint8_t mac[6], const uint8_t ip[4], bool probing)
{
    if (length < ARP_FRAME_SIZE ||
        memcmp(rx_frame + 12, arp_header, sizeof(arp_header)) != 0 ||
        rx_frame[20] != 0 || (rx_frame[21] != 1 && rx_frame[21] != 2) ||
        memcmp(rx_frame + ARP_SENDER_MAC, mac, 6) == 0) {
        return false;
    }
    return memcmp(rx_frame + ARP_SENDER_IP, ip, 4) == 0 ||
           (probing && rx_frame[21] == 1 &&
            memcmp(rx_frame + ARP_SENDER_IP, zero_ip, 4) == 0 &&
            memcmp(rx_frame + ARP_TARGET_IP, ip, 4) == 0);
}

static ArpResult wait_for_arp(const uint8_t mac[6], const uint8_t ip[4],
                             uint32_t wait_ms, bool probing)
{
    const uint32_t started = HAL_GetTick();
    do {
        if (!(getPHYCFGR() & PHYCFGR_LNK_ON)) {
            return ARP_LINK_DOWN;
        }
        for (unsigned i = 0; i < RECEIVE_BUDGET; ++i) {
            uint8_t unused_address[4];
            uint16_t unused_port;
            const int32_t length = recvfrom(ARP_SOCKET, rx_frame, sizeof(rx_frame),
                                            unused_address, &unused_port);
            if (length == SOCK_BUSY) {
                break;
            }
            if (length < 0) {
                return ARP_SOCKET_ERROR;
            }
            if (ip && is_conflict(length, mac, ip, probing)) {
                return ARP_CONFLICT;
            }
        }
        if (HAL_GetTick() - started < wait_ms) {
            osDelay(POLL_TICKS);
        }
    } while (HAL_GetTick() - started < wait_ms);
    return ARP_WAIT_COMPLETE;
}

static ArpResult probe_address(const uint8_t mac[6], const uint8_t ip[4], uint32_t *random)
{
    ArpResult result = wait_for_arp(mac, ip, random_next(random) % 1000U, true);
    for (unsigned probe = 0; probe < PROBE_COUNT; ++probe) {
        if (result != ARP_WAIT_COMPLETE) {
            return result;
        }
        if (!send_arp(mac, ip, true)) {
            return ARP_SOCKET_ERROR;
        }
        const uint32_t wait_ms = probe + 1 == PROBE_COUNT ?
                                 ANNOUNCE_MS : 1000U + random_next(random) % 1000U;
        result = wait_for_arp(mac, ip, wait_ms, true);
    }
    return result;
}

static ArpResult announce_and_defend(const uint8_t mac[6], const uint8_t ip[4])
{
    wiz_NetInfo settings = { .sn = {255, 255, 0, 0}, .dhcp = NETINFO_STATIC };
    memcpy(settings.mac, mac, sizeof(settings.mac));
    memcpy(settings.ip, ip, sizeof(settings.ip));
    wizchip_setnetinfo(&settings);

    for (unsigned announce = 0; announce < ANNOUNCE_COUNT; ++announce) {
        if (!send_arp(mac, ip, false)) {
            return ARP_SOCKET_ERROR;
        }
        const ArpResult result = wait_for_arp(mac, ip, ANNOUNCE_MS, false);
        if (result != ARP_WAIT_COMPLETE) {
            return result;
        }
    }

    uint32_t last_defense = HAL_GetTick() - DEFEND_INTERVAL_MS;
    for (;;) {
        const ArpResult result = wait_for_arp(mac, ip, DEFEND_INTERVAL_MS, false);
        if (result == ARP_WAIT_COMPLETE) {
            continue;
        }
        if (result != ARP_CONFLICT || HAL_GetTick() - last_defense < DEFEND_INTERVAL_MS) {
            return result;
        }
        if (!send_arp(mac, ip, false)) {
            return ARP_SOCKET_ERROR;
        }
        last_defense = HAL_GetTick();
    }
}

void auto_ip_run(const uint8_t mac[6])
{
    if (socket(ARP_SOCKET, Sn_MR_MACRAW, 0, SF_IO_NONBLOCK | Sn_MR_MFEN) != ARP_SOCKET) {
        return;
    }

    /* Reuse the first candidate across boots, while keeping boards distinct. */
    uint32_t random = 0;
    for (unsigned i = 0; i < 6; ++i) {
        random ^= mac[i];
        random_next(&random);
    }
    unsigned conflicts = 0;
    uint8_t ip[4] = {169, 254, 0, 0};
    for (;;) {
        uint8_t unassigned[4] = {0};
        setSIPR(unassigned);
        const uint32_t candidate = random_next(&random);
        ip[2] = (uint8_t)(1U + candidate % 254U);
        ip[3] = (uint8_t)(candidate >> 24);
        if (conflicts >= CONFLICT_LIMIT) {
            /* Use an unassigned address while waiting for the next probe. */
            const ArpResult pause = wait_for_arp(mac, NULL, RATE_LIMIT_MS, false);
            if (pause == ARP_LINK_DOWN || pause == ARP_SOCKET_ERROR) {
                break;
            }
        }

        ArpResult result = probe_address(mac, ip, &random);
        if (result == ARP_WAIT_COMPLETE) {
            result = announce_and_defend(mac, ip);
        }
        if (result != ARP_CONFLICT) {
            break;
        }
        ++conflicts;
    }
    close(ARP_SOCKET);
}
