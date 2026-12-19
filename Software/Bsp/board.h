#ifndef BOARD_H
#define BOARD_H

#include <stdbool.h>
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

enum { BOARD_ENTER_LONG_MS = 600 };

typedef enum { BOARD_ENTER_NONE, BOARD_ENTER_SHORT, BOARD_ENTER_LONG } BoardEnterEvent;
typedef enum { BOARD_ENTER_UP, BOARD_ENTER_DOWN, BOARD_ENTER_LONG_SENT } BoardEnterPhase;

typedef struct {
    uint32_t started_ms;
    BoardEnterPhase phase;
} BoardEnterPress;

typedef struct {
    uint16_t pressed;
    bool enter_long;
} BoardKeyEvents;

/** Feed a stable ENTER state. A long press consumes the release. */
static inline BoardEnterEvent board_enter_update(BoardEnterPress *press, bool down, uint32_t now_ms)
{
    if (down && press->phase == BOARD_ENTER_UP) {
        press->started_ms = now_ms;
        press->phase = BOARD_ENTER_DOWN;
    } else if (press->phase == BOARD_ENTER_DOWN &&
               now_ms - press->started_ms >= BOARD_ENTER_LONG_MS) {
        press->phase = down ? BOARD_ENTER_LONG_SENT : BOARD_ENTER_UP;
        return BOARD_ENTER_LONG;
    } else if (!down) {
        const bool short_press = press->phase == BOARD_ENTER_DOWN;
        press->phase = BOARD_ENTER_UP;
        return short_press ? BOARD_ENTER_SHORT : BOARD_ENTER_NONE;
    }
    return BOARD_ENTER_NONE;
}

/** Start sampling the keys. Keys held at boot must be released first. */
void board_keys_init(uint32_t now_ms);

/** Report debounced presses, with ENTER short on release and long at 600 ms. */
BoardKeyEvents board_keys_poll(uint32_t now_ms);

/** Release the latched board supply. */
void board_power_off(void);

#endif
