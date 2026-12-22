// SPDX-License-Identifier: MIT
// Native tests for LineFrame.h, LoopbackGuard.h, Bme280Comp.h edge cases,
// CommandDecoder strtod underflow handling, and ReconnectOrchestrator fixes.
// Synthetic inputs only; no hardware, pin, broker, or Genesis host required.
#include "cts/Command.h"
#include "cts/LineFrame.h"
#include "cts/LoopbackGuard.h"
#include "cts/ReconnectOrchestrator.h"
#include "cts/sensors/Bme280Comp.h"
#include "session_fixture.h"
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <limits>
#include <string>

static int checks = 0, failures = 0;
#define CHECK(expr)                                                            \
  do {                                                                         \
    ++checks;                                                                  \
    if (!(expr)) {                                                             \
      ++failures;                                                              \
      std::cerr << "FAIL " << __LINE__ << ": " #expr "\n";                     \
    }                                                                          \
  } while (0)

static bool feedAll(cts::LineFrameDecoder<16> &dec, const char *data,
                    size_t len, cts::LineFrameCode &lastCode,
                    const char *&payloadOut, size_t &lenOut) {
  lastCode = cts::LineFrameCode::Incomplete;
  payloadOut = nullptr;
  lenOut = 0;
  for (size_t i = 0; i < len; ++i) {
    lastCode = dec.feed(static_cast<uint8_t>(data[i]), payloadOut, lenOut);
    if (lastCode != cts::LineFrameCode::Incomplete)
      return true;
  }
  return false;
}

