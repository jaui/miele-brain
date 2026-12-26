// Tests for decoding and debouncing, run on a PC. See README.md for the command.

#include "firmware.h"

#include <algorithm>
#include <cstdio>

namespace sketch {
#include "arduino/SPI.h"
#include "../spimaster-test/spimaster-test.ino"
}

using Texts = std::vector<std::string>;

static int checks = 0, failures = 0;
static const char* testName = "";

static void report(bool ok, const std::string& what) {
    checks++;
    if (!ok) {
        failures++;
        printf("FAILED %s: %s\n", testName, what.c_str());
    }
}

static std::string join(const Texts& texts) {
    std::string str;
    for (auto& text : texts) {
        str += "[" + text + "]";
    }
    return str;
}

static void expect(const char* what, const Texts& actual, const Texts& expected) {
    report(actual == expected, std::string(what) + " is " + join(actual) + ", expected " + join(expected));
}

// Registers of both chips as the machine would send them.
struct Bus {
    uint8_t leftCtrl;
    uint32_t leftDisplay;
    uint8_t rightCtrl;
    uint32_t rightDisplay;
};

static const Bus WASHING = {1, 0x541, 1, 0x042000};
static const Bus FAULT = {0x4f, 0xddd, 1, 0x042000};

enum Lost { LEFT_CTRL_LOST = 1, LEFT_DISPLAY_LOST = 2, RIGHT_CTRL_LOST = 4, RIGHT_DISPLAY_LOST = 8 };

struct Rig : Firmware {
    uint32_t now = 0;
    bool displayFirst = false;
    int lost = 0; // Lost flags: one clock is missing in these frames

    explicit Rig(uint32_t start = 0) : now(start) {}

    void bits(uint32_t value, int count) {
        for (int i = count - 1; i >= 0; --i) {
            clock((value >> i) & 1);
        }
    }

    // One frame, followed by one pass of the main loop.
    void frame(Chip chip, uint32_t value, int count) {
        const int ctrlLost = chip == LEFT ? LEFT_CTRL_LOST : RIGHT_CTRL_LOST;
        const bool isLost = lost & (count == 8 ? ctrlLost : ctrlLost << 1);
        chipSelect(chip, false);
        bits(value, isLost ? count - 1 : count);
        chipSelect(chip, true);
        idle(5);
    }

    void idle(uint32_t ms) {
        for (uint32_t i = 0; i < ms; i += 5) {
            now += 5;
            loop(now);
        }
    }

    // Repeats all registers for some time.
    void send(const Bus& bus, uint32_t ms) {
        for (uint32_t i = 0; i < ms; i += 20) {
            for (int k = 0; k < 2; ++k) {
                if ((k == 0) == displayFirst) {
                    frame(LEFT, bus.leftDisplay, 24);
                } else {
                    frame(LEFT, bus.leftCtrl, 8);
                }
            }
            frame(RIGHT, bus.rightCtrl, 8);
            frame(RIGHT, bus.rightDisplay, 24);
        }
    }
};

// Letters: test cases of the code review.

static void testStart() {
    testName = "nothing without frames";
    {
        Rig r;
        r.idle(60000);
        expect("time", r.time, {});
        expect("state", r.state, {});
    }
    testName = "B: no intermediate values after the start";
    {
        Rig r;
        r.send(WASHING, 5000);
        expect("time", r.time, {"1h 45m"});
        expect("state", r.state, {"Washing, Ø 1400"});
    }
    testName = "nothing until all registers are known";
    {
        Rig r;
        for (int i = 0; i < 1000; ++i) {
            r.frame(LEFT, 0x541, 24);
            r.frame(RIGHT, 1, 8);
            r.frame(RIGHT, 0x042000, 24);
        }
        expect("time", r.time, {});
        expect("state", r.state, {});
        r.send(WASHING, 5000);
        expect("time", r.time, {"1h 45m"});
        expect("state", r.state, {"Washing, Ø 1400"});
    }
    testName = "right display register missing";
    {
        Rig r;
        r.lost = RIGHT_DISPLAY_LOST;
        r.send(WASHING, 60000);
        expect("state", r.state, {});
    }
    testName = "right control register missing";
    {
        Rig r;
        r.setBusTimeout(60000);
        r.lost = RIGHT_CTRL_LOST;
        r.send(WASHING, 200000);
        expect("time", r.time, {"1h 45m"});
        expect("state", r.state, {"Washing, Ø 1400"});
    }
    testName = "J: start within a frame";
    {
        Rig r;
        r.bits(0xffffff, 24);
        r.chipSelect(LEFT, true);
        report(r.acceptedFrames(LEFT) == 0, "partial frame accepted");
    }
}

