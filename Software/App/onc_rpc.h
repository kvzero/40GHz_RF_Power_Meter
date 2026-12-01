#ifndef ONC_RPC_H
#define ONC_RPC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    RPC_VERSION = 2,
    RPC_MAX_AUTH = 400,
    RPC_RECORD_CAPACITY = 2048,
    RPC_SUCCESS = 0,
    RPC_PROG_UNAVAIL = 1,
    RPC_PROG_MISMATCH = 2,
    RPC_PROC_UNAVAIL = 3,
    RPC_GARBAGE_ARGS = 4,
    RPC_AUTH_BADCRED = 1,
    RPC_AUTH_BADVERF = 3,
};

typedef struct {
    const uint8_t *data;
    size_t length;
    size_t position;
    bool valid;
} XdrReader;

typedef struct {
    uint8_t *data;
    size_t capacity;
    size_t length;
    bool valid;
} XdrWriter;

typedef struct {
    uint32_t xid;
    uint32_t program;
    uint32_t version;
    uint32_t procedure;
    XdrReader args;
} RpcCall;

typedef enum {
    RPC_CALL_OK,
    RPC_CALL_IGNORE,
    RPC_CALL_BAD_VERSION,
    RPC_CALL_BAD_ARGS,
    RPC_CALL_BAD_CREDENTIALS,
    RPC_CALL_BAD_VERIFIER,
} RpcCallResult;

typedef struct {
    uint8_t data[RPC_RECORD_CAPACITY];
    uint32_t marker;
    uint32_t remaining;
    uint16_t length;
    uint8_t marker_bytes;
    bool last_fragment;
    bool ready;
    bool invalid;
} RpcRecord;

uint32_t xdr_u32(XdrReader *reader);
const uint8_t *xdr_opaque(XdrReader *reader, uint32_t *length);
bool xdr_finished(const XdrReader *reader);
void xdr_put_u32(XdrWriter *writer, uint32_t value);
void xdr_put_opaque(XdrWriter *writer, const void *data, uint32_t length);

RpcCallResult rpc_decode_call(RpcCall *call, const uint8_t *data, size_t length);
void rpc_accept(XdrWriter *writer, uint32_t xid, uint32_t code);
void rpc_reject_version(XdrWriter *writer, uint32_t xid);
void rpc_reject_auth(XdrWriter *writer, uint32_t xid, uint32_t reason);
void rpc_encode_call(XdrWriter *writer, uint32_t xid, uint32_t program, uint32_t version,
                     uint32_t procedure);

/** Consume only through the end of the current record, retaining partial fragments. */
size_t rpc_record_feed(RpcRecord *record, const uint8_t *data, size_t length);
void rpc_record_reset(RpcRecord *record);
void rpc_record_header(uint8_t *data, uint32_t payload_length);

#endif