static void testLineFrame() {
  // Standard CRC-16/CCITT-FALSE check vector.
  const char *vec = "123456789";
  CHECK(cts::crc16CcittFalse(reinterpret_cast<const uint8_t *>(vec), 9) ==
        0x29B1u);
  CHECK(cts::crc16CcittFalse(reinterpret_cast<const uint8_t *>(""), 0) ==
        0xFFFFu);
  CHECK(cts::crc16CcittFalse(nullptr, 4) == 0xFFFFu);

  // Format round-trip and invalid inputs.
  char frame[64];
  char badFrame[64];
  std::memset(frame, 'X', sizeof(frame));
  std::memset(badFrame, 'X', sizeof(badFrame));
  CHECK(cts::formatLineFrame(vec, 9, frame, sizeof(frame)));
  CHECK(std::strcmp(frame, "123456789*29B1\n") == 0);
  CHECK(cts::formatLineFrame("", 0, badFrame, sizeof(badFrame)));
  CHECK(std::strcmp(badFrame, "*FFFF\n") == 0);
  CHECK(!cts::formatLineFrame(nullptr, 1, badFrame, sizeof(badFrame)));
  CHECK(badFrame[0] == '\0');
  CHECK(!cts::formatLineFrame("abc", 3, nullptr, 16));
  CHECK(!cts::formatLineFrame("a\0b", 3, badFrame, sizeof(badFrame)));
  CHECK(badFrame[0] == '\0');
  CHECK(!cts::formatLineFrame("a\rb", 3, badFrame, sizeof(badFrame)));
  CHECK(badFrame[0] == '\0');
  CHECK(!cts::formatLineFrame("a\nb", 3, badFrame, sizeof(badFrame)));
  CHECK(badFrame[0] == '\0');
  CHECK(!cts::formatLineFrame("a*b", 3, badFrame, sizeof(badFrame)));
  CHECK(badFrame[0] == '\0');
  // Exact boundary capacity: len + 7 succeeds, len + 6 fails.
  char tight[16];
  CHECK(!cts::formatLineFrame(vec, 9, tight, 15));
  CHECK(tight[0] == '\0');
  CHECK(cts::formatLineFrame(vec, 9, tight, 16));
  CHECK(std::strcmp(tight, "123456789*29B1\n") == 0);
  CHECK(!cts::formatLineFrame(vec, std::numeric_limits<size_t>::max(),
                              badFrame, sizeof(badFrame)));
  CHECK(badFrame[0] == '\0');

  // Decode valid frames including exact MaxPayload (16 bytes).
  cts::LineFrameDecoder<16> dec;
  cts::LineFrameCode code = cts::LineFrameCode::Incomplete;
  const char *out = nullptr;
  size_t outLen = 0;
  CHECK(feedAll(dec, frame, std::strlen(frame), code, out, outLen));
  CHECK(code == cts::LineFrameCode::Ok);
  CHECK(outLen == 9 && out && std::strcmp(out, vec) == 0);
  CHECK(dec.ok() == 1);

  const char *maxPayload = "0123456789ABCDEF";
  CHECK(cts::formatLineFrame(maxPayload, 16, frame, sizeof(frame)));
  CHECK(feedAll(dec, frame, std::strlen(frame), code, out, outLen));
  CHECK(code == cts::LineFrameCode::Ok);
  CHECK(outLen == 16 && out && std::strcmp(out, maxPayload) == 0);
  CHECK(dec.ok() == 2);

  // Format and CRC rejections.
  CHECK(feedAll(dec, "abc\n", 4, code, out, outLen));
  CHECK(code == cts::LineFrameCode::BadFormat);
  CHECK(feedAll(dec, "a*12\n", 5, code, out, outLen));
  CHECK(code == cts::LineFrameCode::BadFormat);
  CHECK(feedAll(dec, "a*abcd\n", 7, code, out, outLen));
  CHECK(code == cts::LineFrameCode::BadFormat);
  CHECK(feedAll(dec, "a*ZZZZ\n", 7, code, out, outLen));
  CHECK(code == cts::LineFrameCode::BadFormat);
  CHECK(dec.formatErrors() == 4);

  // Long CRC (> 4 chars) and second '*' poison until '\n'.
  const char *longCrc = "a*12345\n";
  CHECK(feedAll(dec, longCrc, std::strlen(longCrc), code, out, outLen));
  CHECK(code == cts::LineFrameCode::BadFormat);
  CHECK(dec.feed(static_cast<uint8_t>('\n'), out, outLen) ==
        cts::LineFrameCode::Incomplete);
  const char *dblStar = "a*b*1234\n";
  CHECK(feedAll(dec, dblStar, std::strlen(dblStar), code, out, outLen));
  CHECK(code == cts::LineFrameCode::BadFormat);
  CHECK(dec.feed(static_cast<uint8_t>('\n'), out, outLen) ==
        cts::LineFrameCode::Incomplete);
  CHECK(dec.formatErrors() == 6);

  // Bad CRC.
  CHECK(feedAll(dec, "123456789*0000\n", 15, code, out, outLen));
  CHECK(code == cts::LineFrameCode::BadCrc);
  CHECK(dec.crcErrors() == 1);

  // Embedded '\0' and '\r'.
  const char badNul[] = {'a', '\0', 'b', '\n'};
  CHECK(feedAll(dec, badNul, sizeof(badNul), code, out, outLen));
  CHECK(code == cts::LineFrameCode::InvalidChar);
  CHECK(dec.feed(static_cast<uint8_t>('\n'), out, outLen) ==
        cts::LineFrameCode::Incomplete);
  const char *badCr = "a\rb\n";
  CHECK(feedAll(dec, badCr, std::strlen(badCr), code, out, outLen));
  CHECK(code == cts::LineFrameCode::InvalidChar);
  CHECK(dec.feed(static_cast<uint8_t>('\n'), out, outLen) ==
        cts::LineFrameCode::Incomplete);
  CHECK(dec.invalidChars() == 2);

  // Overflow: drop until '\n', single counter increment, resync on '\n'.
  const char *over = "0123456789ABCDEFG*0000\n";
  CHECK(feedAll(dec, over, std::strlen(over), code, out, outLen));
  CHECK(code == cts::LineFrameCode::Overflow);
  CHECK(dec.overflowed());
  CHECK(dec.overflows() == 1);
  CHECK(dec.feed(static_cast<uint8_t>('Z'), out, outLen) ==
        cts::LineFrameCode::Overflow);
  CHECK(dec.overflows() == 1);
  CHECK(dec.feed(static_cast<uint8_t>('\n'), out, outLen) ==
        cts::LineFrameCode::Incomplete);
  CHECK(!dec.overflowed());

  // Explicit reset() clears overflow immediately while preserving counters.
  CHECK(feedAll(dec, over, 17, code, out, outLen));
  CHECK(code == cts::LineFrameCode::Overflow);
  CHECK(dec.overflowed());
  CHECK(dec.overflows() == 2);
  dec.reset();
  CHECK(!dec.overflowed());
  CHECK(dec.overflows() == 2);
  CHECK(cts::formatLineFrame("ok", 2, frame, sizeof(frame)));
  CHECK(feedAll(dec, frame, std::strlen(frame), code, out, outLen));
  CHECK(code == cts::LineFrameCode::Ok);
  CHECK(outLen == 2 && std::strcmp(out, "ok") == 0);
  CHECK(dec.ok() == 3);

  // Saturating counter helper boundary.
  uint64_t sat = UINT64_MAX - 1u;
  cts::line_frame_detail::bumpCounter(sat);
  CHECK(sat == UINT64_MAX);
  cts::line_frame_detail::bumpCounter(sat);
  CHECK(sat == UINT64_MAX);
}

