#pragma once

// Turns the registers of the two LED drivers into messages. No ESPHome dependency, see miele-brain/tests.

#include "mc14489.h"

#include <array>
#include <string>
#include <utility>

namespace esphome {
namespace miele_novotronic {

// What the front panel shows.
struct Panel {
    bool displayOn = false;
    std::array<char, 3> digits = {{' ', ' ', ' '}};
    uint32_t leds = 0;
    uint8_t centrifuge = 0;

    bool operator==(const Panel& other) const {
        return displayOn == other.displayOn && digits == other.digits && leds == other.leds &&
            centrifuge == other.centrifuge;
    }
};

enum Led : uint32_t {
    LED_PROGRESS = 0xf007,
    LED_SHORT = 0x40,
    LED_WATER_PLUS = 0x80,
    LED_PRE_WASH = 0x100,
    // 0x200 is probably "Soak". Not verified and not reported, see README.md.
    LED_DELAYED_START = 0x800,
    LED_SUMMER = 0x010000,
    LED_ALL = LED_PROGRESS | LED_SHORT | LED_WATER_PLUS | LED_PRE_WASH | LED_DELAYED_START | LED_SUMMER,
};

inline char decodeBank(uint8_t bankNibble, bool specialDecode) {
    return (specialDecode ? " cHhJLnoPrUuy-=o" : "0123456789ABCDEF")[bankNibble & 0xf];
}

inline Panel decodePanel(const BusSnapshot& bus) {
    Panel panel;

    if (bus.leftCtrl & 1) {
        constexpr uint8_t specialDecode1 = 0x42;
        constexpr uint8_t specialDecode2 = 0x44;
        constexpr uint8_t specialDecode3 = 0x48;

        panel.displayOn = true;
        panel.digits = {{
            decodeBank(bus.leftDisplay & 0xf, (bus.leftCtrl & specialDecode1) == specialDecode1),
            decodeBank((bus.leftDisplay >> 4) & 0xf, (bus.leftCtrl & specialDecode2) == specialDecode2),
            decodeBank((bus.leftDisplay >> 8) & 0xf, (bus.leftCtrl & specialDecode3) == specialDecode3),
        }};
    }

    // A chip that is switched off keeps its display register, but its LEDs are dark.
    if (bus.rightCtrl & 1) {
        panel.leds = bus.rightDisplay & LED_ALL;
        panel.centrifuge = (bus.rightDisplay & 0x7e0000) >> 16;
    }

    return panel;
}

// Shows blinking LEDs and digits as permanently lit: whatever goes dark is kept for `holdMs`. The dashes of a fault
// are also kept if something else is shown instead, so that a fault alternating with the time is a fault.
class BlinkFilter {
public:
    Panel apply(const Panel& now, uint32_t nowMs, uint32_t holdMs) {
        Panel result = now;

        for (size_t i = 0; i < _digits.size(); ++i) {
            const char digit = now.digits[i];
            const bool keep = digit != _digits[i] && (digit == ' ' || _digits[i] == '-');
            if (!keep || nowMs - _digitSeen[i] >= holdMs) {
                _digits[i] = digit;
                _digitSeen[i] = nowMs;
            }
            result.displayOn |= _digits[i] != ' ';
        }
        result.digits = _digits;

        if (now.centrifuge != 0) {
            _centrifuge = now.centrifuge;
            _centrifugeSeen = nowMs;
        } else if (_centrifuge != 0 && nowMs - _centrifugeSeen < holdMs) {
            result.centrifuge = _centrifuge;
        } else {
            _centrifuge = 0;
        }

        for (size_t i = 0; i < _ledSeen.size(); ++i) {
            const uint32_t led = uint32_t(1) << i;
            if (now.leds & led) {
                _leds |= led;
                _ledSeen[i] = nowMs;
            } else if ((_leds & led) && nowMs - _ledSeen[i] >= holdMs) {
                _leds &= ~led;
            }
        }
        result.leds = _leds;

        return result;
    }

private:
    std::array<char, 3> _digits = {{' ', ' ', ' '}};
    std::array<uint32_t, 3> _digitSeen = {};

    uint8_t _centrifuge = 0;
    uint32_t _centrifugeSeen = 0;

