#include "meter_runtime.h"
#include "adc_units.h"
#include "rf_calibration.h"
#include "settings_store.h"

enum { SAMPLE_PERIOD_MS = 166 };

static struct {
    double frequency_hz;
    uint32_t calibration_sequence;
    uint32_t detector_sequence;
    bool awaiting_sample;
    bool refresh_sample;
} live;

static uint32_t last_sample_ms;
static uint32_t displayed_revision;

static AcquisitionDetector live_detector(void)
{
    const double frequency_hz = meter_status()->settings.frequency_hz;
    const uint32_t calibration = rf_calibration_sequence();
    const AcquisitionDetector detector = acquisition_detector();
    if (frequency_hz != live.frequency_hz || calibration != live.calibration_sequence) {
        live.frequency_hz = frequency_hz;
        live.calibration_sequence = calibration;
        /* Require a conversion completed after the settings took effect. */
        live.detector_sequence = detector.sequence;
        live.awaiting_sample = true;
        live.refresh_sample = true;
    } else if (live.awaiting_sample && detector.valid && detector.sequence != live.detector_sequence) {
        live.awaiting_sample = false;
        live.refresh_sample = true;
    }
    return detector;
}

static RfPowerReading live_reading(AcquisitionDetector detector)
{
    return detector.valid && !live.awaiting_sample ?
        rf_calibration_read(live.frequency_hz, adc_detector_microvolts(detector.code)) :
        (RfPowerReading){ .status = RF_POWER_UNAVAILABLE };
}

MeterPowerSample meter_runtime_fetch_power(void)
{
    const AcquisitionDetector detector = live_detector();
    const MeterStatus *status = meter_status();
    return (MeterPowerSample){
        .reading = live_reading(detector),
        .settings = status->settings,
        .detector_sequence = detector.sequence,
        .detector_timestamp_ms = detector.timestamp_ms,
        .detector_valid = detector.valid,
        .awaiting_sample = live.awaiting_sample,
    };
}

MeterChangeResult meter_runtime_change(MeterChange change)
{
    if (change.setting == METER_CAPTURE_REFERENCE) {
        const RfPowerReading reading = live_reading(live_detector());
        if (reading.status != RF_POWER_VALID) {
            return METER_CHANGE_NO_SAMPLE;
        }
        change.data.value = reading.dbm;
    }
    const MeterChangeResult result = meter_apply_change(change);
    if (change.setting == METER_RESET) {
        const AcquisitionDetector detector = acquisition_detector();
        live.frequency_hz = meter_status()->settings.frequency_hz;
        live.calibration_sequence = rf_calibration_sequence();
        live.detector_sequence = detector.sequence;
        live.awaiting_sample = true;
        live.refresh_sample = true;
    }
    return result;
}

MeterChangeResult meter_runtime_panel_change(MeterChange change)
{
    const MeterChangeResult result = meter_runtime_change(change);
    if (result == METER_CHANGE_OK) {
        settings_store_save_panel(change, &meter_status()->settings);
    }
    return result;
}

void meter_runtime_init(uint32_t now_ms, BatteryStatus battery)
{
    meter_init(settings_store_startup()->meter);
    live.frequency_hz = meter_status()->settings.frequency_hz;
    live.calibration_sequence = rf_calibration_sequence();
    live.awaiting_sample = false;
    live.refresh_sample = false;
    last_sample_ms = now_ms;
    displayed_revision = meter_settings_revision();
    meter_ui_init();
    meter_ui_render(acquisition_temperature(), battery);
}

MeterUiAction meter_runtime_handle_keys(BoardKeyEvents events)
{
    for (BoardKey key = BOARD_KEY_UP; key < BOARD_KEY_COUNT; ++key) {
        if ((events.pressed & (1U << key)) != 0 && meter_ui_handle_key(key, false) == METER_UI_SHUTDOWN) {
            return METER_UI_SHUTDOWN;
        }
    }
    return events.enter_long ? meter_ui_handle_key(BOARD_KEY_ENTER, true) : METER_UI_NONE;
}

void meter_runtime_update(uint32_t now_ms, bool keys_pressed, BatteryStatus battery)
{
    const AcquisitionDetector detector = live_detector();
    const bool refresh = live.refresh_sample || now_ms - last_sample_ms >= SAMPLE_PERIOD_MS;
    const uint32_t revision = meter_settings_revision();
    if (refresh) {
        last_sample_ms = now_ms;
        meter_accept_sample(live_reading(detector));
        live.refresh_sample = false;
    }
    if (keys_pressed || refresh || revision != displayed_revision) {
        meter_ui_render(acquisition_temperature(), battery);
        displayed_revision = revision;
    }
}