static void testLoopbackGuard() {
  // Invalid configurations latch immediately.
  cts::LoopbackGuard def;
  CHECK(def.latched() && def.fault() == cts::LoopbackFault::InvalidConfig);
  CHECK(!def.observeLevel(true, true, 10));

  cts::LoopbackConfig badRange;
  badRange.minFreqHz = 200;
  badRange.maxFreqHz = 100;
  badRange.stuckTimeoutUs = 1000;
  cts::LoopbackGuard gRange(badRange);
  CHECK(gRange.fault() == cts::LoopbackFault::InvalidConfig);

  cts::LoopbackConfig badTrans;
  badTrans.minFreqHz = 10;
  badTrans.maxFreqHz = 20;
  badTrans.stuckTimeoutUs = 1000;
  badTrans.expectedTransitions = 0;
  cts::LoopbackGuard gTrans(badTrans);
  CHECK(gTrans.fault() == cts::LoopbackFault::InvalidConfig);

  // Valid config base.
  cts::LoopbackConfig cfg;
  cfg.minFreqHz = 95;
  cfg.maxFreqHz = 105;
  cfg.stuckTimeoutUs = 5000;
  cfg.settleUs = 0;
  cfg.maxDriftCount = 0;
  cfg.expectedTransitions = 2;

  // Immediate OpenWire when settleUs == 0.
  cts::LoopbackGuard gOpen0(cfg);
  CHECK(!gOpen0.observeLevel(true, false, 100));
  CHECK(gOpen0.fault() == cts::LoopbackFault::OpenWire);
  CHECK(gOpen0.health().mismatches == 1);
  // Latch immutability: later rollback cannot overwrite OpenWire.
  CHECK(!gOpen0.observeLevel(true, true, 50));
  CHECK(gOpen0.fault() == cts::LoopbackFault::OpenWire);

  // Settle grace respected when settleUs > 0.
  cfg.settleUs = 1000;
  cts::LoopbackGuard gOpenGrace(cfg);
  CHECK(gOpenGrace.observeLevel(true, false, 0));
  CHECK(gOpenGrace.observeLevel(true, false, 999));
  CHECK(!gOpenGrace.latched());
  CHECK(!gOpenGrace.observeLevel(true, false, 1000));
  CHECK(gOpenGrace.fault() == cts::LoopbackFault::OpenWire);

  // StuckLow requires both expected High and Low during unchanged span AND
  // must respect settleUs grace on idle-to-active transitions.
  cts::LoopbackGuard gLow(cfg);
  CHECK(gLow.observeLevel(false, false, 0));
  CHECK(gLow.observeLevel(false, false, 6000));
  CHECK(!gLow.latched());
  CHECK(gLow.observeLevel(true, false, 6500));
  CHECK(!gLow.latched());
  CHECK(gLow.observeLevel(true, false, 7499));
  CHECK(!gLow.latched());
  CHECK(!gLow.observeLevel(true, false, 7600));
  CHECK(gLow.fault() == cts::LoopbackFault::StuckLow);

  // StuckHigh respects settleUs grace symmetrically.
  cts::LoopbackGuard gHigh(cfg);
  CHECK(gHigh.observeLevel(true, true, 0));
  CHECK(gHigh.observeLevel(true, true, 6000));
  CHECK(!gHigh.latched());
  CHECK(gHigh.observeLevel(false, true, 6500));
  CHECK(!gHigh.latched());
  CHECK(gHigh.observeLevel(false, true, 7499));
  CHECK(!gHigh.latched());
  CHECK(!gHigh.observeLevel(false, true, 7600));
  CHECK(gHigh.fault() == cts::LoopbackFault::StuckHigh);

  // Monotonic rollback on level and pulse window.
  cts::LoopbackGuard gRb1(cfg);
  CHECK(gRb1.observeLevel(true, true, 100));
  CHECK(!gRb1.observeLevel(true, true, 99));
  CHECK(gRb1.fault() == cts::LoopbackFault::TimeRollback);

  cts::LoopbackGuard gRb2(cfg);
  CHECK(gRb2.observePulseWindow(200, 1000000, 1000000));
  CHECK(!gRb2.observePulseWindow(200, 1000000, 999999));
  CHECK(gRb2.fault() == cts::LoopbackFault::TimeRollback);

  // Zero windowUs latches InvalidInput.
  cts::LoopbackGuard gZeroWin(cfg);
  CHECK(!gZeroWin.observePulseWindow(10, 0, 100));
  CHECK(gZeroWin.fault() == cts::LoopbackFault::InvalidInput);

  // FreqDrift low/high with maxDriftCount == 0.
  cts::LoopbackGuard gDriftLow(cfg);
  CHECK(!gDriftLow.observePulseWindow(189, 1000000, 1000000));
  CHECK(gDriftLow.fault() == cts::LoopbackFault::FreqDrift);
  cts::LoopbackGuard gDriftHigh(cfg);
  CHECK(!gDriftHigh.observePulseWindow(211, 1000000, 1000000));
  CHECK(gDriftHigh.fault() == cts::LoopbackFault::FreqDrift);

  // maxDriftCount == 2 tolerates two out-of-band windows and resets on in-band.
  cfg.maxDriftCount = 2;
  cts::LoopbackGuard gTol(cfg);
  CHECK(gTol.observePulseWindow(10, 1000000, 1000000));
  CHECK(gTol.observePulseWindow(10, 1000000, 2000000));
  CHECK(gTol.health().consecutiveDrift == 2 && !gTol.latched());
  CHECK(gTol.observePulseWindow(200, 1000000, 3000000));
  CHECK(gTol.health().consecutiveDrift == 0 && !gTol.latched());
  CHECK(gTol.observePulseWindow(500, 1000000, 4000000));
  CHECK(gTol.observePulseWindow(500, 1000000, 5000000));
  CHECK(!gTol.observePulseWindow(500, 1000000, 6000000));
  CHECK(gTol.fault() == cts::LoopbackFault::FreqDrift);

  // Overflow-safe 128-bit math at UINT32_MAX / UINT64_MAX boundaries.
  cts::LoopbackConfig maxCfg;
  maxCfg.minFreqHz = std::numeric_limits<uint32_t>::max();
  maxCfg.maxFreqHz = std::numeric_limits<uint32_t>::max();
  maxCfg.stuckTimeoutUs = 1;
  maxCfg.expectedTransitions = std::numeric_limits<uint32_t>::max();
  cts::LoopbackGuard gMax(maxCfg);
  CHECK(!gMax.observePulseWindow(UINT64_MAX, UINT64_MAX, UINT64_MAX));
  CHECK(gMax.fault() == cts::LoopbackFault::FreqDrift);
  CHECK(gMax.health().edges == UINT64_MAX);
  const cts::loopback_detail::U128 prod =
      cts::loopback_detail::mulU64(UINT64_MAX, UINT64_MAX);
  CHECK(prod.hi == UINT64_MAX - 1u && prod.lo == 1u);
}

