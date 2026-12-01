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
    ETHERNET_HEADER_SIZE = 14,
    IPV4_HEADER_SIZE = 20,
    IPV4_UDP_PROTOCOL = 17,
    UDP_HEADER_SIZE = 8,
    BOOTP_REPLY = 2,
    BOOTP_CHADDR = 28,
    DHCP_OPTIONS_OFFSET = 240,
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
    ARP_SESSION_ENDED,
    ARP_SOCKET_ERROR,
} ArpResult;

static uint8_t rx_frame[ETHERNET_MAX_FRAME];
static uint8_t dhcp_tx_frame[ETHERNET_HEADER_SIZE + IPV4_HEADER_SIZE + UDP_HEADER_SIZE +
                             DHCP_MESSAGE_CAPACITY];
static struct {
    uint8_t payload[DHCP_MESSAGE_CAPACITY];
    uint8_t server[4];
    uint16_t length;
} dhcp_rx;
static struct {
    uint8_t ip[4];
    uint32_t due;
    uint32_t random;
    unsigned sent;
    bool active;
    bool conflict;
} dhcp_probe;
static const uint8_t *session_mac;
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

static uint16_t read_be16(const uint8_t *data)
{
    return ((uint16_t)data[0] << 8) | data[1];
}

static void write_be16(uint8_t *data, uint16_t value)
{
    data[0] = (uint8_t)(value >> 8);
    data[1] = (uint8_t)value;
}

static uint16_t internet_checksum(const uint8_t *data, uint16_t length, uint32_t sum)
{
    for (; length >= 2; length -= 2, data += 2) {
        sum += read_be16(data);
    }
    if (length != 0) {
        sum += (uint16_t)data[0] << 8;
    }
    sum = (sum & 0xffffU) + (sum >> 16);
    return (uint16_t)~((sum & 0xffffU) + (sum >> 16));
}

static void broadcast_dhcp(const uint8_t *message, uint16_t length)
{
    uint8_t *frame = dhcp_tx_frame;
    uint8_t *ip = frame + ETHERNET_HEADER_SIZE;
    uint8_t *udp = ip + IPV4_HEADER_SIZE;
    const uint16_t udp_length = UDP_HEADER_SIZE + length;
    const uint16_t ip_length = IPV4_HEADER_SIZE + udp_length;
    memset(frame, 0xff, 6);
    memcpy(frame + 6, session_mac, 6);
    write_be16(frame + 12, 0x0800);
    memset(ip, 0, IPV4_HEADER_SIZE);
    ip[0] = 0x45;
    ip[8] = 64;
    ip[9] = IPV4_UDP_PROTOCOL;
    /* RFC 2131 sends acquisition broadcasts from 0.0.0.0, even during Auto IP. */
    memset(ip + 16, 0xff, 4);
    write_be16(ip + 2, ip_length);
    write_be16(ip + 6, 0x4000); /* Atomic datagram. */
    write_be16(ip + 10, internet_checksum(ip, IPV4_HEADER_SIZE, 0));
    write_be16(udp, DHCP_CLIENT_PORT);
    write_be16(udp + 2, DHCP_SERVER_PORT);
    write_be16(udp + 4, udp_length);
    write_be16(udp + 6, 0);
    memcpy(udp + UDP_HEADER_SIZE, message, length);
    const uint16_t checksum = internet_checksum(udp, udp_length, 0x1fffeU +
                                                IPV4_UDP_PROTOCOL + udp_length);
    write_be16(udp + 6, checksum != 0 ? checksum : 0xffff);
    uint8_t unused_address[4] = {0};
    sendto(ARP_SOCKET, frame, ETHERNET_HEADER_SIZE + ip_length, unused_address, 0);
}

