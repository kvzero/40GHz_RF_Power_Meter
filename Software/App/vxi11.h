#ifndef VXI11_H
#define VXI11_H

#include "scpi_engine.h"

/** Poll from the Ethernet task. The callback socket is available in this IPv4 mode. */
void vxi11_poll(uint8_t callback_socket);
void vxi11_stop(void);
/** True while the requesting Core connection is still sending an RPC response. */
bool vxi11_reply_sending(ScpiSession session);

#endif
