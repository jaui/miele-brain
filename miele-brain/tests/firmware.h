#pragma once

// The firmware without ESPHome: bus lines in, published texts out.

#include "../components/miele_novotronic/miele_display.h"

#include <algorithm>
#include <string>
#include <vector>

enum Chip { LEFT, RIGHT };

struct Firmware {
    std::vector<std::string> time, state, delay;

    // Level change (or a spike that is over before the interrupt runs) on a chip select line.
    void chipSelect(Chip chip, bool level) {
        chips[chip].select(!level);
    }

    void clock(bool data) {
        chips[LEFT].clock(data);
        chips[RIGHT].clock(data);
    }

    void loop(uint32_t nowMs) {
        reporter.update(
            takeSnapshot(chips[LEFT], chips[RIGHT]), nowMs,
            [this](esphome::miele_novotronic::Output output, const std::string& text) {
                using namespace esphome::miele_novotronic;
                (output == OUTPUT_STATE ? state : output == OUTPUT_TIME_LEFT ? time : delay).push_back(text);
            });
    }

    void setBusTimeout(uint32_t ms) {
        reporter.setBusTimeout(ms);
    }

    uint32_t acceptedFrames(Chip chip) const {
        return chips[chip].display.confirmed() + chips[chip].ctrl.confirmed();
    }

    uint32_t longestPause(Chip chip) const {
        using namespace esphome::miele_novotronic;
        return chip == LEFT ? std::max(reporter.gap(LEFT_DISPLAY).longest(), reporter.gap(LEFT_CTRL).longest())
                            : reporter.gap(RIGHT_DISPLAY).longest();
    }

    uint8_t ctrl(Chip chip) const {
        return chips[chip].ctrl.value();
    }

    esphome::miele_novotronic::MC14489 chips[2];
    esphome::miele_novotronic::Reporter reporter;
};
