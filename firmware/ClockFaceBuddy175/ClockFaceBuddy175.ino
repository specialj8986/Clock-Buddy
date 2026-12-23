/*
  ClockFaceBuddy175 -- classroom edition
  --------------------------------------
  A living clock face for the Waveshare ESP32-S3-Touch-AMOLED-1.75
  (466x466 round AMOLED, CO5300 over QSPI, CST9217 touch).

  He blinks, looks around, changes expressions and "talks", while his ornate hour
  hand and slender minute hand tell the real time around his golden nose. For the
  classroom he also:
    - keeps time with the board's clock chip (no Wi-Fi needed once set),
    - follows the school day: greetings and reminders, and sleeps (screen off)
      nights and weekends, which also protects the AMOLED from burn-in,
    - drifts a few pixels every few minutes, also against burn-in,
    - laughs, thinks or looks surprised when tapped; gets dizzy when shaken,
    - opens a menu on a long press: 1 / 2 / 5 / 10 minute timers and a noise meter,
    - counts timers down on a gold ring round his face and celebrates at the end,
    - as a noise meter: happy when calm, worried as it rises, "Shh..." when loud,
      and he celebrates a quiet stretch,
    - wears a party hat with confetti on birthdays.
  Everything you would want to change is in config.h.

  Libraries (Arduino Library Manager):
    - "GFX Library for Arduino" by moononournation
    - "XPowersLib" by Lewis He        (power chip: turns the panel's supply on)
    - "SensorLib" by Lewis He, 0.4.0  (clock chip, motion sensor, touch)

  Board: ESP32S3 Dev Module, USB CDC On Boot: Enabled, Flash Size 16MB,
  PSRAM: OPI PSRAM, Partition Scheme: 16M Flash (3MB APP/9.9MB FATFS).
*/

#include <Arduino.h>
#include <Arduino_GFX_Library.h>
#include <Preferences.h>
#include <Wire.h>
#include <WebServer.h>
#include <WiFi.h>
#include <esp_sntp.h>
#include <sys/time.h>
#include <time.h>

#include "buddy_types.h"
#include "config.h"
#include "face_renderer.h"
#include "buddy_ui.h"
#include "buddy_hw.h"
#include "buddy_settings.h"
#include "buddy_web.h"

using namespace clockface;
using namespace buddyui;

// The face renderer keeps its working buffers on the stack (fillPolygon alone uses
// ~5 KB, several layers deep), which overflows the loop task's default 8 KB stack.
SET_LOOP_TASK_STACK_SIZE(32 * 1024);

// ---------------------------------------------------------------- settings
// What the teacher can change lives in `settings` (buddy_settings.h): config.h's
// values at first, then whatever is saved from the ClockBuddy-Setup page.
// (Types used by functions are in buddy_types.h: Arduino writes its own declarations
// of every function above the code, so those types have to come from a header.)

static clockface::Mood moodFor(int m) {
  switch (m) {
    case MOOD_TALK: return Mood::Talk;
    case MOOD_CELEBRATE: return Mood::Celebrate;
    case MOOD_SURPRISED: return Mood::Surprised;
    case MOOD_THINKING: return Mood::Thinking;
    default: return Mood::Happy;
  }
}
static int hhmmToMin(const char* s) {
  int h = 0, m = 0;
  sscanf(s, "%d:%d", &h, &m);
  return h * 60 + m;
}

// ---------------------------------------------------------------- display
static uint16_t* framebuffer = nullptr;
static uint16_t* background = nullptr;   // the parts that never change, drawn once
static Placement place;                   // turn + burn-in drift
static bool backgroundDirty = true;

static Arduino_DataBus* bus = new Arduino_ESP32QSPI(
    LCD_CS, LCD_SCLK, LCD_SDIO0, LCD_SDIO1, LCD_SDIO2, LCD_SDIO3);
static Arduino_CO5300* gfx = new Arduino_CO5300(
    bus, LCD_RST, 0 /* rotation */, WIDTH, HEIGHT, LCD_COL_OFFSET, 0, 0, 0);

static Animator animator;

// ---------------------------------------------------------------- state
static bool timeKnown = false;      // the clock chip (or the phone / NTP) gave a real time
static volatile bool ntpSynced = false;

// a message scrolling across his forehead
static char msgText[128] = "";
static uint32_t setupCardUntil = 0;   // the Setup how-to card is up until then (0 = hidden)
static uint32_t msgStart = 0;
static bool msgActive = false;

// the countdown timer
static bool timerOn = false;
static uint32_t timerBeganMs = 0, timerTotalMs = 0;
static int lastBeepSecond = -1;

// the noise meter
static bool noiseOn = false;
static NoiseState noiseState = NS_QUIET;
static uint32_t loudSince = 0, quietSince = 0, lastShhMsg = 0, lastNoisePrint = 0;

// the menu
static bool menuOpen = false;
static uint32_t menuSince = 0;

// alarms (the list itself is in buddy_settings.h)
static bool alarmRinging = false;
static int ringingIdx = -1;
static uint32_t ringStart = 0, lastRingBeep = 0;
static int snoozeIdx = -1;                 // an alarm snoozing, or -1
static uint32_t snoozeUntil = 0;
static bool alarmEditOpen = false;         // the alarm screen (from the menu)
static int alarmEditIdx = 0;
static uint32_t alarmEditSince = 0;        // last touch on it; it closes itself after 30 s
static bool alarmEditDirty = false;

// Calm: a minute of slow breathing with forest sounds
static bool calmOn = false, calmNoiseWas = false;

// touch gestures
static bool fingerDown = false, longFired = false;
static uint32_t fingerSince = 0;
static Point fingerAt;

// sleeping outside school hours
static bool screenDark = false;
static uint32_t wakeUntil = 0;      // a tap or shake at night wakes him this long

// ---------------------------------------------------------------- sounds
static void soundTap() { hw::play({{988, 45}, {1319, 70}}); }
static void soundMenu() { hw::play({{659, 50}, {880, 70}}); }
static void soundChime() { hw::play({{784, 160}, {988, 160}, {1175, 160}, {1568, 420}}); }
static void soundTick() { hw::play({{1047, 60}}); }
static void soundDizzy() { hw::play({{880, 90}, {740, 90}, {622, 90}, {523, 180}}); }
static void soundShh() { hw::play({{523, 220}, {392, 320}}); }
static void soundHello() { hw::play({{659, 120}, {784, 120}, {1047, 260}}); }
// The candle gag: quiet while the flame creeps in (1.4 s), then a hiss and a
// sliding "YEOW!" as it touches his nose, timed to the animation.
static void soundScream() {
  hw::play({{0, 1400}, {2093, 60}, {1760, 110}, {1976, 120}, {1661, 150}, {1397, 180}, {1175, 220}, {932, 320}});
}

