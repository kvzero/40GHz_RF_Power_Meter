#ifndef VXI11_CORE_H
#define VXI11_CORE_H

#include "onc_rpc.h"
#include "scpi_engine.h"

enum {
    VXI_CORE_PROGRAM = 0x0607AF,
    VXI_ABORT_PROGRAM = 0x0607B0,
    VXI_INTERRUPT_PROGRAM = 0x0607B1,
    VXI_VERSION = 1,
    VXI_CORE_PORT = 5026,
    VXI_ABORT_PORT = 5027,
    VXI_CORE_CONNECTIONS = 2,
    VXI_SRQ_HANDLE_CAPACITY = 40,
};

typedef struct {
    uint32_t link;
    uint32_t sequence;
    const uint8_t *handle;
    uint8_t length;
} VxiServiceRequest;

void vxi11_core_begin(unsigned connection, uint32_t now);
bool vxi11_core_dispatch(unsigned connection, const RpcCall *call, XdrWriter *reply,
                         uint32_t now);
void vxi11_core_closed(unsigned connection);
bool vxi11_core_has_session(unsigned connection, ScpiSession session);
uint32_t vxi11_core_abort(uint32_t link);
bool vxi11_core_service_request(unsigned connection, VxiServiceRequest *request);
void vxi11_core_service_sent(const VxiServiceRequest *request);

/** Return a VXI-11 error code, or -1 while the outbound TCP connection is pending. */
int vxi11_interrupt_open(unsigned connection, uint32_t ip, uint16_t port, uint32_t now);
bool vxi11_interrupt_close(unsigned connection);

#endif
