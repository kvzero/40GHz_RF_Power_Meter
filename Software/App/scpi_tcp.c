#include "scpi_tcp.h"
#include "scpi_engine.h"
#include "socket.h"
#include <string.h>

enum {
    SCPI_TCP_SOCKET = 1,
    SCPI_TCP_PORT = 5025,
};

static struct {
    ScpiEndpoint endpoint;
    char input[SCPI_PROGRAM_CAPACITY];
    uint16_t input_length;
    ScpiReply reply;
    uint16_t reply_sent;
    bool open;
    bool connected;
    bool waiting;
    bool discarding;
    bool overrun;
} server;

static void end_session(void)
{
    if (server.connected) {
        scpi_endpoint_reset(&server.endpoint);
    }
    server.connected = false;
    server.waiting = false;
    server.discarding = false;
    server.overrun = false;
    server.input_length = 0;
    server.reply.length = 0;
    server.reply_sent = 0;
}

void scpi_tcp_stop(void)
{
    if (server.open) {
        close(SCPI_TCP_SOCKET);
        server.open = false;
    }
    end_session();
}

static void consume_input(uint16_t length)
{
    server.input_length -= length;
    memmove(server.input, server.input + length, server.input_length);
}

static bool submit_line(void)
{
    if (server.overrun) {
        if (scpi_submit_overrun(&server.endpoint)) {
            server.waiting = true;
            server.overrun = false;
        }
        return true;
    }

    const char *newline = memchr(server.input, '\n', server.input_length);
    if (server.discarding) {
        if (newline == NULL) {
            server.input_length = 0;
            return false;
        }
        consume_input((uint16_t)(newline - server.input + 1));
        server.discarding = false;
        newline = memchr(server.input, '\n', server.input_length);
    }
    if (newline != NULL) {
        const uint16_t length = (uint16_t)(newline - server.input + 1);
        /* Keep the complete line buffered if the worker's queue is full. */
        if (scpi_submit(&server.endpoint, server.input, length)) {
            consume_input(length);
            server.waiting = true;
        }
        return true;
    }
    if (server.input_length == sizeof(server.input)) {
        /* Discard through the line ending so the tail cannot be parsed as a command. */
        server.input_length = 0;
        server.discarding = true;
        server.overrun = true;
        return true;
    }
    return false;
}

static bool receive_input(void)
{
    if (submit_line()) {
        return true;
    }
    const uint16_t available = getSn_RX_RSR(SCPI_TCP_SOCKET);
    if (available == 0) {
        return false;
    }
    const uint16_t room = sizeof(server.input) - server.input_length;
    const uint16_t length = available < room ? available : room;
    const int32_t received = recv(SCPI_TCP_SOCKET,
                                  (uint8_t *)server.input + server.input_length, length);
    if (received < 0) {
        scpi_tcp_stop();
    } else if (received > 0) {
        server.input_length += (uint16_t)received;
        submit_line();
    }
    return true;
}

static bool finish_sending(void)
{
    if (server.reply_sent < server.reply.length) {
        const uint16_t remaining = server.reply.length - server.reply_sent;
        const int32_t sent = send(SCPI_TCP_SOCKET,
                                  (uint8_t *)server.reply.data + server.reply_sent, remaining);
        if (sent < 0) {
            scpi_tcp_stop();
        } else {
            server.reply_sent += (uint16_t)sent;
        }
        return false;
    }

    /* send() queues bytes to the chip. Wait for completion before a peer half-close. */
    const uint8_t interrupts = getSn_IR(SCPI_TCP_SOCKET);
    if (interrupts & Sn_IR_TIMEOUT) {
        scpi_tcp_stop();
        return false;
    }
    if (!(interrupts & Sn_IR_SENDOK)) {
        return false;
    }
    server.reply.length = 0;
    server.reply_sent = 0;
    scpi_reply_consumed(&server.endpoint);
    return true;
}

void scpi_tcp_poll(void)
{
    const uint8_t socket_state = getSn_SR(SCPI_TCP_SOCKET);
    switch (socket_state) {
    case SOCK_CLOSED:
        end_session();
        server.open = socket(SCPI_TCP_SOCKET, Sn_MR_TCP, SCPI_TCP_PORT, SF_IO_NONBLOCK) ==
                      SCPI_TCP_SOCKET;
        return;
    case SOCK_INIT:
        if (listen(SCPI_TCP_SOCKET) != SOCK_OK) {
            scpi_tcp_stop();
        }
        return;
    case SOCK_ESTABLISHED:
    case SOCK_CLOSE_WAIT:
        server.connected = true;
        break;
    default:
        return;
    }

    if (server.waiting) {
        if (!scpi_take_reply(&server.endpoint, &server.reply)) {
            return;
        }
        server.waiting = false;
    }
    if (server.reply.length != 0 && !finish_sending()) {
        return;
    }
    if (!receive_input() && socket_state == SOCK_CLOSE_WAIT) {
        disconnect(SCPI_TCP_SOCKET);
        end_session();
    }
}