// ---------------------------------------------------------------- messages
// {teacher} and {class} in a message become the names from the settings
static void showMessage(const char* text) {
  size_t j = 0;
  for (const char* p = text; *p && j + 1 < sizeof(msgText);) {
    const char* name = nullptr;
    size_t skip = 0;
    if (strncmp(p, "{teacher}", 9) == 0) { name = settings.teacher; skip = 9; }
    else if (strncmp(p, "{class}", 7) == 0) { name = settings.className; skip = 7; }
    if (name) {
      for (; *name && j + 1 < sizeof(msgText); name++) msgText[j++] = *name;
      p += skip;
    } else {
      msgText[j++] = *p++;
    }
  }
  msgText[j] = 0;
  msgStart = millis();
  msgActive = true;
}

// ---------------------------------------------------------------- time
static void setClockFromCompileTime() {
  struct tm tmv = {};
  char monthStr[4] = {0};
  int day = 1, year = 2026, hour = 0, minute = 0, second = 0;
  if (sscanf(__DATE__, "%3s %d %d", monthStr, &day, &year) == 3 &&
      sscanf(__TIME__, "%d:%d:%d", &hour, &minute, &second) == 3) {
    static const char* kMonths = "JanFebMarAprMayJunJulAugSepOctNovDec";
    const char* found = strstr(kMonths, monthStr);
    tmv.tm_mon = found ? (int)(found - kMonths) / 3 : 0;
    tmv.tm_mday = day;
    tmv.tm_year = year - 1900;
    tmv.tm_hour = hour;
    tmv.tm_min = minute;
    tmv.tm_sec = second;
    tmv.tm_isdst = -1;
    time_t epoch = mktime(&tmv);   // the computer's local time when it was compiled
    if (epoch > 0) {
      struct timeval tv = {epoch, 0};
      settimeofday(&tv, nullptr);
    }
  }
}

static void setTimeEverywhere(time_t utc) {
  struct timeval tv = {utc, 0};
  settimeofday(&tv, nullptr);
  hw::rtcWrite(utc);
  timeKnown = true;
}

static void onNtpSync(struct timeval*) { ntpSynced = true; }

// ---------------------------------------------------------------- Wi-Fi + settings page
static bool wifiConfigured = false;
static bool ntpStarted = false;
static uint32_t lastWifiAttemptMs = 0;
static uint32_t lastNtpSyncMs = 0;
static String savedSsid;
static String savedPassword;
static bool setupApActive = false;
static uint32_t apCloseAt = 0;      // millis() when the setup network closes; 0 = once the time is known
static WebServer setupServer(80);

// Put the settings to work at once (no restart needed).
static void applySettings() {
  hw::gVolume = settings.volume;
  if (!screenDark) gfx->setBrightness(settings.brightness);
  if ((int)place.rotationDeg != settings.rotation) {
    place.rotationDeg = (float)settings.rotation;
    backgroundDirty = true;
  }
  setenv("TZ", settings.tz, 1);
  tzset();
}

static void registerWebPages() {
  setupServer.on("/", []() { setupServer.send(200, "text/html", kSettingsPage); });
  setupServer.on("/settings.json", []() { setupServer.send(200, "application/json", cfg::toJson()); });
  setupServer.on("/noise", []() {
    char b[16];
    snprintf(b, sizeof(b), "%.0f", (double)hw::gMicDb);
    setupServer.send(200, "text/plain", b);
  });
  setupServer.on("/settime", []() {
    long epoch = setupServer.arg("epoch").toInt();
    if (epoch > 1700000000L) {
      setTimeEverywhere((time_t)epoch);
      showMessage("Thank you! Now I know the time.");
      animator.react(Mood::Happy, millis(), 4000);
    }
    setupServer.send(200, "text/plain", "ok");
  });
  setupServer.on("/save", HTTP_POST, []() {
    auto txt = [](const char* key, char* dst, size_t n) {
      if (setupServer.hasArg(key) && setupServer.arg(key).length()) cfg::copyText(dst, n, setupServer.arg(key).c_str());
    };
    auto num = [](const char* key, long fallback) {
      return setupServer.hasArg(key) && setupServer.arg(key).length() ? setupServer.arg(key).toInt() : fallback;
    };
    txt("teacher", settings.teacher, sizeof(settings.teacher));
    txt("cls", settings.className, sizeof(settings.className));
    txt("tz", settings.tz, sizeof(settings.tz));
    if (setupServer.arg("wake").length()) settings.wakeMin = (int16_t)cfg::hhmm(setupServer.arg("wake").c_str());
    if (setupServer.arg("sleep").length()) settings.sleepMin = (int16_t)cfg::hhmm(setupServer.arg("sleep").c_str());
    const String days = setupServer.arg("days");
    if (days.length() == 7) {
      settings.schoolDays = 0;
      for (int d = 0; d < 7; d++) if (days[d] == '1') settings.schoolDays |= (uint8_t)(1 << d);
    }
    settings.volume = (uint8_t)cfg::clampInt(num("vol", settings.volume), 0, 100);
    settings.brightness = (uint8_t)cfg::clampInt(num("bright", settings.brightness), 20, 255);
    const int rot = cfg::clampInt(num("rot", settings.rotation), 0, 270);
    settings.rotation = (int16_t)(rot / 90 * 90);
    settings.worriedDb = (int8_t)cfg::clampInt(num("worried", settings.worriedDb), -80, 0);
    settings.loudDb = (int8_t)cfg::clampInt(num("loud", settings.loudDb), -80, 0);
    if (settings.loudDb <= settings.worriedDb) settings.loudDb = (int8_t)(settings.worriedDb + 1);
    settings.praiseMin = (uint8_t)cfg::clampInt(num("praise", settings.praiseMin), 1, 60);
    if (setupServer.arg("shake").length()) {
      float g = setupServer.arg("shake").toFloat();
      settings.shake = g < 0.3f ? 0.3f : (g > 3.0f ? 3.0f : g);
    }
    if (setupServer.hasArg("sched")) cfg::parseSchedule(setupServer.arg("sched"));
    if (setupServer.hasArg("bday")) cfg::parseBirthdays(setupServer.arg("bday"));
    cfg::save();
    applySettings();
    showMessage("Thanks! My settings are saved.");
    animator.react(Mood::Happy, millis(), 3000);
    setupServer.send(200, "text/plain", "Saved! He is using the new settings now.");
  });
  setupServer.on("/reset", HTTP_POST, []() {
    cfg::forget();
    applySettings();
    showMessage("Back to my first settings.");
    setupServer.send(200, "text/plain", "All settings are back to how they came.");
  });
  setupServer.on("/savewifi", HTTP_POST, []() {
    String ssid = setupServer.arg("ssid");
    String pass = setupServer.arg("pass");
    if (ssid.length() > 0) {
      Preferences prefs;
      prefs.begin("clockbuddy", false);
      prefs.putString("ssid", ssid);
      prefs.putString("pass", pass);
      prefs.end();
    }
    setupServer.send(200, "text/plain", "Saved. He is restarting.");
    delay(800);
    ESP.restart();
  });
}

