#pragma once
// The board's helpers, all on the shared I2C bus (GPIO 15/14) and one I2S audio link:
//   AXP2101 power chip (panel power), PCF85063 real-time clock, QMI8658 motion
//   sensor, CST9217 touch, ES8311 speaker codec, ES7210 microphone codec.
// Only the loop() task touches I2C, so no bus locking is needed. The audio tasks
// only use I2S.
//
// The ES8311 set-up comes from TamaPoke (MIT, botero50/TamaPoke, verified on this
// board); the ES7210 set-up follows Espressif's esp_codec_dev driver (Apache-2.0).

#include <Arduino.h>
#include <Wire.h>
#include <ESP_I2S.h>
#include <initializer_list>
#include <time.h>
#define XPOWERS_CHIP_AXP2101
#include <XPowersLib.h>
#include <SensorPCF85063.hpp>
#include <SensorQMI8658.hpp>
#include <TouchDrvCSTXXX.hpp>

#include "buddy_forest.h"   // the forest loop for Calm
#include "buddy_dongs.h"    // grandfather-clock dongs for start-up
#include "buddy_alarm_clip.h" // clock strikes + birds for alarms

namespace hw {

constexpr int SDA_PIN = 15, SCL_PIN = 14;
constexpr int TOUCH_INT_PIN = 11, TOUCH_RST_PIN = 40;
constexpr int I2S_MCK = 42, I2S_BCK = 9, I2S_WS = 45, I2S_DOUT = 8, I2S_DIN = 10, AMP_PIN = 46;
constexpr int SAMPLE_RATE = 16000;

// ---------------------------------------------------------------- power
static XPowersPMU pmu;
inline bool panelPowerOn() {
  if (!pmu.begin(Wire, AXP2101_SLAVE_ADDRESS, SDA_PIN, SCL_PIN)) {
    Serial.println("AXP2101 power chip not found - the panel may stay unpowered");
    return false;
  }
  pmu.setBLDO1Voltage(3300);   // OLED VDD
  pmu.enableBLDO1();
  delay(20);
  return true;
}

// ---------------------------------------------------------------- real-time clock
// The chip keeps UTC. It keeps counting while the board has power (USB or a battery).
static SensorPCF85063 rtc;
static bool rtcOk = false;

inline int64_t daysFromCivil(int y, unsigned m, unsigned d) {   // Howard Hinnant's algorithm
  y -= m <= 2;
  const int era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = (unsigned)(y - era * 400);
  const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return (int64_t)era * 146097 + (int64_t)doe - 719468;
}

inline bool rtcBegin() {
  rtcOk = rtc.begin(Wire, SDA_PIN, SCL_PIN);
  if (!rtcOk) Serial.println("PCF85063 clock chip not found");
  return rtcOk;
}
// Seconds since 1970 (UTC), or 0 when the chip has no believable time.
inline time_t rtcRead() {
  if (!rtcOk) return 0;
  RTC_DateTime t = rtc.getDateTime();
  if (t.getYear() < 2025 || t.getYear() > 2099) return 0;
  return (time_t)(daysFromCivil(t.getYear(), t.getMonth(), t.getDay()) * 86400 +
                  t.getHour() * 3600 + t.getMinute() * 60 + t.getSecond());
}
inline void rtcWrite(time_t utc) {
  if (!rtcOk) return;
  struct tm g;
  gmtime_r(&utc, &g);
  rtc.setDateTime(RTC_DateTime(g.tm_year + 1900, g.tm_mon + 1, g.tm_mday, g.tm_hour, g.tm_min, g.tm_sec));
}

// ---------------------------------------------------------------- motion (shake)
static SensorQMI8658 imu;
static bool imuOk = false;
inline bool imuBegin() {
  imuOk = imu.begin(Wire, QMI8658_L_SLAVE_ADDRESS, SDA_PIN, SCL_PIN);
  if (!imuOk) { Serial.println("QMI8658 motion sensor not found"); return false; }
  imu.configAccelerometer(SensorQMI8658::ACC_RANGE_4G, SensorQMI8658::ACC_ODR_62_5Hz);
  imu.enableAccelerometer();
  return true;
}
// Returns true once when he has been shaken (a few hard jolts within a second).
inline bool shaken(uint32_t nowMs, float threshold) {
  static uint32_t jolts[4] = {0, 0, 0, 0};
  static uint8_t n = 0;
  static uint32_t lastJolt = 0;
  float x, y, z;
  if (!imuOk || !imu.getDataReady() || !imu.getAccelerometer(x, y, z)) return false;
  float dev = fabsf(sqrtf(x * x + y * y + z * z) - 1.0f);   // 1 g at rest
  if (dev < threshold || nowMs - lastJolt < 120) return false;
  lastJolt = nowMs;
  jolts[n++ & 3] = nowMs;
  int recent = 0;
  for (uint32_t t : jolts) if (t && nowMs - t < 1200) recent++;
  if (recent >= 3) { for (uint32_t& t : jolts) t = 0; return true; }
  return false;
}

// ---------------------------------------------------------------- touch
// CST9217 through SensorLib, set up the way TamaPoke does on this board.
static TouchDrvCST92xx touch;
static bool touchOk = false;
// The chip signals with short LOW pulses on INT (one per report), not a level held
// while touched, so a FALLING-edge interrupt catches them (as TamaPoke does).
static volatile bool touchIrq = false;
static void IRAM_ATTR touchIsr() { touchIrq = true; }
inline bool touchBegin() {
  touch.setPins(TOUCH_RST_PIN, TOUCH_INT_PIN);
  for (int i = 0; i < 3 && !touchOk; i++) {   // sometimes fails on the first attempt
    touchOk = touch.begin(Wire, 0x5A, SDA_PIN, SCL_PIN);
    if (!touchOk) delay(150);
  }
  if (!touchOk) { Serial.println("CST9217 touch not found"); return false; }
  touch.reset();                 // begin() leaves it in command mode; a reset makes it report touches
  touch.setMaxCoordinates(466, 466);
  touch.setMirrorXY(true, true); // the panel is mounted turned 180 degrees relative to the touch layer
  pinMode(TOUCH_INT_PIN, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(TOUCH_INT_PIN), touchIsr, FALLING);
  return true;
}
// true while a finger is down, with its panel position. The bus is only read after
// the chip has signalled (INT pulse) or while a finger is still down, to see it lift:
// reading the sleeping chip otherwise can hang the bus. At most every 20 ms.
// A tap so quick that the finger was already gone by the time we looked
// (he only looks once per frame). touchRead sets it; touchQuickTap() takes it.
static bool quickTap = false;
inline bool touchQuickTap() { const bool q = quickTap; quickTap = false; return q; }

inline bool touchRead(int16_t& x, int16_t& y) {
  static bool down = false;
  static int16_t lx = 0, ly = 0;
  static uint32_t lastPoll = 0, lastUp = 0, missSince = 0;
  if (!touchOk) return false;
  if ((touchIrq || down) && millis() - lastPoll >= 20) {
    lastPoll = millis();
    const bool fromIrq = touchIrq;
    touchIrq = false;
    int16_t tx[1], ty[1];
    const bool pressed = touch.getPoint(tx, ty, 1) > 0;
    if (pressed) { lx = tx[0]; ly = ty[0]; }
    // The chip flagged a touch but the finger is already up and we never saw it
    // down: count it as a quick tap. (Ignore the chip's own pulse just after a
    // release we did see, so one tap isn't counted twice.)
    if (fromIrq && !pressed && !down && millis() - lastUp > 150) quickTap = true;
    // While a finger is down, the chip now and then reports "no touch" for a
    // moment. Only call it lifted after 120 ms of nothing, so a press-and-hold
    // is not cut into short taps.
    if (down && !pressed) {
      if (!missSince) missSince = millis();
      if (millis() - missSince >= 120) { down = false; lastUp = millis(); missSince = 0; }
    } else {
      missSince = 0;
      down = pressed;
    }
  }
  x = lx; y = ly;
  return down;
}

// ---------------------------------------------------------------- audio
static I2SClass i2s;
static bool audioOk = false, micOk = false;
static uint8_t gVolume = 40;        // 0..100
static QueueHandle_t toneQ = nullptr;
static volatile float gMicDb = -90.0f;   // smoothed loudness, dBFS

static bool regW(uint8_t addr, uint8_t reg, uint8_t val) {
  Wire.beginTransmission(addr); Wire.write(reg); Wire.write(val);
  return Wire.endTransmission() == 0;
}
static uint8_t regR(uint8_t addr, uint8_t reg) {
  Wire.beginTransmission(addr); Wire.write(reg); Wire.endTransmission(false);
  Wire.requestFrom(addr, (uint8_t)1);
  return Wire.available() ? Wire.read() : 0;
}
static void regBits(uint8_t addr, uint8_t reg, uint8_t mask, uint8_t val) {
  regW(addr, reg, (uint8_t)((regR(addr, reg) & ~mask) | (val & mask)));
}

// ES8311 (speaker), from TamaPoke's verified sequence: clock from BCLK, 16 kHz, 16-bit, slave.
static bool es8311Init() {
  const uint8_t A = 0x18;
  Wire.beginTransmission(A);
  if (Wire.endTransmission() != 0) return false;
  regW(A, 0x0D, 0xFA); regW(A, 0x44, 0x08); regW(A, 0x44, 0x08);
  regW(A, 0x01, 0x30); regW(A, 0x02, 0x00); regW(A, 0x03, 0x10); regW(A, 0x16, 0x24);
  regW(A, 0x04, 0x10); regW(A, 0x05, 0x00); regW(A, 0x0B, 0x00); regW(A, 0x0C, 0x00);
  regW(A, 0x10, 0x1F); regW(A, 0x11, 0x7F);
  regW(A, 0x00, 0x80); regW(A, 0x00, 0x80);
  regW(A, 0x01, 0xBF);
  regBits(A, 0x06, 0x20, 0x00);
  regW(A, 0x13, 0x10); regW(A, 0x1B, 0x0A); regW(A, 0x1C, 0x6A);
  regW(A, 0x44, 0x58);
  regW(A, 0x02, 0x18); regW(A, 0x05, 0x00); regW(A, 0x03, 0x10); regW(A, 0x04, 0x20);
  regBits(A, 0x07, 0x3F, 0x00);
  regW(A, 0x08, 0xFF);
  regBits(A, 0x06, 0x1F, 0x03);
  regW(A, 0x09, 0x0C); regW(A, 0x0A, 0x0C);
  regW(A, 0x00, 0x80); regW(A, 0x01, 0xBF); regW(A, 0x09, 0x0C); regW(A, 0x0A, 0x0C);
  regW(A, 0x17, 0xBF); regW(A, 0x0E, 0x02); regW(A, 0x12, 0x00); regW(A, 0x14, 0x1A);
  regW(A, 0x0D, 0x01); regW(A, 0x15, 0x40); regW(A, 0x37, 0x08); regW(A, 0x45, 0x00);
  regW(A, 0x32, 0xBF);              // DAC volume ~0 dB (loudness is set in software)
  regBits(A, 0x31, 0x60, 0x00);     // unmute
  return true;
}

// ES7210 (the two front microphones, MIC1 + MIC2), slave mode, MCLK = 256 x 16 kHz,
// 16-bit standard I2S, following Espressif's esp_codec_dev open/set_fs/enable steps.
static bool es7210Init(uint8_t gainCode) {
  const uint8_t A = 0x40;
  Wire.beginTransmission(A);
  if (Wire.endTransmission() != 0) return false;
  regW(A, 0x00, 0xFF); regW(A, 0x00, 0x41);
  regW(A, 0x01, 0x3F);
  regW(A, 0x09, 0x30); regW(A, 0x0A, 0x30);
  regW(A, 0x23, 0x2A); regW(A, 0x22, 0x0A); regW(A, 0x20, 0x0A); regW(A, 0x21, 0x2A);
  regBits(A, 0x08, 0x01, 0x00);     // slave
  regW(A, 0x40, 0x43);
  regW(A, 0x41, 0x70); regW(A, 0x42, 0x70);
  regW(A, 0x07, 0x20);
  regW(A, 0x02, 0xC1);              // adc_div 1, doubler, dll: 4.096 MHz MCLK at 16 kHz
  auto micSelect = [&]() {
    for (uint8_t i = 0; i < 4; i++) regBits(A, 0x43 + i, 0x10, 0x00);
    regW(A, 0x4B, 0xFF); regW(A, 0x4C, 0xFF);
    regBits(A, 0x01, 0x0B, 0x00);
    regW(A, 0x4B, 0x00);
    regBits(A, 0x43, 0x10, 0x10); regBits(A, 0x43, 0x0F, gainCode);
    regBits(A, 0x44, 0x10, 0x10); regBits(A, 0x44, 0x0F, gainCode);
    regW(A, 0x12, 0x00);            // two mics: plain I2S, not TDM
  };
  micSelect();
  const uint8_t offReg = regR(A, 0x01);
  regBits(A, 0x11, 0xE0, 0x60);     // 16-bit
  regBits(A, 0x11, 0x03, 0x00);     // I2S format
  // start
  regW(A, 0x01, offReg);
  regW(A, 0x06, 0x00);
  regW(A, 0x40, 0x43);
  regW(A, 0x47, 0x08); regW(A, 0x48, 0x08); regW(A, 0x49, 0x08); regW(A, 0x4A, 0x08);
  micSelect();
  regW(A, 0x40, 0x43);
  regW(A, 0x00, 0x71); regW(A, 0x00, 0x41);
  return true;
}

struct Tone { uint16_t hz, ms; };
struct ToneMsg { Tone notes[8]; uint8_t n; };

// The forest loop for Calm (buddy_forest.h): while ambOn is true it fades in and loops
// under any chimes; when it goes false it fades out. Otherwise the speaker only wakes for chimes.
static volatile bool ambOn = false;
static float ambLevel = 0.0f;
static uint32_t ambPos = 0;
// a recorded sound played once (the start-up dongs), mixed with everything else
static const int16_t* volatile clipData = nullptr;
static volatile uint32_t clipLen = 0;
static uint32_t clipPos = 0;
static volatile bool clipLoop = false;
static volatile float clipGain = 0.85f;

static void audioTask(void*) {
  static int16_t buf[256 * 2];
  ToneMsg m;
  int note = -1, notePos = 0, noteTotal = 0, amp = 0;
  float phase = 0.0f, step = 0.0f;
  uint16_t hz = 0;
  bool ampOn = false;
  const uint32_t ambLen = sizeof(FOREST_LOOP) / sizeof(FOREST_LOOP[0]);
  auto startNote = [&]() {
    const Tone t = m.notes[note];
    hz = t.hz; noteTotal = SAMPLE_RATE * t.ms / 1000; notePos = 0;
    amp = 9000 * gVolume / 100; phase = 0.0f; step = 2.0f * PI * t.hz / SAMPLE_RATE;
  };
  for (;;) {
    const bool amb = ambOn || ambLevel > 0.001f || clipData != nullptr;
    if (note < 0) {                                   // between sounds: wait for a chime (no waiting while the forest plays)
      if (xQueueReceive(toneQ, &m, amb ? 0 : pdMS_TO_TICKS(500)) == pdTRUE && m.n > 0) { note = 0; startNote(); }
      else if (!amb) {
        if (ampOn) {                                   // a short silence flushes the last samples, then the amp goes off
          memset(buf, 0, sizeof(buf));
          i2s.write((uint8_t*)buf, sizeof(buf));
          digitalWrite(AMP_PIN, LOW); ampOn = false;
        }
        ambPos = 0;
        continue;
      }
    }
    if (!ampOn) { digitalWrite(AMP_PIN, HIGH); delay(6); ampOn = true; }
    const float ambGain = 0.42f * gVolume / 100.0f;
    for (int i = 0; i < 256; i++) {
      float s = 0.0f;
      if (note >= 0) {
        float env = 1.0f;
        if (notePos < 160) env = notePos / 160.0f;                                       // soft start
        else if (notePos > noteTotal - 480) env = (float)(noteTotal - notePos) / 480.0f;  // soft finish
        // a sine plus a little third harmonic: a soft chime, not a buzzer
        if (hz) s = amp * env * (sinf(phase) + 0.18f * sinf(3 * phase));
        phase += step;
        if (phase > 2 * PI) phase -= 2 * PI;
        if (++notePos >= noteTotal) { if (++note < m.n) startNote(); else note = -1; }
      }
      if (clipData) {                                   // the one-shot recording
        s += clipData[clipPos] * (clipGain * gVolume / 100.0f);
        if (++clipPos >= clipLen) { clipPos = 0; if (!clipLoop) clipData = nullptr; }
      }
      if (ambOn || ambLevel > 0.001f) {
        ambLevel += ((ambOn ? 1.0f : 0.0f) - ambLevel) * (ambOn ? 0.00006f : 0.00004f);   // ~1 s in, ~1.5 s out
        s += FOREST_LOOP[ambPos] * ambGain * ambLevel;
        if (++ambPos >= ambLen) ambPos = 0;
      }
      const int16_t v = (int16_t)(s > 32000.0f ? 32000.0f : (s < -32000.0f ? -32000.0f : s));
      buf[i * 2] = v; buf[i * 2 + 1] = v;
    }
    i2s.write((uint8_t*)buf, sizeof(buf));
  }
}

static void micTask(void*) {
  static int16_t buf[512 * 2];
  for (;;) {
    size_t got = i2s.readBytes((char*)buf, sizeof(buf));
    int n = (int)(got / 2);
    if (n <= 0) { vTaskDelay(pdMS_TO_TICKS(20)); continue; }
    // remove the DC offset, then RMS over both microphones
    double mean = 0;
    for (int i = 0; i < n; i++) mean += buf[i];
    mean /= n;
    double acc = 0;
    for (int i = 0; i < n; i++) { double v = buf[i] - mean; acc += v * v; }
    float rms = sqrtf((float)(acc / n)) / 32768.0f;
    float db = rms > 1e-6f ? 20.0f * log10f(rms) : -120.0f;
    // quick to rise, slower to fall, so a shout registers and the meter does not flicker
    float prev = gMicDb;
    gMicDb = db > prev ? prev + 0.5f * (db - prev) : prev + 0.08f * (db - prev);
  }
}

inline bool audioBegin(uint8_t volume, uint8_t micGainCode) {
  gVolume = volume > 100 ? 100 : volume;
  pinMode(AMP_PIN, OUTPUT);
  digitalWrite(AMP_PIN, LOW);
  i2s.setPins(I2S_BCK, I2S_WS, I2S_DOUT, I2S_DIN, I2S_MCK);
  if (!i2s.begin(I2S_MODE_STD, SAMPLE_RATE, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO,
                 I2S_STD_SLOT_BOTH)) {
    Serial.println("I2S start failed (no sound, no noise meter)");
    return false;
  }
  audioOk = es8311Init();
  if (!audioOk) Serial.println("ES8311 speaker codec not found");
  micOk = es7210Init(micGainCode);
  if (!micOk) Serial.println("ES7210 microphone codec not found");
  if (audioOk) {
    toneQ = xQueueCreate(4, sizeof(ToneMsg));
    xTaskCreatePinnedToCore(audioTask, "tones", 4096, nullptr, 2, nullptr, 0);
  }
  if (micOk) xTaskCreatePinnedToCore(micTask, "mic", 4096, nullptr, 1, nullptr, 0);
  return audioOk || micOk;
}

// Plays a recorded sound once, under or over any chimes (16 kHz mono samples).
inline void playClip(const int16_t* data, uint32_t len, bool loop = false, float gain = 0.85f) {
  if (!toneQ || gVolume == 0) return;
  clipData = nullptr; clipPos = 0; clipLen = len; clipLoop = loop; clipGain = gain; clipData = data;
}
inline void stopClip() { clipLoop = false; clipData = nullptr; }

inline void play(std::initializer_list<Tone> notes) {
  if (!toneQ || gVolume == 0) return;
  ToneMsg m;
  m.n = 0;
  for (const Tone& t : notes) if (m.n < 8) m.notes[m.n++] = t;
  xQueueSend(toneQ, &m, 0);   // never wait: a busy speaker just skips a sound
}

}  // namespace hw
