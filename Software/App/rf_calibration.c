#include "rf_calibration.h"
#include "cmsis_os2.h"
#include "main.h"
#include <stddef.h>

#include "rf_factory_table.inc"

/* The Keil application Flash region ends before sector 10. */
#define SLOT_A_ADDRESS UINT32_C(0x080c0000)
#define SLOT_B_ADDRESS UINT32_C(0x080e0000)
#define CALIBRATION_MAGIC UINT32_C(0x54434652) /* RFCT */
#define CALIBRATION_COMMITTED UINT32_C(0x43414c31)

enum { SLOT_BYTES = 128 * 1024, MINIMUM_PAYLOAD_BYTES = 64 };

typedef struct {
    uint32_t magic;
    uint32_t format;
    uint32_t strategy;
    uint32_t length;
    uint32_t payload_crc;
    uint32_t sequence;
    uint32_t header_crc;
    uint32_t committed;
} SlotHeader;

typedef struct {
    RfTable table;
    uint32_t address;
    uint32_t sequence;
} ActiveCalibration;

static osMutexId_t active_mutex;
static ActiveCalibration active;
static struct {
    uint32_t address;
    uint32_t length;
    uint32_t payload_crc;
    uint32_t written;
} upload;

static uint32_t crc32(const void *data, uint32_t length)
{
    const uint8_t *bytes = data;
    uint32_t crc = UINT32_MAX;
    for (uint32_t i = 0; i < length; ++i) {
        crc ^= bytes[i];
        for (unsigned bit = 0; bit < 8; ++bit) {
            const uint32_t mask = 0U - (crc & 1U);
            crc = (crc >> 1) ^ (UINT32_C(0xedb88320) & mask);
        }
    }
    return ~crc;
}

static bool supported_table(uint32_t format, uint32_t strategy, uint32_t length)
{
    return format == RF_TABLE_FORMAT_VERSION && strategy == RF_TABLE_STRATEGY_VERSION &&
           length >= MINIMUM_PAYLOAD_BYTES && length <= SLOT_BYTES - sizeof(SlotHeader) &&
           length % sizeof(uint32_t) == 0;
}

static const uint8_t *slot_payload(uint32_t address)
{
    return (const uint8_t *)(uintptr_t)(address + sizeof(SlotHeader));
}

static bool open_slot(uint32_t address, ActiveCalibration *candidate)
{
    const SlotHeader *header = (const SlotHeader *)(uintptr_t)address;
    if (header->committed != CALIBRATION_COMMITTED || header->magic != CALIBRATION_MAGIC ||
        header->sequence == 0 || !supported_table(header->format, header->strategy, header->length) ||
        crc32(header, offsetof(SlotHeader, header_crc)) != header->header_crc) {
        return false;
    }
    const uint8_t *payload = slot_payload(address);
    if (crc32(payload, header->length) != header->payload_crc ||
        !rf_table_open(&candidate->table, payload, header->length)) {
        return false;
    }
    candidate->address = address;
    candidate->sequence = header->sequence;
    return true;
}

void rf_calibration_init(void)
{
    active = (ActiveCalibration){0};
    upload.length = 0;
    active_mutex = osMutexNew(NULL);
    if (active_mutex == NULL ||
        !rf_table_open(&active.table, factory_payload, sizeof(factory_payload))) {
        Error_Handler();
    }
    open_slot(SLOT_A_ADDRESS, &active);
    ActiveCalibration other;
    if (open_slot(SLOT_B_ADDRESS, &other) &&
        (active.sequence == 0 || (other.sequence != active.sequence &&
         other.sequence - active.sequence < UINT32_C(0x80000000)))) {
        active = other;
    }
}

RfPowerReading rf_calibration_read(uint32_t frequency_khz, int32_t voltage_uv)
{
    /* A lookup can hold the old Flash view until it finishes. */
    osMutexAcquire(active_mutex, osWaitForever);
    RfPowerReading reading = rf_table_lookup(&active.table, frequency_khz, voltage_uv);
    reading.typical = active.sequence == 0;
    osMutexRelease(active_mutex);
    return reading;
}

uint32_t rf_calibration_sequence(void)
{
    osMutexAcquire(active_mutex, osWaitForever);
    const uint32_t sequence = active.sequence;
    osMutexRelease(active_mutex);
    return sequence;
}