// Opens the ClockBuddy-Setup network (with SETUP_PASSWORD, if it is 8+ characters).
// forMs = 0: stays open until the time is known, then 15 more minutes.
static void openSetupNetwork(uint32_t forMs) {
  const uint32_t now = millis();
  apCloseAt = forMs ? now + forMs : 0;
  if (setupApActive) return;
  WiFi.mode(wifiConfigured ? WIFI_AP_STA : WIFI_AP);
  const bool locked = strlen(SETUP_PASSWORD) >= 8;
  WiFi.softAP(SETUP_AP_NAME, locked ? SETUP_PASSWORD : nullptr);
  setupServer.begin();
  setupApActive = true;
  Serial.printf("Setup network on: join '%s'%s%s, open http://192.168.4.1\n", SETUP_AP_NAME,
                locked ? ", password " : "", locked ? SETUP_PASSWORD : "");
}

static void closeSetupNetwork() {
  if (!setupApActive) return;
  setupServer.stop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(wifiConfigured ? WIFI_STA : WIFI_OFF);
  setupApActive = false;
  Serial.println("Setup network closed");
}

static void serviceWifiAndNtp(uint32_t nowMs) {
  if (ntpSynced) {   // the internet time arrived: keep it in the clock chip too
    ntpSynced = false;
    hw::rtcWrite(time(nullptr));
    timeKnown = true;
    Serial.println("Time synced over the internet");
  }
  if (setupApActive) {
    setupServer.handleClient();
    if (!apCloseAt && timeKnown) apCloseAt = nowMs + 15UL * 60UL * 1000UL;
    if (apCloseAt && (int32_t)(nowMs - apCloseAt) >= 0) closeSetupNetwork();
  }
  if (!wifiConfigured) return;
  if (WiFi.status() != WL_CONNECTED) {
    ntpStarted = false;
    if (nowMs - lastWifiAttemptMs > 15000) {
      lastWifiAttemptMs = nowMs;
      WiFi.disconnect();
      WiFi.begin(savedSsid.c_str(), savedPassword.c_str());
    }
    return;
  }
  if (!ntpStarted || nowMs - lastNtpSyncMs > 6UL * 60UL * 60UL * 1000UL) {
    configTzTime(settings.tz, "pool.ntp.org", "time.nist.gov");
    ntpStarted = true;
    lastNtpSyncMs = nowMs;
  }
}

// ---------------------------------------------------------------- the school day
static bool isSchoolDay(const struct tm& t) {
  return (settings.schoolDays >> t.tm_wday) & 1;   // tm_wday: 0 = Sunday
}
// Awake from the wake time to the sleep time, every day (a sleep time past midnight works too).
static bool isAwakeTime(const struct tm& t) {
  const int m = t.tm_hour * 60 + t.tm_min;
  const int wake = settings.wakeMin, sleep = settings.sleepMin;
  return wake <= sleep ? (m >= wake && m < sleep) : (m >= wake || m < sleep);
}
static const BirthdayEntry* birthdayToday(const struct tm& t) {
  for (int i = 0; i < settings.nBirthdays; i++)
    if (settings.birthdays[i].month == t.tm_mon + 1 && settings.birthdays[i].day == t.tm_mday)
      return &settings.birthdays[i];
  return nullptr;
}

// once a minute: the schedule's announcements and the birthday wishes
static void checkSchedule(const struct tm& t, uint32_t nowMs) {
  static int lastMinute = -1;
  const int minuteOfDay = t.tm_hour * 60 + t.tm_min;
  if (minuteOfDay == lastMinute) return;
  lastMinute = minuteOfDay;
  if (!timeKnown || !isAwakeTime(t)) return;
  const bool schoolDay = isSchoolDay(t);
  for (int i = 0; schoolDay && i < settings.nSchedule; ++i) {
    const ScheduleEntry* s = &settings.schedule[i];
    if (s->minute == minuteOfDay) {
      showMessage(s->text);
      animator.react(moodFor(s->mood), nowMs, 7000);
      soundHello();
      return;
    }
  }
  const BirthdayEntry* b = birthdayToday(t);
  if (b && t.tm_min % 15 == 0) {
    char wish[96];
    snprintf(wish, sizeof(wish), "Happy birthday, %s!", b->name);
    showMessage(wish);
    animator.react(Mood::Celebrate, nowMs, 6000);
    soundChime();
  }
}

// ---------------------------------------------------------------- timer + noise
static void beginCountdown(int minutes, uint32_t nowMs) {
  timerOn = true;
  timerBeganMs = nowMs;
  timerTotalMs = (uint32_t)minutes * 60000UL;
  lastBeepSecond = -1;
  char m[40];
  snprintf(m, sizeof(m), "%d minute timer. Go!", minutes);
  showMessage(m);
  animator.react(Mood::Happy, nowMs, 2500);
}

static void updateCountdown(uint32_t nowMs) {
  if (!timerOn) return;
  const uint32_t elapsed = nowMs - timerBeganMs;
  if (elapsed >= timerTotalMs) {
    timerOn = false;
    showMessage("Time's up! Great job!");
    animator.react(Mood::Celebrate, nowMs, 8000);
    soundChime();
    wakeUntil = nowMs + 60000;   // a timer that ends after hours still shows
    return;
  }
  const int secondsLeft = (int)((timerTotalMs - elapsed + 999) / 1000);
  if (secondsLeft <= 5 && secondsLeft != lastBeepSecond) {
    lastBeepSecond = secondsLeft;
    soundTick();
    animator.react(Mood::Surprised, nowMs, 1200);
  }
}

// ---------------------------------------------------------------- alarms
static void soundAlarm() {
  hw::play({{1568, 110}, {0, 70}, {1568, 110}, {0, 70}, {1568, 110}, {0, 70}, {2093, 260}});
}

static void formatTime12(int minute, char* out, size_t n, bool shortAmPm) {
  const int h = minute / 60, m = minute % 60;
  const int h12 = h % 12 == 0 ? 12 : h % 12;
  if (shortAmPm) snprintf(out, n, "%d:%02d%s", h12, m, h < 12 ? "a" : "p");
  else snprintf(out, n, "%d:%02d %s", h12, m, h < 12 ? "AM" : "PM");
}