static void testTexts() {
    struct {
        const char* name;
        Bus bus;
        const char* time;
        const char* state;
    } const cases[] = {
        {"door open", {0, 0x541, 1, 0x042000}, " ", "Door open, Ø 1400"},
        {"fault", {0x4f, 0xddd, 1, 0x042000}, "---", "Fault, Ø 1400"},
        {"minutes only", {0x43, 0x950, 1, 0x022000}, "59 min", "Washing, Ø 1600"},
        {"one digit", {0x47, 0x900, 1, 0x082000}, "9 min", "Washing, Ø 1200"},
        {"finished", {0x47, 0x000, 1, 0x500004}, "0 min", "Finished, Ø 900"},
        {"idle", {1, 0x541, 1, 0x400004}, "1h 45m", "Idle, Ø 600"},
        {"ready", {1, 0x541, 1, 0x300000}, "1h 45m", "Ready, Ø 400"},
        {"pre-washing", {1, 0x541, 1, 0x201100}, "1h 45m", "Pre-washing, Ø Rinse-pause, Pre-wash"},
        {"rinsing", {1, 0x541, 1, 0x104040}, "1h 45m", "Rinsing, Ø No, Short"},
        {"paused rinse", {1, 0x541, 1, 0x008080}, "1h 45m", "Paused Rinse, Wasser Plus"},
        {"pumping", {1, 0x541, 1, 0x010001}, "1h 45m", "Pumping, Summer"},
        {"spinning", {1, 0x541, 1, 0x000002}, "1h 45m", "Spinning"},
        {"soak is not reported", {1, 0x541, 1, 0x002200}, "1h 45m", "Washing"},
        {"H: other centrifuge code", {1, 0x541, 1, 0x062000}, "1h 45m", "Washing"},
        {"G: two program LEDs", {1, 0x541, 1, 0x042001}, "1h 45m", "Washing, Pumping, Ø 1400"},
        {"P: right chip off", {1, 0x541, 0, 0x042000}, "1h 45m", "Ready"},
        {"no digits", {0x43, 0x001, 1, 0x002000}, " ", "Washing"},
        {"letter as the last digit", {1, 0xA41, 1, 0x002000}, " ", "Washing"},
        {"delayed start LED during a program step", {1, 0x541, 1, 0x002800}, "1h 45m", "Washing"},
        {"delayed start LED during a fault", {0x4f, 0xddd, 1, 0x000800}, "---", "Fault"},
    };
    for (auto& c : cases) {
        testName = c.name;
        Rig r;
        r.send(c.bus, 5000);
        expect("time", r.time, {c.time});
        expect("state", r.state, {c.state});
    }

    testName = "characters of the digits";
    std::string hex, special;
    for (uint8_t i = 0; i < 16; ++i) {
        hex += esphome::miele_novotronic::decodeBank(i, false);
        special += esphome::miele_novotronic::decodeBank(i, true);
    }
    report(hex == "0123456789ABCDEF" && special == " cHhJLnoPrUuy-=o", hex + special);

    testName = "G/H: never an empty text";
    for (uint32_t bank4 = 0; bank4 < 16; ++bank4) {
        for (uint32_t centrifuge = 0; centrifuge < 128; centrifuge += 2) {
            Rig r;
            r.send({1, 0x541, 1, bank4 << 12 | centrifuge << 16}, 2500);
            report(r.state.size() == 1 && !r.state[0].empty(), "state is " + join(r.state));
        }
    }
}