RfCalibrationResult rf_calibration_begin(uint32_t format, uint32_t strategy,
                                         uint32_t length, uint32_t payload_crc)
{
    if (!supported_table(format, strategy, length)) {
        return RF_CALIBRATION_INVALID;
    }
    upload.length = 0;
    const bool use_a = active.address != SLOT_A_ADDRESS;
    FLASH_EraseInitTypeDef erase = {
        .TypeErase = FLASH_TYPEERASE_SECTORS,
        .Sector = use_a ? FLASH_SECTOR_10 : FLASH_SECTOR_11,
        .NbSectors = 1,
        .VoltageRange = FLASH_VOLTAGE_RANGE_3,
    };
    if (HAL_FLASH_Unlock() != HAL_OK) {
        return RF_CALIBRATION_STORAGE_ERROR;
    }
    uint32_t sector_error;
    const HAL_StatusTypeDef result = HAL_FLASHEx_Erase(&erase, &sector_error);
    HAL_FLASH_Lock();
    if (result != HAL_OK) {
        return RF_CALIBRATION_STORAGE_ERROR;
    }
    upload.address = use_a ? SLOT_A_ADDRESS : SLOT_B_ADDRESS;
    upload.length = length;
    upload.payload_crc = payload_crc;
    upload.written = 0;
    return RF_CALIBRATION_OK;
}

static bool program_words(uint32_t address, const void *data, uint32_t length)
{
    if (HAL_FLASH_Unlock() != HAL_OK) {
        return false;
    }
    const uint8_t *bytes = data;
    bool success = true;
    for (uint32_t offset = 0; offset < length; offset += sizeof(uint32_t)) {
        const uint32_t word = (uint32_t)bytes[offset] | ((uint32_t)bytes[offset + 1] << 8) |
                              ((uint32_t)bytes[offset + 2] << 16) |
                              ((uint32_t)bytes[offset + 3] << 24);
        if (HAL_FLASH_Program(FLASH_TYPEPROGRAM_WORD, address + offset, word) != HAL_OK) {
            success = false;
            break;
        }
    }
    HAL_FLASH_Lock();
    return success;
}

RfCalibrationResult rf_calibration_write(uint32_t offset, const uint8_t *bytes, uint32_t length)
{
    if (upload.length == 0 || offset != upload.written || length == 0 ||
        length > RF_CALIBRATION_CHUNK_BYTES || length % sizeof(uint32_t) != 0 ||
        length > upload.length - upload.written) {
        return RF_CALIBRATION_INVALID;
    }
    if (!program_words(upload.address + sizeof(SlotHeader) + offset, bytes, length)) {
        upload.length = 0;
        return RF_CALIBRATION_STORAGE_ERROR;
    }
    upload.written += length;
    return RF_CALIBRATION_OK;
}

RfCalibrationResult rf_calibration_commit(void)
{
    if (upload.length == 0 || upload.written != upload.length) {
        return RF_CALIBRATION_INCOMPLETE;
    }
    FLASH_FlushCaches();
    const uint8_t *payload = slot_payload(upload.address);
    ActiveCalibration candidate = { .address = upload.address, .sequence = active.sequence + 1U };
    if (candidate.sequence == 0) {
        candidate.sequence = 1U;
    }
    if (crc32(payload, upload.length) != upload.payload_crc ||
        !rf_table_open(&candidate.table, payload, upload.length)) {
        upload.length = 0;
        return RF_CALIBRATION_BAD_TABLE;
    }
    SlotHeader header = {
        .magic = CALIBRATION_MAGIC, .format = RF_TABLE_FORMAT_VERSION,
        .strategy = RF_TABLE_STRATEGY_VERSION, .length = upload.length,
        .payload_crc = upload.payload_crc, .sequence = candidate.sequence,
        .committed = CALIBRATION_COMMITTED,
    };
    header.header_crc = crc32(&header, offsetof(SlotHeader, header_crc));
    upload.length = 0;
    /* The commit word is written after the payload and the rest of the header. */
    if (!program_words(candidate.address, &header, sizeof(header))) {
        return RF_CALIBRATION_STORAGE_ERROR;
    }

    osMutexAcquire(active_mutex, osWaitForever);
    active = candidate;
    osMutexRelease(active_mutex);
    return RF_CALIBRATION_OK;
}
