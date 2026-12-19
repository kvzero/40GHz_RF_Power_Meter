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
    SCPI_RECONNECT_REPLY_TIMEOUT_MS = 2000,
};

typedef struct {
    ScpiEndpoint *endpoint;
    uint32_t session;
    uint32_t program;
    uint16_t length;
    int16_t transport_error;
    char message[SCPI_PROGRAM_CAPACITY + 1];
} ScpiRequest;

static osMessageQueueId_t requests;
/* Producers reserve a slot before copying. The queue preserves submission order. */
static ScpiRequest request_slots[SCPI_REQUEST_DEPTH];
static unsigned reserved_slots;
static ScpiRequest current_request;
/* The worker owns the parser and the instrument-wide SCPI error queue. */
static scpi_t parser;
static scpi_error_t errors[SCPI_ERROR_DEPTH];
static ScpiReply output;
static bool output_overflow;
static char serial[25];

static ScpiStatusByte status;
static uint8_t status_base;
static uint8_t status_enable;
static unsigned pending_outputs;

static void update_status(void)
{
    const uint8_t conditions = status_base | (pending_outputs != 0 ? STB_MAV : 0);
    const bool service = (conditions & status_enable) != 0;
    if (service && !(status.byte & STB_SRQ)) {
        ++status.service_sequence;
        status.requesting_service = true;
    } else if (!service) {
        status.requesting_service = false;
    }
    status.byte = conditions | (service ? STB_SRQ : 0);
}

void scpi_engine_sync_status(scpi_t *context)
{
    taskENTER_CRITICAL();
    status_base = SCPI_RegGet(context, SCPI_REG_STB) & ~(STB_MAV | STB_SRQ | STB_ESR);
    /* ESE changes also affect ESB when an event is already latched. */
    if (SCPI_RegGet(context, SCPI_REG_ESR) & SCPI_RegGet(context, SCPI_REG_ESE)) {
        status_base |= STB_ESR;
    }
    status_enable = SCPI_RegGet(context, SCPI_REG_SRE) & ~STB_SRQ;
    update_status();
    taskEXIT_CRITICAL();
}

ScpiStatusByte scpi_status_byte(bool serial_poll)
{
    taskENTER_CRITICAL();
    ScpiStatusByte snapshot = status;
    if (serial_poll) {
        snapshot.byte = (snapshot.byte & ~STB_SRQ) |
                        (snapshot.requesting_service ? STB_SRQ : 0);
        status.requesting_service = false;
    }
    taskEXIT_CRITICAL();
    return snapshot;
}

static void set_output_pending(ScpiEndpoint *endpoint, bool pending)
{
    if (endpoint->output_pending != pending) {
        endpoint->output_pending = pending;
        if (pending) {
            ++pending_outputs;
        } else {
            --pending_outputs;
        }
        update_status();
    }
}

void scpi_endpoint_reset(ScpiEndpoint *endpoint)
{
    taskENTER_CRITICAL();
    ++endpoint->session;
    endpoint->reply_ready = false;
    set_output_pending(endpoint, false);
    taskEXIT_CRITICAL();
}