// Both registers of the left chip change, but not at the same moment.
static void testTransitions() {
    const Bus oneHour = {1, 0x001, 1, 0x042000}, minutes = {0x43, 0x950, 1, 0x042000};

    for (bool displayFirst : {false, true}) {
        testName = displayFirst ? "L2: 1h 00m to 59 min, display first" : "L1: 1h 00m to 59 min, ctrl first";
        {
            Rig r;
            r.displayFirst = displayFirst;
            r.send(oneHour, 5000);
            r.send(minutes, 5000);
            expect("time", r.time, {"1h 00m", "59 min"});
            expect("state", r.state, {"Washing, Ø 1400"});
        }
        testName = displayFirst ? "D: fault, display first" : "C: fault, ctrl first";
        {
            Rig r;
            r.displayFirst = displayFirst;
            r.send(WASHING, 5000);
            r.send(FAULT, 5000);
            r.send(WASHING, 5000);
            expect("time", r.time, {"1h 45m", "---", "1h 45m"});
            expect("state", r.state, {"Washing, Ø 1400", "Fault, Ø 1400", "Washing, Ø 1400"});
        }
    }

    testName = "E: display off";
    {
        Rig r;
        r.send(WASHING, 5000);
        r.send({0, 0x541, 1, 0x042000}, 5000);
        expect("time", r.time, {"1h 45m", " "});
        expect("state", r.state, {"Washing, Ø 1400", "Door open, Ø 1400"});
    }
    testName = "next program step arrives within 4 s, without an intermediate state";
    {
        Rig r;
        r.send(WASHING, 5000);
        r.send({1, 0x541, 1, 0x044000}, 4000);
        expect("state", r.state, {"Washing, Ø 1400", "Rinsing, Ø 1400"});
    }
    testName = "counter overflow of millis()";
    {
        Rig r(0u - 7000);
        r.send(WASHING, 6000);
        r.send({1, 0x441, 1, 0x044000}, 4000);
        expect("time", r.time, {"1h 45m", "1h 44m"});
        expect("state", r.state, {"Washing, Ø 1400", "Rinsing, Ø 1400"});
    }
}

static void testBlinking() {
    for (uint32_t half : {260, 500, 1000, 1400}) {
        testName = "N: blinking program LED";
        {
            Rig r;
            for (int i = 0; i < 20; ++i) {
                r.send({1, 0x541, 1, i % 2 ? 0u : 0x042000u}, half);
            }
            expect("state", r.state, {"Washing, Ø 1400"});
        }
        testName = "N: blinking display";
        {
            Rig r;
            for (int i = 0; i < 20; ++i) {
                r.send({uint8_t(i % 2 ? 0 : 1), 0x541, 1, 0x042000}, half);
            }
            expect("time", r.time, {"1h 45m"});
            expect("state", r.state, {"Washing, Ø 1400"});
        }
        testName = "N: display blinking with blank digits";
        {
            Rig r;
            for (int i = 0; i < 20; ++i) {
                r.send(i % 2 ? Bus{0x4f, 0x000, 1, 0x000004} : Bus{0x47, 0x000, 1, 0x000004}, half);
            }
            expect("time", r.time, {"0 min"});
            expect("state", r.state, {"Finished"});
        }
        testName = "change to a blinking LED";
        {
            Rig r;
            r.send(WASHING, 5000);
            for (int i = 0; i < 20; ++i) {
                r.send({1, 0x541, 1, i % 2 ? 0x040000u : 0x048000u}, half);
            }
            expect("state", r.state, {"Washing, Ø 1400", "Paused Rinse, Ø 1400"});
        }
        testName = "M: blinking delayed start LED";
        {
            Rig r;
            for (int i = 0; i < 20; ++i) {
                r.send({1, 0x003, 1, i % 2 ? 0x000000u : 0x000800u}, half);
            }
            expect("time", r.time, {" "});
            expect("state", r.state, {"Delayed start"});
        }
    }
}

// Between two phases the registers of the left chip do not match for a moment.
static void testChangeWhileBlinking() {
    const Bus blank = {0x4f, 0x000, 1, 0x042000}, next = {1, 0x441, 1, 0x042000};
    for (bool displayFirst : {false, true}) {
        for (uint32_t half : {260, 500, 1000}) {
            testName = "time changes while the digits are blinking";
            Rig r;
            r.displayFirst = displayFirst;
            for (int i = 0; i < 20; ++i) {
                r.send(i % 2 ? blank : WASHING, half);
            }
            for (int i = 0; i < 4000; i += 2 * half) {
                r.send(next, half);
                r.send(blank, half);
            }
            expect("time", r.time, {"1h 45m", "1h 44m"});
            expect("state", r.state, {"Washing, Ø 1400"});
        }
    }
    testName = "a LED that never stops flickering does not hide a change";
    {
        Rig r;
        r.send(WASHING, 5000);
        for (int i = 0; i < 60; ++i) {
            r.send({1, 0x441, 1, i % 2 ? 0x042000u : 0x042040u}, 80);
        }
        expect("time", r.time, {"1h 45m", "1h 44m"});
        expect("state", r.state, {"Washing, Ø 1400", "Washing, Ø 1400, Short"});
    }
}

