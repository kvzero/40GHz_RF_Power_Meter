#include "lan_settings.h"
#include "ethernet.h"
#include "ui_widgets.h"
#include <stdio.h>
#include <string.h>

enum {
    LAN_ADDRESS_DIGITS = 12,
    LINK_UP_COLOR = 0x9AF2A8,
    LINK_DOWN_COLOR = 0xFFD085,
};

typedef enum { LAN_MODE, LAN_IP, LAN_SUBNET, LAN_GATEWAY, LAN_APPLY, LAN_ROW_COUNT } LanRow;

typedef struct {
    lv_obj_t *box;
    lv_obj_t *name;
    lv_obj_t *value;
} LanMenuRow;

static struct {
    LanMenuRow rows[LAN_ROW_COUNT];
    lv_obj_t *link;
    lv_obj_t *hint;
    EthernetConfig draft;
    union {
        EthernetAddressMode mode;
        uint8_t address[4];
    } edit;
    LanRow focus;
    unsigned digit;
    bool editing;
    const char *error;
} view;

static const char *const mode_names[] = {
    [ETHERNET_ADDRESS_DHCP] = "DHCP",
    [ETHERNET_ADDRESS_AUTO_IP] = "AUTO IP",
    [ETHERNET_ADDRESS_STATIC] = "STATIC",
};

static const char *const status_names[] = {
    [ETHERNET_LINK_DOWN] = "NO LINK",
    [ETHERNET_DHCP_REQUESTING] = "GETTING IP",
    [ETHERNET_AUTO_IP_PROBING] = "PROBING",
    [ETHERNET_DHCP_ACTIVE] = "DHCP ACTIVE",
    [ETHERNET_AUTO_IP_ACTIVE] = "AUTO IP ACTIVE",
    [ETHERNET_STATIC_ACTIVE] = "STATIC ACTIVE",
    [ETHERNET_UNAVAILABLE] = "LAN ERROR",
};

static bool draft_changed(void)
{
    const EthernetConfig current = ethernet_config();
    return !ethernet_config_equal(&view.draft, &current);
}

static bool is_address_row(LanRow row)
{
    return row >= LAN_IP && row <= LAN_GATEWAY;
}

static uint8_t *draft_address(void)
{
    switch (view.focus) {
    case LAN_IP: return view.draft.ip;
    case LAN_SUBNET: return view.draft.subnet;
    default: return view.draft.gateway;
    }
}

static void format_address(char text[32], const uint8_t ip[4], bool editing)
{
    if (!editing) {
        snprintf(text, 32, "%u.%u.%u.%u",
                 (unsigned)ip[0], (unsigned)ip[1], (unsigned)ip[2], (unsigned)ip[3]);
        return;
    }

    char digits[16];
    snprintf(digits, sizeof(digits), "%03u.%03u.%03u.%03u",
             (unsigned)ip[0], (unsigned)ip[1], (unsigned)ip[2], (unsigned)ip[3]);
    const unsigned cursor = view.digit + view.digit / 3;
    snprintf(text, 32, "%.*s#F5A623 %c#%s", (int)cursor, digits,
             digits[cursor], digits + cursor + 1);
}

void lan_settings_init(lv_obj_t *panel, lv_obj_t *header, lv_coord_t width)
{
    static const char *const labels[] = {
        "MODE", "IP ADDR", "SUBNET", "GATEWAY", "APPLY CHANGES",
    };
    for (LanRow row = LAN_MODE; row < LAN_ROW_COUNT; ++row) {
        LanMenuRow *item = &view.rows[row];
        item->box = ui_box(panel, 6, 29 + 25 * row, width - 16, 23, UI_MENU_ROW);
        item->name = ui_label(item->box, labels[row], &lv_font_montserrat_12, UI_TEXT);
        item->value = ui_label(item->box, "", &lv_font_montserrat_14, UI_TEXT);
        lv_obj_align(item->name, LV_ALIGN_LEFT_MID, 8, 0);
        lv_obj_align(item->value, LV_ALIGN_RIGHT_MID, -8, 0);
        lv_label_set_recolor(item->value, true);
    }
    view.link = ui_label(header, "", &lv_font_montserrat_12, LINK_UP_COLOR);
    lv_obj_align(view.link, LV_ALIGN_RIGHT_MID, -8, 0);
    view.hint = ui_label(panel, "", &lv_font_montserrat_12, UI_TEXT);
    lv_obj_align(view.hint, LV_ALIGN_BOTTOM_MID, 0, -8);
}

