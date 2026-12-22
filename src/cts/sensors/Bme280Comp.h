// SPDX-License-Identifier: MIT
#pragma once
// Pure BME280 compensation. No Arduino, Wire, or Adafruit headers.
// Integer steps in bme280Compensate were copied from Adafruit_BME280.cpp
// (readTemperature, readPressure, and readHumidity) in the Adafruit BME280
// Library, commit ef712e95147de926b4545e379f6296ad271529b5 (version 2.3.0),
// which is BSD-3-Clause. Full notice: THIRD_PARTY_NOTICES. This copy is not
// a Bosch SensorAPI port and is not a datasheet certificate.
// A null or short calibration or measurement image invalidates every sample.
// dig_P1==0 does not run the pressure division and is invalid_calibration.
// The p1==0 division-guard 0 is the same status, not a published sample.
// A pressure the integer sequence actually computes as 0 Pa stays valid.
// Numeric zero is not banned for any other finite result.
#include "../SensorSample.h"
#include <limits>
#include <stddef.h>
#include <stdint.h>
namespace cts {
namespace bme280_detail {
inline bool addI64(int64_t a, int64_t b, int64_t &out) {
  if ((b > 0 && a > INT64_MAX - b) || (b < 0 && a < INT64_MIN - b))
    return false;
  out = a + b;
  return true;
}
inline bool subI64(int64_t a, int64_t b, int64_t &out) {
  if ((b < 0 && a > INT64_MAX + b) || (b > 0 && a < INT64_MIN + b))
    return false;
  out = a - b;
  return true;
}
inline bool mulI64(int64_t a, int64_t b, int64_t &out) {
  if (a == 0 || b == 0) {
    out = 0;
    return true;
  }
  if (a > 0) {
    if (b > 0) {
      if (a > INT64_MAX / b)
        return false;
    } else {
      if (b < INT64_MIN / a)
        return false;
    }
  } else {
    if (b > 0) {
      if (a < INT64_MIN / b)
        return false;
    } else {
      if (a < INT64_MAX / b)
        return false;
    }
  }
  out = a * b;
  return true;
}
inline bool divI64(int64_t a, int64_t b, int64_t &out) {
  if (b == 0 || (a == INT64_MIN && b == -1))
    return false;
  out = a / b;
  return true;
}
} // namespace bme280_detail
struct Bme280Calib {
  uint16_t dig_T1;
  int16_t dig_T2;
  int16_t dig_T3;
  uint16_t dig_P1;
  int16_t dig_P2;
  int16_t dig_P3;
  int16_t dig_P4;
  int16_t dig_P5;
  int16_t dig_P6;
  int16_t dig_P7;
  int16_t dig_P8;
  int16_t dig_P9;
  uint8_t dig_H1;
  int16_t dig_H2;
  uint8_t dig_H3;
  int16_t dig_H4;
  int16_t dig_H5;
  int8_t dig_H6;
};
struct Bme280Adc {
  int32_t adc_T;
  int32_t adc_P;
  int32_t adc_H;
};
struct Bme280Compensated {
  int32_t t_fine;
  double temperatureC;
  double pressurePa;
  double humidityPercent;
  // False when pressure was not computed (dig_P1==0 or the division guard).
  // A computed pressure of 0 Pa leaves this true.
  bool pressureMeasured;
};
struct Bme280Samples {
  Sample temperature;
  Sample pressure;
  Sample humidity;
};
// bytesGot < bytesNeeded is a short read. The candidate is not published.
// A finite numeric 0 stays valid when the transfer length is complete.
// dig_P1==0 is not decided here.
inline Sample bme280ShortReadSample(size_t bytesGot, size_t bytesNeeded,
                                    double candidate, uint64_t utcMs) {
  if (bytesGot < bytesNeeded)
    return Sample::invalid("read_failed", utcMs);
  (void)candidate;
  return scalarIfFinite(candidate, utcMs);
}
inline uint16_t bme280LoadLe16(const uint8_t *p) {
  return static_cast<uint16_t>(static_cast<uint16_t>(p[0]) |
                               (static_cast<uint16_t>(p[1]) << 8));
}
// 12-bit two's-complement field. Unsigned assembly, then sign-extend from
// bit 11. No signed left shift (undefined in C++11 when the value is negative).
inline int16_t bme280SignExtend12(uint16_t field) {
  const uint16_t twelve = static_cast<uint16_t>(field & 0x0FFFu);
  if ((twelve & 0x0800u) != 0u)
    return static_cast<int16_t>(static_cast<int>(twelve) - 4096);
  return static_cast<int16_t>(twelve);
}
inline bool bme280UnpackCalibration(const uint8_t *tempPress, size_t tempPressLen,
                                    const uint8_t *humidity, size_t humidityLen,
                                    Bme280Calib &cal) {
  if (tempPress == nullptr || humidity == nullptr || tempPressLen < 26 ||
      humidityLen < 7)
    return false;
  cal.dig_T1 = bme280LoadLe16(tempPress + 0);
  cal.dig_T2 = static_cast<int16_t>(bme280LoadLe16(tempPress + 2));
  cal.dig_T3 = static_cast<int16_t>(bme280LoadLe16(tempPress + 4));
  cal.dig_P1 = bme280LoadLe16(tempPress + 6);
  cal.dig_P2 = static_cast<int16_t>(bme280LoadLe16(tempPress + 8));
  cal.dig_P3 = static_cast<int16_t>(bme280LoadLe16(tempPress + 10));
  cal.dig_P4 = static_cast<int16_t>(bme280LoadLe16(tempPress + 12));
  cal.dig_P5 = static_cast<int16_t>(bme280LoadLe16(tempPress + 14));
  cal.dig_P6 = static_cast<int16_t>(bme280LoadLe16(tempPress + 16));
  cal.dig_P7 = static_cast<int16_t>(bme280LoadLe16(tempPress + 18));
  cal.dig_P8 = static_cast<int16_t>(bme280LoadLe16(tempPress + 20));
  cal.dig_P9 = static_cast<int16_t>(bme280LoadLe16(tempPress + 22));
  cal.dig_H1 = tempPress[25];
  cal.dig_H2 = static_cast<int16_t>(bme280LoadLe16(humidity + 0));
  cal.dig_H3 = humidity[2];
  // Adafruit readCoefficients layout: high 8 bits in one byte, low 4 bits
  // from the shared nibble. Built in unsigned arithmetic, then sign-extended.
  const uint16_t h4Field = static_cast<uint16_t>(
      (static_cast<uint16_t>(humidity[3]) << 4) |
      (static_cast<uint16_t>(humidity[4]) & 0x0Fu));
  const uint16_t h5Field = static_cast<uint16_t>(
      (static_cast<uint16_t>(humidity[5]) << 4) |
      (static_cast<uint16_t>(humidity[4]) >> 4));
  cal.dig_H4 = bme280SignExtend12(h4Field);
  cal.dig_H5 = bme280SignExtend12(h5Field);
  cal.dig_H6 = static_cast<int8_t>(humidity[6]);
  return true;
}
inline bool bme280UnpackMeasurement(const uint8_t *data, size_t len, Bme280Adc &adc) {
  if (data == nullptr || len < 8)
    return false;
  const uint32_t rawP = (static_cast<uint32_t>(data[0]) << 16) |
                        (static_cast<uint32_t>(data[1]) << 8) |
                        static_cast<uint32_t>(data[2]);
  const uint32_t rawT = (static_cast<uint32_t>(data[3]) << 16) |
                        (static_cast<uint32_t>(data[4]) << 8) |
                        static_cast<uint32_t>(data[5]);
  adc.adc_P = static_cast<int32_t>(rawP >> 4);
  adc.adc_T = static_cast<int32_t>(rawT >> 4);
  adc.adc_H = static_cast<int32_t>((static_cast<uint32_t>(data[6]) << 8) |
                                  static_cast<uint32_t>(data[7]));
  return true;
}
inline Bme280Compensated bme280Compensate(const Bme280Calib &cal, const Bme280Adc &adc) {
  using bme280_detail::addI64;
  using bme280_detail::divI64;
  using bme280_detail::mulI64;
  using bme280_detail::subI64;
  Bme280Compensated out;
  if (cal.dig_T1 == 0) {
    // Guard zero dig_T1 so extreme adc_T cannot overflow var1/var2 while
    // keeping existing all-zero calibration behavior (t_fine=0, temperatureC=0).
    out.t_fine = 0;
    out.temperatureC = 0.0;
  } else {
    int64_t t1 = 0, t2 = 0, v1a = 0, v1b = 0, var1 = 0;
    int64_t u1 = 0, u2 = 0, u3 = 0, u4 = 0, u5 = 0, var2 = 0;
    int64_t tf = 0, tNum = 0, tScaled = 0;
    const int64_t adc_T = static_cast<int64_t>(adc.adc_T);
    const bool tOk =
        divI64(adc_T, 8, t1) &&
        mulI64(static_cast<int64_t>(cal.dig_T1), 2, t2) &&
        subI64(t1, t2, v1a) &&
        mulI64(v1a, static_cast<int64_t>(cal.dig_T2), v1b) &&
        divI64(v1b, 2048, var1) &&
        divI64(adc_T, 16, u1) &&
        subI64(u1, static_cast<int64_t>(cal.dig_T1), u2) &&
        mulI64(u2, u2, u3) &&
        divI64(u3, 4096, u4) &&
        mulI64(u4, static_cast<int64_t>(cal.dig_T3), u5) &&
        divI64(u5, 16384, var2) &&
        addI64(var1, var2, tf) &&
        tf >= INT32_MIN && tf <= INT32_MAX &&
        mulI64(tf, 5, tNum) &&
        addI64(tNum, 128, tScaled);
    if (!tOk) {
      out.t_fine = 0;
      out.temperatureC = std::numeric_limits<double>::quiet_NaN();
    } else {
      out.t_fine = static_cast<int32_t>(tf);
      const int64_t T = tScaled / 256;
      const float temperature = static_cast<float>(T) / 100.0f;
      out.temperatureC = static_cast<double>(temperature);
    }
  }

  if (cal.dig_P1 == 0) {
    // Not a pressure measurement. Do not run the pressure division. The
    // placeholder 0 is not a sample.
    out.pressurePa = 0;
    out.pressureMeasured = false;
  } else {
    int64_t p1 = 0, p1Sq = 0, p2 = 0, p3 = INT64_C(140737488355328), p4 = 0;
    int64_t tA = 0, tB = 0, tC = 0, tD = 0, tE = 0, tF = 0, p1Den = 0;
    const int64_t adc_P = static_cast<int64_t>(adc.adc_P);
    const bool pDenOk =
        subI64(static_cast<int64_t>(out.t_fine), INT64_C(128000), p1) &&
        mulI64(p1, p1, p1Sq) &&
        mulI64(p1Sq, static_cast<int64_t>(cal.dig_P6), tA) &&
        mulI64(p1, static_cast<int64_t>(cal.dig_P5), tB) &&
        mulI64(tB, INT64_C(131072), tB) &&
        mulI64(static_cast<int64_t>(cal.dig_P4), INT64_C(34359738368), tC) &&
        addI64(tA, tB, tD) &&
        addI64(tD, tC, p2) &&
        mulI64(p1Sq, static_cast<int64_t>(cal.dig_P3), tE) &&
        divI64(tE, 256, tE) &&
        mulI64(p1, static_cast<int64_t>(cal.dig_P2), tF) &&
        mulI64(tF, INT64_C(4096), tF) &&
        addI64(tE, tF, p1) &&
        addI64(p3, p1, tA) &&
        mulI64(tA, static_cast<int64_t>(cal.dig_P1), tB) &&
        divI64(tB, INT64_C(8589934592), p1Den);
    if (!pDenOk || p1Den == 0) {
      // Division or overflow guard. This 0 is not a pressure measurement.
      out.pressurePa = 0;
      out.pressureMeasured = false;
    } else {
      int64_t p4Div = 0, pTerm9 = 0, pTerm8 = 0, pTerm7 = 0, pOut = 0;
      const bool pNumOk =
          subI64(INT64_C(1048576), adc_P, p4) &&
          mulI64(p4, INT64_C(2147483648), tA) &&
          subI64(tA, p2, tB) &&
          mulI64(tB, INT64_C(3125), tC) &&
          divI64(tC, p1Den, p4) &&
          divI64(p4, INT64_C(8192), p4Div) &&
          mulI64(static_cast<int64_t>(cal.dig_P9), p4Div, tA) &&
          mulI64(tA, p4Div, tB) &&
          divI64(tB, INT64_C(33554432), pTerm9) &&
          mulI64(static_cast<int64_t>(cal.dig_P8), p4, tC) &&
          divI64(tC, INT64_C(524288), pTerm8) &&
          addI64(p4, pTerm9, tD) &&
          addI64(tD, pTerm8, tE) &&
          divI64(tE, INT64_C(256), tF) &&
          mulI64(static_cast<int64_t>(cal.dig_P7), INT64_C(16), pTerm7) &&
          addI64(tF, pTerm7, pOut);
      if (!pNumOk) {
        out.pressurePa = 0;
        out.pressureMeasured = false;
      } else {
        const float pressure =
            static_cast<float>(static_cast<double>(pOut) / 256.0);
        out.pressurePa = static_cast<double>(pressure);
        out.pressureMeasured = true;
      }
    }
  }

  int64_t h1 = 0, h2 = 0, h3 = 0, h4 = 0, h5 = 0;
  int64_t tA = 0, tB = 0, tC = 0, h3Wide = 0, h3Scaled = 0, h4Wide = 0,
          h5Wide = 0;
  const int64_t adc_H = static_cast<int64_t>(adc.adc_H);
  const bool hOk =
      subI64(static_cast<int64_t>(out.t_fine), INT64_C(76800), h1) &&
      mulI64(adc_H, INT64_C(16384), h2) &&
      mulI64(static_cast<int64_t>(cal.dig_H4), INT64_C(1048576), h3) &&
      mulI64(static_cast<int64_t>(cal.dig_H5), h1, h4) &&
      subI64(h2, h3, tA) &&
      subI64(tA, h4, tB) &&
      addI64(tB, INT64_C(16384), tC) &&
      divI64(tC, INT64_C(32768), h5) &&
      mulI64(h1, static_cast<int64_t>(cal.dig_H6), tA) &&
      divI64(tA, INT64_C(1024), h2) &&
      mulI64(h1, static_cast<int64_t>(cal.dig_H3), tB) &&
      divI64(tB, INT64_C(2048), h3) &&
      addI64(h3, INT64_C(32768), tC) &&
      mulI64(h2, tC, tA) &&
      divI64(tA, INT64_C(1024), tB) &&
      addI64(tB, INT64_C(2097152), h4) &&
      mulI64(h4, static_cast<int64_t>(cal.dig_H2), tC) &&
      addI64(tC, INT64_C(8192), tA) &&
      divI64(tA, INT64_C(16384), h2) &&
      mulI64(h5, h2, h3Wide) &&
      divI64(h3Wide, INT64_C(32768), h3Scaled) &&
      mulI64(h3Scaled, h3Scaled, tB) &&
      divI64(tB, INT64_C(128), h4Wide) &&
      mulI64(h4Wide, static_cast<int64_t>(cal.dig_H1), tC) &&
      divI64(tC, INT64_C(16), tA) &&
      subI64(h3Wide, tA, h5Wide);
  if (!hOk) {
    out.humidityPercent = std::numeric_limits<double>::quiet_NaN();
  } else {
    h5Wide = (h5Wide < 0 ? 0 : h5Wide);
    h5Wide = (h5Wide > INT64_C(419430400) ? INT64_C(419430400) : h5Wide);
    const uint32_t H = static_cast<uint32_t>(h5Wide / 4096);
    const float humidity = static_cast<float>(H) / 1024.0f;
    out.humidityPercent = static_cast<double>(humidity);
  }
  return out;
}
// Any null or short image invalidates all three samples. Complete images use
// the Adafruit 2.3.0 integer sequence. dig_P1==0 and the p1==0 division
// guard are invalid_calibration. A computed pressure of 0 Pa stays valid.
inline Bme280Samples bme280SamplesFromRegisters(const uint8_t *tempPress,
                                               size_t tempPressLen,
                                               const uint8_t *humidity,
                                               size_t humidityLen,
                                               const uint8_t *measurement,
                                               size_t measurementLen,
                                               uint64_t utcMs) {
  Bme280Samples out;
  if (tempPress == nullptr || humidity == nullptr || measurement == nullptr ||
      tempPressLen < 26 || humidityLen < 7 || measurementLen < 8) {
    out.temperature = Sample::invalid("read_failed", utcMs);
    out.pressure = Sample::invalid("read_failed", utcMs);
    out.humidity = Sample::invalid("read_failed", utcMs);
    return out;
  }
  Bme280Calib cal;
  Bme280Adc raw;
  if (!bme280UnpackCalibration(tempPress, tempPressLen, humidity, humidityLen, cal) ||
      !bme280UnpackMeasurement(measurement, measurementLen, raw)) {
    out.temperature = Sample::invalid("read_failed", utcMs);
    out.pressure = Sample::invalid("read_failed", utcMs);
    out.humidity = Sample::invalid("read_failed", utcMs);
    return out;
  }
  const Bme280Compensated comp = bme280Compensate(cal, raw);
  out.temperature = bme280ShortReadSample(tempPressLen, 26, comp.temperatureC, utcMs);
  if (!comp.pressureMeasured)
    out.pressure = Sample::invalid("invalid_calibration", utcMs);
  else
    out.pressure = bme280ShortReadSample(measurementLen, 8, comp.pressurePa, utcMs);
  out.humidity = bme280ShortReadSample(humidityLen, 7, comp.humidityPercent, utcMs);
  return out;
}
} // namespace cts
