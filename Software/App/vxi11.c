#include "vxi11.h"
#include "main.h"
#include "meter_task.h"
#include "scpi_engine.h"
#include "socket.h"
#include "vxi11_core.h"

enum {
    CORE_FIRST_SOCKET = 2,
    PORTMAP_TCP_SOCKET = 4,
    PORTMAP_UDP_SOCKET = 5,
    ABORT_SOCKET = 6,
    PORTMAP_PORT = 111,
    PORTMAP_PROGRAM = 100000,
    PORTMAP_VERSION = 2,
    PORTMAP_GETPORT = 3,
    PORTMAP_DUMP = 4,
    PORTMAP_CALLIT = 5,
    IP_PROTOCOL_TCP = 6,
    IP_PROTOCOL_UDP = 17,
    RPC_REPLY_CAPACITY = 4 + 36 + SCPI_REPLY_CAPACITY,
    INTERRUPT_CONNECT_MS = 2000,
    TCP_KEEPALIVE_5S_UNITS = 6,
    INTERRUPT_NO_CHANNEL = 6,
    INTERRUPT_ALREADY_ESTABLISHED = 29,
};

typedef struct {
    uint8_t socket;
    uint16_t port;
    uint32_t program;
    uint32_t version;
    unsigned connection;
    RpcRecord record;
    uint8_t reply[RPC_REPLY_CAPACITY];
    uint16_t reply_length;
    uint16_t reply_sent;
    bool connected;
} TcpRpcServer;

typedef enum { INTERRUPT_IDLE, INTERRUPT_CONNECTING, INTERRUPT_READY } InterruptState;

static TcpRpcServer servers[] = {
    { .socket = ABORT_SOCKET, .port = VXI_ABORT_PORT, .program = VXI_ABORT_PROGRAM, .version = VXI_VERSION },
    { .socket = PORTMAP_TCP_SOCKET, .port = PORTMAP_PORT, .program = PORTMAP_PROGRAM, .version = PORTMAP_VERSION },
    { .socket = CORE_FIRST_SOCKET, .port = VXI_CORE_PORT, .program = VXI_CORE_PROGRAM, .version = VXI_VERSION },
    { .socket = CORE_FIRST_SOCKET + 1, .port = VXI_CORE_PORT, .program = VXI_CORE_PROGRAM,
      .version = VXI_VERSION, .connection = 1 },
};

static struct {
    InterruptState state;
    unsigned owner;
    uint8_t socket;
    uint32_t started;
    uint32_t xid;
    uint8_t reply[4 + 44 + VXI_SRQ_HANDLE_CAPACITY];
} interrupt;

static uint8_t receive_buffer[RPC_RECORD_CAPACITY];
static bool running;
static bool udp_sending;

static uint32_t mapped_port(uint32_t program, uint32_t version, uint32_t transport)
{
    if (program == VXI_CORE_PROGRAM && version == VXI_VERSION && transport == IP_PROTOCOL_TCP) {
        return VXI_CORE_PORT;
    }
    if (program == PORTMAP_PROGRAM && version == PORTMAP_VERSION &&
        (transport == IP_PROTOCOL_TCP || transport == IP_PROTOCOL_UDP)) {
        return PORTMAP_PORT;
    }
    return 0;
}

static void put_mapping(XdrWriter *reply, uint32_t program, uint32_t version,
                        uint32_t transport, uint32_t port)
{
    xdr_put_u32(reply, 1);
    xdr_put_u32(reply, program);
    xdr_put_u32(reply, version);
    xdr_put_u32(reply, transport);
    xdr_put_u32(reply, port);
}