static void testBme280AndCommandDecoder() {
  // dig_T1 == 0 with maximum adc_T and calibration must not overflow.
  cts::Bme280Calib cal;
  std::memset(&cal, 0, sizeof(cal));
  cal.dig_T1 = 0;
  cal.dig_T2 = 32767;
  cal.dig_T3 = 32767;
  cal.dig_H1 = 255;
  cal.dig_H2 = 32767;
  cal.dig_H3 = 255;
  cal.dig_H4 = -2048;
  cal.dig_H5 = -2048;
  cal.dig_H6 = 127;
  cts::Bme280Adc adc;
  adc.adc_T = 0xFFFFF;
  adc.adc_P = 0xFFFFF;
  adc.adc_H = 65535;
  const cts::Bme280Compensated guarded = cts::bme280Compensate(cal, adc);
  CHECK(guarded.t_fine == 0);
  CHECK(guarded.temperatureC == 0.0);
  CHECK(!guarded.pressureMeasured);
  CHECK(guarded.humidityPercent >= 0.0 && guarded.humidityPercent <= 100.0);

  // Widened var2 * var2 (> INT32_MAX) and checked humidity/pressure overflow.
  cal.dig_T1 = 100;
  cal.dig_T2 = 1000;
  cal.dig_T3 = 32767;
  const cts::Bme280Compensated wide = cts::bme280Compensate(cal, adc);
  CHECK(std::isfinite(wide.temperatureC));
  CHECK(!wide.pressureMeasured);
  CHECK(std::isnan(wide.humidityPercent) ||
        (wide.humidityPercent >= 0.0 && wide.humidityPercent <= 100.0));

  // Adversarial max/min pressure & temperature calibration yields no UB and
  // marks pressure unmeasured (or invalid) cleanly.
  cal.dig_T1 = 1;
  cal.dig_T2 = 32767;
  cal.dig_T3 = 32767;
  cal.dig_P1 = 65535;
  cal.dig_P2 = -32768;
  cal.dig_P3 = 32767;
  cal.dig_P4 = 32767;
  cal.dig_P5 = 32767;
  cal.dig_P6 = 32767;
  cal.dig_P7 = 32767;
  cal.dig_P8 = 32767;
  cal.dig_P9 = 32767;
  adc.adc_T = 0xFFFFF;
  adc.adc_P = 0;
  adc.adc_H = 65535;
  const cts::Bme280Compensated adv = cts::bme280Compensate(cal, adc);
  CHECK(std::isfinite(adv.temperatureC));
  CHECK(!adv.pressureMeasured);
  CHECK(std::isnan(adv.humidityPercent) ||
        (adv.humidityPercent >= 0.0 && adv.humidityPercent <= 100.0));

  // Out-of-spec INT32_MAX adc_T triggers checked overflow -> NaN temperature.
  adc.adc_T = std::numeric_limits<int32_t>::max();
  const cts::Bme280Compensated advT = cts::bme280Compensate(cal, adc);
  CHECK(std::isnan(advT.temperatureC));
  CHECK(advT.t_fine == 0);

  // Existing all-zero calibration register contract remains unchanged.
  const uint8_t z26[26] = {};
  const uint8_t z7[7] = {};
  const uint8_t z8[8] = {};
  const cts::Bme280Samples z =
      cts::bme280SamplesFromRegisters(z26, 26, z7, 7, z8, 8, 42);
  CHECK(z.temperature.valid && z.temperature.value == 0.0);
  CHECK(!z.pressure.valid);

  // CommandDecoder rejects subnormal underflow literal (errno == ERANGE, v==0).
  static cts::CommandDecoder dec;
  cts::CommandContext ctx;
  ctx.swarmId = "lab";
  ctx.nodeId = "node";
  ctx.bootId = "boot";
  ctx.nowMs = fixture::T;
  cts::Command cmd;
  const std::string badRate =
      fixture::command(1, "{\"channel\":\"s\",\"hz\":1e-400}", "set_rate");
  CHECK(dec.decode(badRate.data(), badRate.size(), ctx, cmd) ==
        cts::CommandError::InvalidParameters);
  const std::string okRate =
      fixture::command(2, "{\"channel\":\"s\",\"hz\":5.0}", "set_rate");
  CHECK(dec.decode(okRate.data(), okRate.size(), ctx, cmd) ==
        cts::CommandError::Ok);
  CHECK(cmd.hz == 5.0);
}