// The panel changes faster than the debounce time.
static void testAlternating() {
    for (uint32_t half : {500, 1000, 1900}) {
        testName = "fault alternating with the time";
        Rig r;
        r.send(WASHING, 5000);
        for (int i = 0; i < 100; ++i) {
            r.send(i % 2 ? WASHING : FAULT, half);
        }
        expect("time", r.time, {"1h 45m", "---"});
        expect("state", r.state, {"Washing, Ø 1400", "Fault, Ø 1400"});
        r.send(WASHING, 4000);
        expect("time", r.time, {"1h 45m", "---", "1h 45m"});
        expect("state", r.state, {"Washing, Ø 1400", "Fault, Ø 1400", "Washing, Ø 1400"});
    }
    testName = "only the hour is blinking";
    for (uint32_t half : {500, 1000}) {
        Rig r;
        r.send(WASHING, 5000);
        for (int i = 0; i < 100; ++i) {
            r.send(i % 2 ? Bus{1, 0x441, 1, 0x042000} : Bus{0x43, 0x440, 1, 0x042000}, half);
        }
        expect("time", r.time, {"1h 45m", "1h 44m"});
    }
    testName = "two texts alternating without an end";
    for (uint32_t start : {0u, 0u - 60000u}) {
        Rig r(start);
        r.send(WASHING, 5000);
        for (int i = 0; i < 9; ++i) {
            r.send({1, 0x541, 1, i % 2 ? 0x024000u : 0x084000u}, 1000);
        }
        expect("state", r.state, {"Washing, Ø 1400"});
        for (int i = 0; i < 291; ++i) {
            r.send({1, 0x541, 1, i % 2 ? 0x084000u : 0x024000u}, 1000);
            if (i == 2) {
                report(r.state.size() == 2 && r.state[1].find("Rinsing") == 0, "old state kept");
            }
        }
        report(r.state.size() <= 31, "more than one message in 10 s: " + join(r.state));
        r.send({1, 0x541, 1, 0x048000}, 4000);
        report(r.state.back() == "Paused Rinse, Ø 1400", "last state is " + r.state.back());
    }
    testName = "short flashes of a LED";
    {
        Rig r;
        r.send(WASHING, 5000);
        for (int i = 0; i < 100; ++i) {
            r.send({1, 0x541, 1, 0x048000}, 400);
            r.send({1, 0x541, 1, 0x040000}, 2300);
        }
        report(r.state.size() > 1 && r.state.size() <= 28, "state is " + join(r.state));
        report(std::count(r.state.begin(), r.state.end(), "Paused Rinse, Ø 1400") > 0, "LED not reported");
    }
    testName = "a LED flickers while the program step changes";
    {
        Rig r;
        r.send(WASHING, 5000);
        r.send({1, 0x541, 1, 0x046000}, 300);
        for (int i = 0; i < 6; ++i) {
            r.send({1, 0x541, 1, i % 2 ? 0x044040u : 0x044000u}, 80);
        }
        r.send({1, 0x541, 1, 0x044000}, 5000);
        expect("state", r.state, {"Washing, Ø 1400", "Rinsing, Ø 1400"});
    }
    testName = "program steps overlapping or with a gap";
    for (uint32_t both : {0, 100, 400}) {
        for (uint32_t dark : {0, 100, 400, 1000, 3000}) {
            Rig r;
            r.send(WASHING, 5000);
            r.send({1, 0x541, 1, 0x046000}, both);
            r.send({1, 0x541, 1, 0x040000}, dark);
            r.send({1, 0x541, 1, 0x044000}, 15000);
            expect("state", r.state, {"Washing, Ø 1400", "Rinsing, Ø 1400"});
        }
    }
}

