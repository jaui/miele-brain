#pragma once

// Just enough Arduino to run the test sketch on a PC. Its pins are wired to a Firmware.

#include "../firmware.h"

#include <cstdint>

enum { LOW, HIGH };
enum { OUTPUT = 1 };
enum { LSBFIRST, MSBFIRST };
enum { SPI_MODE0 };

struct Bench {
    Firmware firmware;
    uint32_t now = 0;
};
static Bench* bench = nullptr;

static uint32_t millis() {
    return bench->now;
}

static void delay(uint32_t ms) {
    while (ms--) {
        bench->firmware.loop(++bench->now);
    }
}

static void pinMode(int, int) {}

static void digitalWrite(int pin, int level) {
    bench->firmware.chipSelect(pin == 10 ? LEFT : RIGHT, level == HIGH);
}

struct SPISettings {
    int bitOrder;
    SPISettings(uint32_t, int order, int) : bitOrder(order) {}
};

static struct {
    int bitOrder = MSBFIRST;

    void begin() {}
    void beginTransaction(const SPISettings& settings) {
        bitOrder = settings.bitOrder;
    }
    void endTransaction() {}

    uint8_t transfer(uint8_t value) {
        for (int i = 0; i < 8; ++i) {
            bench->firmware.clock((value >> (bitOrder == MSBFIRST ? 7 - i : i)) & 1);
        }
        return 0;
    }
    void transfer(void* data, size_t bytes) {
        for (size_t i = 0; i < bytes; ++i) {
            transfer(static_cast<uint8_t*>(data)[i]);
        }
    }
} SPI;
