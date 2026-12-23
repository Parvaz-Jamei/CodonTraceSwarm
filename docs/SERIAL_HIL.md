# Wired Serial Framing and Digital-I/O Health Guards

`CodonTraceSwarm` keeps `genesis_swarm_v1`/`v2`, MQTT (`cts/ArduinoMqttAdapter.h`), sensor wrappers, and `cts::ReconnectOrchestrator` as first-class paths. For wired or bench experiments that do not run a Wi-Fi/MQTT stack, two domain-agnostic, zero-heap C++11 headers are provided under `src/cts/`:

- `src/cts/LineFrame.h` — CRC-16/CCITT-FALSE line framing for byte-stream transports (such as UART/USB-Serial, RS-485 bridges, or test harnesses).
- `src/cts/LoopbackGuard.h` — latch-on-fault health guard for expected-vs-measured digital levels and pulse-train transition rates (with USB-Serial/GPIO loopback HIL as one example use case).

Both headers avoid `<Arduino.h>`, vendor SDK headers, heap allocation, and fixed pin or frequency assumptions. Every threshold, window, settle time, drift tolerance, and transition-per-cycle count is caller-configured.

## Wire Constraint (`genesis_swarm_v2`)

At the pinned `codontrace-genesis` contract commit `bc9d13df98bd37a0ba76e5a8f9775893d372dd69` (`v0.3.0b36`; `protocol.py` unchanged since `3e6686d`), `src/codontrace/swarm/protocol.py` (lines 86–89) requires `"wifi": true` in `hello` payloads and forbids extra keys. To preserve 100% compatibility with all 26 SHA-256-pinned fixtures, `SessionConfig`, `Device::begin()`, and `Device::hello()` are unchanged.

Note on `codontrace.swarm.serial_sensor` (`v0.3.0b36`): that host-side serial streamer sends `H\n` (hello) and `S <start_ms>\n` (reading) and passes raw `\n`-terminated lines (up to `8192` bytes) directly to `protocol.decode()` without stripping any CRC suffix. If a wired setup uses `cts::LineFrame` (`<payload>*<XXXX>\n`) for transport integrity, the host bridge must verify and strip `*<XXXX>` before forwarding the JSON line to `protocol.decode()`.

When forwarding `genesis_swarm_v2` JSON lines over a wired stream transport (for example, USB-Serial to a host bridge), wrap each encoded JSON line with `cts::formatLineFrame()` and parse incoming bytes with `cts::LineFrameDecoder<MaxPayload>`:

- Wire format: `<payload>*<XXXX>\n` (uppercase 4-digit hex CRC-16/CCITT-FALSE: poly `0x1021`, init `0xFFFF`, unreflected, xorout `0x0000`).
- `formatLineFrame()` rejects null pointers, embedded `'\0'`, `'\r'`, `'\n'`, or `'*'`, and insufficient buffer capacity (always setting `out[0] = '\0'` when `out && cap > 0`).
- `LineFrameDecoder<MaxPayload>` uses a fixed buffer of `MaxPayload + 6` bytes, rejects embedded `'\0'`/`'\r'`, missing/short/long/lowercase/non-hex CRCs, bad CRCs, and lines exceeding `MaxPayload`, and exposes saturating `uint64_t` counters (`ok()`, `crcErrors()`, `overflows()`, `formatErrors()`, `invalidChars()`).
- On overflow, `overflows()` increments once, `overflowed()` becomes `true`, and `feed()` returns `Overflow` while dropping bytes until `'\n'` resynchronizes to `Incomplete`. Calling `reset()` clears line/overflow/error state immediately without waiting for `'\n'` while preserving counters.

## Digital-I/O and Pulse-Train Monitoring (`cts::LoopbackGuard`)

`cts::LoopbackGuard` follows the `Millis32`/`MonitoredClock` latch-on-fault convention:

- `LoopbackConfig` validates `minFreqHz <= maxFreqHz`, `stuckTimeoutUs > 0`, and `expectedTransitions > 0` in the constructor; invalid configs immediately latch `LoopbackFault::InvalidConfig`.
- `observeLevel(expectedOut, measuredIn, nowUs)` enforces monotonic `nowUs` (`TimeRollback`), latches `OpenWire` when `measuredIn != expectedOut` persists for `>= settleUs` (immediately when `settleUs == 0`), and latches `StuckLow` or `StuckHigh` when `measuredIn` stays unchanged for `>= stuckTimeoutUs` while both expected High and Low states were observed during that span.
- `observePulseWindow(edgeCount, windowUs, nowUs)` enforces monotonic `nowUs` and `windowUs > 0` (`InvalidInput`), compares `edgeCount * 1_000_000` against `[minFreqHz, maxFreqHz] * expectedTransitions * windowUs` using exact pure-C++11 128-bit integer arithmetic (no floats, no overflow, no `__int128`), and latches `FreqDrift` when `consecutiveDrift > maxDriftCount`. Note: a 0-edge window has an effective rate of 0 Hz and is reported as `FreqDrift` (when outside `[minFreqHz, maxFreqHz]`); callers requiring distinct `StuckLow` / `StuckHigh` level faults should call `observeLevel()`. Callers driving steady 0%/100% DC rails should either skip `observePulseWindow()` (using an `interior` duty guard) or monitor levels via `observeLevel()`.
- Once latched, subsequent calls return `false` without overwriting the root-cause fault.

## Runtime Heap Note (newlib / FreeRTOS)

`CodonTraceSwarm` core classes (`Millis32`, `MonitoredClock`, `CommandDecoder`, `LineFrame`, `LoopbackGuard`) perform **0 B** of heap allocation of their own. On ESP32/newlib targets with per-task `_reent` enabled, however, the **first** `std::strtod()` call (`src/cts/Command.cpp:354`) parsing an extreme exponent (for example `"1e-400"`) inside a newly created FreeRTOS task triggers a one-time lazy allocation in newlib's `_Balloc` multiprecision helper, which retains blocks on that task's `_reent` freelist (observed empirically on ESP32-S3 via `generality_heap_probe.json` as `-1672 B` on the first `"1e-400"` call, `0 B` on `second_1e400_alone`, and `0 B` on `pass2`). Warm up `CommandDecoder` (or account for `_reent` initialization) before measuring per-task free-heap deltas on newlib targets.

## Verification Status

`LineFrame.h` and `LoopbackGuard.h` were verified on one physical `ESP32-S3` unit (`QFN56 rev v0.2`, `COM14`, Arduino core `esp32:esp32@2.0.17`, commit `a7e2aaf`) using bare-wire digital loopback and an external 32 KB FreeRTOS test task (`VALIDATION.md`). No physical I2C/FDC sensor, Wi-Fi, TLS, MQTT broker, or classic ESP32 flash was tested. Stack note: `sizeof(cts::Sample) == 2088` and `sizeof(cts::Bme280Samples) == 6264`; on Arduino's default 8 KB `loopTask` stack, avoid placing `Bme280Samples` on the `loopTask` stack (use static storage or a larger task stack). Verified CI status: `arduino.yml` run `51179903646` (`12/12` on `0.13.0` / `b1cd7dd`), plus `arduino.yml` run `51205132088` (`12/12`) and `native.yml` run `51205132110` (`3/3`) on `5e88947a` (compile/native CI only; see `.github/workflows/arduino.yml` and `.github/workflows/native.yml`).
