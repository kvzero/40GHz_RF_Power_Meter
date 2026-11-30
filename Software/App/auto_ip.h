#ifndef AUTO_IP_H
#define AUTO_IP_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    const uint8_t *mac;
    bool (*active)(void);
    void (*assign)(const uint8_t ip[4]);  /**< NULL clears the address before probing. */
} AutoIpSession;

/** Claim and defend an IPv4 link-local address for the duration of the session. */
void auto_ip_run(const AutoIpSession *session);

#endif