static void portmap_dispatch(const RpcCall *call, XdrWriter *reply, bool udp)
{
    XdrReader args = call->args;
    switch (call->procedure) {
    case 0:
    case PORTMAP_DUMP:
        rpc_accept(reply, call->xid, xdr_finished(&args) ? RPC_SUCCESS : RPC_GARBAGE_ARGS);
        if (xdr_finished(&args) && call->procedure == PORTMAP_DUMP) {
            put_mapping(reply, PORTMAP_PROGRAM, PORTMAP_VERSION, IP_PROTOCOL_TCP, PORTMAP_PORT);
            put_mapping(reply, PORTMAP_PROGRAM, PORTMAP_VERSION, IP_PROTOCOL_UDP, PORTMAP_PORT);
            put_mapping(reply, VXI_CORE_PROGRAM, VXI_VERSION, IP_PROTOCOL_TCP, VXI_CORE_PORT);
            xdr_put_u32(reply, 0);
        }
        break;
    case PORTMAP_GETPORT: {
        const uint32_t program = xdr_u32(&args);
        const uint32_t version = xdr_u32(&args);
        const uint32_t transport = xdr_u32(&args);
        xdr_u32(&args); /* The port argument is ignored by GETPORT. */
        if (xdr_finished(&args)) {
            rpc_accept(reply, call->xid, RPC_SUCCESS);
            xdr_put_u32(reply, mapped_port(program, version, transport));
        } else {
            rpc_accept(reply, call->xid, RPC_GARBAGE_ARGS);
        }
        break;
    }
    case PORTMAP_CALLIT: {
        /* Discovery broadcasts use CALLIT to invoke the Core NULL procedure. */
        const uint32_t program = xdr_u32(&args);
        const uint32_t version = xdr_u32(&args);
        const uint32_t procedure = xdr_u32(&args);
        uint32_t size;
        xdr_opaque(&args, &size);
        if (!udp) {
            rpc_accept(reply, call->xid, RPC_PROC_UNAVAIL);
        } else if (xdr_finished(&args) && program == VXI_CORE_PROGRAM &&
            version == VXI_VERSION && procedure == 0 && size == 0) {
            rpc_accept(reply, call->xid, RPC_SUCCESS);
            xdr_put_u32(reply, VXI_CORE_PORT);
            xdr_put_opaque(reply, NULL, 0);
        }
        break;
    }
    case 1: /* SET and UNSET cannot change firmware's static registrations. */
    case 2:
        if (args.length - args.position == 16) {
            rpc_accept(reply, call->xid, RPC_SUCCESS);
            xdr_put_u32(reply, 0);
        } else {
            rpc_accept(reply, call->xid, RPC_GARBAGE_ARGS);
        }
        break;
    default:
        rpc_accept(reply, call->xid, RPC_PROC_UNAVAIL);
        break;
    }
}

static void abort_dispatch(const RpcCall *call, XdrWriter *reply)
{
    XdrReader args = call->args;
    if (call->procedure == 0) {
        rpc_accept(reply, call->xid, xdr_finished(&args) ? RPC_SUCCESS : RPC_GARBAGE_ARGS);
    } else if (call->procedure == 1) {
        const uint32_t link = xdr_u32(&args);
        if (xdr_finished(&args)) {
            rpc_accept(reply, call->xid, RPC_SUCCESS);
            xdr_put_u32(reply, vxi11_core_abort(link));
        } else {
            rpc_accept(reply, call->xid, RPC_GARBAGE_ARGS);
        }
    } else {
        rpc_accept(reply, call->xid, RPC_PROC_UNAVAIL);
    }
}

static bool dispatch(const uint8_t *data, size_t length, uint32_t program, uint32_t version,
                     unsigned connection, XdrWriter *reply, uint32_t now, bool udp)
{
    RpcCall call;
    switch (rpc_decode_call(&call, data, length)) {
    case RPC_CALL_IGNORE:
        return true;
    case RPC_CALL_BAD_VERSION:
        rpc_reject_version(reply, call.xid);
        return true;
    case RPC_CALL_BAD_ARGS:
        rpc_accept(reply, call.xid, RPC_GARBAGE_ARGS);
        return true;
    case RPC_CALL_BAD_CREDENTIALS:
        rpc_reject_auth(reply, call.xid, RPC_AUTH_BADCRED);
        return true;
    case RPC_CALL_BAD_VERIFIER:
        rpc_reject_auth(reply, call.xid, RPC_AUTH_BADVERF);
        return true;
    case RPC_CALL_OK:
        break;
    }
    if (call.program != program) {
        rpc_accept(reply, call.xid, RPC_PROG_UNAVAIL);
    } else if (call.version != version) {
        rpc_accept(reply, call.xid, RPC_PROG_MISMATCH);
        xdr_put_u32(reply, version);
        xdr_put_u32(reply, version);
    } else if (program == PORTMAP_PROGRAM) {
        portmap_dispatch(&call, reply, udp);
    } else if (program == VXI_ABORT_PROGRAM) {
        abort_dispatch(&call, reply);
    } else {
        return vxi11_core_dispatch(connection, &call, reply, now);
    }
    return true;
}

bool vxi11_interrupt_close(unsigned connection)
{
    if (interrupt.state == INTERRUPT_IDLE || interrupt.owner != connection) {
        return false;
    }
    close(interrupt.socket);
    interrupt.state = INTERRUPT_IDLE;
    return true;
}