static void capture_dhcp(int32_t length)
{
    const uint8_t *ip = rx_frame + ETHERNET_HEADER_SIZE;
    if (dhcp_rx.length != 0 || length < ETHERNET_HEADER_SIZE + IPV4_HEADER_SIZE ||
        read_be16(rx_frame + 12) != 0x0800 || (ip[0] >> 4) != 4 ||
        ip[9] != IPV4_UDP_PROTOCOL || (read_be16(ip + 6) & 0x3fff) != 0) {
        return;
    }
    const uint16_t ip_header_size = (ip[0] & 0x0f) * 4;
    const uint16_t ip_length = read_be16(ip + 2);
    if (ip_header_size < IPV4_HEADER_SIZE || ip_length < ip_header_size + UDP_HEADER_SIZE ||
        ip_length > length - ETHERNET_HEADER_SIZE ||
        internet_checksum(ip, ip_header_size, 0) != 0) {
        return;
    }
    const uint8_t *udp = ip + ip_header_size;
    const uint8_t *message = udp + UDP_HEADER_SIZE;
    const uint16_t udp_length = read_be16(udp + 4);
    if (read_be16(udp) != DHCP_SERVER_PORT || read_be16(udp + 2) != DHCP_CLIENT_PORT ||
        udp_length < UDP_HEADER_SIZE + DHCP_OPTIONS_OFFSET ||
        udp_length > ip_length - ip_header_size ||
        udp_length - UDP_HEADER_SIZE > sizeof(dhcp_rx.payload) ||
        message[0] != BOOTP_REPLY || memcmp(message + BOOTP_CHADDR, session_mac, 6) != 0) {
        return;
    }
    const uint32_t pseudo = (uint32_t)read_be16(ip + 12) + read_be16(ip + 14) +
                            read_be16(ip + 16) + read_be16(ip + 18) +
                            IPV4_UDP_PROTOCOL + udp_length;
    if (read_be16(udp + 6) != 0 && internet_checksum(udp, udp_length, pseudo) != 0) {
        return;
    }
    dhcp_rx.length = udp_length - UDP_HEADER_SIZE;
    memcpy(dhcp_rx.payload, message, dhcp_rx.length);
    memcpy(dhcp_rx.server, ip + 12, sizeof(dhcp_rx.server));
}

static int32_t receive_dhcp(uint8_t *message, uint16_t capacity, uint8_t server[4])
{
    const uint16_t length = dhcp_rx.length;
    dhcp_rx.length = 0;
    if (length == 0 || length > capacity) {
        return 0;
    }
    memcpy(message, dhcp_rx.payload, length);
    memcpy(server, dhcp_rx.server, sizeof(dhcp_rx.server));
    return length;
}

static DhcpProbeResult probe_dhcp(const uint8_t address[4])
{
    const uint32_t now = HAL_GetTick();
    if (!dhcp_probe.active) {
        memcpy(dhcp_probe.ip, address, sizeof(dhcp_probe.ip));
        dhcp_probe.active = true;
        dhcp_probe.conflict = false;
        dhcp_probe.sent = 0;
        dhcp_probe.due = now + random_next(&dhcp_probe.random) % 1000U;
    }
    if (dhcp_probe.conflict) {
        dhcp_probe.active = false;
        return DHCP_PROBE_CONFLICT;
    }
    if ((int32_t)(now - dhcp_probe.due) < 0) {
        return DHCP_PROBE_PENDING;
    }
    if (dhcp_probe.sent == PROBE_COUNT) {
        dhcp_probe.active = false;
        return DHCP_PROBE_FREE;
    }
    if (send_arp(session_mac, address, true)) {
        ++dhcp_probe.sent;
    }
    dhcp_probe.due = now + (dhcp_probe.sent == PROBE_COUNT ? ANNOUNCE_MS :
                            1000U + random_next(&dhcp_probe.random) % 1000U);
    return DHCP_PROBE_PENDING;
}

const DhcpAcquisitionTransport auto_ip_dhcp_transport = {
    .broadcast = broadcast_dhcp,
    .receive = receive_dhcp,
    .probe = probe_dhcp,
};