struct MockLink : cts::ConnectAttemptClient {
  int starts = 0, cancels = 0;
  bool done = false, ok = true;
  uint64_t gen = 0;
  cts::AttemptIo start(uint64_t g) noexcept override {
    ++starts;
    gen = g;
    return cts::AttemptIo::Ok;
  }
  cts::AttemptIo poll(uint64_t g, bool &p, bool &d, bool &o) noexcept override {
    p = true;
    d = done && g == gen;
    o = ok;
    return cts::AttemptIo::Ok;
  }
  void cancel(uint64_t) noexcept override { ++cancels; }
};

struct MockPub : cts::QosPublisher {
  bool fail = false;
  int cancels = 0;
  bool step(uint64_t, const char *, size_t size, size_t &accepted,
            bool &writeComplete, bool &qos1Complete) noexcept override {
    if (fail) {
      accepted = 0;
      writeComplete = false;
      qos1Complete = false;
      return false;
    }
    accepted = size;
    writeComplete = true;
    qos1Complete = true;
    return true;
  }
  void cancel(uint64_t) noexcept override { ++cancels; }
};

struct OrchRig {
  cts::Device d;
  fixture::Clock clk;
  fixture::Executor ex;
  cts::CommandSession ses;
  cts::NetworkInbox inbox;
  char scratch[cts::TxBytes] = {};
  OrchRig() : ses(d, clk, ex) {}
};

