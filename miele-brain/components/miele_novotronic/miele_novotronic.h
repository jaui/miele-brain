#pragma once

#include "miele_display.h"

#include "esphome/components/text_sensor/text_sensor.h"
#include "esphome/core/component.h"
#include "esphome/core/hal.h"

namespace esphome {
namespace miele_novotronic {

// Listens to the display bus of the washing machine. Only reads, never drives a line.
class MieleNovotronic : public Component {
public:
    void set_data_pin(InternalGPIOPin* pin) { _dataPin = pin; }
    void set_clock_pin(InternalGPIOPin* pin) { _clockPin = pin; }
    void set_left_select_pin(InternalGPIOPin* pin) { _left.pin = pin; }
    void set_right_select_pin(InternalGPIOPin* pin) { _right.pin = pin; }

    void set_debounce(uint32_t ms) { _reporter.setDebounce(ms); }
    void set_bus_timeout(uint32_t ms) {
        _busTimeoutMs = ms;
        _reporter.setBusTimeout(ms);
    }

    void set_time_left_sensor(text_sensor::TextSensor* sensor) { _sensors[OUTPUT_TIME_LEFT] = sensor; }
    void set_state_sensor(text_sensor::TextSensor* sensor) { _sensors[OUTPUT_STATE] = sensor; }
    void set_start_delay_sensor(text_sensor::TextSensor* sensor) { _sensors[OUTPUT_START_DELAY] = sensor; }

    float get_setup_priority() const override {
        return setup_priority::AFTER_CONNECTION;
    }

    void setup() override;
    void loop() override;
    void dump_config() override;

private:
    struct Chip {
        InternalGPIOPin* pin = nullptr;
        ISRInternalGPIOPin isrPin;
        MC14489 driver;

        void setup();
    };

    static void handleSelect(Chip* chip);
    static void handleClock(MieleNovotronic* self);

    void logBus(const BusSnapshot& bus, uint32_t nowMs);

    InternalGPIOPin* _dataPin = nullptr;
    InternalGPIOPin* _clockPin = nullptr;
    ISRInternalGPIOPin _dataIsrPin;
    Chip _left, _right;

    Reporter _reporter;
    uint32_t _busTimeoutMs = 0;
    std::array<text_sensor::TextSensor*, OUTPUT_COUNT> _sensors = {};

    BusSnapshot _loggedBus;
    uint32_t _gapLoggedMs = 0;
};

}
}
