#include "meter.h"

static MeterStatus status;
static float history[METER_TREND_CAPACITY];
static unsigned history_next;

void meter_init(void)
{
    status = (MeterStatus){
        .frequency_10mhz = METER_FREQ_DEFAULT_10MHZ,
        .unit = METER_UNIT_DBM,
    };
    history_next = 0;
}

const MeterStatus *meter_status(void)
{
    return &status;
}

void meter_accept_sample(RfPowerReading reading)
{
    if (status.hold) {
        return;
    }

    status.reading = reading;
    if (reading.status != RF_POWER_VALID) {
        return;
    }
    if (!status.stats_valid || reading.dbm < status.min_probe_dbm) {
        status.min_probe_dbm = reading.dbm;
    }
    if (!status.stats_valid || reading.dbm > status.max_probe_dbm) {
        status.max_probe_dbm = reading.dbm;
    }
    status.stats_valid = true;

    history[history_next] = reading.dbm;
    history_next = (history_next + 1U) % METER_TREND_CAPACITY;
    if (status.trend_count < METER_TREND_CAPACITY) {
        ++status.trend_count;
    }
}

float meter_trend_at(unsigned index)
{
    unsigned first = (history_next + METER_TREND_CAPACITY - status.trend_count)
                     % METER_TREND_CAPACITY;
    return history[(first + index) % METER_TREND_CAPACITY];
}

void meter_toggle_hold(void)
{
    status.hold = !status.hold;
}

void meter_clear_stats(void)
{
    status.stats_valid = status.reading.status == RF_POWER_VALID;
    status.min_probe_dbm = status.reading.dbm;
    status.max_probe_dbm = status.reading.dbm;
}

void meter_set_unit(MeterUnit unit)
{
    status.unit = unit;
}

void meter_toggle_unit(void)
{
    meter_set_unit(status.unit == METER_UNIT_DBM ? METER_UNIT_WATTS : METER_UNIT_DBM);
}

void meter_set_offset(int offset_db)
{
    enum { OFFSET_MIN_DB = -30, OFFSET_MAX_DB = 30 };
    if (offset_db < OFFSET_MIN_DB) {
        offset_db = OFFSET_MIN_DB;
    }
    if (offset_db > OFFSET_MAX_DB) {
        offset_db = OFFSET_MAX_DB;
    }
    status.offset_db = (int8_t)offset_db;
}

bool meter_set_frequency(uint16_t frequency_10mhz)
{
    if (frequency_10mhz < METER_FREQ_MIN_10MHZ || frequency_10mhz > METER_FREQ_MAX_10MHZ) {
        return false;
    }
    status.frequency_10mhz = frequency_10mhz;
    return true;
}
