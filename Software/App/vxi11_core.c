#include "vxi11_core.h"
#include "meter_task.h"
#include "scpi_engine.h"
#include <string.h>

/* VXI-11 Revision 1.0, sections B.5 and B.6. */
enum {
    VXI_LINKS = 2,
    VXI_CREATE_LINK = 10, VXI_WRITE, VXI_READ, VXI_READ_STB, VXI_TRIGGER,
    VXI_CLEAR, VXI_REMOTE, VXI_LOCAL, VXI_LOCK, VXI_UNLOCK, VXI_ENABLE_SRQ,
    VXI_DOCMD = 22, VXI_DESTROY_LINK, VXI_CREATE_INTR = 25, VXI_DESTROY_INTR,
    VXI_OK = 0, VXI_DEVICE_NOT_ACCESSIBLE = 3, VXI_INVALID_LINK = 4,
    VXI_PARAMETER_ERROR = 5, VXI_NO_CHANNEL = 6, VXI_UNSUPPORTED = 8,
    VXI_NO_RESOURCES = 9, VXI_LOCKED = 11, VXI_NO_LOCK = 12,
    VXI_IO_TIMEOUT = 15, VXI_ABORTED = 23,
    VXI_WAIT_LOCK = 1, VXI_END = 8, VXI_TERM_CHAR_SET = 0x80,
    VXI_REASON_COUNT = 1, VXI_REASON_CHAR = 2, VXI_REASON_END = 4,
};

typedef struct {
    uint32_t id;
    unsigned connection;
    ScpiEndpoint endpoint;
    ScpiReply reply;
    uint16_t reply_offset;
    uint16_t input_length;
    char input[SCPI_PROGRAM_CAPACITY];
    bool waiting;
    bool input_overrun;
    bool srq_enabled;
    uint8_t handle_length;
    uint8_t handle[VXI_SRQ_HANDLE_CAPACITY];
    uint32_t service_seen;
} Link;

typedef struct {
    uint32_t link;
    uint32_t started;
    uint32_t io_started;
    uint16_t written;
    bool in_io;
    bool aborted;
} PendingCall;

typedef struct {
    uint32_t error;
    uint32_t value;
    uint32_t reason;
    const uint8_t *data;
    uint32_t length;
} DeviceResult;

static Link links[VXI_LINKS];
static PendingCall pending_calls[VXI_CORE_CONNECTIONS];
static uint32_t next_link;
static uint32_t lock_owner;

static Link *find_link(uint32_t id)
{
    if (id != 0) {
        for (unsigned i = 0; i < VXI_LINKS; ++i) {
            if (links[i].id == id) {
                return &links[i];
            }
        }
    }
    return NULL;
}

static void clear_io(Link *link)
{
    scpi_endpoint_reset(&link->endpoint);
    link->reply.length = 0;
    link->reply_offset = 0;
    link->input_length = 0;
    link->input_overrun = false;
    link->waiting = false;
}

static void destroy_link(Link *link)
{
    if (lock_owner == link->id) {
        lock_owner = 0;
    }
    clear_io(link);
    link->srq_enabled = false;
    link->id = 0;
}

void vxi11_core_begin(unsigned connection, uint32_t now)
{
    pending_calls[connection] = (PendingCall){ .started = now };
}

void vxi11_core_closed(unsigned connection)
{
    for (unsigned i = 0; i < VXI_LINKS; ++i) {
        if (links[i].id != 0 && links[i].connection == connection) {
            destroy_link(&links[i]);
        }
    }
    vxi11_core_begin(connection, 0);
}

bool vxi11_core_has_session(unsigned connection, ScpiSession session)
{
    for (unsigned i = 0; i < VXI_LINKS; ++i) {
        if (links[i].id != 0 && links[i].connection == connection &&
            session.endpoint == &links[i].endpoint) {
            return scpi_session_is_open(session);
        }
    }
    return false;
}

uint32_t vxi11_core_abort(uint32_t id)
{
    Link *link = find_link(id);
    if (link == NULL) {
        return VXI_INVALID_LINK;
    }
    PendingCall *pending = &pending_calls[link->connection];
    if (pending->link == id) {
        pending->aborted = true;
    }
    return VXI_OK;
}

static void reset_service_sequence(Link *link)
{
    const ScpiStatusByte status = scpi_status_byte(false);
    link->service_seen = status.service_sequence - (status.requesting_service ? 1U : 0U);
}

