#include "scpi_engine.h"
#include "FreeRTOS.h"
#include "cmsis_os2.h"
#include "main.h"
#include "scpi_commands.h"
#include "task.h"
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

enum {
    SCPI_REQUEST_DEPTH = 4,
    SCPI_ERROR_DEPTH = 30,
    SCPI_STACK_BYTES = 3072,
};

typedef struct {
    ScpiEndpoint *endpoint;
    uint32_t session;
    uint16_t length;
    int16_t transport_error;
    char message[SCPI_PROGRAM_CAPACITY + 1];
} ScpiRequest;

static osMessageQueueId_t requests;
/* The worker owns the parser and the instrument-wide SCPI error queue. */
static scpi_t parser;
static scpi_error_t errors[SCPI_ERROR_DEPTH];
static ScpiReply output;
static bool output_overflow;
static char serial[25];

void scpi_endpoint_reset(ScpiEndpoint *endpoint)
{
    taskENTER_CRITICAL();
    ++endpoint->session;
    endpoint->reply_ready = false;
    taskEXIT_CRITICAL();
}

static bool enqueue(ScpiEndpoint *endpoint, const char *message, uint16_t length, int16_t error)
{
    ScpiRequest request;
    request.endpoint = endpoint;
    request.length = length;
    request.transport_error = error;
    taskENTER_CRITICAL();
    request.session = endpoint->session;
    taskEXIT_CRITICAL();
    if (length != 0) {
        memcpy(request.message, message, length);
    }
    request.message[length] = '\0';
    return osMessageQueuePut(requests, &request, 0, 0) == osOK;
}

bool scpi_submit(ScpiEndpoint *endpoint, const char *message, uint16_t length)
{
    return length <= SCPI_PROGRAM_CAPACITY && enqueue(endpoint, message, length, 0);
}

bool scpi_submit_overrun(ScpiEndpoint *endpoint)
{
    return enqueue(endpoint, NULL, 0, SCPI_ERROR_INPUT_BUFFER_OVERRUN);
}

bool scpi_take_reply(ScpiEndpoint *endpoint, ScpiReply *reply)
{
    taskENTER_CRITICAL();
    const bool ready = endpoint->reply_ready;
    if (ready) {
        reply->length = endpoint->reply.length;
        memcpy(reply->data, endpoint->reply.data, reply->length);
        endpoint->reply_ready = false;
    }
    taskEXIT_CRITICAL();
    return ready;
}

static size_t write_reply(scpi_t *context, const char *data, size_t length)
{
    (void)context;
    if (output_overflow || length > sizeof(output.data) - output.length) {
        output_overflow = true;
        return 0;
    }
    memcpy(output.data + output.length, data, length);
    output.length += (uint16_t)length;
    return length;
}

static bool session_matches(const ScpiRequest *request)
{
    taskENTER_CRITICAL();
    const bool matches = request->endpoint->session == request->session;
    taskEXIT_CRITICAL();
    return matches;
}

static void finish_request(const ScpiRequest *request)
{
    ScpiEndpoint *endpoint = request->endpoint;
    taskENTER_CRITICAL();
    /* Check the session again after execution so a reconnect cannot inherit the old reply. */
    if (endpoint->session == request->session) {
        endpoint->reply.length = output.length;
        memcpy(endpoint->reply.data, output.data, output.length);
        endpoint->reply_ready = true;
    }
    taskEXIT_CRITICAL();
}

static void run_scpi(void *argument)
{
    (void)argument;
    static scpi_interface_t interface = { .write = write_reply };
    ScpiRequest request;
    SCPI_Init(&parser, scpi_commands, &interface, scpi_meter_units,
              "KVZERO", "40GHz RF Power Meter", serial, "0.1.0",
              request.message, sizeof(request.message), errors, SCPI_ERROR_DEPTH);
    for (;;) {
        if (osMessageQueueGet(requests, &request, NULL, osWaitForever) != osOK ||
            !session_matches(&request)) {
            continue;
        }

        output.length = 0;
        output_overflow = false;
        if (request.transport_error != 0) {
            SCPI_ErrorPush(&parser, request.transport_error);
        } else {
            SCPI_Parse(&parser, request.message, request.length);
        }
        if (output_overflow) {
            output.length = 0;
            SCPI_ErrorPush(&parser, SCPI_ERROR_QUERY_ERROR);
        }
        finish_request(&request);
    }
}

void scpi_engine_create(void)
{
    static const osThreadAttr_t attributes = {
        .name = "scpi",
        .stack_size = SCPI_STACK_BYTES,
        .priority = osPriorityNormal,
    };
    snprintf(serial, sizeof(serial), "%08" PRIX32 "%08" PRIX32 "%08" PRIX32,
             HAL_GetUIDw0(), HAL_GetUIDw1(), HAL_GetUIDw2());
    requests = osMessageQueueNew(SCPI_REQUEST_DEPTH, sizeof(ScpiRequest), NULL);
    if (requests == NULL || osThreadNew(run_scpi, NULL, &attributes) == NULL) {
        Error_Handler();
    }
}
