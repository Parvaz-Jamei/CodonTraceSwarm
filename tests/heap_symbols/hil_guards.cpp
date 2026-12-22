// SPDX-License-Identifier: MIT
// Symbol-check TU (tools/check_no_heap.py): emits LineFrame.h and
// LoopbackGuard.h entry points so -O0/-O2 object inspection confirms zero heap.
#include "cts/LineFrame.h"
#include "cts/LoopbackGuard.h"
namespace emit {
uint16_t crc(const uint8_t *data, size_t len) {
  return cts::crc16CcittFalse(data, len);
}
bool format(const char *payload, size_t len, char *out, size_t cap) {
  return cts::formatLineFrame(payload, len, out, cap);
}
cts::LineFrameCode feed(cts::LineFrameDecoder<256> &dec, uint8_t byte,
                        const char *&out, size_t &len) {
  return dec.feed(byte, out, len);
}
void resetDecoder(cts::LineFrameDecoder<256> &dec) { dec.reset(); }
uint64_t decoderOk(const cts::LineFrameDecoder<256> &dec) {
  return dec.ok() + dec.crcErrors() + dec.overflows() + dec.formatErrors() +
         dec.invalidChars();
}
bool level(cts::LoopbackGuard &g, bool expected, bool measured,
           uint64_t nowUs) {
  return g.observeLevel(expected, measured, nowUs);
}
bool window(cts::LoopbackGuard &g, uint64_t edges, uint64_t windowUs,
            uint64_t nowUs) {
  return g.observePulseWindow(edges, windowUs, nowUs);
}
cts::LoopbackFault fault(const cts::LoopbackGuard &g) { return g.fault(); }
bool latched(const cts::LoopbackGuard &g) { return g.latched(); }
uint64_t edges(const cts::LoopbackGuard &g) { return g.health().edges; }
} // namespace emit