int vxi11_interrupt_open(unsigned connection, uint32_t ip, uint16_t port, uint32_t now)
{
    if (interrupt.state != INTERRUPT_IDLE) {
        if (interrupt.owner != connection) {
            return INTERRUPT_NO_CHANNEL;
        }
        if (interrupt.state == INTERRUPT_READY) {
            return INTERRUPT_ALREADY_ESTABLISHED;
        }
        const uint8_t state = getSn_SR(interrupt.socket);
        if (state == SOCK_ESTABLISHED) {
            interrupt.state = INTERRUPT_READY;
            return 0;
        }
        if (state == SOCK_CLOSED || now - interrupt.started >= INTERRUPT_CONNECT_MS) {
            vxi11_interrupt_close(connection);
            return INTERRUPT_NO_CHANNEL;
        }
        return -1;
    }
    uint8_t address[4] = { (uint8_t)(ip >> 24), (uint8_t)(ip >> 16),
                           (uint8_t)(ip >> 8), (uint8_t)ip };
    if (socket(interrupt.socket, Sn_MR_TCP, 0, SF_IO_NONBLOCK) != interrupt.socket) {
        return INTERRUPT_NO_CHANNEL;
    }
    if (connect(interrupt.socket, address, port) < 0) {
        close(interrupt.socket);
        return INTERRUPT_NO_CHANNEL;
    }
    interrupt.state = INTERRUPT_CONNECTING;
    interrupt.owner = connection;
    interrupt.started = now;
    return -1;
}

static void poll_interrupt(void)
{
    if (interrupt.state != INTERRUPT_READY) {
        return;
    }
    if (getSn_SR(interrupt.socket) != SOCK_ESTABLISHED) {
        vxi11_interrupt_close(interrupt.owner);
        return;
    }
    VxiServiceRequest request;
    if (!vxi11_core_service_request(interrupt.owner, &request)) {
        return;
    }
    XdrWriter reply = { interrupt.reply + 4, sizeof(interrupt.reply) - 4, 0, true };
    rpc_encode_call(&reply, interrupt.xid + 1U, VXI_INTERRUPT_PROGRAM, VXI_VERSION, 30);
    xdr_put_opaque(&reply, request.handle, request.length);
    rpc_record_header(interrupt.reply, (uint32_t)reply.length);
    const uint16_t length = (uint16_t)(reply.length + 4);
    const int32_t sent = send(interrupt.socket, interrupt.reply, length);
    if (sent == length) {
        ++interrupt.xid;
        vxi11_core_service_sent(&request);
    } else if (sent != SOCK_BUSY) {
        vxi11_interrupt_close(interrupt.owner);
    }
}

static void reset_tcp(TcpRpcServer *server)
{
    if (server->connected && server->program == VXI_CORE_PROGRAM) {
        vxi11_interrupt_close(server->connection);
        vxi11_core_closed(server->connection);
    }
    server->connected = false;
    server->reply_length = 0;
    server->reply_sent = 0;
    rpc_record_reset(&server->record);
}

static void close_tcp(TcpRpcServer *server)
{
    close(server->socket);
    reset_tcp(server);
}

static bool write_tcp(TcpRpcServer *server)
{
    if (server->reply_sent < server->reply_length) {
        const uint16_t length = server->reply_length - server->reply_sent;
        const int32_t sent = send(server->socket, server->reply + server->reply_sent, length);
        if (sent < 0) {
            close_tcp(server);
        } else {
            server->reply_sent += (uint16_t)sent;
        }
        return false;
    }
    if (server->reply_length != 0) {
        const uint8_t flags = getSn_IR(server->socket);
        if (flags & Sn_IR_TIMEOUT) {
            close_tcp(server);
            return false;
        }
        if (!(flags & Sn_IR_SENDOK)) {
            return false;
        }
        server->reply_length = 0;
        server->reply_sent = 0;
    }
    return true;
}

