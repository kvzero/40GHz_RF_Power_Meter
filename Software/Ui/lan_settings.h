#ifndef LAN_SETTINGS_H
#define LAN_SETTINGS_H

#include "board.h"
#include "lvgl.h"
#include <stdbool.h>

typedef enum {
    LAN_SETTINGS_STAY,
    LAN_SETTINGS_BACK,
    LAN_SETTINGS_CONFIRM_EXIT,
} LanSettingsAction;

void lan_settings_init(lv_obj_t *panel, lv_obj_t *header, lv_coord_t width);
void lan_settings_open(void);
void lan_settings_render(void);
LanSettingsAction lan_settings_handle_key(BoardKey key);
bool lan_settings_apply(void);

#endif
