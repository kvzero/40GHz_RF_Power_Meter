#ifndef EEPROM_H
#define EEPROM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { EEPROM_BYTES = 256, EEPROM_PAGE_BYTES = 8 };

bool eeprom_read(uint8_t address, uint8_t *data, size_t size);
/** Write one aligned AT24C02C page and wait for the internal write cycle. */
bool eeprom_write_page(uint8_t address, const uint8_t data[EEPROM_PAGE_BYTES]);

#endif