static const char* daysText(uint8_t d) {
  static char b[40];
  if (d == 0x7F) return "Every day";
  if (d == 0x3E) return "Mon - Fri";
  if (d == 0x41) return "Weekends";
  if (d == 0) return "No days set";
  static const char* kD[] = {"Su", "Mo", "Tu", "We", "Th", "Fr", "Sa"};
  b[0] = 0;
  for (int i = 0; i < 7; i++)
    if ((d >> i) & 1) { if (b[0]) strcat(b, " "); strcat(b, kD[i]); }
  return b;
}

// The Alarm button's second line: the next alarm to ring, or OFF.
static void nextAlarmLine(char* out, size_t n) {
  struct timeval tv;
  gettimeofday(&tv, nullptr);
  struct tm t;
  localtime_r(&tv.tv_sec, &t);
  const int nowMin = t.tm_hour * 60 + t.tm_min;
  int best = -1, bestWait = 1 << 30;
  for (int i = 0; i < MAX_ALARMS; i++) {
    if (!alarms[i].on) continue;
    for (int k = 0; k < 8; k++) {   // today (later on), then the next 7 days
      const int wd = (t.tm_wday + k) % 7;
      if (!((alarms[i].days >> wd) & 1)) continue;
      const int wait = k * 1440 + alarms[i].minute - nowMin;
      if (wait <= 0) continue;
      if (wait < bestWait) { bestWait = wait; best = i; }
      break;
    }
  }
  if (best < 0) snprintf(out, n, "OFF");
  else formatTime12(alarms[best].minute, out, n, true);
}

static void startRinging(int i, uint32_t nowMs) {
  alarmRinging = true;
  ringingIdx = i;
  ringStart = nowMs;
  lastRingBeep = 0;
  menuOpen = false;
  alarmEditOpen = false;
  setupCardUntil = 0;
  wakeUntil = nowMs + 150000UL;   // screen on while it rings, even at night
  hw::playClip(ALARM_LOOP, sizeof(ALARM_LOOP) / sizeof(ALARM_LOOP[0]), true, 1.0f);   // clock strikes + birds, looping
  Serial.printf("Alarm %d ringing\n", i + 1);
}

static void stopAlarm(uint32_t nowMs, bool tapped) {
  alarmRinging = false;
  hw::stopClip();
  wakeUntil = nowMs + 30000;
  showMessage(tapped ? "Alarm off. Have a great day, {teacher}!" : "Alarm off.");
  animator.react(Mood::Happy, nowMs, 3000);
  Serial.println("Alarm stopped");
}

static void snoozeAlarm(uint32_t nowMs) {
  alarmRinging = false;
  hw::stopClip();
  snoozeIdx = ringingIdx;
  snoozeUntil = nowMs + 9UL * 60000UL;
  showMessage("Snoozing for 9 minutes... zzz");
  animator.react(Mood::Sleepy, nowMs, 4000);
  soundMenu();
  Serial.println("Alarm snoozed 9 minutes");
}

// Every frame: starts an alarm at its minute (or when a snooze ends), and keeps a
// ringing one beeping. Runs at night too, before the screen-off check.
static void serviceAlarms(const struct tm& t, uint32_t nowMs) {
  static int lastMinute = -1;
  const int minuteOfDay = t.tm_hour * 60 + t.tm_min;
  if (minuteOfDay != lastMinute) {
    lastMinute = minuteOfDay;
    if (timeKnown && !alarmRinging) {
      for (int i = 0; i < MAX_ALARMS; i++) {
        const AlarmEntry& a = alarms[i];
        if (a.on && a.minute == minuteOfDay && ((a.days >> t.tm_wday) & 1)) {
          if (snoozeIdx == i) snoozeIdx = -1;
          startRinging(i, nowMs);
          break;
        }
      }
    }
  }
  if (snoozeIdx >= 0 && !alarmRinging && (int32_t)(nowMs - snoozeUntil) >= 0) {
    const int i = snoozeIdx;
    snoozeIdx = -1;
    startRinging(i, nowMs);
  }
  if (!alarmRinging) return;
  if (nowMs - ringStart >= 120000UL) {   // gives up after 2 minutes
    stopAlarm(nowMs, false);
    return;
  }
  if (lastRingBeep == 0 || nowMs - lastRingBeep >= 1800) {
    lastRingBeep = nowMs;
    if (hw::gVolume == 0 || !hw::clipData) soundAlarm();   // fallback beeps if the clip isn't playing
    animator.react(Mood::Surprised, nowMs, 1900);
  }
}

// ---- the alarm screen: hour and minute buttons, On/Off, Next, Done ----
enum AlarmButton { AB_NONE = -1, AB_HOUR_UP, AB_HOUR_DN, AB_MIN_UP, AB_MIN_DN, AB_TOGGLE, AB_NEXT, AB_DONE };
static const float kAbX[] = {58, 58, 182, 182, 80, 160, 120};
static const float kAbY[] = {104, 146, 104, 146, 180, 180, 210};
static const float kAbHalfW[] = {19, 19, 19, 19, 30, 30, 26};   // round buttons: half width = radius

static int alarmEditHit(float x, float y) {
  for (int b = 0; b <= AB_DONE; b++) {
    const float dx = fabsf(x - kAbX[b]), dy = fabsf(y - kAbY[b]);
    if (dx <= kAbHalfW[b] + 5 && dy <= 19) return b;
  }
  return AB_NONE;
}

static void closeAlarmEditor(uint32_t nowMs) {
  alarmEditOpen = false;
  if (alarmEditDirty) {
    cfg::saveAlarms();
    alarmEditDirty = false;
    char line[16];
    nextAlarmLine(line, sizeof(line));
    char m[64];
    if (strcmp(line, "OFF") == 0) snprintf(m, sizeof(m), "Alarms saved. None are on.");
    else snprintf(m, sizeof(m), "Alarms saved! Next one: %s", line);
    showMessage(m);
    animator.react(Mood::Happy, nowMs, 2500);
  }
}

