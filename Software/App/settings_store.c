#include "settings_store.h"
#include "eeprom.h"
#include "FreeRTOS.h"
#include "main.h"
#include "task.h"
#include <math.h>
#include <string.h>

/* Two 128-byte slots. The first page contains the version and commit sequence.
 * The rest contains six binary64 settings, the display and network settings, and a CRC. */
enum {
    SLOT_BYTES = EEPROM_BYTES / 2,
    SEQUENCE = 4,
    FREQUENCY = 8, GAIN = 16, POWER_LOW = 24, POWER_HIGH = 32, RATIO_LOW = 40, RATIO_HIGH = 48,
    POWER_UNIT = 56, RATIO_UNIT = 57, GAIN_ENABLED = 58, LAN_MODE = 59,
    LAN_IP = 60, LAN_MASK = 64, LAN_GATEWAY = 68, USB_MODE = 72,
    CRC_OFFSET = 76, RECORD_BYTES = 80, RECORD_PAGES = RECORD_BYTES / EEPROM_PAGE_BYTES,
    SAVE_DELAY_MS = 750, RETRY_DELAY_MS = 5000,
};

static const uint8_t signature[] = { 'R', 'F', 'P', 1 };
static StartupSettings startup;
static StartupSettings desired;
static uint32_t revision;
static uint32_t changed_at;

/* Only the meter task operates on the writer once startup is complete. */
static struct {
    uint8_t active_slot;
    uint8_t page;
    bool writing;
    bool retry_pending;
    uint32_t failed_at;
    uint32_t sequence;
    uint32_t snapshot_revision;
    uint32_t saved_revision;
    uint8_t saved[RECORD_BYTES];
    uint8_t pending[RECORD_BYTES];
} writer;

static void put_le(uint8_t *out, uint64_t value, unsigned bytes)
{
    for (unsigned i = 0; i < bytes; ++i) {
        out[i] = (uint8_t)value;
        value >>= 8;
    }
}

static uint64_t get_le(const uint8_t *in, unsigned bytes)
{
    uint64_t value = 0;
    while (bytes != 0) {
        value = (value << 8) | in[--bytes];
    }
    return value;
}

static void put_double(uint8_t *out, double value)
{
    uint64_t bits;
    memcpy(&bits, &value, sizeof(bits));
    put_le(out, bits, sizeof(bits));
}

static double get_double(const uint8_t *in)
{
    const uint64_t bits = get_le(in, sizeof(uint64_t));
    double value;
    memcpy(&value, &bits, sizeof(value));
    return value;
}

static uint32_t record_crc(const uint8_t *data)
{
    uint32_t crc = UINT32_MAX;
    for (unsigned i = 0; i < CRC_OFFSET; ++i) {
        crc ^= data[i];
        for (unsigned bit = 0; bit < 8; ++bit) {
            crc = (crc >> 1) ^ ((crc & 1U) ? 0xedb88320U : 0U);
        }
    }
    return ~crc;
}

static void encode(uint8_t *record, const StartupSettings *settings, uint32_t sequence)
{
    const MeterSettings *meter = &settings->meter;
    const EthernetConfig *lan = &settings->lan;
    memset(record, 0, RECORD_BYTES);
    memcpy(record, signature, sizeof(signature));
    put_le(record + SEQUENCE, sequence, 4);
    put_double(record + FREQUENCY, meter->frequency_hz);
    put_double(record + GAIN, meter->gain_db);
    put_double(record + POWER_LOW, meter->power_scale.lower);
    put_double(record + POWER_HIGH, meter->power_scale.upper);
    put_double(record + RATIO_LOW, meter->relative_scale.lower);
    put_double(record + RATIO_HIGH, meter->relative_scale.upper);
    record[POWER_UNIT] = (uint8_t)meter->power_unit;
    record[RATIO_UNIT] = (uint8_t)meter->ratio_unit;
    record[GAIN_ENABLED] = meter->gain_enabled;
    record[LAN_MODE] = (uint8_t)lan->mode;
    memcpy(record + LAN_IP, lan->ip, sizeof(lan->ip));
    memcpy(record + LAN_MASK, lan->subnet, sizeof(lan->subnet));
    memcpy(record + LAN_GATEWAY, lan->gateway, sizeof(lan->gateway));
    record[USB_MODE] = (uint8_t)settings->usb;
    put_le(record + CRC_OFFSET, record_crc(record), 4);
}

