#ifndef SETTINGS_STORE_H
#define SETTINGS_STORE_H

#include "ethernet.h"
#include "meter.h"
#include "usb_scpi.h"

typedef struct {
    MeterSettings meter;
    EthernetConfig lan;
    UsbScpiMode usb;
} StartupSettings;

/** Read the EEPROM before starting the meter and communications tasks. */
void settings_store_init(void);
const StartupSettings *settings_store_startup(void);

/** Record a confirmed panel edit or a configuration applied by a transport. */
void settings_store_save_panel(MeterChange change, const MeterSettings *settings);
void settings_store_save_lan(const EthernetConfig *config);
void settings_store_save_usb(UsbScpiMode mode);

/** Only the meter task writes EEPROM. Service one page per iteration. */
void settings_store_poll(uint32_t now_ms);
void settings_store_flush(void);

#endif
