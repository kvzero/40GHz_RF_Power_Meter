#ifndef ETHERNET_H
#define ETHERNET_H

#include "scpi_engine.h"
#include <stdbool.h>
#include <stdint.h>

typedef enum {
    ETHERNET_ADDRESS_STATIC = 0,
    ETHERNET_ADDRESS_AUTO_IP = 1,
    ETHERNET_ADDRESS_DHCP_ONLY = 2,
    ETHERNET_ADDRESS_DHCP = ETHERNET_ADDRESS_DHCP_ONLY | ETHERNET_ADDRESS_AUTO_IP,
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
    ETHERNET_RESTARTING,
    ETHERNET_UNAVAILABLE,
} EthernetAddressStatus;

typedef struct {
    EthernetAddressStatus address_status;
    bool applying;
    uint8_t ip[4];
    uint8_t subnet[4];
    uint8_t gateway[4];
} EthernetStatus;

typedef enum { ETHERNET_IP_ADDRESS, ETHERNET_SUBNET_MASK, ETHERNET_DEFAULT_GATEWAY } EthernetField;
typedef enum { ETHERNET_CONFIG_OK, ETHERNET_CONFIG_IP_MISSING, ETHERNET_CONFIG_BAD_MASK } EthernetConfigResult;

typedef struct {
    ScpiReplyFence after;
    uint32_t sequence;
} EthernetRestart;

/** Own the W5500, run address acquisition, and apply configuration requests. */
void ethernet_run(void);
EthernetStatus ethernet_status(void);
void ethernet_mac(uint8_t mac[6]);

EthernetConfig ethernet_default_config(void);
void ethernet_config_init(EthernetConfig config);
/** Settings selected by the operator and the settings currently used by the network task. */
EthernetConfig ethernet_config(void);
EthernetConfig ethernet_applied_config(void);
bool ethernet_config_equal(const EthernetConfig *a, const EthernetConfig *b);
EthernetConfigResult ethernet_validate_config(const EthernetConfig *config);

void ethernet_stage_protocol(EthernetAddressMode protocol, bool enabled);
EthernetConfigResult ethernet_stage_address(EthernetField field, const uint8_t address[4]);
EthernetConfigResult ethernet_restart(ScpiReplyFence after);
/** Merge and apply the fields actually edited on the panel. */
EthernetConfigResult ethernet_apply_edits(const EthernetConfig *original, const EthernetConfig *draft);

/** The Ethernet task owns consumption and applies the newest completed restart. */
bool ethernet_pending_restart(EthernetRestart *request);
bool ethernet_take_restart(uint32_t sequence);

#endif