bool vxi11_core_service_request(unsigned connection, VxiServiceRequest *request)
{
    const uint32_t sequence = scpi_status_byte(false).service_sequence;
    for (unsigned i = 0; i < VXI_LINKS; ++i) {
        Link *link = &links[i];
        if (link->id != 0 && link->connection == connection && link->srq_enabled &&
            link->service_seen != sequence) {
            *request = (VxiServiceRequest){ link->id, sequence, link->handle, link->handle_length };
            return true;
        }
    }
    return false;
}

void vxi11_core_service_sent(const VxiServiceRequest *request)
{
    Link *link = find_link(request->link);
    if (link != NULL) {
        link->service_seen = request->sequence;
    }
}

static bool make_link(unsigned connection, PendingCall *pending, XdrReader *args,
                      DeviceResult *result, uint32_t now)
{
    xdr_u32(args); /* clientId is advisory. */
    const uint32_t lock = xdr_u32(args);
    const uint32_t wait = xdr_u32(args);
    uint32_t name_length;
    const uint8_t *name = xdr_opaque(args, &name_length);
    if (lock > 1) {
        args->valid = false;
    }
    if (!xdr_finished(args)) {
        return true;
    }
    if (name_length != 5 || memcmp(name, "inst0", 5) != 0) {
        result->error = VXI_DEVICE_NOT_ACCESSIBLE;
        return true;
    }
    if (lock && lock_owner != 0) {
        result->error = VXI_LOCKED;
        return now - pending->started >= wait;
    }
    for (unsigned i = 0; i < VXI_LINKS; ++i) {
        Link *link = &links[i];
        if (link->id == 0) {
            do {
                ++next_link;
            } while (next_link == 0 || find_link(next_link) != NULL);
            link->id = next_link;
            link->connection = connection;
            result->value = link->id;
            if (lock) {
                lock_owner = link->id;
            }
            return true;
        }
    }
    result->error = VXI_NO_RESOURCES;
    return true;
}

static void take_reply(Link *link)
{
    if (link->waiting && scpi_take_reply(&link->endpoint, &link->reply)) {
        link->waiting = false;
    }
}

static bool wait_for_io(PendingCall *pending, DeviceResult *result,
                        uint32_t now, uint32_t timeout)
{
    if (now - pending->io_started < timeout) {
        return false;
    }
    result->error = VXI_IO_TIMEOUT;
    return true;
}

static bool device_write(Link *link, PendingCall *pending, DeviceResult *result,
                         const uint8_t *data, uint32_t length, uint32_t flags,
                         uint32_t now, uint32_t timeout)
{
    if (length > SCPI_PROGRAM_CAPACITY) {
        result->error = VXI_PARAMETER_ERROR;
        return true;
    }
    if (length == 0) {
        return true;
    }
    while (pending->written < length) {
        result->value = pending->written;
        take_reply(link);
        if (link->waiting || link->reply.length != 0) {
            return wait_for_io(pending, result, now, timeout);
        }
        const uint8_t *start = data + pending->written;
        const uint32_t remaining = length - pending->written;
        const uint8_t *lf = memchr(start, '\n', remaining);
        const uint16_t count = lf ? (uint16_t)(lf - start + 1) : (uint16_t)remaining;
        const bool end = lf != NULL || (flags & VXI_END);
        const bool overrun = link->input_overrun || count > sizeof(link->input) - link->input_length;
        if (!overrun) {
            memcpy(link->input + link->input_length, start, count);
        }
        /* Consume oversized text programs through their terminator. */
        if (end) {
            const bool queued = overrun ? scpi_submit_overrun(&link->endpoint) :
                                scpi_submit(&link->endpoint, link->input,
                                            (uint16_t)(link->input_length + count));
            if (!queued) {
                return wait_for_io(pending, result, now, timeout);
            }
            link->waiting = true;
            link->input_length = 0;
            link->input_overrun = false;
        } else {
            link->input_overrun = overrun;
            if (!overrun) {
                link->input_length += count;
            }
        }
        pending->written += count;
    }
    result->value = length;
    return true;
}

