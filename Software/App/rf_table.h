#ifndef RF_TABLE_H
#define RF_TABLE_H

#include <stdbool.h>
#include <stdint.h>

enum {
    RF_TABLE_FORMAT_VERSION = 1,
    RF_TABLE_STRATEGY_VERSION = 1,
    RF_TABLE_MIN_KHZ = 100000,
    RF_TABLE_MAX_KHZ = 40000000,
};

typedef enum {
    RF_POWER_UNAVAILABLE,
    RF_POWER_VALID,
    RF_POWER_BELOW,
    RF_POWER_ABOVE,
    RF_POWER_OVERLOAD, /**< Reserved for a separate detector hardware limit. */
} RfPowerStatus;

typedef struct {
    RfPowerStatus status;
    float dbm;   /**< A measured value, or the applicable bound when out of range. */
    bool typical;
} RfPowerReading;

typedef struct {
    const uint8_t *columns;
    const uint8_t *nodes;
    uint32_t column_count;
} RfTable;

/** Validate a little-endian payload and provide a view into its original storage. */
bool rf_table_open(RfTable *table, const uint8_t *payload, uint32_t length);
RfPowerReading rf_table_lookup(const RfTable *table, uint32_t frequency_khz, int32_t voltage_uv);

#endif
