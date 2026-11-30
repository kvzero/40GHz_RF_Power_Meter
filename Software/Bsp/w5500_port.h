#ifndef W5500_PORT_H
#define W5500_PORT_H

#include "wizchip_conf.h"
#include <stdbool.h>

/** Start the W5500 with the supplied IPv4 settings and a board-derived MAC address.
 *  Call from task context. One task owns all ioLibrary access.
 */
bool w5500_port_start(const wiz_NetInfo *network);

#endif
