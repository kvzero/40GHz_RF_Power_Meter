#include "rf_table.h"

enum { TABLE_PREFIX_BYTES = 8, COLUMN_BYTES = 12, NODE_BYTES = 8 };

typedef struct {
    const uint8_t *nodes;
    uint32_t count;
} Column;

typedef struct {
    int32_t power;
    int32_t voltage;
} Node;

static uint32_t read_word(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) |
           ((uint32_t)bytes[2] << 16) | ((uint32_t)bytes[3] << 24);
}

static uint32_t frequency_at(const RfTable *table, uint32_t index)
{
    return read_word(table->columns + index * COLUMN_BYTES);
}

static Column column_at(const RfTable *table, uint32_t index)
{
    const uint8_t *entry = table->columns + index * COLUMN_BYTES;
    return (Column){ table->nodes + read_word(entry + 4) * NODE_BYTES, read_word(entry + 8) };
}

static Node node_at(Column column, uint32_t index)
{
    const uint8_t *node = column.nodes + index * NODE_BYTES;
    return (Node){ (int32_t)read_word(node), (int32_t)read_word(node + 4) };
}

bool rf_table_open(RfTable *table, const uint8_t *payload, uint32_t length)
{
    if (length < TABLE_PREFIX_BYTES) {
        return false;
    }
    const uint32_t column_count = read_word(payload);
    const uint32_t node_count = read_word(payload + 4);
    uint32_t remaining = length - TABLE_PREFIX_BYTES;
    if (column_count < 2 || column_count > remaining / COLUMN_BYTES) {
        return false;
    }
    remaining -= column_count * COLUMN_BYTES;
    if (node_count > remaining / NODE_BYTES || remaining != node_count * NODE_BYTES) {
        return false;
    }

    const uint8_t *directory = payload + TABLE_PREFIX_BYTES;
    const RfTable candidate = { directory, directory + column_count * COLUMN_BYTES, column_count };
    if (frequency_at(&candidate, 0) != RF_TABLE_MIN_KHZ ||
        frequency_at(&candidate, column_count - 1) != RF_TABLE_MAX_KHZ) {
        return false;
    }

    uint32_t expected_first = 0;
    uint32_t previous_frequency = 0;
    Node previous_minimum = { 0 };
    Node previous_maximum = { 0 };
    for (uint32_t i = 0; i < column_count; ++i) {
        const uint8_t *entry = directory + i * COLUMN_BYTES;
        const uint32_t frequency = read_word(entry);
        const uint32_t first = read_word(entry + 4);
        const uint32_t count = read_word(entry + 8);
        if (frequency <= previous_frequency || first != expected_first ||
            count < 2 || count > node_count - expected_first) {
            return false;
        }
        const Column column = column_at(&candidate, i);
        const Node minimum = node_at(column, 0);
        const Node maximum = node_at(column, column.count - 1);
        if (i != 0 && (minimum.power >= previous_maximum.power ||
                       previous_minimum.power >= maximum.power)) {
            return false;
        }
        Node previous = minimum;
        for (uint32_t j = 1; j < column.count; ++j) {
            const Node next = node_at(column, j);
            if (next.power <= previous.power || next.voltage <= previous.voltage) {
                return false;
            }
            previous = next;
        }
        previous_frequency = frequency;
        previous_minimum = minimum;
        previous_maximum = maximum;
        expected_first += count;
    }
    if (expected_first != node_count) {
        return false;
    }
    *table = candidate;
    return true;
}

static uint32_t first_node_above(Column column, int32_t power)
{
    uint32_t first = 0;
    uint32_t end = column.count;
    while (first < end) {
        const uint32_t middle = first + (end - first) / 2;
        if (node_at(column, middle).power <= power) {
            first = middle + 1;
        } else {
            end = middle;
        }
    }
    return first;
}

static double voltage_at(Column column, int32_t power, uint32_t upper)
{
    const Node low = node_at(column, upper - 1);
    if (power == low.power) {
        return low.voltage;
    }
    const Node high = node_at(column, upper);
    const double fraction = ((double)power - low.power) / ((double)high.power - low.power);
    return low.voltage + fraction * ((double)high.voltage - low.voltage);
}

static RfPowerReading reading(RfPowerStatus status, double power_mdbm)
{
    return (RfPowerReading){ status, (float)(power_mdbm / 1000.0), false };
}

RfPowerReading rf_table_lookup(const RfTable *table, double frequency_hz, int32_t voltage_uv)
{
    if (!(frequency_hz >= RF_TABLE_MIN_HZ && frequency_hz <= RF_TABLE_MAX_HZ)) {
        return (RfPowerReading){ .status = RF_POWER_UNAVAILABLE };
    }
    uint32_t first = 0;
    uint32_t end = table->column_count - 1;
    while (first < end) {
        const uint32_t middle = first + (end - first) / 2;
        if (frequency_at(table, middle) * 1000.0 < frequency_hz) {
            first = middle + 1;
        } else {
            end = middle;
        }
    }

    const double high_frequency_hz = frequency_at(table, first) * 1000.0;
    const bool exact = frequency_hz == high_frequency_hz;
    const Column right = column_at(table, first);
    const Column left = exact ? right : column_at(table, first - 1);
    const double low_frequency_hz = exact ? high_frequency_hz :
                                            frequency_at(table, first - 1) * 1000.0;
    const double weight = exact ? 0.0 : (frequency_hz - low_frequency_hz) /
                                         (high_frequency_hz - low_frequency_hz);

    const int32_t left_minimum = node_at(left, 0).power;
    const int32_t right_minimum = node_at(right, 0).power;
    const int32_t left_maximum = node_at(left, left.count - 1).power;
    const int32_t right_maximum = node_at(right, right.count - 1).power;
    int32_t low_power = left_minimum > right_minimum ? left_minimum : right_minimum;
    const int32_t maximum = left_maximum < right_maximum ? left_maximum : right_maximum;
    uint32_t left_next = first_node_above(left, low_power);
    uint32_t right_next = first_node_above(right, low_power);
    double low_voltage = (1.0 - weight) * voltage_at(left, low_power, left_next) +
                         weight * voltage_at(right, low_power, right_next);
    if (voltage_uv < low_voltage) {
        return reading(RF_POWER_BELOW, low_power);
    }

    /* Merge power knots in the common domain. The blended voltage is linear between knots. */
    while (low_power < maximum) {
        const int32_t left_power = node_at(left, left_next).power;
        const int32_t right_power = node_at(right, right_next).power;
        int32_t high_power = left_power < right_power ? left_power : right_power;
        if (high_power > maximum) {
            high_power = maximum;
        }
        const double high_voltage = (1.0 - weight) * voltage_at(left, high_power, left_next) +
                                    weight * voltage_at(right, high_power, right_next);
        if (voltage_uv <= high_voltage) {
            const double fraction = (voltage_uv - low_voltage) / (high_voltage - low_voltage);
            return reading(RF_POWER_VALID, low_power + fraction * ((double)high_power - low_power));
        }
        left_next += left_power == high_power;
        right_next += right_power == high_power;
        low_power = high_power;
        low_voltage = high_voltage;
    }
    return reading(RF_POWER_ABOVE, maximum);
}
