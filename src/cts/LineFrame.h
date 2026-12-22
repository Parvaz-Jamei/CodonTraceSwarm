// SPDX-License-Identifier: MIT
#pragma once
// Domain-agnostic, zero-heap line framing with CRC-16/CCITT-FALSE verification
// for wired serial/UART or stream transports. No Arduino headers or GPIO.
// Wire format: <payload>*<XXXX>\n (uppercase 4-digit hex CRC-16/CCITT-FALSE:
// poly 0x1021, init 0xFFFF, no reflection, xorout 0x0000).
#include <cstddef>
#include <cstdint>
namespace cts {
namespace line_frame_detail {
inline char hexUpper(uint8_t nibble) noexcept {
  const uint8_t v = static_cast<uint8_t>(nibble & 0x0Fu);
  return static_cast<char>(v < 10u ? ('0' + v) : ('A' + (v - 10u)));
}
inline int parseHexUpper(uint8_t byte) noexcept {
  if (byte >= '0' && byte <= '9')
    return static_cast<int>(byte - '0');
  if (byte >= 'A' && byte <= 'F')
    return static_cast<int>(10u + (byte - 'A'));
  return -1;
}
inline void bumpCounter(uint64_t &value) noexcept {
  if (value != UINT64_MAX)
    ++value;
}
} // namespace line_frame_detail

inline uint16_t crc16CcittFalse(const uint8_t *data, size_t len) noexcept {
  uint16_t crc = 0xFFFFu;
  if (!data)
    return crc;
  for (size_t i = 0; i < len; ++i) {
    crc = static_cast<uint16_t>(crc ^ (static_cast<uint16_t>(data[i]) << 8));
    for (unsigned bit = 0; bit < 8u; ++bit) {
      if ((crc & 0x8000u) != 0u)
        crc = static_cast<uint16_t>((crc << 1) ^ 0x1021u);
      else
        crc = static_cast<uint16_t>(crc << 1);
    }
  }
  return crc;
}

// Formats "<payload>*<XXXX>\n\0" into out (must not overlap payload).
// Rejects null pointers, embedded '\0'/'\r'/'\n'/'*', and insufficient cap.
// Always sets out[0] = '\0' when out != nullptr && cap > 0 on failure.
inline bool formatLineFrame(const char *payload, size_t len, char *out,
                            size_t cap) noexcept {
  if (out && cap > 0u)
    out[0] = '\0';
  if (!payload || !out)
    return false;
  if (len > cap || cap - len < 7u)
    return false;
  for (size_t i = 0; i < len; ++i) {
    const char ch = payload[i];
    if (ch == '\0' || ch == '\r' || ch == '\n' || ch == '*')
      return false;
  }
  const uint16_t crc =
      crc16CcittFalse(reinterpret_cast<const uint8_t *>(payload), len);
  for (size_t i = 0; i < len; ++i)
    out[i] = payload[i];
  out[len] = '*';
  out[len + 1u] = line_frame_detail::hexUpper(static_cast<uint8_t>(crc >> 12));
  out[len + 2u] = line_frame_detail::hexUpper(static_cast<uint8_t>(crc >> 8));
  out[len + 3u] = line_frame_detail::hexUpper(static_cast<uint8_t>(crc >> 4));
  out[len + 4u] = line_frame_detail::hexUpper(static_cast<uint8_t>(crc));
  out[len + 5u] = '\n';
  out[len + 6u] = '\0';
  return true;
}

enum class LineFrameCode {
  Incomplete,
  Ok,
  Overflow,
  BadCrc,
  BadFormat,
  InvalidChar
};

// Streaming fixed-buffer line decoder.
// Overflow semantics: when a payload exceeds MaxPayload bytes, overflows() is
// incremented once, overflowed() becomes true, and feed() returns Overflow
// while dropping bytes until '\n' (which clears overflowed() and returns
// Incomplete to resynchronize). Calling reset() clears line/overflow/error
// state immediately without waiting for '\n'; saturating counters persist.
// payloadOut points into the internal buffer and remains valid until the next
// feed() or reset() call.
template <size_t MaxPayload = 256> class LineFrameDecoder {
public:
  static_assert(MaxPayload >= 1u, "MaxPayload must be at least 1");

  LineFrameDecoder() noexcept = default;

  void reset() noexcept {
    len_ = 0;
    starPos_ = 0;
    hasStar_ = false;
    overflowed_ = false;
    invalidLine_ = false;
  }

  LineFrameCode feed(uint8_t byte, const char *&payloadOut,
                     size_t &lenOut) noexcept {
    payloadOut = nullptr;
    lenOut = 0;
    if (overflowed_) {
      if (byte == '\n') {
        reset();
        return LineFrameCode::Incomplete;
      }
      return LineFrameCode::Overflow;
    }
    if (invalidLine_) {
      if (byte == '\n')
        reset();
      return LineFrameCode::Incomplete;
    }
    if (byte == 0u || byte == '\r') {
      reset();
      invalidLine_ = true;
      line_frame_detail::bumpCounter(invalidChars_);
      return LineFrameCode::InvalidChar;
    }
    if (byte == '\n') {
      if (!hasStar_) {
        reset();
        line_frame_detail::bumpCounter(formatErrors_);
        return LineFrameCode::BadFormat;
      }
      const size_t crcLen = len_ - (starPos_ + 1u);
      if (crcLen != 4u) {
        reset();
        line_frame_detail::bumpCounter(formatErrors_);
        return LineFrameCode::BadFormat;
      }
      const int d0 = line_frame_detail::parseHexUpper(
          static_cast<uint8_t>(buf_[starPos_ + 1u]));
      const int d1 = line_frame_detail::parseHexUpper(
          static_cast<uint8_t>(buf_[starPos_ + 2u]));
      const int d2 = line_frame_detail::parseHexUpper(
          static_cast<uint8_t>(buf_[starPos_ + 3u]));
      const int d3 = line_frame_detail::parseHexUpper(
          static_cast<uint8_t>(buf_[starPos_ + 4u]));
      if (d0 < 0 || d1 < 0 || d2 < 0 || d3 < 0) {
        reset();
        line_frame_detail::bumpCounter(formatErrors_);
        return LineFrameCode::BadFormat;
      }
      const uint16_t expected = static_cast<uint16_t>(
          (static_cast<uint16_t>(d0) << 12) |
          (static_cast<uint16_t>(d1) << 8) |
          (static_cast<uint16_t>(d2) << 4) | static_cast<uint16_t>(d3));
      const uint16_t actual =
          crc16CcittFalse(reinterpret_cast<const uint8_t *>(buf_), starPos_);
      if (actual != expected) {
        reset();
        line_frame_detail::bumpCounter(crcErrors_);
        return LineFrameCode::BadCrc;
      }
      const size_t frameLen = starPos_;
      buf_[frameLen] = '\0';
      reset();
      payloadOut = buf_;
      lenOut = frameLen;
      line_frame_detail::bumpCounter(ok_);
      return LineFrameCode::Ok;
    }
    if (hasStar_) {
      if (byte == '*' || len_ - (starPos_ + 1u) >= 4u) {
        reset();
        invalidLine_ = true;
        line_frame_detail::bumpCounter(formatErrors_);
        return LineFrameCode::BadFormat;
      }
      buf_[len_++] = static_cast<char>(byte);
      return LineFrameCode::Incomplete;
    }
    if (byte == '*') {
      starPos_ = len_;
      hasStar_ = true;
      buf_[len_++] = '*';
      return LineFrameCode::Incomplete;
    }
    if (len_ >= MaxPayload) {
      reset();
      overflowed_ = true;
      line_frame_detail::bumpCounter(overflows_);
      return LineFrameCode::Overflow;
    }
    buf_[len_++] = static_cast<char>(byte);
    return LineFrameCode::Incomplete;
  }

  bool overflowed() const noexcept { return overflowed_; }
  uint64_t ok() const noexcept { return ok_; }
  uint64_t crcErrors() const noexcept { return crcErrors_; }
  uint64_t overflows() const noexcept { return overflows_; }
  uint64_t formatErrors() const noexcept { return formatErrors_; }
  uint64_t invalidChars() const noexcept { return invalidChars_; }

private:
  char buf_[MaxPayload + 6] = {};
  size_t len_ = 0;
  size_t starPos_ = 0;
  bool hasStar_ = false;
  bool overflowed_ = false;
  bool invalidLine_ = false;
  uint64_t ok_ = 0;
  uint64_t crcErrors_ = 0;
  uint64_t overflows_ = 0;
  uint64_t formatErrors_ = 0;
  uint64_t invalidChars_ = 0;
};
} // namespace cts