static bool device_read(Link *link, PendingCall *pending, DeviceResult *result,
                        uint32_t requested, uint32_t flags, uint8_t term_char,
                        uint32_t now, uint32_t timeout)
{
    if (requested == 0) {
        result->reason = VXI_REASON_COUNT;
        return true;
    }
    take_reply(link);
    if (link->reply.length == 0) {
        return wait_for_io(pending, result, now, timeout);
    }
    const uint16_t remaining = link->reply.length - link->reply_offset;
    const uint8_t *data = (const uint8_t *)link->reply.data + link->reply_offset;
    uint32_t count = remaining < requested ? remaining : requested;
    if (flags & VXI_TERM_CHAR_SET) {
        const uint8_t *term = memchr(data, term_char, count);
        if (term != NULL) {
            count = (uint32_t)(term - data) + 1;
            result->reason |= VXI_REASON_CHAR;
        }
    }
    if (count == requested) {
        result->reason |= VXI_REASON_COUNT;
    }
    link->reply_offset += (uint16_t)count;
    if (link->reply_offset == link->reply.length) {
        result->reason |= VXI_REASON_END;
        link->reply_offset = 0;
        link->reply.length = 0;
        scpi_reply_consumed(&link->endpoint);
    }
    result->data = data;
    result->length = count;
    return true;
}

static bool simple_link_call(uint32_t procedure, Link *link, XdrReader *args,
                             DeviceResult *result)
{
    if (procedure == VXI_ENABLE_SRQ) {
        const uint32_t enable = xdr_u32(args);
        uint32_t length;
        const uint8_t *handle = xdr_opaque(args, &length);
        if (enable > 1 || length > VXI_SRQ_HANDLE_CAPACITY) {
            args->valid = false;
        }
        if (xdr_finished(args) && link != NULL) {
            link->srq_enabled = enable != 0;
            link->handle_length = (uint8_t)length;
            memcpy(link->handle, handle, length);
            reset_service_sequence(link);
        }
    } else if (xdr_finished(args) && link != NULL) {
        if (procedure == VXI_DESTROY_LINK) {
            destroy_link(link);
        } else if (lock_owner == link->id) {
            lock_owner = 0;
        } else {
            result->error = VXI_NO_LOCK;
        }
    }
    if (link == NULL) {
        result->error = VXI_INVALID_LINK;
    }
    return true;
}

static bool locked_link_call(uint32_t procedure, Link *link, PendingCall *pending,
                             XdrReader *args, DeviceResult *result, uint32_t now)
{
    uint32_t requested = 0;
    uint32_t flags;
    uint32_t io_timeout = 0;
    uint32_t lock_timeout;
    uint32_t term = 0;
    uint32_t length = 0;
    const uint8_t *data = NULL;
    if (procedure == VXI_WRITE || procedure == VXI_READ) {
        if (procedure == VXI_READ) {
            requested = xdr_u32(args);
        }
        io_timeout = xdr_u32(args);
        lock_timeout = xdr_u32(args);
        flags = xdr_u32(args);
        if (procedure == VXI_READ) {
            term = xdr_u32(args);
        } else {
            data = xdr_opaque(args, &length);
        }
    } else {
        flags = xdr_u32(args);
        lock_timeout = xdr_u32(args);
        if (procedure != VXI_LOCK) {
            io_timeout = xdr_u32(args);
        }
        if (procedure == VXI_DOCMD) {
            xdr_u32(args); /* command */
            if (xdr_u32(args) > 1) {
                args->valid = false;
            }
            xdr_u32(args); /* data size */
            xdr_opaque(args, &length);
        }
    }
    if (!xdr_finished(args)) {
        return true;
    }
    if (link == NULL) {
        result->error = VXI_INVALID_LINK;
        return true;
    }
    pending->link = link->id;
    if (pending->aborted) {
        result->error = VXI_ABORTED;
        result->value = pending->written;
        return true;
    }
    if (!pending->in_io && lock_owner != 0 && lock_owner != link->id) {
        result->error = VXI_LOCKED;
        return !(flags & VXI_WAIT_LOCK) || now - pending->started >= lock_timeout;
    }
    if (!pending->in_io) {
        pending->in_io = true;
        pending->io_started = now;
    }
    switch (procedure) {
    case VXI_WRITE:
        return device_write(link, pending, result, data, length, flags, now, io_timeout);
    case VXI_READ:
        return device_read(link, pending, result, requested, flags, (uint8_t)term, now, io_timeout);
    case VXI_READ_STB:
        result->value = scpi_status_byte(true).byte;
        break;
    case VXI_CLEAR:
        for (unsigned i = 0; i < VXI_LINKS; ++i) {
            if (links[i].id != 0) {
                clear_io(&links[i]);
            }
        }
        break;
    case VXI_REMOTE:
        meter_task_set_remote(true);
        break;
    case VXI_LOCAL:
        meter_task_set_remote(false);
        break;
    case VXI_LOCK:
        lock_owner = link->id;
        break;
    case VXI_TRIGGER:
    case VXI_DOCMD:
        result->error = VXI_UNSUPPORTED;
        break;
    }
    return true;
}