void lan_settings_open(void)
{
    view.draft = ethernet_config();
    view.focus = LAN_MODE;
    view.editing = false;
    view.error = NULL;
    lan_settings_render();
}

void lan_settings_render(void)
{
    const EthernetStatus status = ethernet_status();
    const bool link_up = status.address_status != ETHERNET_LINK_DOWN &&
                         status.address_status != ETHERNET_UNAVAILABLE;
    const bool dirty = draft_changed();
    const EthernetAddressMode mode = view.editing && view.focus == LAN_MODE ?
                                     view.edit.mode : view.draft.mode;
    const bool static_mode = mode == ETHERNET_ADDRESS_STATIC;
    const uint8_t *const addresses[] = {
        static_mode ? view.draft.ip : status.ip,
        static_mode ? view.draft.subnet : status.subnet,
        static_mode ? view.draft.gateway : status.gateway,
    };
    const char *link_text = link_up ? "LINK UP" : "NO LINK";
    if (status.address_status == ETHERNET_UNAVAILABLE) {
        link_text = "LAN ERROR";
    }
    ui_text(view.link, link_text);
    ui_foreground(view.link, link_up ? LINK_UP_COLOR : LINK_DOWN_COLOR);

    for (LanRow row = LAN_MODE; row < LAN_ROW_COUNT; ++row) {
        const LanMenuRow *item = &view.rows[row];
        const bool focused = row == view.focus;
        const bool read_only = is_address_row(row) && !static_mode;
        const bool editing = focused && view.editing;
        const uint32_t foreground = row == LAN_APPLY && dirty ? UI_AMBER : UI_TEXT;
        ui_background(item->box, focused ? UI_MENU_FOCUS : UI_MENU_ROW);
        ui_foreground(item->name, read_only ? UI_MUTED : foreground);
        ui_foreground(item->value, editing && row == LAN_MODE ? UI_AMBER : foreground);

        if (row == LAN_MODE) {
            ui_text(item->value, mode_names[mode]);
        } else if (row == LAN_APPLY) {
            const char *value = status_names[status.address_status];
            if (dirty) {
                value = "PENDING";
            } else if (status.applying) {
                value = "APPLYING";
            }
            ui_text(item->value, value);
        } else {
            char text[32];
            const uint8_t *address = editing ? view.edit.address : addresses[row - LAN_IP];
            format_address(text, address, editing);
            ui_text(item->value, text);
        }
    }

    const char *hint = "^v SELECT   ENT EDIT/APPLY   < BACK";
    if (view.error != NULL) {
        hint = view.error;
    } else if (view.editing) {
        hint = view.focus == LAN_MODE ? "^v SELECT   ENT OK   < CANCEL" :
                                       "<> DIGIT   ^v EDIT   ENT OK";
    }
    ui_text(view.hint, hint);
    ui_foreground(view.hint, view.error != NULL ? UI_AMBER : UI_TEXT);
}

static bool valid_subnet(const uint8_t bytes[4])
{
    const uint32_t mask = ((uint32_t)bytes[0] << 24) | ((uint32_t)bytes[1] << 16) |
                          ((uint32_t)bytes[2] << 8) | bytes[3];
    const uint32_t host = ~mask;
    return (host & (host + 1U)) == 0;
}