static bool valid_scale(MeterScale scale)
{
    /* A lower limit of zero watts or percent is stored as negative infinity. */
    return isfinite(scale.upper) && scale.lower < scale.upper;
}

static bool decode(const uint8_t *record, StartupSettings *settings)
{
    if (memcmp(record, signature, sizeof(signature)) != 0 ||
        record_crc(record) != get_le(record + CRC_OFFSET, 4) ||
        record[GAIN_ENABLED] > 1 || record[LAN_MODE] > ETHERNET_ADDRESS_DHCP ||
        record[USB_MODE] > USB_SCPI_TMC ||
        (record[POWER_UNIT] != METER_UNIT_DBM && record[POWER_UNIT] != METER_UNIT_WATTS) ||
        (record[RATIO_UNIT] != METER_UNIT_DB && record[RATIO_UNIT] != METER_UNIT_PERCENT)) {
        return false;
    }

    MeterSettings meter = meter_default_settings();
    meter.frequency_hz = get_double(record + FREQUENCY);
    meter.gain_db = get_double(record + GAIN);
    meter.power_scale = (MeterScale){ get_double(record + POWER_LOW), get_double(record + POWER_HIGH) };
    meter.relative_scale = (MeterScale){ get_double(record + RATIO_LOW), get_double(record + RATIO_HIGH) };
    meter.power_unit = (MeterUnit)record[POWER_UNIT];
    meter.ratio_unit = (MeterUnit)record[RATIO_UNIT];
    meter.gain_enabled = record[GAIN_ENABLED] != 0;

    EthernetConfig lan = { .mode = (EthernetAddressMode)record[LAN_MODE] };
    memcpy(lan.ip, record + LAN_IP, sizeof(lan.ip));
    memcpy(lan.subnet, record + LAN_MASK, sizeof(lan.subnet));
    memcpy(lan.gateway, record + LAN_GATEWAY, sizeof(lan.gateway));
    if (!(meter.frequency_hz >= RF_TABLE_MIN_HZ && meter.frequency_hz <= RF_TABLE_MAX_HZ) ||
        !(meter.gain_db >= METER_GAIN_MIN_DB && meter.gain_db <= METER_GAIN_MAX_DB) ||
        !valid_scale(meter.power_scale) || !valid_scale(meter.relative_scale) ||
        ethernet_validate_config(&lan) != ETHERNET_CONFIG_OK) {
        return false;
    }
    *settings = (StartupSettings){ meter, lan, (UsbScpiMode)record[USB_MODE] };
    return true;
}

void settings_store_init(void)
{
    startup = (StartupSettings){ meter_default_settings(), ethernet_default_config(), USB_SCPI_TMC };
    memset(&writer, 0, sizeof(writer));
    writer.active_slot = 1;
    encode(writer.saved, &startup, 0);

    bool found = false;
    for (uint8_t slot = 0; slot < 2; ++slot) {
        uint8_t record[RECORD_BYTES];
        StartupSettings candidate;
        if (!eeprom_read(slot * SLOT_BYTES, record, sizeof(record)) || !decode(record, &candidate)) {
            continue;
        }
        const uint32_t sequence = (uint32_t)get_le(record + SEQUENCE, 4);
        const uint32_t distance = sequence - writer.sequence;
        if (!found || (distance != 0 && distance < 0x80000000U)) {
            startup = candidate;
            writer.active_slot = slot;
            writer.sequence = sequence;
            memcpy(writer.saved, record, sizeof(record));
            found = true;
        }
    }
    desired = startup;
    revision = 0;
    changed_at = 0;
}

const StartupSettings *settings_store_startup(void)
{
    return &startup;
}

/* The meter, USB and Ethernet tasks can all change the desired startup settings. */
static void mark_changed(void)
{
    ++revision;
    changed_at = HAL_GetTick();
}