static void poll_tcp(TcpRpcServer *server, uint32_t now)
{
    const uint8_t state = getSn_SR(server->socket);
    switch (state) {
    case SOCK_CLOSED:
        reset_tcp(server);
        socket(server->socket, Sn_MR_TCP, server->port, SF_IO_NONBLOCK);
        return;
    case SOCK_INIT:
        if (listen(server->socket) != SOCK_OK) {
            close_tcp(server);
        }
        return;
    case SOCK_ESTABLISHED:
    case SOCK_CLOSE_WAIT:
        if (!server->connected) {
            setSn_KPALVTR(server->socket, TCP_KEEPALIVE_5S_UNITS);
        }
        server->connected = true;
        break;
    default:
        return;
    }
    if (!write_tcp(server)) {
        return;
    }

    RpcRecord *record = &server->record;
    /* Leave the next record in the W5500 FIFO when the current call must wait. */
    for (unsigned reads = 0; !record->ready && reads < 4; ++reads) {
        const uint16_t available = getSn_RX_RSR(server->socket);
        if (available == 0) {
            if (state == SOCK_CLOSE_WAIT) {
                close_tcp(server);
            }
            return;
        }
        const uint16_t needed = record->remaining != 0 ? (uint16_t)record->remaining :
                                (uint16_t)(4 - record->marker_bytes);
        const uint16_t length = available < needed ? available : needed;
        const int32_t received = recv(server->socket, receive_buffer, length);
        if (received < 0) {
            close_tcp(server);
            return;
        }
        if (received == 0) {
            return;
        }
        rpc_record_feed(record, receive_buffer, (size_t)received);
        if (record->invalid) {
            close_tcp(server);
            return;
        }
        if (record->ready && server->program == VXI_CORE_PROGRAM) {
            vxi11_core_begin(server->connection, now);
        }
    }
    if (!record->ready) {
        return;
    }
    XdrWriter reply = { server->reply + 4, sizeof(server->reply) - 4, 0, true };
    if (dispatch(record->data, record->length, server->program, server->version,
                 server->connection, &reply, now, false)) {
        rpc_record_reset(record);
        if (reply.valid && reply.length != 0) {
            rpc_record_header(server->reply, (uint32_t)reply.length);
            server->reply_length = (uint16_t)(reply.length + 4);
            write_tcp(server);
        }
    }
}

static void poll_udp(uint32_t now)
{
    const uint8_t socket_id = PORTMAP_UDP_SOCKET;
    if (getSn_SR(socket_id) == SOCK_CLOSED) {
        udp_sending = false;
        socket(socket_id, Sn_MR_UDP, PORTMAP_PORT, SF_IO_NONBLOCK);
        return;
    }
    if (udp_sending) {
        const uint8_t flags = getSn_IR(socket_id) & (Sn_IR_SENDOK | Sn_IR_TIMEOUT);
        if (flags == 0) {
            return;
        }
        setSn_IR(socket_id, flags);
        udp_sending = false;
    }
    if (getSn_RX_RSR(socket_id) == 0) {
        return;
    }
    uint8_t address[4];
    uint16_t port;
    const int32_t received = recvfrom(socket_id, receive_buffer, sizeof(receive_buffer), address, &port);
    if (received <= 0) {
        return;
    }
    uint8_t data[96];
    XdrWriter reply = { data, sizeof(data), 0, true };
    dispatch(receive_buffer, (size_t)received, PORTMAP_PROGRAM, PORTMAP_VERSION, 0,
             &reply, now, true);
    if (reply.valid && reply.length != 0) {
        /* ioLibrary's UDP send waits for ARP even in nonblocking mode. Poll SENDOK here. */
        setSn_DIPR(socket_id, address);
        setSn_DPORT(socket_id, port);
        wiz_send_data(socket_id, data, (uint16_t)reply.length);
        setSn_CR(socket_id, Sn_CR_SEND);
        udp_sending = true;
    }
}

void vxi11_poll(uint8_t callback_socket)
{
    if (!running) {
        interrupt.socket = callback_socket;
        running = true;
    }
    const uint32_t now = HAL_GetTick();
    poll_udp(now);
    for (unsigned i = 0; i < sizeof(servers) / sizeof(servers[0]); ++i) {
        poll_tcp(&servers[i], now);
    }
    poll_interrupt();
}

bool vxi11_reply_sending(ScpiSession session)
{
    if (session.endpoint != NULL) {
        for (unsigned i = 0; i < sizeof(servers) / sizeof(servers[0]); ++i) {
            const TcpRpcServer *server = &servers[i];
            if (server->program == VXI_CORE_PROGRAM && server->reply_length != 0 &&
                vxi11_core_has_session(server->connection, session)) {
                return true;
            }
        }
    }
    return false;
}

void vxi11_stop(void)
{
    if (!running) {
        return;
    }
    for (unsigned i = 0; i < sizeof(servers) / sizeof(servers[0]); ++i) {
        close_tcp(&servers[i]);
    }
    vxi11_interrupt_close(interrupt.owner);
    close(PORTMAP_UDP_SOCKET);
    udp_sending = false;
    meter_task_set_remote(false);
    running = false;
}