static void alarmEditTap(float x, float y, uint32_t nowMs) {
  alarmEditSince = nowMs;
  AlarmEntry& a = alarms[alarmEditIdx];
  const int b = alarmEditHit(x, y);
  switch (b) {
    case AB_HOUR_UP: a.minute = (int16_t)((a.minute + 60) % 1440); break;
    case AB_HOUR_DN: a.minute = (int16_t)((a.minute + 1440 - 60) % 1440); break;
    case AB_MIN_UP: a.minute = (int16_t)(a.minute / 60 * 60 + (a.minute % 60 + 5) / 5 * 5 % 60); break;
    case AB_MIN_DN: a.minute = (int16_t)(a.minute / 60 * 60 + ((a.minute % 60 + 59) / 5 * 5) % 60); break;
    case AB_TOGGLE:
      a.on = !a.on;
      if (a.on && a.days == 0) a.days = 0x7F;
      break;
    case AB_NEXT: alarmEditIdx = (alarmEditIdx + 1) % MAX_ALARMS; break;
    case AB_DONE: closeAlarmEditor(nowMs); soundMenu(); return;
    default: return;   // a tap between buttons does nothing
  }
  // changing the time of an alarm that is off turns it on
  if (b <= AB_MIN_DN && !a.on) { a.on = 1; if (a.days == 0) a.days = 0x7F; }
  alarmEditDirty = true;
  soundTick();
}

static void updateNoise(uint32_t nowMs) {
  if (!noiseOn) return;
  const float db = hw::gMicDb;
  NoiseState next = db >= settings.loudDb ? NS_LOUD : (db >= settings.worriedDb ? NS_WORRIED : NS_QUIET);
  // loud only counts once it lasts a moment, so one dropped book does not set him off
  if (next == NS_LOUD) {
    if (!loudSince) loudSince = nowMs;
    if (nowMs - loudSince < 700) next = NS_WORRIED;
  } else {
    loudSince = 0;
  }
  if (next == NS_LOUD && noiseState != NS_LOUD && nowMs - lastShhMsg > 20000) {
    showMessage("Shh... it's getting too loud!");
    soundShh();
    lastShhMsg = nowMs;
  }
  noiseState = next;
  if (noiseState == NS_QUIET) {
    if (!quietSince) quietSince = nowMs;
    if (nowMs - quietSince >= (uint32_t)settings.praiseMin * 60000UL) {
      showMessage("Great job being quiet, everyone!");
      animator.react(Mood::Celebrate, nowMs, 7000);
      soundChime();
      quietSince = nowMs;
    }
  } else {
    quietSince = 0;
  }
  if (nowMs - lastNoisePrint > 3000) {
    lastNoisePrint = nowMs;
    Serial.printf("noise %.1f dBFS (%s)\n", db,
                  noiseState == NS_LOUD ? "loud" : noiseState == NS_WORRIED ? "worried" : "quiet");
  }
}

static void setNoise(bool on, uint32_t nowMs);
// ---------------------------------------------------------------- calm
static void startCalm(uint32_t nowMs) {
  calmOn = true;
  calmNoiseWas = noiseOn;
  if (noiseOn) setNoise(false, nowMs);   // (the forest sounds would set off his super-ears)
  msgActive = false;
  animator.startCalm(nowMs, 60.0f);
  hw::ambOn = true;
  Serial.println("Calm: one minute of breathing");
}
static void stopCalm(uint32_t nowMs, bool finished) {
  calmOn = false;
  animator.stopCalm();
  hw::ambOn = false;
  showMessage(finished ? "Great breathing, everyone!" : "Calm stopped.");
  animator.react(Mood::Happy, nowMs, 3500);
  if (calmNoiseWas) setNoise(true, nowMs);
}
static void updateCalm(uint32_t nowMs) {
  if (calmOn && !animator.calming()) stopCalm(nowMs, true);   // the minute is up
}

static void setNoise(bool on, uint32_t nowMs) {
  noiseOn = on;
  noiseState = NS_QUIET;
  loudSince = 0;
  quietSince = nowMs;
  showMessage(on ? "Noise meter on. I'm listening!" : "Noise meter off.");
}

// ---------------------------------------------------------------- touch
static void onTap(clockface::Point panel, uint32_t nowMs) {
  if (alarmRinging) { stopAlarm(nowMs, true); return; }
  if (alarmEditOpen) {
    Canvas probe(framebuffer, place);
    const Point d = probe.toDesign(panel);
    alarmEditTap(d.x, d.y, nowMs);
    return;
  }
  if (setupCardUntil && !menuOpen) { setupCardUntil = 0; soundMenu(); return; }   // a tap hides the Setup card
  if (menuOpen) {
    Canvas probe(framebuffer, place);
    const int hit = menuHit(probe.toDesign(panel));
    menuOpen = false;
    switch (hit) {
      case MI_T1: beginCountdown(1, nowMs); break;
      case MI_T2: beginCountdown(2, nowMs); break;
      case MI_T5: beginCountdown(5, nowMs); break;
      case MI_T10: beginCountdown(10, nowMs); break;
      case MI_NOISE: setNoise(!noiseOn, nowMs); break;
      case MI_ALARM:
        alarmEditOpen = true;
        alarmEditSince = nowMs;
        // start on the first alarm that is on, else alarm 1
        alarmEditIdx = 0;
        for (int i = 0; i < MAX_ALARMS; i++) if (alarms[i].on) { alarmEditIdx = i; break; }
        break;
      case MI_CALM:
        if (calmOn) stopCalm(nowMs, false); else startCalm(nowMs);
        break;
      case MI_SETUP: {
        openSetupNetwork(15UL * 60UL * 1000UL);
        setupCardUntil = nowMs + 30000;   // the how-to card stays up 30 s (a tap hides it)
        Serial.printf("Setup button: network '%s' open for 15 minutes\n", SETUP_AP_NAME);
        animator.react(Mood::Talk, nowMs, 3000);
        break;
      }
      case MI_CLOSE:
        if (timerOn) { timerOn = false; showMessage("Timer stopped."); }
        else if (calmOn) stopCalm(nowMs, false);
        break;
      default: break;   // a tap outside the buttons just closes the menu
    }
    soundMenu();
    return;
  }
  // Triple tap: the candle gets his nose and he screams.
  {
    static uint32_t tapTimes[3] = {0, 0, 0};
    tapTimes[0] = tapTimes[1];
    tapTimes[1] = tapTimes[2];
    tapTimes[2] = nowMs;
    Serial.println("tap");
    if (tapTimes[0] != 0 && nowMs - tapTimes[0] < 2500 && !animator.candleGagging()) {
      Serial.println("Triple tap: here comes the candle!");
      tapTimes[0] = tapTimes[1] = tapTimes[2] = 0;
      animator.startCandleGag(nowMs);
      soundScream();
      return;
    }
  }
  static const Mood kTapMoods[] = {Mood::Laugh, Mood::Surprised, Mood::Love,
                                   Mood::Wink, Mood::Laugh, Mood::Unamused};
  const Mood m = kTapMoods[(int)(animator.rand01() * 6.0f) % 6];
  animator.react(m, nowMs, m == Mood::Love ? 3500 : 2600);
  soundTap();
}

