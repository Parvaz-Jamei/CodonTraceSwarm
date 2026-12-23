# Arduino portability — version 0.13.0

The current profile is not for every Arduino board. `library.properties` lists only
architectures whose boards have enough SRAM for this build. Eleven examples print a
local Serial line and are compiled in CI for one FQBN per listed architecture (table
below), plus `esp32:esp32:esp32s3` added in `0.13.0` (verified in CI: run `51179903646` `12/12` on `0.13.0`/`b1cd7dd`, run `51205132088` `12/12` and `native.yml` run `51205132110` `3/3` on `5e88947a`).
Local sketches do not connect or read a chip. Only one `ESP32-S3` unit has been
flashed for bare-wire digital loopback and codec/math verification (`VALIDATION.md`);
no other board was flashed and no physical sensors, Wi-Fi, TLS, or MQTT brokers were
bench-tested.

## Why boards were removed

Native sizes, host measurement not an MCU map: `Device` 34,928 bytes,
`CommandSession` 12,352, `NetworkInbox` 16,824. Together that is 64,104 bytes,
almost all fixed buffers (`TxBytes` 8192, eight channel records, three 4096-byte
inbox frames plus assembly). A sketch that also keeps a transmit buffer adds
another 8192. On AVR, `double` is 32-bit so `Device` shrinks by about 4 KB and
is still far above 16 KB.

A board stays eligible only when its SRAM is at least 128 KB, leaving headroom
for the core, stack, and radio. No small-memory profile exists, so these parts
are unsupported rather than silently truncated.

| Removed | SRAM | architectures id |
|---|---|---|
| UNO R3, Nano, Leonardo | 2–2.5 KB | avr |
| Mega 2560 | 8 KB | avr |
| Nano Every, Uno WiFi Rev2 | 6 KB | megaavr |
| UNO R4 Minima / WiFi | 32 KB | renesas_uno |
| MKR family, Nano 33 IoT, Zero | 32 KB | samd |
| Due | 96 KB | sam |
| ESP8266 | about 50 KB usable with Wi-Fi | esp8266 |
| STM32F103 Blue Pill and other small STM32 parts | 20 KB class | stm32 |
| nRF52832, Nicla Sense ME | 64 KB | nrf52, mbed_nicla |

SAMD51 boards have enough RAM, but they share the `samd` id with SAMD21, so the
whole architecture is excluded. STM32 parts with 128 KB or more are excluded for
the same reason: one id covers the 20 KB parts.

## Eligible, compile-tested in CI, not flashed

Every example is compiled for one FQBN per architecture on each push
(`.github/workflows/arduino.yml`, recorded in `evidence/arduino_compile_matrix.json`).
Only the FQBN named here was compiled; other boards of the same family were not.

