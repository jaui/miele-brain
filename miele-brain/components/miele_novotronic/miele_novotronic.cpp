#include "miele_novotronic.h"

#include "esphome/core/log.h"

#include <cinttypes>

namespace esphome {
namespace miele_novotronic {

static const char* const TAG = "miele_novotronic";

// Interrupts also occur while the flash is being written and cannot be read. Everything called by the two
// handlers therefore has to be in IRAM: ISRInternalGPIOPin::digital_read() is, InternalGPIOPin::digital_read()
// is not, and the MC14489 methods are always inlined.

void IRAM_ATTR HOT MieleNovotronic::handleSelect(Chip* chip) {
    // chip select is active low
    chip->driver.select(!chip->isrPin.digital_read());
}

void IRAM_ATTR HOT MieleNovotronic::handleClock(MieleNovotronic* self) {
    const bool data = self->_dataIsrPin.digital_read();
    self->_left.driver.clock(data);
    self->_right.driver.clock(data);
}

void MieleNovotronic::Chip::setup() {
    pin->setup();
    isrPin = pin->to_isr();
    pin->attach_interrupt(&MieleNovotronic::handleSelect, this, gpio::INTERRUPT_ANY_EDGE);
}

void MieleNovotronic::setup() {
    _dataPin->setup();
    _dataIsrPin = _dataPin->to_isr();
    _clockPin->setup();
    _left.setup();
    _right.setup();

    _clockPin->attach_interrupt(&MieleNovotronic::handleClock, this, gpio::INTERRUPT_RISING_EDGE);
}

void MieleNovotronic::loop() {
    const uint32_t now = millis();
    const BusSnapshot bus = takeSnapshot(_left.driver, _right.driver);

    logBus(bus, now);
    _reporter.update(bus, now, [this](Output output, const std::string& text) {
        if (_sensors[output] != nullptr) {
            _sensors[output]->publish_state(text);
        }
    });
}

// Only for finding out how the machine behaves, needs `logger:`.
void MieleNovotronic::logBus(const BusSnapshot& bus, uint32_t nowMs) {
    if (bus.leftDisplay != _loggedBus.leftDisplay || bus.leftCtrl != _loggedBus.leftCtrl ||
        bus.rightDisplay != _loggedBus.rightDisplay || bus.rightCtrl != _loggedBus.rightCtrl) {
        _loggedBus = bus;
        ESP_LOGD(TAG, "Left: display=%06" PRIx32 " ctrl=%02x, right: display=%06" PRIx32 " ctrl=%02x", bus.leftDisplay,
            bus.leftCtrl, bus.rightDisplay, bus.rightCtrl);
    }
    if (nowMs - _gapLoggedMs >= 60000) {
        _gapLoggedMs = nowMs;
        ESP_LOGI(TAG, "Longest pause of the bus so far: left display %" PRIu32 " ms, left ctrl %" PRIu32
            " ms, right display %" PRIu32 " ms (frames: %" PRIu32 ", %" PRIu32 ", %" PRIu32 ")",
            _reporter.gap(LEFT_DISPLAY).longest(), _reporter.gap(LEFT_CTRL).longest(),
            _reporter.gap(RIGHT_DISPLAY).longest(), bus.frames[LEFT_DISPLAY], bus.frames[LEFT_CTRL],
            bus.frames[RIGHT_DISPLAY]);
    }
}

void MieleNovotronic::dump_config() {
    ESP_LOGCONFIG(TAG, "Miele Novotronic:");
    LOG_PIN("  Data pin: ", _dataPin);
    LOG_PIN("  Clock pin: ", _clockPin);
    LOG_PIN("  Left select pin: ", _left.pin);
    LOG_PIN("  Right select pin: ", _right.pin);
    ESP_LOGCONFIG(TAG, "  Bus timeout: %" PRIu32 " ms (0: never)", _busTimeoutMs);
    LOG_TEXT_SENSOR("  ", "Time left", _sensors[OUTPUT_TIME_LEFT]);
    LOG_TEXT_SENSOR("  ", "State", _sensors[OUTPUT_STATE]);
    LOG_TEXT_SENSOR("  ", "Start delay", _sensors[OUTPUT_START_DELAY]);
}

}
}
