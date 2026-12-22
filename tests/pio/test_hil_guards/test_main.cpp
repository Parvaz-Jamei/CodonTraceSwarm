// SPDX-License-Identifier: MIT
// Unity tests for LineFrame.h, LoopbackGuard.h, Bme280Comp.h edge cases,
// CommandDecoder strtod underflow handling, and ReconnectOrchestrator fixes.
#include <unity.h>

#include <stdint.h>
#include <cstring>
#include <string>

#include "cts/Command.h"
#include "cts/LineFrame.h"
#include "cts/LoopbackGuard.h"
#include "cts/ReconnectOrchestrator.h"
#include "cts/sensors/Bme280Comp.h"
#include "session_fixture.h"

void setUp() {}
void tearDown() {}

struct PioMockLink : cts::ConnectAttemptClient {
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

struct PioMockPub : cts::QosPublisher {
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

struct PioOrchRig {
  cts::Device d;
  fixture::Clock clk;
  fixture::Executor ex;
  cts::CommandSession ses;
  cts::NetworkInbox inbox;
  char scratch[cts::TxBytes] = {};
  PioOrchRig() : ses(d, clk, ex) {}
};

static void test_crc_and_frame_roundtrip() {
  const char *vec = "123456789";
  TEST_ASSERT_EQUAL_HEX16(
      0x29B1u, cts::crc16CcittFalse(reinterpret_cast<const uint8_t *>(vec), 9));
  char frame[64];
  TEST_ASSERT_TRUE(cts::formatLineFrame(vec, 9, frame, sizeof(frame)));
  TEST_ASSERT_EQUAL_STRING("123456789*29B1\n", frame);
  char badFrame[64];
  std::memset(badFrame, 'X', sizeof(badFrame));
  TEST_ASSERT_FALSE(cts::formatLineFrame("a*b", 3, badFrame, sizeof(badFrame)));
  TEST_ASSERT_EQUAL_CHAR('\0', badFrame[0]);
  cts::LineFrameDecoder<16> dec;
  const char *out = nullptr;
  size_t len = 0;
  cts::LineFrameCode code = cts::LineFrameCode::Incomplete;
  for (size_t i = 0; frame[i] != '\0'; ++i)
    code = dec.feed(static_cast<uint8_t>(frame[i]), out, len);
  TEST_ASSERT_TRUE(code == cts::LineFrameCode::Ok);
  TEST_ASSERT_EQUAL_UINT32(9u, static_cast<uint32_t>(len));
  TEST_ASSERT_EQUAL_STRING(vec, out);
}

static void test_decoder_rejections_and_overflow() {
  cts::LineFrameDecoder<8> dec;
  const char *out = nullptr;
  size_t len = 0;
  const char *badLower = "a*abcd\n";
  cts::LineFrameCode code = cts::LineFrameCode::Incomplete;
  for (size_t i = 0; badLower[i] != '\0'; ++i)
    code = dec.feed(static_cast<uint8_t>(badLower[i]), out, len);
  TEST_ASSERT_TRUE(code == cts::LineFrameCode::BadFormat);
  const char *over = "123456789";
  for (size_t i = 0; over[i] != '\0'; ++i)
    code = dec.feed(static_cast<uint8_t>(over[i]), out, len);
  TEST_ASSERT_TRUE(code == cts::LineFrameCode::Overflow);
  TEST_ASSERT_TRUE(dec.overflowed());
  TEST_ASSERT_EQUAL_UINT32(1u, static_cast<uint32_t>(dec.overflows()));
  TEST_ASSERT_TRUE(dec.feed(static_cast<uint8_t>('\n'), out, len) ==
                   cts::LineFrameCode::Incomplete);
  TEST_ASSERT_FALSE(dec.overflowed());
}

static void test_loopback_guard_faults_and_u128() {
  cts::LoopbackGuard bad;
  TEST_ASSERT_TRUE(bad.fault() == cts::LoopbackFault::InvalidConfig);
  cts::LoopbackConfig cfg;
  cfg.minFreqHz = 95;
  cfg.maxFreqHz = 105;
  cfg.stuckTimeoutUs = 5000;
  cfg.settleUs = 0;
  cfg.maxDriftCount = 0;
  cfg.expectedTransitions = 2;
  cts::LoopbackGuard gOpen(cfg);
  TEST_ASSERT_FALSE(gOpen.observeLevel(true, false, 0));
  TEST_ASSERT_TRUE(gOpen.fault() == cts::LoopbackFault::OpenWire);
  TEST_ASSERT_FALSE(gOpen.observeLevel(true, true, 0));
  TEST_ASSERT_TRUE(gOpen.fault() == cts::LoopbackFault::OpenWire);

  cfg.settleUs = 1000;
  cts::LoopbackGuard gLow(cfg);
  TEST_ASSERT_TRUE(gLow.observeLevel(false, false, 0));
  TEST_ASSERT_TRUE(gLow.observeLevel(false, false, 6000));
  TEST_ASSERT_TRUE(gLow.observeLevel(true, false, 6500));
  TEST_ASSERT_FALSE(gLow.latched());
  TEST_ASSERT_FALSE(gLow.observeLevel(true, false, 7600));
  TEST_ASSERT_TRUE(gLow.fault() == cts::LoopbackFault::StuckLow);

  cts::LoopbackGuard gHigh(cfg);
  TEST_ASSERT_TRUE(gHigh.observeLevel(true, true, 0));
  TEST_ASSERT_TRUE(gHigh.observeLevel(true, true, 6000));
  TEST_ASSERT_TRUE(gHigh.observeLevel(false, true, 6500));
  TEST_ASSERT_FALSE(gHigh.latched());
  TEST_ASSERT_FALSE(gHigh.observeLevel(false, true, 7600));
  TEST_ASSERT_TRUE(gHigh.fault() == cts::LoopbackFault::StuckHigh);

  cts::LoopbackGuard gDrift(cfg);
  TEST_ASSERT_TRUE(gDrift.observePulseWindow(200, 1000000, 1000000));
  TEST_ASSERT_FALSE(gDrift.observePulseWindow(100, 1000000, 2000000));
  TEST_ASSERT_TRUE(gDrift.fault() == cts::LoopbackFault::FreqDrift);
  const cts::loopback_detail::U128 p =
      cts::loopback_detail::mulU64(UINT64_MAX, UINT64_MAX);
  TEST_ASSERT_TRUE(p.hi == UINT64_MAX - 1u && p.lo == 1u);
}

static void test_bme280_and_command_underflow() {
  cts::Bme280Calib cal;
  std::memset(&cal, 0, sizeof(cal));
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
  const cts::Bme280Compensated r = cts::bme280Compensate(cal, adc);
  TEST_ASSERT_EQUAL_INT32(0, r.t_fine);
  TEST_ASSERT_FALSE(r.pressureMeasured);
  TEST_ASSERT_TRUE(r.humidityPercent >= 0.0 && r.humidityPercent <= 100.0);

  cal.dig_T1 = 1;
  cal.dig_P1 = 65535;
  cal.dig_P3 = 32767;
  cal.dig_P6 = 32767;
  adc.adc_P = 0;
  const cts::Bme280Compensated adv = cts::bme280Compensate(cal, adc);
  TEST_ASSERT_FALSE(adv.pressureMeasured);

  static cts::CommandDecoder dec;
  cts::CommandContext ctx;
  ctx.swarmId = "lab";
  ctx.nodeId = "node";
  ctx.bootId = "boot";
  ctx.nowMs = fixture::T;
  cts::Command cmd;
  const std::string badRate =
      fixture::command(1, "{\"channel\":\"s\",\"hz\":1e-400}", "set_rate");
  TEST_ASSERT_TRUE(dec.decode(badRate.data(), badRate.size(), ctx, cmd) ==
                   cts::CommandError::InvalidParameters);
}

static uint64_t run_hello_drop_due(PioOrchRig &r, uint32_t jitter) {
  cts::ReconnectConfig rc;
  rc.initialMs = 1000;
  rc.maximumMs = 60000;
  rc.timeoutMs = 10000;
  rc.stableMs = 30000;
  cts::ReconnectPolicy pol(rc);
  PioMockLink link;
  PioMockPub pub;
  r.d.define(fixture::channel());
  r.ses.begin(fixture::config());
  r.inbox.bind("lab", "node");
  cts::ReconnectOrchestrator orch(r.d, r.ses, r.inbox, pol, link, pub, 100);
  orch.start(0);
  orch.poll(0, true, 0);
  link.done = true;
  pub.fail = true;
  orch.poll(10, true, 0);
  orch.poll(210, true, jitter);
  return pol.nextAttemptMs();
}

static void test_orchestrator_jitter_now_and_close() {
  static PioOrchRig rigs[4];
  const uint64_t dueMin = run_hello_drop_due(rigs[0], 0);
  const uint64_t dueMax = run_hello_drop_due(rigs[1], UINT32_MAX);
  TEST_ASSERT_TRUE(dueMax > dueMin);

  {
    PioOrchRig &r = rigs[2];
    cts::ReconnectPolicy pol;
    PioMockLink link;
    PioMockPub pub;
    r.d.define(fixture::channel());
    r.ses.begin(fixture::config());
    r.inbox.bind("lab", "node");
    cts::ReconnectOrchestrator orch(r.d, r.ses, r.inbox, pol, link, pub, 100);
    orch.start(0);
    orch.poll(0, true, 0);
    link.done = true;
    orch.poll(10, true, 0);
    TEST_ASSERT_TRUE(orch.helloComplete());
    pub.fail = true;
    TEST_ASSERT_TRUE(orch.publishReading("s",
                                         cts::Sample::scalar(1.0, fixture::T),
                                         r.scratch, sizeof(r.scratch),
                                         5000) == cts::OrchCode::Busy);
    orch.poll(5199, true, 0);
    TEST_ASSERT_EQUAL_UINT32(0u, static_cast<uint32_t>(orch.losses()));
    orch.poll(5200, true, 0);
    TEST_ASSERT_EQUAL_UINT32(1u, static_cast<uint32_t>(orch.losses()));
  }

  {
    PioOrchRig &r = rigs[3];
    cts::ReconnectPolicy pol;
    PioMockLink link;
    PioMockPub pub;
    r.d.define(fixture::channel());
    r.ses.begin(fixture::config());
    r.inbox.bind("lab", "node");
    cts::ReconnectOrchestrator orch(r.d, r.ses, r.inbox, pol, link, pub, 1000);
    orch.start(0);
    orch.poll(0, true, 0);
    orch.poll(5, false, 0);
    TEST_ASSERT_EQUAL_INT(1, link.cancels);
    orch.poll(2000, true, 0);
    link.done = true;
    orch.poll(2005, true, 0);
    orch.poll(2010, false, 0);
    TEST_ASSERT_EQUAL_INT(2, link.cancels);
  }
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_crc_and_frame_roundtrip);
  RUN_TEST(test_decoder_rejections_and_overflow);
  RUN_TEST(test_loopback_guard_faults_and_u128);
  RUN_TEST(test_bme280_and_command_underflow);
  RUN_TEST(test_orchestrator_jitter_now_and_close);
  return UNITY_END();
}