| architectures id | Examples | SRAM | Verified |
|---|---|---|---|
| esp32 | ESP32, S2, S3, C3, C6 | 272 KB and up | `esp32:esp32:esp32` and `esp32:esp32:esp32s3` on esp32 core 3.3.12 compiled in CI (`arduino-cli` 1.5.1, run `51179903646`, 12/12 jobs succeeded), not flashed in CI. `esp32:esp32:esp32s3` (PSRAM=opi, 16 MB QIO, 8 MB partition) also compiled locally on core 2.0.17 (`CoreSmoke`: 269,849 B flash [8%], 69,788 B RAM [21%], 257,892 B free; `swarm_s3_bench`: 286,349 B flash [8%], 69,332 B RAM [21%]) and flashed for bare-wire digital loopback only (`VALIDATION.md`). S2/C3/C6 not compiled or flashed |
| rp2040 | Pico, Pico 2 on the Earle core | 264 KB and up | `rp2040:rp2040:rpipico` on rp2040 core 6.3.0 compiled (arduino-cli 1.5.1, run 39674582185), not flashed. Pico 2 not compiled |
| mbed_nano | Nano 33 BLE | 256 KB | `arduino:mbed_nano:nano33ble` on mbed_nano 4.6.0 (Linux, Windows, macOS hosts) compiled (arduino-cli 1.5.1, run 39674582185), not flashed |
| mbed_rp2040 | Nano RP2040 Connect | 264 KB | `arduino:mbed_rp2040:pico` on mbed_rp2040 4.6.0 compiled (arduino-cli 1.5.1, run 39674582185), not flashed |
| mbed_portenta | Portenta H7 | megabytes | `arduino:mbed_portenta:envie_m7` on mbed_portenta 4.6.0 compiled (arduino-cli 1.5.1, run 39674582185), not flashed |
| mbed_giga | Giga R1 | megabytes | `arduino:mbed_giga:giga` on mbed_giga 4.6.0 compiled (arduino-cli 1.5.1, run 39674582185), not flashed |
| mbed_opta | Opta | megabytes | `arduino:mbed_opta:opta` on mbed_opta 4.6.0 compiled (arduino-cli 1.5.1, run 39674582185), not flashed |
| renesas_portenta | Portenta C33 | 512 KB | `arduino:renesas_portenta:portenta_c33` on renesas_portenta 1.6.0 compiled (arduino-cli 1.5.1, run 39674582185), not flashed |

Eligibility is not Wi-Fi or TLS. Optional sensor headers call another library; they were compiled here and not flashed. `CoreSmoke` still constructs a
full `Device` and prints the local hello. On Nano 33 BLE that sketch linked at
91,288 bytes of flash and 87,616 bytes of RAM. `CheckInclude` linked at 85,392
flash and 44,552 RAM. `PortableClock` linked at 85,744 flash and 44,576 RAM.
Nothing was uploaded. The same source is what Arduino IDE builds on Windows,
Linux, and macOS; the size figures above are from Nano 33 BLE only.

Sensor sketches `Bme280Adafruit`, `Sht4xAdafruit`, `Ina219Adafruit`, `Vl53l0xAdafruit`,
`Hx711Bogde`, `Fdc1004Protocentral`, `FdcxCapSense`, and `AnySensorLibrary` also
compile in CI for every FQBN below after those vendor libraries are installed. That compile
does not mean a chip answered.

## Compile an eligible board

Install that board core first. This script does not install cores, upload, or
touch hardware. A missing CLI is NOT_RUN. A compiler error is FAIL, never PASS.

```sh
python3 tools/check_arduino.py --fqbn YOUR:CORE:BOARD \
  --example CoreSmoke --output build-board-core
python3 tools/check_arduino.py --fqbn YOUR:CORE:BOARD \
  --example PortableClock --output build-board-clock
```

Full qualification still needs a memory map, toolchain pin, and hardware tests.
`PortableClock` does not construct `Device` and does not prove the full profile.
Stack sizing caveat: `sizeof(cts::Sample) == 2088` bytes and
`sizeof(cts::Bme280Samples) == 6264` bytes. On ESP32-S3 Arduino's default 8 KB
`loopTask` stack, avoid placing `cts::Bme280Samples` on the `loopTask` stack;
use static storage or a larger FreeRTOS task stack.

## Generic millis counter

`cts::Millis32` observes an unsigned 32-bit counter. It is not UTC and it does
not make a removed board supported.

## Compiler warnings in CI

`.github/workflows/arduino.yml` compiles with `arduino-cli compile --warnings all`.
arduino-cli has no portable warnings-as-errors switch, and adding `-Werror` through
`compiler.cpp.extra_flags` would also fail on warnings inside board cores and the seven
third-party sensor libraries, which this repository does not control. So the job fails
when any warning points into this library's `src/` or an example sketch, and only prints
warnings from cores and sensor libraries. The host-native builds (`tools/check.py`,
`platformio.ini`) use `-Wall -Wextra -Wpedantic -Werror` with no exception.