static void testDelayedStart() {
    testName = "M: delayed start";
    Rig r;
    r.send({1, 0x541, 1, 0x040000}, 5000);
    r.send({1, 0x003, 1, 0x040800}, 5000);
    r.send(WASHING, 5000);
    expect("time", r.time, {"1h 45m", " ", "1h 45m"});
    expect("delay", r.delay, {" ", "3h 00m", " "});
    expect("state", r.state, {"Ready, Ø 1400", "Delayed start, Ø 1400", "Washing, Ø 1400"});
}

static void testNoise() {
    testName = "a value has to arrive three times in a row";
    {
        Rig r;
        for (int i = 0; i < 100; ++i) {
            r.frame(LEFT, 0x43, 8);
            r.frame(LEFT, 0x43, 8);
            r.frame(LEFT, 0x01, 8);
        }
        report(r.acceptedFrames(LEFT) == 0, "accepted earlier");
        r.frame(LEFT, 0x01, 8);
        r.frame(LEFT, 0x01, 8);
        report(r.acceptedFrames(LEFT) == 1 && r.ctrl(LEFT) == 0x01, "not accepted");
    }
    testName = "F: one bad frame and two spikes on chip select";
    {
        Rig r;
        r.send(WASHING, 5000);
        const uint32_t before = r.acceptedFrames(RIGHT);
        r.frame(RIGHT, 0x044000, 24);
        for (int i = 0; i < 1000; ++i) {
            r.chipSelect(RIGHT, true);
            r.idle(5);
        }
        report(r.acceptedFrames(RIGHT) == before, "spikes repeat the last frame");
        r.send(WASHING, 5000);
        expect("state", r.state, {"Washing, Ø 1400"});
    }
    testName = "missed end of a frame";
    {
        Rig r;
        r.chipSelect(LEFT, false);
        r.bits(0x5, 5);
        for (int i = 0; i < 3; ++i) {
            r.frame(LEFT, 0x43, 8);
        }
        report(r.ctrl(LEFT) == 0x43, "next frame lost");
    }
    testName = "I: wrong number of clocks";
    {
        Rig r;
        r.send(WASHING, 5000);
        const uint32_t before = r.acceptedFrames(RIGHT);
        for (int count : {7, 9, 23, 25, 264, 280}) {
            for (int i = 0; i < 5; ++i) {
                r.chipSelect(RIGHT, false);
                for (int k = 0; k < count; ++k) {
                    r.clock(k & 1);
                }
                r.chipSelect(RIGHT, true);
            }
        }
        report(r.acceptedFrames(RIGHT) == before, "frame accepted");
    }
}

