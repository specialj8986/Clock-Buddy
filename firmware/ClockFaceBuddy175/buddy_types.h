#pragma once
// Small types the sketch's functions use. They live here, not in the .ino, because
// Arduino puts its own declarations of every function near the top of the .ino,
// above anything defined there -- a header is always read first.

// How a schedule announcement looks (used in config.h's SCHEDULE_ITEMS)
enum { MOOD_HAPPY, MOOD_TALK, MOOD_CELEBRATE, MOOD_SURPRISED, MOOD_THINKING };

struct ScheduleItem { const char* hhmm; const char* text; int mood; };
struct BirthdayItem { const char* mmdd; const char* name; };

enum NoiseState { NS_QUIET, NS_WORRIED, NS_LOUD };

// ---- the settings the teacher can change from a phone (buddy_settings.h) ----
// config.h gives the first values; after that they live in the watch's memory.
constexpr int MAX_SCHEDULE = 16;
constexpr int MAX_BIRTHDAYS = 40;

struct ScheduleEntry { int16_t minute; uint8_t mood; char text[72]; };
struct BirthdayEntry { uint8_t month, day; char name[32]; };

// ---- alarms: kept apart from Settings (their own memory slot), so adding them
// did not wipe settings already saved from the phone ----
constexpr int MAX_ALARMS = 6;
struct AlarmEntry {
  uint8_t on;          // 1 = set
  uint8_t days;        // bit 0 = Sunday ... bit 6 = Saturday
  int16_t minute;      // minutes after midnight
  char label[32];      // what he says when it rings ("" = "Alarm!")
};

struct Settings {
  char teacher[40];
  char className[40];
  int16_t wakeMin, sleepMin;    // minutes after midnight
  uint8_t schoolDays;           // bit 0 = Sunday ... bit 6 = Saturday
  uint8_t volume;               // 0..100
  uint8_t brightness;           // 20..255
  int8_t worriedDb, loudDb;     // noise meter levels (dBFS)
  uint8_t praiseMin;            // quiet minutes before he celebrates
  int16_t rotation;             // 0, 90, 180, 270
  float shake;                  // g
  char tz[64];                  // POSIX time zone
  uint8_t nSchedule;
  ScheduleEntry schedule[MAX_SCHEDULE];
  uint8_t nBirthdays;
  BirthdayEntry birthdays[MAX_BIRTHDAYS];
};
