#ifndef ETHERNET_H
#define ETHERNET_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    ETHERNET_ADDRESS_DHCP,     /* Use AutoIP if the initial DHCP attempt times out. */
    ETHERNET_ADDRESS_AUTO_IP,
    ETHERNET_ADDRESS_STATIC,
} EthernetAddressMode;

typedef struct {
    EthernetAddressMode mode;
    uint8_t ip[4];
    uint8_t subnet[4];
    uint8_t gateway[4];
} EthernetConfig;

typedef enum {
    ETHERNET_LINK_DOWN,
    ETHERNET_DHCP_REQUESTING,
    ETHERNET_AUTO_IP_PROBING,
    ETHERNET_DHCP_ACTIVE,
    ETHERNET_AUTO_IP_ACTIVE,
    ETHERNET_STATIC_ACTIVE,
    ETHERNET_UNAVAILABLE,
} EthernetAddressStatus;

typedef struct {
    EthernetAddressStatus address_status;
    bool applying;
    uint8_t ip[4];
    uint8_t subnet[4];
    uint8_t gateway[4];
} EthernetStatus;

/** Own the W5500, run address acquisition, and apply configuration requests. */
void ethernet_run(void);
EthernetConfig ethernet_config(void);
EthernetStatus ethernet_status(void);
bool ethernet_config_equal(const EthernetConfig *a, const EthernetConfig *b);

/** Request an update from task context. The Ethernet task performs all chip I/O. */
void ethernet_set_config(const EthernetConfig *settings);

#endif
