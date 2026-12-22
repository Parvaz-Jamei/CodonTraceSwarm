// SPDX-License-Identifier: MIT
#pragma once
// Domain-agnostic, zero-heap digital-I/O and pulse-train health guard.
// Follows the Millis32/MonitoredClock latch-on-fault pattern with saturating
// counters: no silent clamping, no auto-reset, no floating-point math, no
// Arduino headers or GPIO bindings. Every threshold is caller-configured.
#include <cstdint>
namespace cts {
namespace loopback_detail {
struct U128 {
  uint64_t hi;
  uint64_t lo;
};
inline U128 mulU64(uint64_t a, uint64_t b) noexcept {
  const uint64_t aLo = a & UINT64_C(0xFFFFFFFF);
  const uint64_t aHi = a >> 32;
  const uint64_t bLo = b & UINT64_C(0xFFFFFFFF);
  const uint64_t bHi = b >> 32;
  const uint64_t p0 = aLo * bLo;
  const uint64_t p1 = aLo * bHi;
  const uint64_t p2 = aHi * bLo;
  const uint64_t p3 = aHi * bHi;
  const uint64_t mid = (p0 >> 32) + (p1 & UINT64_C(0xFFFFFFFF)) +
                       (p2 & UINT64_C(0xFFFFFFFF));
  U128 out;
  out.hi = p3 + (p1 >> 32) + (p2 >> 32) + (mid >> 32);
  out.lo = (mid << 32) | (p0 & UINT64_C(0xFFFFFFFF));
  return out;
}
inline int cmpU128(const U128 &a, const U128 &b) noexcept {
  if (a.hi < b.hi)
    return -1;
  if (a.hi > b.hi)
    return 1;
  if (a.lo < b.lo)
    return -1;
  if (a.lo > b.lo)
    return 1;
  return 0;
}
inline void bump(uint64_t &v) noexcept {
  if (v != UINT64_MAX)
    ++v;
}
inline void addSat(uint64_t &v, uint64_t delta) noexcept {
  if (UINT64_MAX - v < delta)
    v = UINT64_MAX;
  else
    v += delta;
}
} // namespace loopback_detail

enum class LoopbackFault {
  None,
  StuckLow,
  StuckHigh,
  OpenWire,
  FreqDrift,
  TimeRollback,
  InvalidConfig,
  InvalidInput
};

inline const char *loopbackFaultName(LoopbackFault f) noexcept {
  switch (f) {
  case LoopbackFault::None:
    return "none";
  case LoopbackFault::StuckLow:
    return "stuck_low";
  case LoopbackFault::StuckHigh:
    return "stuck_high";
  case LoopbackFault::OpenWire:
    return "open_wire";
  case LoopbackFault::FreqDrift:
    return "freq_drift";
  case LoopbackFault::TimeRollback:
    return "time_rollback";
  case LoopbackFault::InvalidConfig:
    return "invalid_config";
  case LoopbackFault::InvalidInput:
    return "invalid_input";
  }
  return "unknown";
}

struct LoopbackConfig {
  uint32_t minFreqHz = 0;
  uint32_t maxFreqHz = 0;
  uint64_t stuckTimeoutUs = 0;
  uint64_t settleUs = 0;
  uint32_t maxDriftCount = 0;
  uint32_t expectedTransitions = 2;
};

struct LoopbackHealth {
  LoopbackFault fault = LoopbackFault::None;
  bool latched = false;
  uint64_t samples = 0;
  uint64_t edges = 0;
  uint64_t mismatches = 0;
  uint64_t consecutiveDrift = 0;
};

// Single-owner latch-on-fault guard for expected-vs-measured digital levels
// and pulse-window transition rates. Once latched, subsequent calls return
// false without overwriting the root-cause fault.
class LoopbackGuard {
public:
  explicit LoopbackGuard(const LoopbackConfig &cfg = LoopbackConfig()) noexcept
      : cfg_(cfg) {
    if (cfg_.minFreqHz > cfg_.maxFreqHz || cfg_.stuckTimeoutUs == 0u ||
        cfg_.expectedTransitions == 0u) {
      latch(LoopbackFault::InvalidConfig);
    }
  }