    uint32_t _leds = 0;
    std::array<uint32_t, 17> _ledSeen = {};
};

inline bool isFault(const Panel& panel) {
    return panel.displayOn && panel.digits[0] == '-';
}

// Waiting for the delayed start: no program step is lit yet and the display shows the delay.
inline bool isWaitingForStart(const Panel& panel) {
    return panel.displayOn && !isFault(panel) && (panel.leds & LED_DELAYED_START) && !(panel.leds & LED_PROGRESS);
}

// The time on the display, " " if it does not show a time.
inline std::string formatTime(const Panel& panel) {
    if (!panel.displayOn) {
        return " ";
    }
    if (isFault(panel)) {
        return "---";
    }

    const auto& disp = panel.digits;
    auto isDigit = [](char c) { return c >= '0' && c <= '9'; };
    if (!isDigit(disp[2]) || (disp[1] != ' ' && !isDigit(disp[1])) || (disp[0] != ' ' && !isDigit(disp[0]))) {
        return " ";
    }

    const bool hasHours = disp[0] != ' ';
    std::string str;
    if (hasHours) {
        str += disp[0];
        str += "h ";
    }
    if (disp[1] != ' ') {
        str += disp[1];
    }
    str += disp[2];
    str += hasHours ? "m" : " min";
    return str;
}

inline std::string formatState(const Panel& panel) {
    std::string str;
    auto add = [&str](const char* state) {
        if (!str.empty()) {
            str += ", ";
        }
        str += state;
    };

    if (!panel.displayOn) {
        add("Door open");
    } else if (isFault(panel)) {
        add("Fault");
    } else if (isWaitingForStart(panel)) {
        add("Delayed start");
    } else if (!(panel.leds & LED_PROGRESS)) {
        add("Ready");
    } else {
        // Usually one LED is lit. Report all of them otherwise.
        if (panel.leds & 0x1000) add("Pre-washing");
        if (panel.leds & 0x2000) add("Washing");
        if (panel.leds & 0x4000) add("Rinsing");
        if (panel.leds & 0x8000) add("Paused Rinse");
        if (panel.leds & 0x0001) add("Pumping");
        if (panel.leds & 0x0002) add("Spinning");
        if (panel.leds & 0x0004) {
            add(panel.digits == std::array<char, 3>{{' ', ' ', '0'}} ? "Finished" : "Idle");
        }
    }

    // Other codes are left out, the program state above is always there.
    switch (panel.centrifuge) {
        case 0x02: add("Ø 1600"); break;
        case 0x04: add("Ø 1400"); break;
        case 0x08: add("Ø 1200"); break;
        case 0x50: add("Ø 900"); break;
        case 0x40: add("Ø 600"); break;
        case 0x30: add("Ø 400"); break;
        case 0x20: add("Ø Rinse-pause"); break;
        case 0x10: add("Ø No"); break;
    }

    if (panel.leds & LED_PRE_WASH) add("Pre-wash");
    if (panel.leds & LED_SHORT) add("Short");
    if (panel.leds & LED_WATER_PLUS) add("Wasser Plus");
    if (panel.leds & LED_SUMMER) add("Summer");

    return str;
}

// Lets a value through once it has not changed for a while. If it keeps changing, the current one is let through
// after five times that long, so that an old value does not stay forever.
template <typename T>
class Debouncer {
public:
    void set(T value, uint32_t nowMs) {
        if (_hasCandidate && value == _candidate) {
            return;
        }
        _candidate = std::move(value);
        _hasCandidate = true;
        _since = nowMs;
        if (_settled) {
            _settled = false;
            _unsettledSince = nowMs;
        }
    }

    // True if there is a new value to publish.
    bool poll(uint32_t nowMs, uint32_t debounceMs) {
        if (nowMs - _since >= debounceMs) {
            _settled = true;
        }
        if (!_hasCandidate || (_hasPublished && _candidate == _published) ||
            (!_settled && nowMs - _unsettledSince < 5 * debounceMs)) {
            return false;
        }
        _published = _candidate;
        _hasPublished = true;
        _unsettledSince = nowMs;
        return true;
    }

