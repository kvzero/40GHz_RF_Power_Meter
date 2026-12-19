#include "ethernet.h"
#include "FreeRTOS.h"
#include "settings_store.h"
#include "task.h"
#include <string.h>

static EthernetConfig staged;
static EthernetConfig applied;

static EthernetConfig restart_config;
static EthernetRestart restart_request;
static bool restart_pending;

EthernetConfig ethernet_default_config(void)
{
    return (EthernetConfig){ .mode = ETHERNET_ADDRESS_DHCP, .ip = {192, 168, 77, 2},
                             .subnet = {255, 255, 255, 0} };
}

void ethernet_config_init(EthernetConfig config)
{
    staged = config;
    applied = config;
    restart_pending = false;
}

EthernetConfig ethernet_config(void)
{
    taskENTER_CRITICAL();
    const EthernetConfig snapshot = staged;
    taskEXIT_CRITICAL();
    return snapshot;
}

EthernetConfig ethernet_applied_config(void)
{
    taskENTER_CRITICAL();
    const EthernetConfig snapshot = applied;
    taskEXIT_CRITICAL();
    return snapshot;
}

bool ethernet_config_equal(const EthernetConfig *a, const EthernetConfig *b)
{
    return a->mode == b->mode &&
           memcmp(a->ip, b->ip, sizeof(a->ip)) == 0 &&
           memcmp(a->subnet, b->subnet, sizeof(a->subnet)) == 0 &&
           memcmp(a->gateway, b->gateway, sizeof(a->gateway)) == 0;
}

static bool valid_subnet(const uint8_t bytes[4])
{
    const uint32_t mask = ((uint32_t)bytes[0] << 24) | ((uint32_t)bytes[1] << 16) |
                          ((uint32_t)bytes[2] << 8) | bytes[3];
    const uint32_t host = ~mask;
    return (host & (host + 1U)) == 0;
}

void ethernet_stage_protocol(EthernetAddressMode protocol, bool enabled)
{
    taskENTER_CRITICAL();
    if (enabled) {
        staged.mode = (EthernetAddressMode)(staged.mode | protocol);
    } else {
        staged.mode = (EthernetAddressMode)(staged.mode & ~protocol);
    }
    taskEXIT_CRITICAL();
}

EthernetConfigResult ethernet_stage_address(EthernetField field, const uint8_t address[4])
{
    if (field == ETHERNET_SUBNET_MASK && !valid_subnet(address)) {
        return ETHERNET_CONFIG_BAD_MASK;
    }
    taskENTER_CRITICAL();
    uint8_t *target = field == ETHERNET_IP_ADDRESS ? staged.ip :
                      field == ETHERNET_SUBNET_MASK ? staged.subnet : staged.gateway;
    memcpy(target, address, 4);
    taskEXIT_CRITICAL();
    return ETHERNET_CONFIG_OK;
}

EthernetConfigResult ethernet_validate_config(const EthernetConfig *config)
{
    if (config->mode == ETHERNET_ADDRESS_STATIC) {
        static const uint8_t zero[4] = {0};
        if (memcmp(config->ip, zero, sizeof(zero)) == 0) {
            return ETHERNET_CONFIG_IP_MISSING;
        }
        if (!valid_subnet(config->subnet)) {
            return ETHERNET_CONFIG_BAD_MASK;
        }
    }
    return ETHERNET_CONFIG_OK;
}

/* Call with the config lock held. Take a snapshot so later staging cannot change this restart. */
static void queue_restart(ScpiReplyFence after)
{
    restart_config = staged;
    restart_request.after = after;
    ++restart_request.sequence;
    restart_pending = true;
}

EthernetConfigResult ethernet_restart(ScpiReplyFence after)
{
    taskENTER_CRITICAL();
    const EthernetConfigResult result = ethernet_validate_config(&staged);
    if (result == ETHERNET_CONFIG_OK) {
        queue_restart(after);
    }
    taskEXIT_CRITICAL();
    return result;
}

EthernetConfigResult ethernet_apply_edits(const EthernetConfig *original, const EthernetConfig *draft)
{
    taskENTER_CRITICAL();
    EthernetConfig merged = staged;
    if (original->mode != draft->mode) {
        merged.mode = draft->mode;
    }
    if (memcmp(original->ip, draft->ip, sizeof(merged.ip)) != 0) {
        memcpy(merged.ip, draft->ip, sizeof(merged.ip));
    }
    if (memcmp(original->subnet, draft->subnet, sizeof(merged.subnet)) != 0) {
        memcpy(merged.subnet, draft->subnet, sizeof(merged.subnet));
    }
    if (memcmp(original->gateway, draft->gateway, sizeof(merged.gateway)) != 0) {
        memcpy(merged.gateway, draft->gateway, sizeof(merged.gateway));
    }
    const EthernetConfigResult result = ethernet_validate_config(&merged);
    if (result == ETHERNET_CONFIG_OK) {
        staged = merged;
        if ((restart_pending && !ethernet_config_equal(&merged, &restart_config)) ||
            (!restart_pending && !ethernet_config_equal(&merged, &applied))) {
            queue_restart((ScpiReplyFence){0});
        }
    }
    taskEXIT_CRITICAL();
    return result;
}

bool ethernet_pending_restart(EthernetRestart *request)
{
    taskENTER_CRITICAL();
    const bool pending = restart_pending;
    if (pending && request != NULL) {
        *request = restart_request;
    }
    taskEXIT_CRITICAL();
    return pending;
}

bool ethernet_take_restart(uint32_t sequence)
{
    taskENTER_CRITICAL();
    const bool ready = restart_pending && restart_request.sequence == sequence;
    if (ready) {
        applied = restart_config;
        restart_pending = false;
    }
    taskEXIT_CRITICAL();
    if (ready) {
        settings_store_save_lan(&applied);
    }
    return ready;
}
