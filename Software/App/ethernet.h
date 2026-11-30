#ifndef ETHERNET_H
#define ETHERNET_H

typedef enum {
    ETHERNET_ADDRESS_DHCP,     /* Use AutoIP if the initial DHCP attempt times out. */
    ETHERNET_ADDRESS_AUTO_IP,
    ETHERNET_ADDRESS_STATIC,
} EthernetAddressMode;

/** Configure IPv4 and keep the selected addressing mode running in this task. */
void ethernet_run(EthernetAddressMode mode);

#endif
