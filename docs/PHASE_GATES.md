# Phase gates — 0.13.0

`library.properties` lists only architectures with at least 128 KB SRAM. It is **not** tested board support. AVR, megaAVR, SAMD21, UNO R4, ESP8266, Due and other smaller parts are unsupported. Nano 33 BLE and ESP32 classic examples were compiled in CI and not flashed. One `ESP32-S3` unit (`COM14`, core `2.0.17`) was flashed for bare-wire digital loopback and codec/math verification only (`VALIDATION.md`). No physical I2C/FDC sensor, Wi-Fi, TLS, or MQTT broker was bench-tested.

Checkpoint number is not a phase number. Phase 2 stays **PARTIAL**. Phase 3 mock drivers stay **mock-only**. Vendor wrappers are a separate row: compile-tested, bench **NOT_RUN**, engine **NOT_RUN**. That is not a hardware PASS. Phase 4 engine/panel and phase 5 soak/research are **BLOCKED**.

| Phase | Status | What this checkpoint actually did |
|---|---|---|
| 1 — core and contract | PARTIAL | Existing codec, grants, and host pin kept. No new memory-map or full-phase PASS. |
| 2 — network, clock, queue | PARTIAL | Native reconnect orchestrator and a separate nonblocking connect seam. `ArduinoMqttAdapter` stays synchronous, may block, and does **not** implement that seam. No board TLS, Wi-Fi, or MCU cancellation. |
| 3 — sensors and FDC | MOCK_ONLY | Six injected-bus mock drivers plus an FDC2214 guard that does not link FDCxCapSense. Only mock-tested may be PASS. |
| 3 — vendor wrappers | COMPILE_TESTED | Separate from mock-tested. Wrappers and example sketches are compile-tested for FQBN `arduino:mbed_nano:nano33ble` only. Bench NOT_RUN. Engine NOT_RUN. Not a hardware PASS. |
| 4 — command engine and panel | BLOCKED | No shared engine/panel trace, replay, or hardware sample loop. |
| 5 — soak and research | BLOCKED | No baseline/shadow/active run, no overnight soak, no scientific RQ result. |

| Gate | Status | Why |
|---|---|---|
| Hardware bench | PARTIAL (bare-wire digital loopback on one `ESP32-S3` only) | `GPIO21->GPIO1` digital loopback (`LineFrame`, `LoopbackGuard`) and codec/math harness verified on `COM14` (`a7e2aaf`, core `2.0.17`). Other chips, physical sensor calibration, Wi-Fi, TLS, and MQTT brokers: `NOT_RUN`. |
| ESP32 flash | PARTIAL (`ESP32-S3` only) | One `ESP32-S3` QFN56 v0.2 (`COM14`, core `2.0.17`) flashed for bare-wire loopback and `swarm_s3_bench`. Classic `ESP32` (`esp32:esp32:esp32`), `S2`, `C3`, and `C6`: `NOT_RUN`. |
| Overnight soak | NOT_RUN | Not started. Do not relabel a short native or bench test as soak. |
| Scientific RQ | NOT_RUN | No preregistered research result. Interoperability tests are not discoveries. |
| Compiled on board | PARTIAL (`ESP32-S3` bare-wire harness only) | External scratch harness and `swarm_s3_bench` ran on `ESP32-S3` (core `2.0.17`). `CoreSmoke` and sensor wrappers were compile-tested only. |
| Engine-integrated | NOT_RUN | Samples can be encoded by `Device`. They are not wired into the Genesis engine or panel. |

A PASS in `docs/DRIVER_STATUS.md` applies only to the mock-tested column. Copying that word into bench, flash, soak, or RQ columns is a false claim.
