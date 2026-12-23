#pragma once

// ---------------------------------------------------------------------------
// ClockFaceBuddy175 configuration
// Waveshare ESP32-S3-Touch-AMOLED-1.75 (plain 1.75, not 1.75C):
// 466x466 round AMOLED, CO5300 controller over QSPI, CST9217 touch.
// ---------------------------------------------------------------------------

// ======================= PERSONALISE THESE BEFORE WRAPPING ==================
// These are his STARTING settings. Everything in this section (and the sound,
// screen, noise and shake settings below) can also be changed later from a phone:
// press and hold his face, tap Setup, join the ClockBuddy-Setup Wi-Fi and open
// http://192.168.4.1. Saved changes are kept in his memory and win over this file.

// How he greets the teacher and the class. Keep them short: they scroll across
// his forehead.
#define TEACHER_NAME   "Ms. Smith"
#define CLASS_NAME     "Room 12"

// When he sleeps, every day (24-hour clock). Overnight the screen is off, which also
// protects the AMOLED from burn-in; a tap or a shake wakes him for a minute.
#define WAKE_TIME      "06:00"
#define SLEEP_TIME     "22:00"

// School days: the announcements below only play on these days.
#define SCHOOL_DAYS    "MTWRF"      // M T W R(=Thursday) F S U(=Sunday)

// Things he announces during the school day: time, message, and how he looks.
// {teacher} and {class} in a message become the names above.
// Moods: HAPPY, TALK, CELEBRATE, SURPRISED, THINKING. Add or remove lines freely.
#define SCHEDULE_ITEMS \
  { "07:45", "Good morning, {class}!", MOOD_HAPPY },             \
  { "11:30", "Lunch time! Wash your hands!", MOOD_TALK },        \
  { "14:50", "Time to pack up!", MOOD_TALK },                    \
  { "15:05", "Great day, everyone! See you tomorrow!", MOOD_CELEBRATE },

// Birthdays: "MM-DD" and a name. On that day he wears a party hat, confetti
// falls, and he wishes them a happy birthday every 15 minutes. Leave the list
// empty ({ }) if you don't want any.
#define BIRTHDAY_ITEMS \
  { "03-14", "Maya" },  \
  { "10-02", "{teacher}" },

// ======================= HOW HE BEHAVES ======================================

// Sound: 0 = silent, up to 100. Classrooms are noisy, but chimes should be gentle.
#define SOUND_VOLUME   35

// Noise meter (turned on and off from his menu: press and hold his face).
// Levels are in dBFS from his microphones; the Serial Monitor prints the live
// level every few seconds while the meter is on, so you can tune these in the
// room. Higher numbers = louder before he reacts.
#define NOISE_WORRIED_DB  -36   // above this he looks worried
#define NOISE_LOUD_DB     -28   // above this for a moment he squeezes his eyes and says "Shh..."
#define NOISE_PRAISE_MIN  5     // this many quiet minutes in a row and he celebrates
#define MIC_GAIN_CODE     8     // ES7210 microphone gain: 0 = 0 dB ... 8 = 24 dB ... 10 = 30 dB

// Shake sensitivity: how hard a jolt counts (in g beyond resting). Three jolts in a
// second make him dizzy.
#define SHAKE_THRESHOLD   0.9f

// Screen brightness, 0-255. Lower is kinder to the AMOLED over months of use.
#define BRIGHTNESS        250

// How the board sits in the head: turn the picture by 0, 90, 180 or 270 degrees
// (clockwise) if he looks sideways or upside down once mounted.
#define FACE_ROTATION_DEG 0

// ======================= HARDWARE AND TIME ===================================

#define LCD_CS 12
#define LCD_SCLK 38
#define LCD_SDIO0 4
#define LCD_SDIO1 5
#define LCD_SDIO2 6
#define LCD_SDIO3 7
#define LCD_RST 39
// The CO5300 panel on this board needs a 6-column offset.
#define LCD_COL_OFFSET 6

// QSPI clock. 80 MHz, as the vendor examples (and TamaPoke on this board) run it.
// Drop back to 40000000 if the panel ever shows garbage.
#define DISPLAY_SPI_HZ 80000000

// Wi-Fi for NTP time sync. Leave both blank for no-Wi-Fi use: he keeps time with
// his own clock chip. When the time has never been set he opens a
// "ClockBuddy-Setup" Wi-Fi network: connect a phone, open http://192.168.4.1 and
// tap "Set clock to phone time" (or save a Wi-Fi network there). The setup
// network turns itself off 15 minutes after start-up once the time is known.
#define WIFI_SSID ""
#define WIFI_PASSWORD ""

// Setup network name, and its password (8 or more characters; "" = an open network).
// The network opens on its own only until the time is known (and for 15 minutes
// after start-up when there is no Wi-Fi); otherwise from his menu's Setup button,
// for 15 minutes.
#define SETUP_AP_NAME "ClockBuddy-Setup"
#define SETUP_PASSWORD "Cogsworth"

// POSIX timezone string. Default is Pacific time with US daylight-saving rules.
#define TIMEZONE_STRING "PST8PDT,M3.2.0,M11.1.0"

// Set to 1 for a slender sweeping second hand as well.
#define SHOW_SECOND_HAND 0

// Target frame rate cap.
#define TARGET_FPS 30
