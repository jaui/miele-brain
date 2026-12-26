#pragma once

// Receiver for the serial frames of two MC14489 LED drivers. No ESPHome dependency, see miele-brain/tests.

#include <array>
#include <cstddef>
#include <cstdint>

// select() and clock() run in interrupts. Always inlining them (and their helpers) into the IRAM handlers
// guarantees that no call into flash is left over, whatever the optimization level.
#define MIELE_ISR_INLINE inline __attribute__((always_inline))

namespace esphome {
namespace miele_novotronic {

// Accepts a value once it was received `Votes` times in a row.
template <typename T, uint8_t Votes = 3>
class ConsensusRegister {
public:
    MIELE_ISR_INLINE void push(T value) {
        if (_votes == 0 || value != _candidate) {
            _candidate = value;
            _votes = 1;
        } else if (_votes < Votes) {
            _votes++;
        }
        if (_votes == Votes) {
            _value = value;
            _confirmed = _confirmed + 1;
        }
    }

    // How often a value was confirmed. 0: nothing valid received yet.
    uint32_t confirmed() const {
        return _confirmed;
    }

    T value() const {
        return _value;
    }

private:
    T _candidate = T();
    uint8_t _votes = 0;

    volatile T _value = T();
    volatile uint32_t _confirmed = 0;
};

class MC14489 {
public:
    // Chip select changed. `selected` is true while the (active low) line is low.
    MIELE_ISR_INLINE void select(bool selected) {
        if (selected) {
            _selected = true;
            _buffer = 0;
            _bits = 0;
            return;
        }
        if (!_selected) {
            // Spike on an idle line: the frame has already been taken over.
            return;
        }
        _selected = false;
        if (_bits == 8) {
            ctrl.push(uint8_t(_buffer));
        } else if (_bits == 24) {
            display.push(_buffer);
        }
        // anything else is a glitch
        _bits = 0;
    }

    // Rising clock edge.
    MIELE_ISR_INLINE void clock(bool data) {
        if (!_selected) {
            return;
        }
        _buffer = (_buffer << 1) | (data ? 1 : 0);
        // Saturate at an invalid length so a noisy frame cannot wrap to 8/24.
        if (_bits < 25) {
            _bits++;
        }
    }

    ConsensusRegister<uint32_t> display;
    ConsensusRegister<uint8_t> ctrl;

private:
    bool _selected = false;
    uint32_t _buffer = 0;
    uint8_t _bits = 0;
};

// The registers that are needed for decoding. The control register of the right chip is not: until it arrives, the
// chip counts as switched on.
enum Register {
    LEFT_DISPLAY,
    LEFT_CTRL,
    RIGHT_DISPLAY,
    REGISTER_COUNT,
};

// What the main loop sees of the bus.
struct BusSnapshot {
    uint32_t leftDisplay = 0, rightDisplay = 0;
    uint8_t leftCtrl = 0, rightCtrl = 0;
    // Confirmed frames, to detect a silent bus.
    std::array<uint32_t, REGISTER_COUNT> frames = {};
    // Everything needed for a correct message has been received.
    bool complete = false;
};

inline BusSnapshot takeSnapshot(const MC14489& left, const MC14489& right) {
    BusSnapshot bus;
    // Read the counters before the values: a counter above 0 means that the value is valid.
    bus.frames = {{left.display.confirmed(), left.ctrl.confirmed(), right.display.confirmed()}};
    const bool hasRightCtrl = right.ctrl.confirmed() > 0;

    bus.complete = bus.frames[LEFT_DISPLAY] > 0 && bus.frames[LEFT_CTRL] > 0 && bus.frames[RIGHT_DISPLAY] > 0;
    bus.leftDisplay = left.display.value();
    bus.leftCtrl = left.ctrl.value();
    bus.rightDisplay = right.display.value();
    bus.rightCtrl = hasRightCtrl ? right.ctrl.value() : 1;
    return bus;
}

}
}
