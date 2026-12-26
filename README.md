ESPHome-based firmware that adds WiFi connectivity and state reporting over MQTT to my old Miele Novotronic washing machine.

Detailed write-up:

https://www.reddit.com/r/esp8266/comments/msot24/i_implanted_a_brain_into_my_washing_machine/

## How it works

An ESP8266 (D1 mini) listens to the serial bus between the controller of the machine and its two MC14489 LED drivers. It only reads: all four pins are inputs. From the digits and LEDs it derives these sensors:

| Sensor | MQTT topic | Example |
|---|---|---|
| Time Left | `miele-novotronic/sensor/time_left/state` | `1h 45m`, `59 min`, `---` (fault), a single space if no time is shown |
| State | `miele-novotronic/sensor/state/state` | `Washing, Ø 1400, Short` |
| Start Delay | `miele-novotronic/sensor/start_delay/state` | `3h 00m` while waiting for a delayed start, otherwise a single space |

- Nothing is published until all required registers have been received. Until then the broker keeps the last retained value (exception: `bus_timeout`, see below).
- A change is published once it has been stable for 2 seconds (`debounce`). If something goes dark, for example when one program step follows another, it takes up to 4 seconds. If a text keeps changing faster than that, the current one is published at most every 10 seconds (5 times `debounce`).
- Blinking LEDs and digits are reported as lit, and `---` alternating with the time as `Fault`. With the default this covers dark phases, or a time in between, of up to 1 second, and of up to 3 seconds if the lit phases last at least 1 second. `debounce` can be set to `500ms` up to `10s` next to `bus_timeout`, but a shorter time also shortens these limits: with `500ms`, a LED that blinks once in 2 seconds changes State every time.
- State starts with `Door open` (display off), `Fault`, `Delayed start`, `Ready` or the lit program LEDs. That a dark display means an open door is an assumption in the code: the machine may also show this when it is switched off.
- The LED for soaking is not reported. According to an old comment in the code it is bit `0x200` of the right display register, but this has not been verified. If no other program LED is lit at the same time, State is `Ready` while soaking.

## Safety

**The electronics of a washing machine can carry mains voltage, even where it looks like low voltage: such controllers often have no isolation from the mains.** Whether this one is isolated is unknown. Unplug the machine before opening it, and leave the work to a qualified person if you are not one. Never connect a USB cable, a serial adapter or an oscilloscope to the ESP while it is connected to the machine and the machine is plugged in.

## Wiring

| D1 mini | Bus line |
|---|---|
| D5 (GPIO14) | data |
| D6 (GPIO12) | clock, data is read on the rising edge |
| D2 (GPIO4) | chip select of the left driver (digits), active low |
| D1 (GPIO5) | chip select of the right driver (LEDs), active low |

The pins can be changed in `miele-novotronic.yaml`. The internal pull-up resistors are off. D4 drives the status LED on the board.

Not documented here, because it has not been measured or recorded:

- the voltage levels of the four lines. The inputs of the ESP8266 are made for 3.3 V. Measure first, and use a level shifter if the bus has more.
- where to tap the bus and the supply voltage in the machine
- whether the ESP keeps running when the machine is switched off

The ESP and the bus need a common ground. If the controller is not isolated from the mains, that ground is not safe to touch either.

## Build and flash

Requires ESPHome 2026.12.2 or newer; this is the only version it was built with.

1. Create `secrets.yaml` next to `miele-novotronic.yaml`:

   ```yaml
   wifi_ssid: "..."
   wifi_pass: "..."
   ```

2. Adjust the MQTT broker in `miele-novotronic.yaml`. The default is `mqtt.local` without a login. If your broker requires one, add `mqtt_user` and `mqtt_pass` to `secrets.yaml` and uncomment the two lines below `broker`. This is recommended: without a login, any device in the network can read the messages or send fake ones.
3. Check and build:

   ```
   esphome config miele-novotronic.yaml
   esphome compile miele-novotronic.yaml
   ```

4. Remove the ESP from the machine, connect it over USB and flash it with `esphome upload miele-novotronic.yaml`. There is no `ota:` in the configuration, so updates over WiFi are not possible.

## Detecting a silent bus

If the bus falls silent, for example because the machine is switched off or a wire comes loose, the last state is kept. With `bus_timeout`, State changes to `Offline` instead, also if the bus is already silent when the ESP starts. It is enough that one of the three registers needed for decoding is missing: both registers of the left driver and the display register of the right one. This is off by default: it is not known whether the machine repeats all of them all the time. If it pauses during a long program step, that step would be reported as `Offline`.

To find out, uncomment `logger:` in `miele-novotronic.yaml` and subscribe to `miele-novotronic/debug`:

```
mosquitto_sub -h mqtt.local -t miele-novotronic/debug
```

Once a minute the log contains the longest pause since the start:

```
Longest pause of the bus so far: left display 40 ms, left ctrl 40 ms, right display 40 ms (frames: 12345, 12345, 12345)
```

Let it run through some complete programs, including the time before the start, rinse hold and the time after the end. If all three pauses always stay in the range of seconds, set `bus_timeout` to several times the longest one, but at least `10s`. If one of them reaches minutes, leave it off.

If a number of frames stays at 0, neither a time nor a state is published. Either the wiring or the signal is not right, or the machine does not repeat this register: a value is only accepted after it has been received three times in a row, so a machine that sends every change only once cannot be read with this firmware.

The log also shows the raw registers whenever they change.

## Tests

Decoding and debouncing do not depend on ESPHome and can be tested on a PC:

```
g++ -std=c++17 -Wall -Wextra -I miele-brain/tests/arduino -o test_miele.exe miele-brain/tests/test_miele.cpp
./test_miele.exe
```

`miele-brain/spimaster-test` is a sketch for an Arduino Uno that imitates the bus, to test a flashed ESP on the bench. Mind the notes on wiring and voltage at its beginning.