static bool enqueue(ScpiEndpoint *endpoint, const char *message, uint16_t length, int16_t error)
{
    unsigned slot = 0;
    taskENTER_CRITICAL();
    while (slot < SCPI_REQUEST_DEPTH && (reserved_slots & (1U << slot))) {
        ++slot;
    }
    if (slot == SCPI_REQUEST_DEPTH) {
        taskEXIT_CRITICAL();
        return false;
    }
    reserved_slots |= 1U << slot;
    ScpiRequest *request = &request_slots[slot];
    request->session = endpoint->session;
    request->program = ++endpoint->submitted_program;
    taskEXIT_CRITICAL();
    request->endpoint = endpoint;
    request->length = length;
    request->transport_error = error;
    if (length != 0) {
        memcpy(request->message, message, length);
    }
    request->message[length] = '\0';
    if (osMessageQueuePut(requests, &slot, 0, 0) == osOK) {
        return true;
    }
    taskENTER_CRITICAL();
    reserved_slots &= ~(1U << slot);
    taskEXIT_CRITICAL();
    return false;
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

void scpi_reply_consumed(ScpiEndpoint *endpoint)
{
    taskENTER_CRITICAL();
    set_output_pending(endpoint, false);
    taskEXIT_CRITICAL();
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

ScpiSession scpi_request_session(void)
{
    return (ScpiSession){current_request.endpoint, current_request.session};
}

bool scpi_session_is_open(ScpiSession session)
{
    taskENTER_CRITICAL();
    const bool open = session.endpoint != NULL && session.endpoint->session == session.generation;
    taskEXIT_CRITICAL();
    return open;
}

bool scpi_request_cancelled(void)
{
    return !scpi_session_is_open(scpi_request_session());
}

ScpiReplyFence scpi_request_reply_fence(void)
{
    return (ScpiReplyFence){ scpi_request_session(), current_request.program };
}

bool scpi_reply_waiting(ScpiReplyFence fence)
{
    const ScpiEndpoint *endpoint = fence.session.endpoint;
    const uint32_t now = HAL_GetTick();
    taskENTER_CRITICAL();
    const bool waiting = endpoint != NULL && endpoint->session == fence.session.generation &&
        ((int32_t)(endpoint->completed_program - fence.program) < 0 ||
         (endpoint->completed_program == fence.program && endpoint->output_pending &&
          now - endpoint->reply_started_ms < SCPI_RECONNECT_REPLY_TIMEOUT_MS));
    taskEXIT_CRITICAL();
    return waiting;
}

static scpi_result_t status_control(scpi_t *context, scpi_ctrl_name_t control,
                                    scpi_reg_val_t value)
{
    (void)control;
    (void)value;
    scpi_engine_sync_status(context);
    return SCPI_RES_OK;
}

static scpi_bool_t parser_cancelled(scpi_t *context)
{
    (void)context;
    return scpi_request_cancelled();
}

static void finish_request(const ScpiRequest *request)
{
    ScpiEndpoint *endpoint = request->endpoint;
    const uint32_t now = HAL_GetTick();
    taskENTER_CRITICAL();
    /* Check the session again after execution so a reconnect cannot inherit the old reply. */
    if (endpoint->session == request->session) {
        endpoint->completed_program = request->program;
        endpoint->reply_started_ms = now;
        endpoint->reply.length = output.length;
        memcpy(endpoint->reply.data, output.data, output.length);
        endpoint->reply_ready = true;
        set_output_pending(endpoint, output.length != 0);
    }
    taskEXIT_CRITICAL();
}

static void run_scpi(void *argument)
{
    (void)argument;
    static scpi_interface_t interface = {
        .write = write_reply, .control = status_control, .cancelled = parser_cancelled,
    };
    SCPI_Init(&parser, scpi_commands, &interface, scpi_meter_units,
              "KVZERO", "40GHz RF Power Meter", serial, "0.1.0",
              current_request.message, sizeof(current_request.message), errors, SCPI_ERROR_DEPTH);
    SCPI_RegSetBits(&parser, SCPI_REG_ESR, ESR_PON);
    scpi_engine_sync_status(&parser);
    for (;;) {
        unsigned slot;
        if (osMessageQueueGet(requests, &slot, NULL, osWaitForever) != osOK) {
            continue;
        }
        current_request = request_slots[slot];
        taskENTER_CRITICAL();
        reserved_slots &= ~(1U << slot);
        taskEXIT_CRITICAL();
        if (scpi_request_cancelled()) {
            continue;
        }

        output.length = 0;
        output_overflow = false;
        if (current_request.transport_error != 0) {
            SCPI_ErrorPush(&parser, current_request.transport_error);
        } else {
            SCPI_Parse(&parser, current_request.message, current_request.length);
        }
        if (output_overflow) {
            output.length = 0;
            SCPI_ErrorPush(&parser, SCPI_ERROR_QUERY_ERROR);
        }
        scpi_engine_sync_status(&parser);
        finish_request(&current_request);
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
    requests = osMessageQueueNew(SCPI_REQUEST_DEPTH, sizeof(unsigned), NULL);
    if (requests == NULL || osThreadNew(run_scpi, NULL, &attributes) == NULL) {
        Error_Handler();
    }
}
