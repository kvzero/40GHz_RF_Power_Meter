#ifndef BOARD_H
#define BOARD_H

#include <stdint.h>

typedef enum {
    BOARD_KEY_UP,
    BOARD_KEY_DOWN,
    BOARD_KEY_LEFT,
    BOARD_KEY_RIGHT,
    BOARD_KEY_MENU,
    BOARD_KEY_ENTER,
    BOARD_KEY_FREQ,
    BOARD_KEY_HOLD,
    BOARD_KEY_POWER,
    BOARD_KEY_COUNT
} BoardKey;

/** Start sampling the keys. Keys held at boot must be released first. */
void board_keys_init(uint32_t now_ms);

/** Return one bit per newly pressed key, indexed by BoardKey. */
uint16_t board_keys_pressed(uint32_t now_ms);

/** Release the latched board supply. */
void board_power_off(void);

#endif