static void testBusTimeout() {
    testName = "A: silent bus, monitoring off";
    {
        Rig r;
        r.send(WASHING, 5000);
        r.idle(4 * 3600 * 1000);
        expect("time", r.time, {"1h 45m"});
        expect("state", r.state, {"Washing, Ø 1400"});
    }
    testName = "A: silent bus, monitoring on";
    {
        Rig r;
        r.setBusTimeout(60000);
        r.send(WASHING, 5000);
        r.idle(59000);
        expect("state", r.state, {"Washing, Ø 1400"});
        r.idle(3600 * 1000);
        expect("time", r.time, {"1h 45m", " "});
        expect("state", r.state, {"Washing, Ø 1400", "Offline"});
        report(r.longestPause(LEFT) > 3600 * 1000u, "gap not measured");

        // A single frame may be noise.
        r.frame(LEFT, 0x123456, 24);
        r.idle(10000);
        expect("state", r.state, {"Washing, Ø 1400", "Offline"});

        r.send(WASHING, 5000);
        expect("time", r.time, {"1h 45m", " ", "1h 45m"});
        expect("state", r.state, {"Washing, Ø 1400", "Offline", "Washing, Ø 1400"});
    }
    testName = "one chip silent, monitoring on";
    {
        Rig r;
        r.setBusTimeout(60000);
        r.send(WASHING, 5000);
        for (int i = 0; i < 13000; ++i) {
            r.frame(LEFT, 0x541, 24);
        }
        expect("state", r.state, {"Washing, Ø 1400", "Offline"});
    }
    testName = "steady bus, monitoring on";
    {
        Rig r;
        r.setBusTimeout(1000);
        r.send(WASHING, 600000);
        expect("state", r.state, {"Washing, Ø 1400"});
        report(r.longestPause(RIGHT) <= 20, "wrong gap");
    }
    testName = "silent since the start, monitoring on";
    for (uint32_t start : {0u, 0u - 30000u}) {
        Rig r(start);
        r.setBusTimeout(60000);
        r.idle(59000);
        expect("state", r.state, {});
        r.idle(3600 * 1000);
        expect("time", r.time, {" "});
        expect("state", r.state, {"Offline"});

        r.send(WASHING, 5000);
        expect("time", r.time, {" ", "1h 45m"});
        expect("state", r.state, {"Offline", "Washing, Ø 1400"});
        report(r.longestPause(LEFT) <= 20 && r.longestPause(RIGHT) <= 20, "time before the first frame in the log");
    }
    testName = "one chip silent since the start, monitoring on";
    for (int lost : {LEFT_CTRL_LOST | LEFT_DISPLAY_LOST, RIGHT_CTRL_LOST | RIGHT_DISPLAY_LOST}) {
        Rig r;
        r.setBusTimeout(60000);
        r.lost = lost;
        r.send(WASHING, 120000);
        expect("state", r.state, {"Offline"});
        r.lost = 0;
        r.send(WASHING, 5000);
        expect("state", r.state, {"Offline", "Washing, Ø 1400"});
    }
    testName = "single registers missing, monitoring on";
    for (int lost : {int(LEFT_CTRL_LOST), int(LEFT_DISPLAY_LOST), int(RIGHT_DISPLAY_LOST),
             LEFT_DISPLAY_LOST | RIGHT_DISPLAY_LOST}) {
        for (uint32_t start : {0u, 0u - 40000u}) {
            Rig r(start);
            r.setBusTimeout(60000);
            r.send(WASHING, 5000);
            r.lost = lost;
            r.send(WASHING, 59000);
            expect("state", r.state, {"Washing, Ø 1400"});
            r.send(WASHING, 600000);
            expect("time", r.time, {"1h 45m", " "});
            expect("state", r.state, {"Washing, Ø 1400", "Offline"});
            report(std::max(r.longestPause(LEFT), r.longestPause(RIGHT)) >= 659000, "gap not measured");

            // It returns with the current message, without the one from before.
            r.lost = 0;
            r.send({1, 0x441, 1, 0x044000}, 4000);
            expect("time", r.time, {"1h 45m", " ", "1h 44m"});
            expect("state", r.state, {"Washing, Ø 1400", "Offline", "Rinsing, Ø 1400"});
        }
    }
    testName = "right control register no longer sent, monitoring on";
    {
        Rig r;
        r.setBusTimeout(60000);
        r.send(WASHING, 5000);
        r.lost = RIGHT_CTRL_LOST;
        r.send(WASHING, 200000);
        expect("state", r.state, {"Washing, Ø 1400"});
    }
    testName = "silent for longer than millis() can count";
    {
        Rig r;
        r.setBusTimeout(60000);
        r.send(WASHING, 5000);
        r.idle(120000);
        r.now += 0u - 150000; // the overflow is 30 s later
        r.idle(60000);
        expect("state", r.state, {"Washing, Ø 1400", "Offline"});
        report(r.longestPause(LEFT) >= 0u - 60000, "gap shrinks");
        r.send(WASHING, 5000);
        expect("state", r.state, {"Washing, Ø 1400", "Offline", "Washing, Ø 1400"});
    }
}

static void testSketch() {
    testName = "Q/R: test sketch";
    sketch::Bench bench;
    sketch::bench = &bench;
    sketch::setup();
    sketch::loop();
    expect("time", bench.firmware.time, {" ", "1h 00m", "59 min", "8 min", "0 min", "---", " "});
    expect("delay", bench.firmware.delay, {"3h 00m", " "});
    expect("state", bench.firmware.state,
        {"Delayed start, Ø 1400", "Washing, Ø 1400", "Spinning, Ø 1400", "Finished, Ø 1400", "Fault, Ø 1400",
            "Door open"});
}

int main() {
    testStart();
    testTexts();
    testTransitions();
    testBlinking();
    testChangeWhileBlinking();
    testAlternating();
    testDelayedStart();
    testNoise();
    testBusTimeout();
    testSketch();

    printf("%d checks, %d failed\n", checks, failures);
    return failures != 0;
}