  // Updates level samples, transition edges (on measuredIn changes), and
  // mismatches (on latched OpenWire). Monotonic nowUs is required.
  bool observeLevel(bool expectedOut, bool measuredIn,
                    uint64_t nowUs) noexcept {
    if (health_.latched)
      return false;
    if (!observeTime(nowUs))
      return false;
    loopback_detail::bump(health_.samples);
    if (!hasLevel_) {
      hasLevel_ = true;
      lastExpected_ = expectedOut;
      lastMeasured_ = measuredIn;
      expectedSinceUs_ = nowUs;
      measuredSinceUs_ = nowUs;
      sawExpectedLow_ = !expectedOut;
      sawExpectedHigh_ = expectedOut;
      if (measuredIn != expectedOut && cfg_.settleUs == 0u) {
        loopback_detail::bump(health_.mismatches);
        latch(LoopbackFault::OpenWire);
        return false;
      }
      return true;
    }
    if (measuredIn != lastMeasured_) {
      loopback_detail::bump(health_.edges);
      lastMeasured_ = measuredIn;
      measuredSinceUs_ = nowUs;
      sawExpectedLow_ = !expectedOut;
      sawExpectedHigh_ = expectedOut;
    } else {
      if (expectedOut)
        sawExpectedHigh_ = true;
      else
        sawExpectedLow_ = true;
    }
    if (expectedOut != lastExpected_) {
      lastExpected_ = expectedOut;
      expectedSinceUs_ = nowUs;
    }
    const bool mismatched = (measuredIn != expectedOut);
    const bool settled =
        !mismatched || (nowUs - expectedSinceUs_ >= cfg_.settleUs);
    if (sawExpectedLow_ && sawExpectedHigh_ &&
        nowUs - measuredSinceUs_ >= cfg_.stuckTimeoutUs && settled) {
      latch(measuredIn ? LoopbackFault::StuckHigh : LoopbackFault::StuckLow);
      return false;
    }
    if (mismatched && settled) {
      loopback_detail::bump(health_.mismatches);
      latch(LoopbackFault::OpenWire);
      return false;
    }
    return true;
  }

  // Evaluates whether edgeCount transitions observed over windowUs fall within
  // [minFreqHz, maxFreqHz] * expectedTransitions using exact 128-bit integer
  // arithmetic (zero overflow, zero floats, zero __int128). Adds edgeCount to
  // health().edges (saturating). maxDriftCount == 0 latches on the first
  // out-of-band window.
  bool observePulseWindow(uint64_t edgeCount, uint64_t windowUs,
                          uint64_t nowUs) noexcept {
    if (health_.latched)
      return false;
    if (!observeTime(nowUs))
      return false;
    if (windowUs == 0u) {
      latch(LoopbackFault::InvalidInput);
      return false;
    }
    loopback_detail::addSat(health_.edges, edgeCount);
    const uint64_t minTps = static_cast<uint64_t>(cfg_.minFreqHz) *
                            static_cast<uint64_t>(cfg_.expectedTransitions);
    const uint64_t maxTps = static_cast<uint64_t>(cfg_.maxFreqHz) *
                            static_cast<uint64_t>(cfg_.expectedTransitions);
    const loopback_detail::U128 lhs =
        loopback_detail::mulU64(edgeCount, UINT64_C(1000000));
    const loopback_detail::U128 loBound =
        loopback_detail::mulU64(minTps, windowUs);
    const loopback_detail::U128 hiBound =
        loopback_detail::mulU64(maxTps, windowUs);
    if (loopback_detail::cmpU128(lhs, loBound) < 0 ||
        loopback_detail::cmpU128(lhs, hiBound) > 0) {
      loopback_detail::bump(health_.consecutiveDrift);
      if (health_.consecutiveDrift > cfg_.maxDriftCount) {
        latch(LoopbackFault::FreqDrift);
        return false;
      }
      return true;
    }
    health_.consecutiveDrift = 0;
    return true;
  }

  const LoopbackHealth &health() const noexcept { return health_; }
  LoopbackFault fault() const noexcept { return health_.fault; }
  bool latched() const noexcept { return health_.latched; }

private:
  LoopbackConfig cfg_;
  LoopbackHealth health_;
  uint64_t lastUs_ = 0;
  uint64_t expectedSinceUs_ = 0;
  uint64_t measuredSinceUs_ = 0;
  bool hasTime_ = false;
  bool hasLevel_ = false;
  bool lastExpected_ = false;
  bool lastMeasured_ = false;
  bool sawExpectedLow_ = false;
  bool sawExpectedHigh_ = false;

  void latch(LoopbackFault f) noexcept {
    if (!health_.latched) {
      health_.fault = f;
      health_.latched = true;
    }
  }
  bool observeTime(uint64_t nowUs) noexcept {
    if (hasTime_ && nowUs < lastUs_) {
      latch(LoopbackFault::TimeRollback);
      return false;
    }
    hasTime_ = true;
    lastUs_ = nowUs;
    return true;
  }
};
} // namespace cts
