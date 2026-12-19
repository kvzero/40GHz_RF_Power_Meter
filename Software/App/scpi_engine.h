#ifndef SCPI_ENGINE_H
#define SCPI_ENGINE_H

#include <stdbool.h>
#include <stdint.h>

enum {
    SCPI_PROGRAM_CAPACITY = 1024,
    SCPI_REPLY_CAPACITY = 512,
};

typedef struct {
    uint16_t length;
    char data[SCPI_REPLY_CAPACITY];
} ScpiReply;

/** Zero-initialize transport-owned storage and keep it alive for the SCPI worker's lifetime. */
typedef struct {
    uint32_t session;
    uint32_t submitted_program;
    uint32_t completed_program;
    uint32_t reply_started_ms;
    bool reply_ready;
    bool output_pending;
    ScpiReply reply;
} ScpiEndpoint;

/** The identity of one transport session, including reuse of the endpoint. */
typedef struct {
    const ScpiEndpoint *endpoint;
    uint32_t generation;
} ScpiSession;

/** Delays a connection change until the initiating program and its reply are complete. */
typedef struct {
    ScpiSession session;
    uint32_t program;
} ScpiReplyFence;

ScpiSession scpi_request_session(void);
bool scpi_session_is_open(ScpiSession session);
ScpiReplyFence scpi_request_reply_fence(void);
bool scpi_reply_waiting(ScpiReplyFence fence);

void scpi_engine_create(void);

/**
 * Invalidate the previous session and its reply when reusing an endpoint.
 * A command already executing may still take effect.
 */
void scpi_endpoint_reset(ScpiEndpoint *endpoint);

/**
 * Queue one complete program message. Retry on queue saturation.
 * After a successful submission, take its completion before submitting again on this endpoint.
 */
bool scpi_submit(ScpiEndpoint *endpoint, const char *message, uint16_t length);

/** Queue an oversized message error with the same completion rules as scpi_submit(). */
bool scpi_submit_overrun(ScpiEndpoint *endpoint);

/** Take the result of a completed request. An empty reply completes a write command. */
bool scpi_take_reply(ScpiEndpoint *endpoint, ScpiReply *reply);

/** Clear Message Available for an endpoint after its transport delivers the reply. */
void scpi_reply_consumed(ScpiEndpoint *endpoint);

typedef struct {
    uint8_t byte;
    bool requesting_service;
    uint32_t service_sequence;
} ScpiStatusByte;

/** Read the instrument status. A serial poll consumes the RQS latch. */
ScpiStatusByte scpi_status_byte(bool serial_poll);

/** True when the worker's current command has lost its original transport session. */
bool scpi_request_cancelled(void);

#endif
