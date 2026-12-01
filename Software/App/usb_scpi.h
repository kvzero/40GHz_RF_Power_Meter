#ifndef USB_SCPI_H
#define USB_SCPI_H

typedef enum {
    USB_SCPI_CDC,
    USB_SCPI_TMC,
} UsbScpiMode;

void usb_scpi_task_create(void);

/** Return the panel's selected USB mode. The setting is held in RAM. */
UsbScpiMode usb_scpi_mode(void);

/** Request a mode change from the panel. The USB task handles re-enumeration. */
void usb_scpi_set_mode(UsbScpiMode mode);

/** Return the descriptor mode from the USB task. */
UsbScpiMode usb_scpi_descriptor_mode(void);

#endif
