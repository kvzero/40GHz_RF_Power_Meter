#include "board.h"
#include "main.h"
#include <stdbool.h>

enum { KEY_DEBOUNCE_MS = 20 };

typedef struct {
    GPIO_TypeDef *port;
    uint16_t pin;
} KeyPin;

typedef struct {
    uint32_t changed_ms;
    bool sampled;
    bool stable;
} KeyState;

static const KeyPin key_pins[BOARD_KEY_COUNT] = {
    [BOARD_KEY_UP] = { KEY_UP_GPIO_Port, KEY_UP_Pin },
    [BOARD_KEY_DOWN] = { KEY_DOWN_GPIO_Port, KEY_DOWN_Pin },
    [BOARD_KEY_LEFT] = { KEY_LEFT_GPIO_Port, KEY_LEFT_Pin },
    [BOARD_KEY_RIGHT] = { KEY_RIGHT_GPIO_Port, KEY_RIGHT_Pin },
    [BOARD_KEY_MENU] = { KEY_MENU_GPIO_Port, KEY_MENU_Pin },
    [BOARD_KEY_ENTER] = { KEY_ENTER_GPIO_Port, KEY_ENTER_Pin },
    [BOARD_KEY_FREQ] = { KEY_FREQ_GPIO_Port, KEY_FREQ_Pin },
    [BOARD_KEY_HOLD] = { KEY_HOLD_GPIO_Port, KEY_HOLD_Pin },
    [BOARD_KEY_POWER] = { KEY_PWR_GPIO_Port, KEY_PWR_Pin },
};

static KeyState keys[BOARD_KEY_COUNT];
static BoardEnterPress enter_press;

static bool key_is_pressed(BoardKey key)
{
    return HAL_GPIO_ReadPin(key_pins[key].port, key_pins[key].pin) == GPIO_PIN_RESET;
}

void board_keys_init(uint32_t now_ms)
{
    for (BoardKey key = BOARD_KEY_UP; key < BOARD_KEY_COUNT; ++key) {
        bool pressed = key_is_pressed(key);
        keys[key] = (KeyState){ now_ms, pressed, pressed };
    }
    enter_press.phase = keys[BOARD_KEY_ENTER].stable ? BOARD_ENTER_LONG_SENT : BOARD_ENTER_UP;
}

BoardKeyEvents board_keys_poll(uint32_t now_ms)
{
    BoardKeyEvents events = {0};
    for (BoardKey key = BOARD_KEY_UP; key < BOARD_KEY_COUNT; ++key) {
        KeyState *state = &keys[key];
        bool sampled = key_is_pressed(key);
        if (sampled != state->sampled) {
            state->sampled = sampled;
            state->changed_ms = now_ms;
        }
        const bool edge = sampled != state->stable && now_ms - state->changed_ms >= KEY_DEBOUNCE_MS;
        if (edge) {
            state->stable = sampled;
        }
        if (key == BOARD_KEY_ENTER) {
            if (sampled == state->stable) {
                const BoardEnterEvent enter = board_enter_update(
                    &enter_press, sampled, edge ? state->changed_ms : now_ms);
                if (enter == BOARD_ENTER_SHORT) {
                    events.pressed |= (uint16_t)(1U << key);
                }
                events.enter_long = enter == BOARD_ENTER_LONG;
            }
        } else if (edge && sampled) {
            events.pressed |= (uint16_t)(1U << key);
        }
    }
    return events;
}

void board_power_off(void)
{
    HAL_GPIO_WritePin(PWR_HOLD_GPIO_Port, PWR_HOLD_Pin, GPIO_PIN_RESET);
}
