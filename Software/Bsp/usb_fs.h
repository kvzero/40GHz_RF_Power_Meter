#ifndef USB_FS_H
#define USB_FS_H

#include <stdbool.h>

void usb_fs_init(void);
void usb_fs_reset(void);
bool usb_fs_vbus_present(void);

#endif