void settings_store_save_panel(MeterChange change, const MeterSettings *settings)
{
    taskENTER_CRITICAL();
    MeterSettings *saved = &desired.meter;
    switch (change.setting) {
    case METER_SET_FREQUENCY: saved->frequency_hz = settings->frequency_hz; break;
    case METER_SET_POWER_UNIT: saved->power_unit = settings->power_unit; break;
    case METER_SET_RATIO_UNIT: saved->ratio_unit = settings->ratio_unit; break;
    case METER_SET_GAIN_VALUE:
    case METER_SET_GAIN_ENABLED:
        saved->gain_db = settings->gain_db;
        saved->gain_enabled = settings->gain_enabled;
        break;
    case METER_SET_SCALE_LOWER:
    case METER_SET_SCALE_UPPER:
        if (change.data.scale.bank == METER_SCALE_RELATIVE ||
            (change.data.scale.bank == METER_SCALE_ACTIVE && settings->relative_enabled)) {
            saved->relative_scale = settings->relative_scale;
        } else {
            saved->power_scale = settings->power_scale;
        }
        break;
    default:
        taskEXIT_CRITICAL();
        return;
    }
    mark_changed();
    taskEXIT_CRITICAL();
}

void settings_store_save_lan(const EthernetConfig *config)
{
    taskENTER_CRITICAL();
    desired.lan = *config;
    mark_changed();
    taskEXIT_CRITICAL();
}

void settings_store_save_usb(UsbScpiMode mode)
{
    taskENTER_CRITICAL();
    desired.usb = mode;
    mark_changed();
    taskEXIT_CRITICAL();
}

static void begin_write(uint32_t now, bool flush)
{
    if (!flush && writer.retry_pending && now - writer.failed_at < RETRY_DELAY_MS) {
        return;
    }
    StartupSettings snapshot;
    taskENTER_CRITICAL();
    /* A different task may have marked a change after this call read the tick. */
    const bool ready = revision != writer.saved_revision &&
                       (flush || (int32_t)(now - changed_at) >= SAVE_DELAY_MS);
    if (ready) {
        snapshot = desired;
        writer.snapshot_revision = revision;
    }
    taskEXIT_CRITICAL();
    if (!ready) {
        return;
    }
    encode(writer.pending, &snapshot, writer.sequence + 1U);
    if (memcmp(writer.pending + FREQUENCY, writer.saved + FREQUENCY, CRC_OFFSET - FREQUENCY) == 0) {
        writer.saved_revision = writer.snapshot_revision;
        return;
    }
    writer.page = 0;
    writer.writing = true;
}

static bool write_step(void)
{
    const uint8_t target_slot = writer.active_slot ^ 1U;
    const uint8_t base = target_slot * SLOT_BYTES;
    bool ok;
    if (writer.page <= RECORD_PAGES) {
        static const uint8_t invalid[EEPROM_PAGE_BYTES] = {0};
        /* Invalidate the destination, write its body, and commit its header last. */
        const unsigned offset = writer.page == RECORD_PAGES ? 0 : writer.page * EEPROM_PAGE_BYTES;
        const uint8_t *data = writer.page == 0 ? invalid : writer.pending + offset;
        ok = eeprom_write_page(base + offset, data);
        ++writer.page;
    } else {
        uint8_t check[RECORD_BYTES];
        ok = eeprom_read(base, check, sizeof(check)) && memcmp(check, writer.pending, sizeof(check)) == 0;
        if (ok) {
            writer.active_slot = target_slot;
            ++writer.sequence;
            writer.saved_revision = writer.snapshot_revision;
            memcpy(writer.saved, writer.pending, sizeof(writer.saved));
            writer.writing = false;
            writer.retry_pending = false;
        }
    }
    if (!ok) {
        writer.writing = false;
        writer.retry_pending = true;
        writer.failed_at = HAL_GetTick();
    }
    return ok;
}

void settings_store_poll(uint32_t now_ms)
{
    if (!writer.writing) {
        begin_write(now_ms, false);
    }
    if (writer.writing) {
        write_step();
    }
}

void settings_store_flush(void)
{
    while (writer.writing) {
        if (!write_step()) {
            return;
        }
    }
    begin_write(HAL_GetTick(), true);
    while (writer.writing) {
        if (!write_step()) {
            return;
        }
    }
}
