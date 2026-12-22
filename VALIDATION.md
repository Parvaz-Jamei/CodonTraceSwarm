# Checkpoint 12 validation — 2026-10-13

Historical snapshot: `python3 tools/check.py --host /workspace/codontrace-genesis` passed against reference host `74c7b3f15c2d093da03e392094814d63a4997c2c` (now retained in `.github/workflows/native.yml` as the depth-64 negative control). The current pinned contract host and vendored fixtures live at `bc9d13df98bd37a0ba76e5a8f9775893d372dd69` (`v0.3.0b36`, `tests/golden/genesis_swarm/GENESIS_REV`; `protocol.py` and all 26 fixtures are unchanged since `3e6686d`). No host source was modified. Compiler flags for the native binaries are `-std=c++11 -Wall -Wextra -Wpedantic -Werror`.

| Suite | Result |
|---|---|
| Existing native codec | PASS, checks=117 |
| Command decoder, including 20,000 fuzz inputs | PASS, checks=607 |
| Dispatcher | PASS, checks=1848 |
| Command session | PASS, checks=196 |
| Clock and acquisition | PASS, checks=1101 |
| Independent clock review binary | PASS, checks=50 |
| Network inbox | PASS, checks=2377 |
| Independent network review binary | PASS, checks=87 |
| Millis32 and reconnect/inbox review binary | PASS, 290 checks |
| Pinned host hello, commands, session, clock, network | PASS |
| Nonblocking attempt seam | PASS, checks=108 |
| Sample scheduler, including burst | PASS, checks=36 |
| Six mock drivers | PASS, checks=82 |
| FDC2214 guard | PASS, checks=38 |
| Reconnect orchestrator | PASS, checks=174 |

The previously summed 6,383 native assertions are the first nine rows except the separate 290-check review binary (117+607+1848+196+1101+50+2377+87). They were re-run, not replaced. New checks are 415. These are synthetic protocol and mock-bus tests.

Attack coverage in the new binaries: scheduler burst does not catch up; SHT4x pressure bind/read is unsupported; FDC1004 second CAPDAC is `AlreadyApplied`; FDC2214 register divider 0 is not the divider-1 frequency; FDC211x precise conversion is `NotSupported`; the two FDC2214 frequency paths differ; a failed or QoS-incomplete reply publish does not call a successful `confirmReplyPublished`; disconnect during an in-flight reply increments `losses()` and leaves the reply pending; hello is serialized again before a reading after reconnect; clock-not-ready does not start a connect; invalid BME280, VL53L0X, HX711, FDC1004, and SHT4x results encode as JSON null with `valid:false`, not a valid numeric zero. A connect failure cancels the client before the attempt leaves Running. A handshake the inbox rejects is cancelled before another start. A serialized reading whose publish step fails returns Busy and is retried as those same bytes. An unrepresentable connect deadline does not stay in progress.

| Gate | Actual result |
|---|---|
| Phase 2 | PARTIAL |
| Phase 3 drivers | MOCK_ONLY |
| Phase 4 engine/panel | BLOCKED |
| Phase 5 soak/research | BLOCKED |
| Hardware bench | NOT_RUN |
| ESP32 flash | NOT_RUN |
| Overnight soak | NOT_RUN |
| Scientific RQ | NOT_RUN |
| Compiled for every listed architecture | PASS (compile only; CI compile matrix (evidence/arduino_compile_matrix.json, Actions run 39674582185)) |
| Run on a physical board | NOT_RUN |
| Engine-integrated drivers | NOT_RUN |

`architectures` is not tested board support. Boards under 128 KB SRAM are excluded. `ArduinoMqttAdapter` was not turned into the nonblocking seam and may still block. Mock sensor numbers are SYNTHETIC. No PASS is claimed for sensor bench, Wi-Fi/TLS/MQTT, soak, or scientific RQ.

## Version 0.13.0 — ESP32-S3 Round 2 Independent Verification (`a7e2aaf`)

