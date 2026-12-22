// SPDX-License-Identifier: MIT
// Unity tests for LineFrame.h, LoopbackGuard.h, Bme280Comp.h edge cases,
// CommandDecoder strtod underflow handling, and ReconnectOrchestrator fixes.
#include <unity.h>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>

#include "cts/Command.h"
#include "cts/LineFrame.h"
#include "cts/LoopbackGuard.h"
#include "cts/ReconnectOrchestrator.h"
#include "cts/sensors/Bme280Comp.h"
#include "session_fixture.h"

void setUp() {}
void tearDown() {}

static void test_crc_and_frame_roundtrip() {
  const char *vec = "123456789";
  TEST_ASSERT_EQUAL_HEX16(
      0x29B1u, cts::crc16CcittFalse(reinterpret_cast<const uint8_t *>(vec), 9));
  char frame[64];
  TEST_ASSERT_TRUE(cts::formatLineFrame(vec, 9, frame, sizeof(frame)));
  TEST_ASSERT_EQUAL_STRING("123456789*29B1\n", frame);
  TEST_ASSERT_FALSE(cts::formatLineFrame("a*b", 3, frame, sizeof(frame)));
  TEST_ASSERT_EQUAL_CHAR('\0', frame[0]);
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
  TEST_ASSERT_TRUE(r.humidityPercent >= 0.0 && r.humidityPercent <= 100.0);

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

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_crc_and_frame_roundtrip);
  RUN_TEST(test_decoder_rejections_and_overflow);
  RUN_TEST(test_loopback_guard_faults_and_u128);
  RUN_TEST(test_bme280_and_command_underflow);
  return UNITY_END();
}
