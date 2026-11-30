#ifndef AUTO_IP_H
#define AUTO_IP_H

#include <stdint.h>

/** Claim and defend an IPv4 link-local address until the Ethernet link drops. */
void auto_ip_run(const uint8_t mac[6]);

#endif