static void testOrchestrator() {
  static OrchRig rigs[4];
  // Verify jitter forwarded on dropped Hello backoff (jitter=0 vs UINT32_MAX).
  auto runHelloDrop = [](OrchRig &r, uint32_t jitter) -> uint64_t {
    cts::ReconnectConfig rc;
    rc.initialMs = 1000;
    rc.maximumMs = 60000;
    rc.timeoutMs = 10000;
    rc.stableMs = 30000;
    cts::ReconnectPolicy pol(rc);
    MockLink link;
    MockPub pub;
    r.d.define(fixture::channel());
    r.ses.begin(fixture::config());
    r.inbox.bind("lab", "node");
    cts::ReconnectOrchestrator orch(r.d, r.ses, r.inbox, pol, link, pub, 100);
    orch.start(0);
    orch.poll(0, true, 0);
    link.done = true;
    pub.fail = true;
    orch.poll(10, true, 0);
    // Drop retry after 2 * 100 = 200 ms.
    orch.poll(210, true, jitter);
    return pol.nextAttemptMs();
  };
  const uint64_t dueMin = runHelloDrop(rigs[0], 0);
  const uint64_t dueMax =
      runHelloDrop(rigs[1], std::numeric_limits<uint32_t>::max());
  CHECK(dueMax > dueMin);

  // Verify publishReading(..., now) uses caller timestamp for retry expiry.
  {
    OrchRig &r = rigs[2];
    cts::ReconnectPolicy pol;
    MockLink link;
    MockPub pub;
    r.d.define(fixture::channel());
    r.ses.begin(fixture::config());
    r.inbox.bind("lab", "node");
    cts::ReconnectOrchestrator orch(r.d, r.ses, r.inbox, pol, link, pub, 100);
    orch.start(0);
    orch.poll(0, true, 0);
    link.done = true;
    orch.poll(10, true, 0);
    CHECK(orch.helloComplete());
    pub.fail = true;
    CHECK(orch.publishReading("s", cts::Sample::scalar(1.0, fixture::T),
                              r.scratch, sizeof(r.scratch),
                              5000) == cts::OrchCode::Busy);
    // At t=5199 (< 5200), retry still active (not dropped as loss).
    orch.poll(5199, true, 0);
    CHECK(orch.losses() == 0);
    // At t=5200 (>= 5000 + 200), retry drops with exactly one loss.
    orch.poll(5200, true, 0);
    CHECK(orch.losses() == 1);
  }

  // Verify close path cancels both Running and Succeeded attempt phases.
  {
    OrchRig &r = rigs[3];
    cts::ReconnectPolicy pol;
    MockLink link;
    MockPub pub;
    r.d.define(fixture::channel());
    r.ses.begin(fixture::config());
    r.inbox.bind("lab", "node");
    cts::ReconnectOrchestrator orch(r.d, r.ses, r.inbox, pol, link, pub, 1000);
    orch.start(0);
    orch.poll(0, true, 0); // Running
    orch.poll(5, false, 0);
    CHECK(link.cancels == 1);
    orch.poll(2000, true, 0);
    link.done = true;
    orch.poll(2005, true, 0); // Succeeded
    orch.poll(2010, false, 0);
    CHECK(link.cancels == 2);
  }
}

int main() {
  testLineFrame();
  testLoopbackGuard();
  testBme280AndCommandDecoder();
  testOrchestrator();
  if (failures) {
    std::cerr << "hil_guards FAILED: " << failures << " / " << checks << "\n";
    return 1;
  }
  std::cout << "PASS: hil_guards checks=" << checks << "\n";
  return 0;
}
