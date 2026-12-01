# TinyUSB

Source https://github.com/hathach/tinyusb/tree/0.19.0

Revision `331c263400dd5ccf77264cab1fa6bbd9f374b44e`.
This import contains the device core, CDC and USBTMC classes, the STM32 DWC2
device controller driver, and the upstream MIT license.

The USBTMC class has local fixes for full-width abort tags and for rearming
Bulk-OUT after a Bulk-IN abort.

The STM32 DWC2 driver uses the legacy GCCFG VBUS override on cores that
provide it, including STM32F407. The board checks cable VBUS on PA9.