static ArpResult wait_for_arp(const AutoIpSession *session, const uint8_t ip[4],
                             uint32_t wait_ms, bool probing)
{
    const uint32_t started = HAL_GetTick();
    do {
        if (!session->active()) {
            return ARP_SESSION_ENDED;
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
            capture_dhcp(length);
            if (dhcp_probe.active && is_conflict(length, session->mac, dhcp_probe.ip, true)) {
                dhcp_probe.conflict = true;
            }
            if (ip && is_conflict(length, session->mac, ip, probing)) {
                return ARP_CONFLICT;
            }
        }
        if (HAL_GetTick() - started < wait_ms) {
            osDelay(POLL_TICKS);
        }
    } while (HAL_GetTick() - started < wait_ms);
    return ARP_WAIT_COMPLETE;
}

static ArpResult probe_address(const AutoIpSession *session, const uint8_t ip[4], uint32_t *random)
{
    ArpResult result = wait_for_arp(session, ip, random_next(random) % 1000U, true);
    for (unsigned probe = 0; probe < PROBE_COUNT; ++probe) {
        if (result != ARP_WAIT_COMPLETE) {
            return result;
        }
        if (!send_arp(session->mac, ip, true)) {
            return ARP_SOCKET_ERROR;
        }
        const uint32_t wait_ms = probe + 1 == PROBE_COUNT ?
                                 ANNOUNCE_MS : 1000U + random_next(random) % 1000U;
        result = wait_for_arp(session, ip, wait_ms, true);
    }
    return result;
}

static ArpResult announce_and_defend(const AutoIpSession *session, const uint8_t ip[4])
{
    session->assign(ip);

    for (unsigned announce = 0; announce < ANNOUNCE_COUNT; ++announce) {
        if (!send_arp(session->mac, ip, false)) {
            return ARP_SOCKET_ERROR;
        }
        const ArpResult result = wait_for_arp(session, ip, ANNOUNCE_MS, false);
        if (result != ARP_WAIT_COMPLETE) {
            return result;
        }
    }

    uint32_t last_defense = HAL_GetTick() - DEFEND_INTERVAL_MS;
    for (;;) {
        const ArpResult result = wait_for_arp(session, ip, DEFEND_INTERVAL_MS, false);
        if (result == ARP_WAIT_COMPLETE) {
            continue;
        }
        if (result != ARP_CONFLICT || HAL_GetTick() - last_defense < DEFEND_INTERVAL_MS) {
            return result;
        }
        if (!send_arp(session->mac, ip, false)) {
            return ARP_SOCKET_ERROR;
        }
        last_defense = HAL_GetTick();
    }
}

void auto_ip_run(const AutoIpSession *session)
{
    if (socket(ARP_SOCKET, Sn_MR_MACRAW, 0, SF_IO_NONBLOCK | Sn_MR_MFEN) != ARP_SOCKET) {
        return;
    }

    /* Reuse the first candidate across boots, while keeping boards distinct. */
    uint32_t random = 0;
    for (unsigned i = 0; i < 6; ++i) {
        random ^= session->mac[i];
        random_next(&random);
    }
    session_mac = session->mac;
    dhcp_rx.length = 0;
    dhcp_probe.active = false;
    dhcp_probe.random = random;
    unsigned conflicts = 0;
    uint8_t ip[4] = {169, 254, 0, 0};
    for (;;) {
        session->assign(NULL);
        const uint32_t candidate = random_next(&random);
        ip[2] = (uint8_t)(1U + candidate % 254U);
        ip[3] = (uint8_t)(candidate >> 24);
        if (conflicts >= CONFLICT_LIMIT) {
            /* Use an unassigned address while waiting for the next probe. */
            const ArpResult pause = wait_for_arp(session, NULL, RATE_LIMIT_MS, false);
            if (pause != ARP_WAIT_COMPLETE) {
                break;
            }
        }

        ArpResult result = probe_address(session, ip, &random);
        if (result == ARP_WAIT_COMPLETE) {
            result = announce_and_defend(session, ip);
        }
        if (result != ARP_CONFLICT) {
            break;
        }
        ++conflicts;
    }
    close(ARP_SOCKET);
}