static void serviceTouch(uint32_t nowMs) {
  int16_t x, y;
  const bool down = hw::touchRead(x, y);
  // A tap too quick to catch the finger down still counts (not in the menu,
  // where we need to know exactly where it landed).
  if (hw::touchQuickTap() && !down && !fingerDown && !menuOpen && !alarmEditOpen) {
    if (screenDark) { wakeUntil = nowMs + 60000; }
    else onTap(fingerAt, nowMs);
  }
  if (down && !fingerDown) {
    fingerDown = true;
    longFired = false;
    fingerSince = nowMs;
    fingerAt = Point(x, y);
    Serial.println("touch: down");
  } else if (down && fingerDown) {
    if (!longFired && alarmRinging && nowMs - fingerSince >= 800) {
      longFired = true;    // press and hold while ringing: snooze
      snoozeAlarm(nowMs);
    } else if (!longFired && !menuOpen && !alarmEditOpen && !screenDark && nowMs - fingerSince >= 800) {
      longFired = true;    // press and hold: the menu
      Serial.println("touch: held, menu open");
      menuOpen = true;
      menuSince = nowMs;
      soundMenu();
    }
  } else if (!down && fingerDown) {
    fingerDown = false;
    Serial.printf("touch: up after %lu ms\n", (unsigned long)(nowMs - fingerSince));
    if (longFired) return;
    if (screenDark) { wakeUntil = nowMs + 60000; return; }   // a tap at night just wakes him
    if (nowMs - fingerSince < 800) onTap(fingerAt, nowMs);
  }
  if (menuOpen && nowMs - menuSince > 10000) menuOpen = false;   // closes itself if ignored
  if (alarmEditOpen && nowMs - alarmEditSince > 30000) closeAlarmEditor(nowMs);   // saves what was changed
}

// ---------------------------------------------------------------- drawing the alarms
static void drawAlarmEditor(clockface::Canvas& cv) {
  const AlarmEntry& a = alarms[alarmEditIdx];
  const Color gold = rgb(217, 154, 38), cream = rgb(250, 240, 220), dim = rgb(190, 170, 150),
              dark = rgb(40, 20, 15), card = rgb(30, 18, 18);
  cv.fillCircle(120, 120, 121.0f, card);   // a dark screen of its own, easy to read
  char b[32];
  snprintf(b, sizeof(b), "Alarm %d of %d", alarmEditIdx + 1, MAX_ALARMS);
  drawCentered(cv, BF_MSG, 120, 52, b, cream);
  drawCentered(cv, BF_MSG, 120, 72, a.on ? daysText(a.days) : "Off", a.on ? gold : dim);
  drawCentered(cv, BF_MSG, 58, 80, "hour", dim);
  drawCentered(cv, BF_MSG, 182, 80, "min", dim);
  // the time, big, between the buttons
  const int h = a.minute / 60, m = a.minute % 60;
  snprintf(b, sizeof(b), "%d:%02d", h % 12 == 0 ? 12 : h % 12, m);
  drawCentered(cv, BF_BIG, 120, 134, b, a.on ? cream : dim);
  drawCentered(cv, BF_MSG, 120, 156, h < 12 ? "AM" : "PM", a.on ? gold : dim);
  for (int i = AB_HOUR_UP; i <= AB_MIN_DN; i++) {
    cv.fillCircle(kAbX[i], kAbY[i], 19.0f, gold);
    drawCentered(cv, BF_BIG, kAbX[i], kAbY[i] + 9.5f, (i == AB_HOUR_UP || i == AB_MIN_UP) ? "+" : "-", dark);
  }
  for (int i = AB_TOGGLE; i <= AB_DONE; i++) {
    const float r = 12.0f, hw2 = kAbHalfW[i];
    const Color fill = i == AB_TOGGLE ? (a.on ? rgb(120, 200, 120) : rgb(110, 90, 85))
                     : i == AB_DONE ? rgb(122, 30, 28) : gold;
    drawPill(cv, kAbX[i] - hw2 + r, kAbX[i] + hw2 - r, kAbY[i], 2 * r, fill, 255);
    const char* t = i == AB_TOGGLE ? (a.on ? "ON" : "OFF") : i == AB_NEXT ? "Next" : "Done";
    drawCentered(cv, BF_MSG, kAbX[i], kAbY[i] + 6.0f, t, i == AB_DONE ? cream : dark);
  }
}

static void drawAlarmRinging(clockface::Canvas& cv, uint32_t nowMs) {
  const AlarmEntry& a = alarms[ringingIdx < 0 ? 0 : ringingIdx];
  const Color card = rgb(30, 18, 18), gold = rgb(255, 214, 90), cream = rgb(250, 240, 220);
  const bool flash = ((nowMs - ringStart) / 450) % 2 == 0;
  for (int i = 0; i < 4; ++i) drawPill(cv, 50, 190, 128 + 19 * i, 26, card, 255);
  char b[24];
  formatTime12(a.minute, b, sizeof(b), false);
  drawCentered(cv, BF_MSG, 120, 128 + 6, flash ? "ALARM!" : "* ALARM! *", gold);
  drawCentered(cv, BF_MSG, 120, 147 + 6, b, cream);
  drawCentered(cv, BF_MSG, 120, 166 + 6, a.label[0] ? a.label : "Time to wake up!", gold);
  drawCentered(cv, BF_MSG, 120, 185 + 6, "Tap: stop  Hold: snooze", cream);
}

