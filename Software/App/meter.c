#include "meter.h"

static MeterStatus status;
static float history[METER_TREND_CAPACITY];
static unsigned history_next;

void meter_init(float probe_dbm)
{
    status = (MeterStatus){
        .frequency_10mhz = METER_FREQ_DEFAULT_10MHZ,
        .unit = METER_UNIT_DBM,
        .average = METER_AVERAGE_AUTO,
    };
    history_next = 0;
    meter_accept_sample(probe_dbm);
    meter_clear_stats();
}

const MeterStatus *meter_status(void)
{
    return &status;
}

void meter_accept_sample(float probe_dbm)
{
    if (status.hold) {
        return;
    }

    status.probe_dbm = probe_dbm;
    if (probe_dbm < status.min_probe_dbm) {
        status.min_probe_dbm = probe_dbm;
    }
    if (probe_dbm > status.max_probe_dbm) {
        status.max_probe_dbm = probe_dbm;
    }

    history[history_next] = probe_dbm;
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
    status.min_probe_dbm = status.probe_dbm;
    status.max_probe_dbm = status.probe_dbm;
}

void meter_toggle_unit(void)
{
    status.unit = status.unit == METER_UNIT_DBM ? METER_UNIT_WATTS : METER_UNIT_DBM;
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

void meter_step_average(int direction)
{
    status.average = (MeterAverage)(((int)status.average + direction + METER_AVERAGE_COUNT)
                                    % METER_AVERAGE_COUNT);
}

bool meter_set_frequency(uint16_t frequency_10mhz)
{
    if (frequency_10mhz < METER_FREQ_MIN_10MHZ || frequency_10mhz > METER_FREQ_MAX_10MHZ) {
        return false;
    }
    status.frequency_10mhz = frequency_10mhz;
    return true;
}
