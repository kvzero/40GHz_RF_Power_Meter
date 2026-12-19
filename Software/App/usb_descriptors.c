#include "usb_scpi.h"
#include "main.h"
#include "tusb.h"
#include <inttypes.h>
#include <stdio.h>

enum {
    STRING_MANUFACTURER = 1,
    STRING_PRODUCT,
    STRING_SERIAL,
    CDC_CONFIG_LENGTH = TUD_CONFIG_DESC_LEN + TUD_CDC_DESC_LEN,
    TMC_CONFIG_LENGTH = TUD_CONFIG_DESC_LEN + TUD_USBTMC_IF_DESCRIPTOR_LEN +
                        TUD_USBTMC_BULK_DESCRIPTORS_LEN,
    USB_FS_PACKET_SIZE = 64,
};

static const tusb_desc_device_t cdc_device = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0200,
    .bDeviceClass = TUSB_CLASS_MISC,
    .bDeviceSubClass = MISC_SUBCLASS_COMMON,
    .bDeviceProtocol = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = 0x0483,
    .idProduct = 0x5740,
    .bcdDevice = 0x0201,
    .iManufacturer = STRING_MANUFACTURER,
    .iProduct = STRING_PRODUCT,
    .iSerialNumber = STRING_SERIAL,
    .bNumConfigurations = 1,
};

/* Use the TinyUSB example VID and a separate development PID for USBTMC. */
static const tusb_desc_device_t tmc_device = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0200,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = 0xCAFE,
    .idProduct = 0x4010,
    .bcdDevice = 0x0100,
    .iManufacturer = STRING_MANUFACTURER,
    .iProduct = STRING_PRODUCT,
    .iSerialNumber = STRING_SERIAL,
    .bNumConfigurations = 1,
};

static const uint8_t cdc_config[] = {
    TUD_CONFIG_DESCRIPTOR(1, 2, 0, CDC_CONFIG_LENGTH, TUSB_DESC_CONFIG_ATT_SELF_POWERED, 100),
    TUD_CDC_DESCRIPTOR(0, 0, 0x82, 8, 0x01, USB_SCPI_BULK_IN_ENDPOINT, USB_FS_PACKET_SIZE),
};

static const uint8_t tmc_config[] = {
    TUD_CONFIG_DESCRIPTOR(1, 1, 0, TMC_CONFIG_LENGTH, TUSB_DESC_CONFIG_ATT_SELF_POWERED, 100),
    TUD_USBTMC_IF_DESCRIPTOR(0, 2, 0, 0),
    TUD_USBTMC_BULK_DESCRIPTORS(0x01, USB_SCPI_BULK_IN_ENDPOINT, USB_FS_PACKET_SIZE),
};

const uint8_t *tud_descriptor_device_cb(void)
{
    return (const uint8_t *)(usb_scpi_descriptor_mode() == USB_SCPI_CDC ? &cdc_device : &tmc_device);
}

const uint8_t *tud_descriptor_configuration_cb(uint8_t index)
{
    (void)index;
    return usb_scpi_descriptor_mode() == USB_SCPI_CDC ? cdc_config : tmc_config;
}

const uint16_t *tud_descriptor_string_cb(uint8_t index, uint16_t langid)
{
    (void)langid;
    static uint16_t descriptor[32];
    size_t count = 0;
    if (index == 0) {
        descriptor[++count] = 0x0409;
    } else {
        const char *string;
        char serial[25];
        switch (index) {
        case STRING_MANUFACTURER:
            string = "KVZERO";
            break;
        case STRING_PRODUCT:
            string = usb_scpi_descriptor_mode() == USB_SCPI_CDC ?
                     "40GHz RF Power Meter CDC" : "40GHz RF Power Meter USBTMC";
            break;
        case STRING_SERIAL:
            snprintf(serial, sizeof(serial), "%08" PRIX32 "%08" PRIX32 "%08" PRIX32,
                     HAL_GetUIDw0(), HAL_GetUIDw1(), HAL_GetUIDw2());
            string = serial;
            break;
        default:
            return NULL;
        }
        while (*string != '\0' && count < sizeof(descriptor) / sizeof(descriptor[0]) - 1) {
            descriptor[++count] = (uint8_t)*string++;
        }
    }
    descriptor[0] = (uint16_t)((TUSB_DESC_STRING << 8) | (2 * (count + 1)));
    return descriptor;
}
