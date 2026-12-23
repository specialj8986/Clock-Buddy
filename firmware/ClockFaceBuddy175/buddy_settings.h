#pragma once
// The teacher's settings: defaults from config.h, kept in the watch's memory
// (Preferences "buddycfg"), shown and changed on the ClockBuddy-Setup page.

#include <Arduino.h>
#include <Preferences.h>
#include "buddy_types.h"
#include "config.h"

static Settings settings;
static AlarmEntry alarms[MAX_ALARMS];

namespace cfg {

static const uint32_t MAGIC = 0xB0DD1E00u + (uint32_t)sizeof(Settings);   // changes when the layout does

inline int hhmm(const char* s) { int h = 0, m = 0; sscanf(s, "%d:%d", &h, &m); return h * 60 + m; }

inline uint8_t daysFromLetters(const char* s) {   // "MTWRF" -> bits (S = Saturday, U = Sunday)
  static const char kDay[] = "UMTWRFS";
  uint8_t bits = 0;
  for (int d = 0; d < 7; d++) if (strchr(s, kDay[d])) bits |= (uint8_t)(1 << d);
  return bits;
}

inline void copyText(char* dst, size_t n, const char* src) {   // keeps the stored lists parseable
  size_t j = 0;
  for (size_t i = 0; src[i] && j + 1 < n; i++) {
    char c = src[i];
    if (c == '|' || c == '\n' || c == '\r' || c == '\t') c = ' ';
    dst[j++] = c;
  }
  dst[j] = 0;
}

struct DefaultSchedule { const char* hhmm; const char* text; int mood; };
struct DefaultBirthday { const char* mmdd; const char* name; };

inline void loadDefaults() {
  static const DefaultSchedule kSched[] = { SCHEDULE_ITEMS { nullptr, nullptr, 0 } };
  static const DefaultBirthday kBday[] = { BIRTHDAY_ITEMS { nullptr, nullptr } };
  memset(&settings, 0, sizeof(settings));
  copyText(settings.teacher, sizeof(settings.teacher), TEACHER_NAME);
  copyText(settings.className, sizeof(settings.className), CLASS_NAME);
  settings.wakeMin = (int16_t)hhmm(WAKE_TIME);
  settings.sleepMin = (int16_t)hhmm(SLEEP_TIME);
  settings.schoolDays = daysFromLetters(SCHOOL_DAYS);
  settings.volume = SOUND_VOLUME;
  settings.brightness = BRIGHTNESS;
  settings.worriedDb = NOISE_WORRIED_DB;
  settings.loudDb = NOISE_LOUD_DB;
  settings.praiseMin = NOISE_PRAISE_MIN;
  settings.rotation = FACE_ROTATION_DEG;
  settings.shake = SHAKE_THRESHOLD;
  copyText(settings.tz, sizeof(settings.tz), TIMEZONE_STRING);
  for (const DefaultSchedule* s = kSched; s->hhmm && settings.nSchedule < MAX_SCHEDULE; ++s) {
    ScheduleEntry& e = settings.schedule[settings.nSchedule++];
    e.minute = (int16_t)hhmm(s->hhmm);
    e.mood = (uint8_t)s->mood;
    copyText(e.text, sizeof(e.text), s->text);
  }
  for (const DefaultBirthday* b = kBday; b->mmdd && settings.nBirthdays < MAX_BIRTHDAYS; ++b) {
    BirthdayEntry& e = settings.birthdays[settings.nBirthdays++];
    int m = 0, d = 0;
    sscanf(b->mmdd, "%d-%d", &m, &d);
    e.month = (uint8_t)m; e.day = (uint8_t)d;
    copyText(e.name, sizeof(e.name), b->name);
  }
}

// ---- alarms (Preferences "buddyalarm") ----
static const uint32_t ALARM_MAGIC = 0xA1A20000u + (uint32_t)sizeof(alarms);

inline void alarmDefaults() {
  memset(alarms, 0, sizeof(alarms));
  for (int i = 0; i < MAX_ALARMS; i++) { alarms[i].days = 0x7F; alarms[i].minute = 7 * 60; }
}
inline void loadAlarms() {
  alarmDefaults();
  Preferences p;
  if (!p.begin("buddyalarm", true)) return;
  if (p.getUInt("magic", 0) == ALARM_MAGIC && p.getBytesLength("a") == sizeof(alarms)) {
    p.getBytes("a", alarms, sizeof(alarms));
    for (int i = 0; i < MAX_ALARMS; i++) {
      alarms[i].label[sizeof(alarms[i].label) - 1] = 0;
      if (alarms[i].minute < 0 || alarms[i].minute >= 24 * 60) alarms[i].minute = 7 * 60;
      alarms[i].days &= 0x7F;
    }
  }
  p.end();
}
inline void saveAlarms() {
  Preferences p;
  if (!p.begin("buddyalarm", false)) return;
  p.putBytes("a", alarms, sizeof(alarms));
  p.putUInt("magic", ALARM_MAGIC);
  p.end();
}

inline void load() {
  loadAlarms();
  loadDefaults();
  Preferences p;
  if (!p.begin("buddycfg", true)) return;
  if (p.getUInt("magic", 0) == MAGIC && p.getBytesLength("cfg") == sizeof(Settings)) {
    p.getBytes("cfg", &settings, sizeof(Settings));
    settings.teacher[sizeof(settings.teacher) - 1] = 0;   // never trust a stored string's end
    settings.className[sizeof(settings.className) - 1] = 0;
    settings.tz[sizeof(settings.tz) - 1] = 0;
    if (settings.nSchedule > MAX_SCHEDULE) settings.nSchedule = 0;
    if (settings.nBirthdays > MAX_BIRTHDAYS) settings.nBirthdays = 0;
    for (int i = 0; i < settings.nSchedule; i++) settings.schedule[i].text[sizeof(settings.schedule[i].text) - 1] = 0;
    for (int i = 0; i < settings.nBirthdays; i++) settings.birthdays[i].name[sizeof(settings.birthdays[i].name) - 1] = 0;
    Serial.println("Settings loaded from memory");
  }
  p.end();
}

inline void save() {
  Preferences p;
  if (!p.begin("buddycfg", false)) return;
  p.putBytes("cfg", &settings, sizeof(Settings));
  p.putUInt("magic", MAGIC);
  p.end();
}

inline void forget() {   // back to config.h's values
  Preferences p;
  if (p.begin("buddycfg", false)) { p.clear(); p.end(); }
  if (p.begin("buddyalarm", false)) { p.clear(); p.end(); }
  loadDefaults();
  alarmDefaults();
}

// ---- the settings as JSON for the page ----
inline void jsonStr(String& o, const char* s) {
  o += '"';
  for (; *s; s++) {
    char c = *s;
    if (c == '"' || c == '\\') { o += '\\'; o += c; }
    else if ((uint8_t)c < 0x20) o += ' ';
    else o += c;
  }
  o += '"';
}
inline String toJson() {
  String o;
  o.reserve(4096);
  char b[64];
  o += "{\"teacher\":"; jsonStr(o, settings.teacher);
  o += ",\"cls\":"; jsonStr(o, settings.className);
  snprintf(b, sizeof(b), ",\"wake\":\"%02d:%02d\",\"sleep\":\"%02d:%02d\"", settings.wakeMin / 60,
           settings.wakeMin % 60, settings.sleepMin / 60, settings.sleepMin % 60);
  o += b;
  o += ",\"days\":\"";
  for (int d = 0; d < 7; d++) o += (settings.schoolDays >> d) & 1 ? '1' : '0';
  o += '"';
  snprintf(b, sizeof(b), ",\"vol\":%u,\"bright\":%u,\"worried\":%d,\"loud\":%d,\"praise\":%u", settings.volume,
           settings.brightness, settings.worriedDb, settings.loudDb, settings.praiseMin);
  o += b;
  snprintf(b, sizeof(b), ",\"rot\":%d,\"shake\":%.1f,\"tz\":", settings.rotation, settings.shake);
  o += b;
  jsonStr(o, settings.tz);
  o += ",\"sched\":[";
  for (int i = 0; i < settings.nSchedule; i++) {
    const ScheduleEntry& e = settings.schedule[i];
    snprintf(b, sizeof(b), "%s{\"t\":\"%02d:%02d\",\"m\":%u,\"x\":", i ? "," : "", e.minute / 60, e.minute % 60, e.mood);
    o += b;
    jsonStr(o, e.text);
    o += '}';
  }
  o += "],\"bday\":[";
  for (int i = 0; i < settings.nBirthdays; i++) {
    const BirthdayEntry& e = settings.birthdays[i];
    snprintf(b, sizeof(b), "%s{\"d\":\"%02u-%02u\",\"n\":", i ? "," : "", e.month, e.day);
    o += b;
    jsonStr(o, e.name);
    o += '}';
  }
  o += "],\"alarms\":[";
  for (int i = 0; i < MAX_ALARMS; i++) {
    const AlarmEntry& a = alarms[i];
    snprintf(b, sizeof(b), "%s{\"on\":%u,\"t\":\"%02d:%02d\",\"d\":\"", i ? "," : "", a.on ? 1 : 0,
             a.minute / 60, a.minute % 60);
    o += b;
    for (int d = 0; d < 7; d++) o += (a.days >> d) & 1 ? '1' : '0';
    o += "\",\"x\":";
    jsonStr(o, a.label);
    o += '}';
  }
  o += "]}";
  return o;
}

// ---- reading the page's form back ----
// lists arrive as lines: "HH:MM|mood|text" and "MM-DD|name"
inline void parseSchedule(const String& s) {
  settings.nSchedule = 0;
  int start = 0;
  while (start < (int)s.length() && settings.nSchedule < MAX_SCHEDULE) {
    int end = s.indexOf('\n', start);
    if (end < 0) end = s.length();
    String line = s.substring(start, end);
    start = end + 1;
    int a = line.indexOf('|'), b = a < 0 ? -1 : line.indexOf('|', a + 1);
    if (a < 0 || b < 0) continue;
    String text = line.substring(b + 1);
    text.trim();
    if (!text.length()) continue;
    ScheduleEntry& e = settings.schedule[settings.nSchedule++];
    e.minute = (int16_t)hhmm(line.substring(0, a).c_str());
    int mood = line.substring(a + 1, b).toInt();
    e.mood = (uint8_t)(mood < 0 || mood > 4 ? 0 : mood);
    copyText(e.text, sizeof(e.text), text.c_str());
  }
}
inline void parseBirthdays(const String& s) {
  settings.nBirthdays = 0;
  int start = 0;
  while (start < (int)s.length() && settings.nBirthdays < MAX_BIRTHDAYS) {
    int end = s.indexOf('\n', start);
    if (end < 0) end = s.length();
    String line = s.substring(start, end);
    start = end + 1;
    int a = line.indexOf('|');
    if (a < 0) continue;
    int m = 0, d = 0;
    if (sscanf(line.substring(0, a).c_str(), "%d-%d", &m, &d) != 2 || m < 1 || m > 12 || d < 1 || d > 31) continue;
    String name = line.substring(a + 1);
    name.trim();
    if (!name.length()) continue;
    BirthdayEntry& e = settings.birthdays[settings.nBirthdays++];
    e.month = (uint8_t)m; e.day = (uint8_t)d;
    copyText(e.name, sizeof(e.name), name.c_str());
  }
}

// one line per alarm, in order: "on|HH:MM|days(7 x 0/1, Sunday first)|label"
inline void parseAlarms(const String& s) {
  int start = 0;
  for (int i = 0; i < MAX_ALARMS; i++) {
    AlarmEntry& a = alarms[i];
    if (start > (int)s.length()) { a.on = 0; continue; }
    int end = s.indexOf('\n', start);
    if (end < 0) end = s.length();
    String line = s.substring(start, end);
    start = end + 1;
    int p1 = line.indexOf('|'), p2 = p1 < 0 ? -1 : line.indexOf('|', p1 + 1),
        p3 = p2 < 0 ? -1 : line.indexOf('|', p2 + 1);
    if (p3 < 0) { a.on = 0; continue; }
    int h = -1, m = -1;
    if (sscanf(line.substring(p1 + 1, p2).c_str(), "%d:%d", &h, &m) != 2 || h < 0 || h > 23 || m < 0 || m > 59) {
      a.on = 0;
      continue;
    }
    a.minute = (int16_t)(h * 60 + m);
    String days = line.substring(p2 + 1, p3);
    a.days = 0;
    for (int d = 0; d < 7 && d < (int)days.length(); d++) if (days[d] == '1') a.days |= (uint8_t)(1 << d);
    a.on = line.substring(0, p1).toInt() == 1 && a.days ? 1 : 0;
    String label = line.substring(p3 + 1);
    label.trim();
    copyText(a.label, sizeof(a.label), label.c_str());
  }
}

inline int clampInt(long v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : (int)v); }

}  // namespace cfg
