#include "usb_scpi.h"
#include "FreeRTOS.h"
#include "cmsis_os2.h"
#include "device/usbd_pvt.h"
#include "main.h"
#include "scpi_engine.h"
#include "settings_store.h"
#include "task.h"
#include "tusb.h"
#include "usb_fs.h"
#include <string.h>

enum {
    USB_PORT = 0,
    USB_TASK_STACK_BYTES = 2048,
    USB_RECONNECT_DELAY_MS = 250,
    USB_POLL_TICKS = 1,
};

typedef struct {
    UsbScpiMode mode;
    ScpiReplyFence after;
} UsbSelection;

static UsbSelection selected = { .mode = USB_SCPI_TMC };
static UsbScpiMode descriptor_mode = USB_SCPI_TMC;
static ScpiEndpoint endpoint;
static struct {
    char input[SCPI_PROGRAM_CAPACITY];
    uint16_t input_length;
    bool input_ready;
    bool input_overrun;
    bool waiting;
    ScpiReply reply;
    uint16_t reply_offset;
} exchange;

static struct {
    uint32_t out_remaining;
    uint32_t read_size;
    uint8_t term_char;
    bool eom;
    bool read_requested;
    bool term_enabled;
} tmc;

UsbScpiMode usb_scpi_mode(void)
{
    taskENTER_CRITICAL();
    const UsbScpiMode mode = selected.mode;
    taskEXIT_CRITICAL();
    return mode;
}

void usb_scpi_set_mode(UsbScpiMode mode, ScpiReplyFence after)
{
    taskENTER_CRITICAL();
    if (selected.mode != mode) {
        selected = (UsbSelection){ mode, after };
    }
    taskEXIT_CRITICAL();
}

UsbScpiMode usb_scpi_descriptor_mode(void)
{
    return descriptor_mode;
}

static void reset_exchange(void)
{
    /* Invalidate replies from the old USB session, including work still queued in SCPI. */
    scpi_endpoint_reset(&endpoint);
    exchange.input_length = 0;
    exchange.input_ready = false;
    exchange.input_overrun = false;
    exchange.waiting = false;
    exchange.reply.length = 0;
    exchange.reply_offset = 0;
    memset(&tmc, 0, sizeof(tmc));
}

static void append_input(const void *data, size_t length)
{
    if (length > sizeof(exchange.input) - exchange.input_length) {
        exchange.input_overrun = true;
    }
    if (!exchange.input_overrun) {
        memcpy(exchange.input + exchange.input_length, data, length);
        exchange.input_length += (uint16_t)length;
    }
}

static bool submit_input(void)
{
    if (!exchange.input_ready || exchange.waiting || exchange.reply.length != 0) {
        return false;
    }
    const bool submitted = exchange.input_overrun ? scpi_submit_overrun(&endpoint) :
                           scpi_submit(&endpoint, exchange.input, exchange.input_length);
    if (submitted) {
        exchange.input_length = 0;
        exchange.input_ready = false;
        exchange.input_overrun = false;
        exchange.waiting = true;
    }
    return submitted;
}

static void receive_reply(void)
{
    if (exchange.waiting && scpi_take_reply(&endpoint, &exchange.reply)) {
        exchange.waiting = false;
    }
}

static void poll_cdc(void)
{
    if (exchange.reply.length != 0) {
        if (exchange.reply_offset < exchange.reply.length) {
            const uint16_t remaining = exchange.reply.length - exchange.reply_offset;
            const uint32_t written = tud_cdc_write(exchange.reply.data + exchange.reply_offset,
                                                   remaining);
            exchange.reply_offset += (uint16_t)written;
            tud_cdc_write_flush();
        }
        if (exchange.reply_offset != exchange.reply.length ||
            tud_cdc_write_available() != CFG_TUD_CDC_TX_BUFSIZE ||
            usbd_edpt_busy(USB_PORT, USB_SCPI_BULK_IN_ENDPOINT)) {
            return;
        }
        exchange.reply.length = 0;
        exchange.reply_offset = 0;
        scpi_reply_consumed(&endpoint);
    }

    if (!exchange.waiting) {
        while (!exchange.input_ready && tud_cdc_available() != 0) {
            const char byte = (char)tud_cdc_read_char();
            append_input(&byte, 1);
            exchange.input_ready = byte == '\n';
        }
        submit_input();
    }
}

static void poll_tmc(void)
{
    if (submit_input()) {
        /* A host can ask for the result while the SCPI worker is still executing. */
        tud_usbtmc_start_bus_read();
    }
    if (!tmc.read_requested || exchange.reply.length == 0) {
        return;
    }

    const char *data = exchange.reply.data + exchange.reply_offset;
    const uint16_t remaining = exchange.reply.length - exchange.reply_offset;
    size_t count = remaining < tmc.read_size ? remaining : tmc.read_size;
    const char *terminator = tmc.term_enabled ? memchr(data, tmc.term_char, count) : NULL;
    if (terminator != NULL) {
        count = (size_t)(terminator - data) + 1;
    }
    if (count != 0 && tud_usbtmc_transmit_dev_msg_data(data, count, count == remaining,
                                                      terminator != NULL)) {
        /* The class driver keeps this buffer until the transfer-complete callback. */
        exchange.reply_offset += (uint16_t)count;
        tmc.read_requested = false;
    }
}

void tud_mount_cb(void)
{
    reset_exchange();
}

void tud_umount_cb(void)
{
    reset_exchange();
}

