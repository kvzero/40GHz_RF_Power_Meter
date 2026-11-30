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
}

uint16_t board_keys_pressed(uint32_t now_ms)
{
    uint16_t pressed = 0;
    for (BoardKey key = BOARD_KEY_UP; key < BOARD_KEY_COUNT; ++key) {
        KeyState *state = &keys[key];
        bool sampled = key_is_pressed(key);
        if (sampled != state->sampled) {
            state->sampled = sampled;
            state->changed_ms = now_ms;
        }
        if (sampled != state->stable && now_ms - state->changed_ms >= KEY_DEBOUNCE_MS) {
            state->stable = sampled;
            if (sampled) {
                pressed |= (uint16_t)(1U << key);
            }
        }
    }
    return pressed;
}

void board_power_off(void)
{
    HAL_GPIO_WritePin(PWR_HOLD_GPIO_Port, PWR_HOLD_Pin, GPIO_PIN_RESET);
}