static bool interrupt_call(unsigned connection, uint32_t procedure, XdrReader *args,
                           DeviceResult *result, uint32_t now)
{
    if (procedure == VXI_DESTROY_INTR) {
        if (xdr_finished(args) && !vxi11_interrupt_close(connection)) {
            result->error = VXI_NO_CHANNEL;
        }
        return true;
    }
    const uint32_t ip = xdr_u32(args);
    const uint32_t port = xdr_u32(args);
    const uint32_t program = xdr_u32(args);
    const uint32_t version = xdr_u32(args);
    const uint32_t family = xdr_u32(args);
    if (!xdr_finished(args)) {
        return true;
    }
    if (family != 0 || program != VXI_INTERRUPT_PROGRAM || version != VXI_VERSION) {
        result->error = VXI_UNSUPPORTED;
    } else if (ip == 0 || port == 0 || port > UINT16_MAX) {
        result->error = VXI_NO_CHANNEL;
    } else {
        const int error = vxi11_interrupt_open(connection, ip, (uint16_t)port, now);
        if (error < 0) {
            return false;
        }
        result->error = (uint32_t)error;
        if (error == VXI_OK) {
            const uint32_t sequence = scpi_status_byte(false).service_sequence;
            for (unsigned i = 0; i < VXI_LINKS; ++i) {
                if (links[i].id != 0 && links[i].connection == connection) {
                    links[i].service_seen = sequence;
                }
            }
        }
    }
    return true;
}

bool vxi11_core_dispatch(unsigned connection, const RpcCall *call, XdrWriter *reply,
                         uint32_t now)
{
    PendingCall *pending = &pending_calls[connection];
    XdrReader args = call->args;
    DeviceResult result = { 0 };
    const uint32_t procedure = call->procedure;
    bool done;
    if (procedure == 0) {
        rpc_accept(reply, call->xid, xdr_finished(&args) ? RPC_SUCCESS : RPC_GARBAGE_ARGS);
        return true;
    }
    if (procedure == VXI_CREATE_LINK) {
        done = make_link(connection, pending, &args, &result, now);
    } else if (procedure == VXI_CREATE_INTR || procedure == VXI_DESTROY_INTR) {
        done = interrupt_call(connection, procedure, &args, &result, now);
    } else if ((procedure >= VXI_WRITE && procedure <= VXI_ENABLE_SRQ) ||
               procedure == VXI_DOCMD || procedure == VXI_DESTROY_LINK) {
        Link *link = find_link(xdr_u32(&args));
        if (link != NULL && link->connection != connection) {
            link = NULL;
        }
        if (procedure == VXI_UNLOCK || procedure == VXI_ENABLE_SRQ ||
            procedure == VXI_DESTROY_LINK) {
            done = simple_link_call(procedure, link, &args, &result);
        } else {
            done = locked_link_call(procedure, link, pending, &args, &result, now);
        }
    } else {
        rpc_accept(reply, call->xid, RPC_PROC_UNAVAIL);
        return true;
    }
    if (!done) {
        return false;
    }
    pending->link = 0;
    if (!xdr_finished(&args)) {
        rpc_accept(reply, call->xid, RPC_GARBAGE_ARGS);
        return true;
    }

    rpc_accept(reply, call->xid, RPC_SUCCESS);
    xdr_put_u32(reply, result.error);
    switch (procedure) {
    case VXI_CREATE_LINK:
        xdr_put_u32(reply, result.value);
        xdr_put_u32(reply, result.error == VXI_OK ? VXI_ABORT_PORT : 0);
        xdr_put_u32(reply, result.error == VXI_OK ? SCPI_PROGRAM_CAPACITY : 0);
        break;
    case VXI_WRITE:
    case VXI_READ_STB:
        xdr_put_u32(reply, result.value);
        break;
    case VXI_READ:
        xdr_put_u32(reply, result.reason);
        xdr_put_opaque(reply, result.data, result.length);
        break;
    case VXI_DOCMD:
        xdr_put_opaque(reply, NULL, 0);
        break;
    }
    return true;
}