    // As of the last poll()
    bool settled() const {
        return _settled;
    }
    const T& published() const {
        return _published;
    }

private:
    T _candidate = T(), _published = T();
    uint32_t _since = 0, _unsettledSince = 0;
    bool _hasCandidate = false, _hasPublished = false, _settled = true;
};

// Measures how long a register has not been confirmed.
class GapTimer {
public:
    void update(uint32_t frames, uint32_t nowMs) {
        if (!_started) {
            _started = true;
            _lastMs = nowMs;
        }
        const uint32_t gap = nowMs - _lastMs;
        // Never shrink within one gap, so that a millis() overflow does not end it.
        if (gap > _current) {
            _current = gap;
        }
        // The time before the first frame is not a pause between frames.
        if (_frames != 0 && _current > _longest) {
            _longest = _current;
        }
        if (frames != _frames) {
            _frames = frames;
            _lastMs = nowMs;
            _current = 0;
        }
    }

    // In ms, since the last frame or, without any frame, since the first update()
    uint32_t current() const {
        return _current;
    }
    // In ms, between two frames
    uint32_t longest() const {
        return _longest;
    }

private:
    bool _started = false;
    uint32_t _frames = 0, _lastMs = 0, _current = 0, _longest = 0;
};

enum Output {
    OUTPUT_TIME_LEFT,
    OUTPUT_STATE,
    OUTPUT_START_DELAY,
    OUTPUT_COUNT,
};

class Reporter {
public:
    void setDebounce(uint32_t ms) {
        _debounceMs = ms;
    }

    // 0: never report a silent bus
    void setBusTimeout(uint32_t ms) {
        _busTimeoutMs = ms;
    }

    // Calls publish(Output, const std::string&) for every text that has changed.
    template <typename Publish>
    void update(const BusSnapshot& bus, uint32_t nowMs, Publish publish) {
        bool silent = false;
        for (size_t i = 0; i < _gaps.size(); ++i) {
            _gaps[i].update(bus.frames[i], nowMs);
            silent |= _busTimeoutMs != 0 && _gaps[i].current() >= _busTimeoutMs;
        }
        if (silent) {
            if (!_silent) {
                set("Offline", " ", " ", nowMs);
                flush(nowMs, 0, publish);
            }
            _silent = true;
            return;
        }
        if (!bus.complete) {
            return;
        }

        // When the display changes, its registers do not arrive at the same moment. The blink filter must not hold
        // on to a mixture of old and new ones, so it only gets to see settled panels.
        _settledPanel.set(decodePanel(bus), nowMs);
        if (_settledPanel.poll(nowMs, SETTLE_MS) || _settledPanel.settled()) {
            const Panel panel = _blinkFilter.apply(_settledPanel.published(), nowMs, holdMs());
            // Only build the texts if something has changed.
            if (!_hasPanel || _silent || !(panel == _panel)) {
                _panel = panel;
                _hasPanel = true;
                _silent = false;

                const bool waiting = isWaitingForStart(panel);
                const std::string time = formatTime(panel);
                set(formatState(panel), waiting ? " " : time, waiting ? time : " ", nowMs);
            }
        }
        flush(nowMs, _debounceMs, publish);
    }

    const GapTimer& gap(Register reg) const {
        return _gaps[reg];
    }

private:
    static constexpr uint32_t SETTLE_MS = 100;

    uint32_t _debounceMs = 2000;
    uint32_t _busTimeoutMs = 0;

    std::array<GapTimer, REGISTER_COUNT> _gaps;
    bool _silent = false;

    Debouncer<Panel> _settledPanel;
    BlinkFilter _blinkFilter;
    Panel _panel;
    bool _hasPanel = false;

    std::array<Debouncer<std::string>, OUTPUT_COUNT> _outputs;

    // Shorter than the debounce time. When the LEDs change from one program step to the next, both appear lit
    // for this long, and that must not be published.
    uint32_t holdMs() const {
        return _debounceMs / 4 * 3;
    }

    void set(std::string state, std::string timeLeft, std::string startDelay, uint32_t nowMs) {
        _outputs[OUTPUT_STATE].set(std::move(state), nowMs);
        _outputs[OUTPUT_TIME_LEFT].set(std::move(timeLeft), nowMs);
        _outputs[OUTPUT_START_DELAY].set(std::move(startDelay), nowMs);
    }

    template <typename Publish>
    void flush(uint32_t nowMs, uint32_t debounceMs, Publish& publish) {
        for (size_t i = 0; i < _outputs.size(); ++i) {
            if (_outputs[i].poll(nowMs, debounceMs)) {
                publish(Output(i), _outputs[i].published());
            }
        }
    }
};

}
}