bool lan_settings_apply(void)
{
    if (!draft_changed()) {
        return true;
    }
    if (view.draft.mode == ETHERNET_ADDRESS_STATIC) {
        const uint8_t zero[4] = {0};
        if (memcmp(view.draft.ip, zero, sizeof(zero)) == 0) {
            view.focus = LAN_IP;
            view.error = "ENTER A STATIC IP ADDRESS";
            lan_settings_render();
            return false;
        }
        if (!valid_subnet(view.draft.subnet)) {
            view.focus = LAN_SUBNET;
            view.error = "INVALID SUBNET MASK";
            lan_settings_render();
            return false;
        }
    }

    ethernet_set_config(&view.draft);
    view.error = NULL;
    lan_settings_render();
    return true;
}

static void adjust_digit(int step)
{
    static const int places[] = {100, 10, 1};
    uint8_t *octet = &view.edit.address[view.digit / 3];
    const int place = places[view.digit % 3];
    const int digit = *octet / place % 10;
    const int base = *octet - digit * place;
    const int max_digit = (255 - base) / place;
    const int count = max_digit < 9 ? max_digit + 1 : 10;
    const int next = (digit + step + count) % count;
    *octet = (uint8_t)(base + next * place);
}

static void handle_edit(BoardKey key)
{
    if (key == BOARD_KEY_ENTER) {
        if (view.focus == LAN_MODE) {
            view.draft.mode = view.edit.mode;
        } else {
            memcpy(draft_address(), view.edit.address, sizeof(view.edit.address));
        }
        view.editing = false;
    } else if (key == BOARD_KEY_LEFT && view.digit == 0) {
        view.editing = false;
    } else if (view.focus == LAN_MODE) {
        if (key == BOARD_KEY_UP || key == BOARD_KEY_DOWN) {
            const int step = key == BOARD_KEY_UP ? -1 : 1;
            const int count = sizeof(mode_names) / sizeof(mode_names[0]);
            view.edit.mode = (EthernetAddressMode)(((int)view.edit.mode + count + step) % count);
        }
    } else if (key == BOARD_KEY_LEFT) {
        --view.digit;
    } else if (key == BOARD_KEY_RIGHT && view.digit + 1 < LAN_ADDRESS_DIGITS) {
        ++view.digit;
    } else if (key == BOARD_KEY_UP || key == BOARD_KEY_DOWN) {
        adjust_digit(key == BOARD_KEY_UP ? 1 : -1);
    }
}

LanSettingsAction lan_settings_handle_key(BoardKey key)
{
    view.error = NULL;
    if (view.editing) {
        handle_edit(key);
    } else if (key == BOARD_KEY_LEFT) {
        return draft_changed() ? LAN_SETTINGS_CONFIRM_EXIT : LAN_SETTINGS_BACK;
    } else if (key == BOARD_KEY_UP || key == BOARD_KEY_DOWN) {
        const int step = key == BOARD_KEY_UP ? -1 : 1;
        view.focus = (LanRow)(((int)view.focus + LAN_ROW_COUNT + step) % LAN_ROW_COUNT);
        if (view.draft.mode != ETHERNET_ADDRESS_STATIC && is_address_row(view.focus)) {
            view.focus = step > 0 ? LAN_APPLY : LAN_MODE;
        }
    } else if (view.focus == LAN_APPLY) {
        if (key == BOARD_KEY_ENTER) {
            lan_settings_apply();
            return LAN_SETTINGS_STAY;
        }
    } else if (key == BOARD_KEY_ENTER || key == BOARD_KEY_RIGHT) {
        if (view.focus == LAN_MODE) {
            view.edit.mode = view.draft.mode;
        } else {
            memcpy(view.edit.address, draft_address(), sizeof(view.edit.address));
        }
        view.digit = 0;
        view.editing = true;
    }
    lan_settings_render();
    return LAN_SETTINGS_STAY;
}