// ---------------------------------------------------------------- drawing the extras
static void drawExtras(uint32_t nowMs) {
  Canvas cv(framebuffer, place);
  const Color ink = rgb(60, 24, 20);

  // the timer: a gold ring that empties, and the minutes:seconds on his chin
  if (timerOn) {
    const uint32_t left = timerTotalMs - (nowMs - timerBeganMs);
    const float frac = (float)left / (float)timerTotalMs;
    drawArc(cv, 0.0f, 360.0f, 112.5f, 119.5f, rgb(92, 40, 34));
    drawArc(cv, 0.0f, 360.0f * frac, 112.5f, 119.5f, rgb(245, 190, 60));
    char t[16];
    const unsigned s = (left + 999) / 1000;
    snprintf(t, sizeof(t), "%u:%02u", s / 60, s % 60);
    drawPill(cv, 90, 150, 211, 26, rgb(40, 18, 16), 215);
    drawCentered(cv, BF_BIG, 120, 222, t, rgb(255, 214, 90));
  }

  // the noise meter: an arc up from the bottom, green / amber / red
  if (noiseOn) {
    float level = (hw::gMicDb - (settings.worriedDb - 15.0f)) /
                  ((settings.loudDb + 6.0f) - (settings.worriedDb - 15.0f));
    level = clampf(level, 0.0f, 1.0f);
    const float span = 20.0f + 280.0f * level;
    const Color c = noiseState == NS_LOUD ? rgb(235, 70, 60)
                  : noiseState == NS_WORRIED ? rgb(245, 180, 50) : rgb(90, 200, 110);
    drawArc(cv, 180.0f - span / 2, span, 104.0f, 110.0f, c);
  }

  // a message scrolling across his forehead (static if it fits)
  // Calm: air drifting in toward his nose, puffs of breath out of his mouth, and the cue
  if (calmOn && animator.calming()) {
    const float p = animator.calmTime(nowMs);
    if (p < 4.0f) {
      for (int k = 0; k < 6; k++) {
        const float u = fmodf(p * 0.55f + k / 6.0f, 1.0f);
        const float sx = (k & 1) ? 196.0f : 44.0f, sy = 196.0f - (k % 3) * 14.0f;
        const float x = sx + (120.0f - sx) * u, y = sy + (122.0f - sy) * u;
        cv.fillCircle(x, y, 7.0f - 4.0f * u, rgb(185, 225, 255), (uint8_t)(110.0f * sinf(u * 3.14159f)));
      }
    } else if (p < 9.0f) {
      for (int k = 0; k < 5; k++) {
        const float u = fmodf((p - 4.0f) * 0.5f + k / 5.0f, 1.0f);
        const float dir = -1.0f + k * 0.5f;
        cv.fillCircle(120.0f + dir * 34.0f * u, 174.0f + 30.0f * u, 4.0f + 9.0f * u, rgb(230, 244, 255), (uint8_t)(120.0f * (1.0f - u)));
      }
    }
    int left = 0;
    const bool inhale = animator.calmPhase(nowMs, left);
    char cue[24];
    snprintf(cue, sizeof(cue), inhale ? "Breathe in  %d" : "Breathe out  %d", left);
    drawPill(cv, 68, 172, 34, 26, rgb(30, 18, 18), 215);
    drawCentered(cv, BF_MSG, 120, 34 + 6, cue, inhale ? rgb(160, 215, 255) : rgb(220, 240, 255));
  }

  if (msgActive && !calmOn) {
    const int w = textWidth(BF_MSG, msgText);
    const int clip = 116;
    const uint32_t age = nowMs - msgStart;
    if (w <= 2 * clip - 8) {
      if (age > 5000) msgActive = false;
      else drawText(cv, BF_MSG, 120, 30, msgText, ink, -w / 2);
    } else {
      const int x = clip - (int)(age * 95 / 1000);   // 95 px a second
      if (x + w < -clip) msgActive = false;
      else drawText(cv, BF_MSG, 120, 30, msgText, ink, x, -clip, clip);
    }
  }

  // the Setup card: how to reach his settings page, big and still
  if (setupCardUntil) {
    if ((int32_t)(nowMs - setupCardUntil) >= 0) {
      setupCardUntil = 0;
    } else {
      const Color card = rgb(30, 18, 18), gold = rgb(255, 214, 90), cream = rgb(250, 240, 220);
      for (int i = 0; i < 4; ++i) drawPill(cv, 52, 188, 128 + 19 * i, 26, card, 255);
      char pw[48];
      if (strlen(SETUP_PASSWORD) >= 8) snprintf(pw, sizeof(pw), "Password: %s", SETUP_PASSWORD);
      else snprintf(pw, sizeof(pw), "No password");
      drawCentered(cv, BF_MSG, 120, 128 + 6, "Join Wi-Fi", cream);
      drawCentered(cv, BF_MSG, 120, 147 + 6, SETUP_AP_NAME, gold);
      drawCentered(cv, BF_MSG, 120, 166 + 6, pw, gold);
      drawCentered(cv, BF_MSG, 120, 185 + 6, "Open 192.168.4.1", cream);
    }
  }

  if (alarmEditOpen) drawAlarmEditor(cv);
  if (alarmRinging) drawAlarmRinging(cv, nowMs);

  if (menuOpen) {
    char line[16];
    nextAlarmLine(line, sizeof(line));
    drawMenu(cv, noiseOn, timerOn || calmOn, line);
  }
}

// ---------------------------------------------------------------- setup
void setup() {
  Serial.begin(115200);
  delay(50);

  // Power the panel, then the display, so any later failure is visible on screen.
  hw::panelPowerOn();
  if (!gfx->begin(DISPLAY_SPI_HZ)) {
    Serial.println("CO5300 begin() failed - check the board model (plain 1.75, not 1.75C)");
  }
  cfg::load();   // the saved settings (or config.h's, the first time)
  gfx->setBrightness(settings.brightness);
  gfx->fillScreen(0xF800);  // red flash: proves the panel is alive
  delay(300);
  gfx->fillScreen(0x0000);
  Serial.println("CO5300 display initialized");

  framebuffer = (uint16_t*)ps_malloc((size_t)WIDTH * HEIGHT * sizeof(uint16_t));
  if (!framebuffer) {
    Serial.println("PSRAM framebuffer allocation failed - enable OPI PSRAM");
    gfx->setTextColor(0xFFFF);
    gfx->setTextSize(3);
    gfx->setCursor(60, 200);
    gfx->println("PSRAM not enabled");
    gfx->setCursor(60, 240);
    gfx->println("Set PSRAM: OPI PSRAM");
    gfx->setCursor(60, 280);
    gfx->println("then re-upload");
    while (true) delay(1000);
  }
  background = (uint16_t*)ps_malloc((size_t)WIDTH * HEIGHT * sizeof(uint16_t));
  if (!background) Serial.println("No memory for the background buffer - drawing it every frame");
  place.rotationDeg = (float)settings.rotation;

  hw::touchBegin();
  hw::imuBegin();
  hw::audioBegin(settings.volume, MIC_GAIN_CODE);

  // Time: the clock chip first; if it has never been set, the moment this sketch
  // was compiled (and the setup network below lets a phone set it properly).
  setenv("TZ", settings.tz, 1);
  tzset();
  hw::rtcBegin();
  const time_t chip = hw::rtcRead();
  if (chip) {
    struct timeval tv = {chip, 0};
    settimeofday(&tv, nullptr);
    timeKnown = true;
    Serial.println("Time from the clock chip");
  } else {
    // The compile time is only right on the first start after an upload. After a
    // power loss (no battery) it would be days old, so then he asks to be set
    // (the setup network stays open and he stays awake until he is).
    setClockFromCompileTime();
    Preferences prefs;
    prefs.begin("clockbuddy", false);
    const String stamp = String(__DATE__ " " __TIME__);
    if (prefs.getString("build", "") != stamp) {
      prefs.putString("build", stamp);
      hw::rtcWrite(time(nullptr));
      timeKnown = true;
      Serial.println("New upload: time set from the compile time");
    } else {
      Serial.println("The clock chip lost the time: join ClockBuddy-Setup to set it");
    }
    prefs.end();
  }
  sntp_set_time_sync_notification_cb(onNtpSync);

  // Wi-Fi from config.h wins; otherwise one saved through the setup page; otherwise
  // the setup network (only needed until the time is known).
  savedSsid = WIFI_SSID;
  savedPassword = WIFI_PASSWORD;
  if (savedSsid.length() == 0) {
    Preferences prefs;
    prefs.begin("clockbuddy", true);
    savedSsid = prefs.getString("ssid", "");
    savedPassword = prefs.getString("pass", "");
    prefs.end();
  }
  wifiConfigured = savedSsid.length() > 0;
  registerWebPages();
  if (wifiConfigured) {
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    WiFi.begin(savedSsid.c_str(), savedPassword.c_str());
    lastWifiAttemptMs = millis();
  }
  // The setup network: until the time is known (then 15 more minutes), or for the
  // first 15 minutes after start-up when there is no Wi-Fi. Later: his menu's Setup button.
  if (!timeKnown) openSetupNetwork(0);
  else if (!wifiConfigured) openSetupNetwork(15UL * 60UL * 1000UL);

  animator.reset(millis());
  if (!timeKnown) showMessage("Please set my clock: join ClockBuddy-Setup on a phone.");
  else showMessage("Hello, {teacher}!");
  animator.react(Mood::Happy, millis(), 4000);
  hw::playClip(CLOCK_DONGS, sizeof(CLOCK_DONGS) / sizeof(CLOCK_DONGS[0]));   // start-up: grandfather-clock dongs
  Serial.println("ClockFaceBuddy175 running (alarms version)");
}

