// Imitates the display bus of the washing machine, to test the firmware on the bench.
//
// Written for an Arduino Uno (ATmega328P). Its outputs have 5 V, the inputs of the ESP8266 are made for 3.3 V:
// use a level shifter, and connect the grounds of both boards. Never connect it while the washing machine
// is connected.
//
//   Uno            D1 mini
//   11 (MOSI)      D5 (data)
//   13 (SCK)       D6 (clock)
//   10             D2 (chip select of the left chip)
//    9             D1 (chip select of the right chip)
//
// Do not run this on an ESP8266 as it is: its GPIO 9 and 10 are usually connected to the flash.

#include <SPI.h>

const int leftSelectPin = 10;
const int rightSelectPin = 9;

// The clock and the pauses are assumptions, they have not been measured at the machine. 125 kHz is the slowest clock
// that the SPI of the Uno can generate. It is high for only 4 us: if the ESP8266 reacts later, it misses the clock
// and drops the frame. So lost frames on the bench do not have to be an error of the firmware.
const SPISettings settings(125000, MSBFIRST, SPI_MODE0);
const int framePause = 1; // ms
const int cyclePause = 20; // ms

// Each scene is repeated for this long. The firmware reports it after at most 4 seconds.
const unsigned long sceneDuration = 10000; // ms

struct Scene {
  uint8_t leftCtrl;
  uint32_t leftDisplay;
  uint8_t rightCtrl;
  uint32_t rightDisplay;
};

const Scene scenes[] = {
  { 0x01, 0x000003, 0x01, 0x040800 }, // Delayed start, Ø 1400 / Start Delay 3h 00m
  { 0x01, 0x000001, 0x01, 0x042000 }, // Washing, Ø 1400 / 1h 00m
  { 0x43, 0x000950, 0x01, 0x042000 }, // Washing, Ø 1400 / 59 min
  { 0x47, 0x000800, 0x01, 0x040002 }, // Spinning, Ø 1400 / 8 min
  { 0x47, 0x000000, 0x01, 0x040004 }, // Finished, Ø 1400 / 0 min
  { 0x4f, 0x000ddd, 0x01, 0x040000 }, // Fault, Ø 1400 / ---
  { 0x00, 0x000000, 0x00, 0x000000 }, // Door open
};

// Sends the lowest `bytes` bytes of `value`, highest bit first.
void sendFrame(int selectPin, uint32_t value, int bytes) {
  digitalWrite(selectPin, LOW);
  delay(framePause);
  SPI.beginTransaction(settings);
  for (int i = bytes - 1; i >= 0; --i) {
    SPI.transfer(uint8_t(value >> (8 * i)));
  }
  SPI.endTransaction();
  delay(framePause);
  digitalWrite(selectPin, HIGH);
  delay(framePause);
}

void setup() {
  digitalWrite(leftSelectPin, HIGH);
  digitalWrite(rightSelectPin, HIGH);
  pinMode(leftSelectPin, OUTPUT);
  pinMode(rightSelectPin, OUTPUT);
  SPI.begin();
}

void loop() {
  for (const Scene& scene : scenes) {
    const unsigned long start = millis();
    // The firmware only accepts a value that it has received three times in a row.
    while (millis() - start < sceneDuration) {
      sendFrame(leftSelectPin, scene.leftCtrl, 1);
      sendFrame(leftSelectPin, scene.leftDisplay, 3);
      sendFrame(rightSelectPin, scene.rightCtrl, 1);
      sendFrame(rightSelectPin, scene.rightDisplay, 3);
      delay(cyclePause);
    }
  }
}
