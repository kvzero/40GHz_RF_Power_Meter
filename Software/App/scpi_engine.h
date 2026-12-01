#ifndef SCPI_ENGINE_H
#define SCPI_ENGINE_H

#include <stdbool.h>
#include <stdint.h>

enum {
    SCPI_PROGRAM_CAPACITY = 256,
    SCPI_REPLY_CAPACITY = 512,
};

typedef struct {
    uint16_t length;
    char data[SCPI_REPLY_CAPACITY];
} ScpiReply;

/** Zero-initialize transport-owned storage and keep it alive for the SCPI worker's lifetime. */
typedef struct {
    uint32_t session;
    bool reply_ready;
    ScpiReply reply;
} ScpiEndpoint;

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

#endif