// ---------------------------------------------------------------- loop
void loop() {
  const uint32_t frameBudgetMs = 1000 / TARGET_FPS;
  const uint32_t frameStart = millis();

  serviceWifiAndNtp(frameStart);
  serviceTouch(frameStart);
  if (hw::shaken(frameStart, settings.shake)) {
    if (screenDark) wakeUntil = frameStart + 60000;
    animator.react(Mood::Dizzy, frameStart, 3500);
    soundDizzy();
  }

  struct timeval tv;
  gettimeofday(&tv, nullptr);
  struct tm local;
  localtime_r(&tv.tv_sec, &local);

  checkSchedule(local, frameStart);
  updateCountdown(frameStart);
  updateCalm(frameStart);
  serviceAlarms(local, frameStart);

  // Awake in school hours, while a timer runs, or for a minute after a tap at night.
  const bool awake = !timeKnown || isAwakeTime(local) || timerOn || calmOn || alarmRinging || alarmEditOpen ||
                     (int32_t)(wakeUntil - frameStart) > 0;
  if (!awake) {
    if (!screenDark) {
      screenDark = true;
      menuOpen = false;
      if (alarmEditOpen) closeAlarmEditor(frameStart);
      if (noiseOn) setNoise(false, frameStart);
      gfx->setBrightness(0);
      gfx->fillScreen(0x0000);
      Serial.println("Night: screen off");
    }
    delay(50);
    return;
  }
  if (screenDark) {
    screenDark = false;
    gfx->setBrightness(settings.brightness);
  }
  updateNoise(frameStart);

  // What he looks like when nothing else is happening.
  if (!isAwakeTime(local) && timeKnown) animator.hold(Mood::Sleepy);   // woken at night
  else if (noiseOn) animator.hold(noiseState == NS_LOUD ? Mood::Shh
                                  : noiseState == NS_WORRIED ? Mood::Worried : Mood::Happy);
  else if (timerOn) animator.hold(Mood::Idle);   // calm while the class works
  else animator.release();

  // Burn-in drift: a few pixels, somewhere new every 3 minutes.
  {
    static const int8_t kDrift[][2] = {{0, 0}, {3, 1}, {-2, 3}, {-3, -2}, {2, -3}, {1, 2}, {-1, -1}};
    static int lastSlot = -1;
    const int slot = (int)((tv.tv_sec / 180) % 7);
    if (slot != lastSlot) {
      lastSlot = slot;
      place.offsetX = kDrift[slot][0];
      place.offsetY = kDrift[slot][1];
      backgroundDirty = true;
    }
  }
  if (backgroundDirty && background) {
    renderBackground(background, place);
    backgroundDirty = false;
  }

  float seconds = (float)local.tm_sec + (float)tv.tv_usec / 1000000.0f;
  float minuteAngle = ((float)local.tm_min + seconds / 60.0f) * 6.0f;
  float hourAngle = ((float)(local.tm_hour % 12) +
                     ((float)local.tm_min + seconds / 60.0f) / 60.0f) * 30.0f;
  float secondAngle = seconds * 6.0f;

  // his surprise moments only when nothing else is going on
  animator.allowSpecials(!screenDark && !calmOn && !timerOn && !menuOpen && !alarmEditOpen &&
                         !alarmRinging && !noiseOn && !msgActive && setupCardUntil == 0);
  Expression expression = animator.update(frameStart);
  if (animator.takeRandomGag()) soundScream();   // the candle sneaks up on him
  float bobY = sinf((float)frameStart / 1000.0f * 1.7f * expression.bob) * 0.7f - 6.0f * expression.breath;   // Calm: he rises as he breathes in
  const bool birthday = timeKnown && birthdayToday(local) != nullptr;

  renderFace(framebuffer, expression, hourAngle, minuteAngle, secondAngle,
             SHOW_SECOND_HAND != 0, bobY, background, place, birthday, birthday);
  drawExtras(frameStart);
  gfx->draw16bitRGBBitmap(0, 0, framebuffer, WIDTH, HEIGHT);

  // Frame rate report every 5 s on the Serial Monitor (115200)
  static uint32_t fpsFrames = 0, fpsSince = 0;
  fpsFrames++;
  if (millis() - fpsSince >= 5000) {
    Serial.printf("%.1f fps (last frame %lu ms)\n", fpsFrames * 1000.0f / (millis() - fpsSince),
                  (unsigned long)(millis() - frameStart));
    fpsFrames = 0;
    fpsSince = millis();
  }

  uint32_t elapsed = millis() - frameStart;
  if (elapsed < frameBudgetMs) delay(frameBudgetMs - elapsed);
}