void tud_usbtmc_open_cb(uint8_t interface_id)
{
    (void)interface_id;
    tud_usbtmc_start_bus_read();
}

const usbtmc_response_capabilities_t *tud_usbtmc_get_capabilities_cb(void)
{
    static const usbtmc_response_capabilities_t capabilities = {
        .USBTMC_status = USBTMC_STATUS_SUCCESS,
        .bcdUSBTMC = USBTMC_VERSION,
        .bmDevCapabilities = { .canEndBulkInOnTermChar = 1 },
    };
    return &capabilities;
}

bool tud_usbtmc_msgBulkOut_start_cb(const usbtmc_msg_request_dev_dep_out *header)
{
    if (header->header.MsgID != USBTMC_MSGID_DEV_DEP_MSG_OUT) {
        return false;
    }
    tmc.out_remaining = header->TransferSize;
    tmc.eom = header->bmTransferAttributes.EOM;
    return true;
}

bool tud_usbtmc_msg_data_cb(void *data, size_t length, bool transfer_complete)
{
    append_input(data, length);
    tmc.out_remaining -= length;
    if (!transfer_complete) {
        return tud_usbtmc_start_bus_read();
    }
    if (tmc.out_remaining != 0) {
        reset_exchange();
        return false;
    }
    if (tmc.eom) {
        /* EOM completes a SCPI message even when the host omits the LF. */
        exchange.input_ready = true;
        return true;
    }
    return tud_usbtmc_start_bus_read();
}

bool tud_usbtmc_msgBulkIn_request_cb(const usbtmc_msg_request_dev_dep_in *request)
{
    tmc.read_size = request->TransferSize;
    tmc.term_char = request->TermChar;
    tmc.term_enabled = request->bmTransferAttributes.TermCharEnabled;
    tmc.read_requested = true;
    return true;
}

bool tud_usbtmc_msgBulkIn_complete_cb(void)
{
    if (exchange.reply_offset == exchange.reply.length) {
        exchange.reply.length = 0;
        exchange.reply_offset = 0;
        scpi_reply_consumed(&endpoint);
    }
    return tud_usbtmc_start_bus_read();
}

bool tud_usbtmc_initiate_clear_cb(uint8_t *status)
{
    reset_exchange();
    *status = USBTMC_STATUS_SUCCESS;
    return true;
}

bool tud_usbtmc_check_clear_cb(usbtmc_get_clear_status_rsp_t *response)
{
    response->USBTMC_status = USBTMC_STATUS_SUCCESS;
    return true;
}

bool tud_usbtmc_initiate_abort_bulk_in_cb(uint8_t *status)
{
    reset_exchange();
    *status = USBTMC_STATUS_SUCCESS;
    return true;
}

bool tud_usbtmc_check_abort_bulk_in_cb(usbtmc_check_abort_bulk_rsp_t *response)
{
    (void)response;
    return true;
}

bool tud_usbtmc_initiate_abort_bulk_out_cb(uint8_t *status)
{
    exchange.input_ready = false;
    exchange.input_length = 0;
    exchange.input_overrun = false;
    *status = USBTMC_STATUS_SUCCESS;
    return true;
}

bool tud_usbtmc_check_abort_bulk_out_cb(usbtmc_check_abort_bulk_rsp_t *response)
{
    (void)response;
    return true;
}

void tud_usbtmc_bulkIn_clearFeature_cb(void)
{
    reset_exchange();
}

void tud_usbtmc_bulkOut_clearFeature_cb(void)
{
    reset_exchange();
    tud_usbtmc_start_bus_read();
}

uint32_t tusb_time_millis_api(void)
{
    return HAL_GetTick();
}

static void detach_usb(void)
{
    tusb_deinit(USB_PORT);
    reset_exchange();
}

static void run_usb(void *argument)
{
    (void)argument;
    usb_fs_init();
    for (;;) {
        taskENTER_CRITICAL();
        const UsbSelection requested = selected;
        taskEXIT_CRITICAL();
        if (descriptor_mode != requested.mode && !scpi_reply_waiting(requested.after)) {
            if (tud_inited()) {
                detach_usb();
                /* The host needs to see a disconnect before descriptors and PID change. */
                osDelay(USB_RECONNECT_DELAY_MS);
            }
            descriptor_mode = requested.mode;
            settings_store_save_usb(descriptor_mode);
        }

        if (usb_fs_vbus_present()) {
            if (!tud_inited()) {
                usb_fs_reset();
                const tusb_rhport_init_t device = {
                    .role = TUSB_ROLE_DEVICE,
                    .speed = TUSB_SPEED_FULL,
                };
                if (!tusb_rhport_init(USB_PORT, &device)) {
                    Error_Handler();
                }
            }
            tud_task_ext(0, false);
            if (tud_mounted()) {
                receive_reply();
                if (descriptor_mode == USB_SCPI_CDC) {
                    poll_cdc();
                } else {
                    poll_tmc();
                }
            }
        } else if (tud_inited()) {
            detach_usb();
        }
        osDelay(USB_POLL_TICKS);
    }
}

void usb_scpi_task_create(void)
{
    selected.mode = settings_store_startup()->usb;
    descriptor_mode = selected.mode;
    static const osThreadAttr_t attributes = {
        .name = "usb",
        .stack_size = USB_TASK_STACK_BYTES,
        .priority = osPriorityNormal,
    };
    if (osThreadNew(run_usb, NULL, &attributes) == NULL) {
        Error_Handler();
    }
}
