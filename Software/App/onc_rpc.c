#include "onc_rpc.h"
#include <string.h>

enum { RPC_CALL = 0, RPC_REPLY = 1, RPC_ACCEPTED = 0, RPC_DENIED = 1, RPC_AUTH_NONE = 0 };
enum { RPC_AUTH_SYS = 1, RPC_MISMATCH = 0, RPC_AUTH_ERROR = 1 };
#define RPC_LAST_FRAGMENT UINT32_C(0x80000000)

uint32_t xdr_u32(XdrReader *reader)
{
    if (!reader->valid || reader->length - reader->position < 4) {
        reader->valid = false;
        return 0;
    }
    const uint8_t *p = reader->data + reader->position;
    reader->position += 4;
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

const uint8_t *xdr_opaque(XdrReader *reader, uint32_t *length)
{
    *length = xdr_u32(reader);
    const size_t padding = (4U - (*length & 3U)) & 3U;
    const size_t available = reader->length - reader->position;
    if (!reader->valid || *length > available || padding > available - *length) {
        reader->valid = false;
        *length = 0;
        return NULL;
    }
    const uint8_t *value = reader->data + reader->position;
    /* NI-VISA can send nonzero padding. It is outside the opaque value. */
    reader->position += *length + padding;
    return value;
}

bool xdr_finished(const XdrReader *reader)
{
    return reader->valid && reader->position == reader->length;
}

void xdr_put_u32(XdrWriter *writer, uint32_t value)
{
    if (!writer->valid || writer->capacity - writer->length < 4) {
        writer->valid = false;
        return;
    }
    uint8_t *p = writer->data + writer->length;
    p[0] = (uint8_t)(value >> 24);
    p[1] = (uint8_t)(value >> 16);
    p[2] = (uint8_t)(value >> 8);
    p[3] = (uint8_t)value;
    writer->length += 4;
}

void xdr_put_opaque(XdrWriter *writer, const void *data, uint32_t length)
{
    xdr_put_u32(writer, length);
    const size_t padding = (4U - (length & 3U)) & 3U;
    const size_t available = writer->capacity - writer->length;
    if (!writer->valid || length > available || padding > available - length) {
        writer->valid = false;
        return;
    }
    if (length != 0) {
        memcpy(writer->data + writer->length, data, length);
    }
    writer->length += length;
    memset(writer->data + writer->length, 0, padding);
    writer->length += padding;
}

static bool auth_sys_valid(const uint8_t *data, uint32_t length)
{
    XdrReader args = { data, length, 0, true };
    uint32_t name_length;
    xdr_u32(&args); /* stamp */
    xdr_opaque(&args, &name_length);
    xdr_u32(&args); /* uid */
    xdr_u32(&args); /* gid */
    const uint32_t groups = xdr_u32(&args);
    return args.valid && name_length <= 255 && groups <= 16 &&
           args.length - args.position == groups * 4;
}

RpcCallResult rpc_decode_call(RpcCall *call, const uint8_t *data, size_t length)
{
    XdrReader reader = { data, length, 0, true };
    call->xid = xdr_u32(&reader);
    const uint32_t kind = xdr_u32(&reader);
    if (!reader.valid || kind != RPC_CALL) {
        return RPC_CALL_IGNORE;
    }
    if (xdr_u32(&reader) != RPC_VERSION) {
        return reader.valid ? RPC_CALL_BAD_VERSION : RPC_CALL_BAD_ARGS;
    }
    call->program = xdr_u32(&reader);
    call->version = xdr_u32(&reader);
    call->procedure = xdr_u32(&reader);
    if (!reader.valid) {
        return RPC_CALL_BAD_ARGS;
    }
    uint32_t auth_length;
    const uint32_t flavor = xdr_u32(&reader);
    const uint8_t *auth = xdr_opaque(&reader, &auth_length);
    /* AUTH_SYS supplies advisory identity. VXI-11 does not authenticate users. */
    if (!reader.valid || auth_length > RPC_MAX_AUTH ||
        !((flavor == RPC_AUTH_NONE && auth_length == 0) ||
          (flavor == RPC_AUTH_SYS && auth_sys_valid(auth, auth_length)))) {
        return RPC_CALL_BAD_CREDENTIALS;
    }
    const uint32_t verifier = xdr_u32(&reader);
    xdr_opaque(&reader, &auth_length);
    if (!reader.valid || verifier != RPC_AUTH_NONE || auth_length != 0) {
        return RPC_CALL_BAD_VERIFIER;
    }
    call->args = reader;
    return RPC_CALL_OK;
}

void rpc_accept(XdrWriter *writer, uint32_t xid, uint32_t code)
{
    xdr_put_u32(writer, xid);
    xdr_put_u32(writer, RPC_REPLY);
    xdr_put_u32(writer, RPC_ACCEPTED);
    xdr_put_u32(writer, RPC_AUTH_NONE);
    xdr_put_u32(writer, 0);
    xdr_put_u32(writer, code);
}

void rpc_reject_version(XdrWriter *writer, uint32_t xid)
{
    xdr_put_u32(writer, xid);
    xdr_put_u32(writer, RPC_REPLY);
    xdr_put_u32(writer, RPC_DENIED);
    xdr_put_u32(writer, RPC_MISMATCH);
    xdr_put_u32(writer, RPC_VERSION);
    xdr_put_u32(writer, RPC_VERSION);
}

void rpc_reject_auth(XdrWriter *writer, uint32_t xid, uint32_t reason)
{
    xdr_put_u32(writer, xid);
    xdr_put_u32(writer, RPC_REPLY);
    xdr_put_u32(writer, RPC_DENIED);
    xdr_put_u32(writer, RPC_AUTH_ERROR);
    xdr_put_u32(writer, reason);
}

void rpc_encode_call(XdrWriter *writer, uint32_t xid, uint32_t program, uint32_t version,
                     uint32_t procedure)
{
    xdr_put_u32(writer, xid);
    xdr_put_u32(writer, RPC_CALL);
    xdr_put_u32(writer, RPC_VERSION);
    xdr_put_u32(writer, program);
    xdr_put_u32(writer, version);
    xdr_put_u32(writer, procedure);
    for (unsigned auth = 0; auth < 2; ++auth) {
        xdr_put_u32(writer, RPC_AUTH_NONE);
        xdr_put_u32(writer, 0);
    }
}

size_t rpc_record_feed(RpcRecord *record, const uint8_t *data, size_t length)
{
    size_t used = 0;
    while (used < length && !record->ready && !record->invalid) {
        if (record->remaining == 0) {
            record->marker = (record->marker << 8) | data[used++];
            if (++record->marker_bytes != 4) {
                continue;
            }
            record->last_fragment = (record->marker & RPC_LAST_FRAGMENT) != 0;
            record->remaining = record->marker & ~RPC_LAST_FRAGMENT;
            record->marker_bytes = 0;
            record->marker = 0;
            if (record->remaining > sizeof(record->data) - record->length) {
                record->invalid = true;
            }
        } else {
            const size_t available = length - used;
            const size_t count = available < record->remaining ? available : record->remaining;
            memcpy(record->data + record->length, data + used, count);
            record->length += (uint16_t)count;
            record->remaining -= count;
            used += count;
        }
        record->ready = record->remaining == 0 && record->last_fragment;
    }
    return used;
}

void rpc_record_reset(RpcRecord *record)
{
    record->marker = 0;
    record->remaining = 0;
    record->length = 0;
    record->marker_bytes = 0;
    record->last_fragment = false;
    record->ready = false;
    record->invalid = false;
}

void rpc_record_header(uint8_t *data, uint32_t payload_length)
{
    XdrWriter writer = { data, 4, 0, true };
    xdr_put_u32(&writer, RPC_LAST_FRAGMENT | payload_length);
}
