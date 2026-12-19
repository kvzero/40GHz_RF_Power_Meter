#ifndef USB_SCPI_H
#define USB_SCPI_H

#include "scpi_engine.h"

enum { USB_SCPI_BULK_IN_ENDPOINT = 0x81 };

typedef enum {
    USB_SCPI_CDC,
    USB_SCPI_TMC,
} UsbScpiMode;

void usb_scpi_task_create(void);

/** Return the panel's selected USB mode, which may be awaiting re-enumeration. */
UsbScpiMode usb_scpi_mode(void);

/** Select a class. The USB task drains the requesting reply before re-enumeration. */
void usb_scpi_set_mode(UsbScpiMode mode, ScpiReplyFence after);

/** Return the descriptor mode from the USB task. */
UsbScpiMode usb_scpi_descriptor_mode(void);

#endif
