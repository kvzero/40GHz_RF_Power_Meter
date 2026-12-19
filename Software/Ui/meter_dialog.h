#ifndef METER_DIALOG_H
#define METER_DIALOG_H

#include "meter_ui.h"
#include "lvgl.h"

void meter_dialog_init(lv_obj_t *screen);
void meter_dialog_update(void);

/** Route a key to the active dialog or open one for a dedicated hardware key. */
bool meter_dialog_handle_key(BoardKey key, bool long_press, MeterUiAction *action);

#endif