Independent verifier Round 2 returned **PASS** on commit `a7e2aafc640e3ca7131aa0892ce4d1ae7b4488e0` (`feat/s3-serial-hil-hardening`) on physical `ESP32-S3` hardware (bare-wire digital loopback only):

- **Hardware / Toolchain**: `ESP32-S3` (`QFN56 rev v0.2`, 16 MB QIO flash, 8 MB OPI PSRAM, bare jumper `GPIO21 -> GPIO1`, `COM14`). Arduino core `esp32:esp32@2.0.17`, FQBN `esp32:esp32:esp32s3:PSRAM=opi,FlashSize=16M,FlashMode=qio,PartitionScheme=default_8MB,CDCOnBoot=default`, `--warnings all` (`0` own warnings, `0` total warnings). Note: Arduino core v2.0.17 reports `chip_rev: 0` while `esptool` reports `v0.2`.
- **`cts_0130_silicon_test` (external scratch sketch, 32 KB FreeRTOS task)**:
  - `LineFrame`: `"123456789" -> 0x29B1`, format/CRC/overflow/reset edge cases, `heap_delta: 0`.
  - `LoopbackGuard`: `settleUs` idle-to-active grace, `heap_delta: 0`; physical `GPIO21 -> GPIO1`: `1 kHz` -> `400 edges / 199996 us` OK + `LineFrame` round-trip; `2 kHz` -> `800 edges / 199999 us` `freq_drift`; DC LOW -> `stuck_low`; DC HIGH -> `stuck_high`.
  - `Bme280Comp` (**software math only; no physical BME280 sensor connected**): regression vector (`t_fine=4869`, `T=0.95`, `P=96983.64`, `H=69.9463`), guarded `dig_T1==0`, wide, adversarial, `INT32_MAX`, `INT32_MIN`, and all-zero cases.
  - `CommandDecoder`: `1e-400` subnormal underflow rejected.
  - `ReconnectOrchestrator`: `due_min=710`, `due_max=1210`, `max_live_close=1`, `max_live_disc=1`.
- **`swarm_s3_bench` (`0.12.11` vs `0.13.0`)**:
  - `0.12.11`: `pass:true`, `encode_1000_us:125314`, `heap_delta_bytes:0`.
  - `0.13.0` (`55595e0`): `pass:true`, `encode_1000_us:123476`, `heap_delta_bytes:0`, `flash=286349 B (8%)`, `ram=69332 B (21%)`, `wifi_flag_required_by_lib:true`, `wifi_radio_enabled:false`.
- **`examples/CoreSmoke` compile (`a7e2aaf`, `--warnings all`, 0 own warnings)**: `269849 B` flash (`8%`), `69788 B` RAM (`21%`, `257892 B` free).
- **Stack caveat**: `sizeof(cts::Sample) == 2088` and `sizeof(cts::Bme280Samples) == 6264`; avoid placing `Bme280Samples` on ESP32-S3 Arduino's default 8 KB `loopTask` stack (use static storage or a larger task stack).
- **CI & remaining `NOT_RUN`**:
  - `arduino.yml` compile matrix on `b1cd7dd`: **PASS** (`12/12` jobs succeeded, Actions run `51179903646`, including `esp32:esp32:esp32s3` on `esp32:esp32@3.3.12` and `macos-latest` `nano33ble`; compile only, recorded in `evidence/arduino_compile_matrix.json`).
  - Host-native ASan/UBSan (`ctest`, `pio test -e native`) and `native_noheap`: not re-verified in this local Windows shell (no host C++ compiler on `PATH`); check the `native.yml` Actions run for the commit.
  - All 7 physical I2C/FDC sensors (`bench`: `NOT_RUN`, `engine-integrated`: `NOT_RUN`).
  - Wi-Fi, TLS, MQTT broker round-trip (N06), classic `ESP32` (`esp32:esp32:esp32`) flash, `S2`/`C3`/`C6` compile/flash, overnight soak, and scientific RQ (N10).
