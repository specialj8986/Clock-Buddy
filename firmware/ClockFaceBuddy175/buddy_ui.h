#pragma once
// Things drawn over the face: text (messages, the timer, the menu), the timer's
// ring, the noise meter's arc and the menu. Everything goes through the Canvas, so
// it turns and drifts with the face.

#include "face_renderer.h"
#include "buddy_fonts.h"

namespace buddyui {
using namespace clockface;

inline const BfGlyph* glyphFor(const BfFont& f, char ch) {
  uint8_t c = (uint8_t)ch;
  if (c < f.first || c >= f.first + f.count) c = '?';
  return &f.glyphs[c - f.first];
}

inline int textWidth(const BfFont& f, const char* s) {
  int w = 0;
  for (; *s; ++s) w += glyphFor(f, *s)->adv;
  return w;
}

// Draws s with its baseline at design point (dx, dy). xFrom is the left edge in
// panel pixels relative to that point (use -width/2 to centre). Pixels whose
// x (relative, panel pixels) falls outside [clipL, clipR] are skipped -- that is
// how the scrolling messages stay inside their band.
inline void drawText(Canvas& cv, const BfFont& f, float dx, float dy, const char* s,
                     Color col, int xFrom, int clipL = -10000, int clipR = 10000,
                     uint8_t alpha = 255) {
  const Point anchor = cv.toPanel(Point(dx, dy));
  int x = xFrom;
  for (; *s; ++s) {
    const BfGlyph* g = glyphFor(f, *s);
    const uint8_t* d = f.data + g->off;
    uint32_t i = 0;
    for (int row = 0; row < g->h; ++row) {
      for (int c = 0; c < g->w; ++c, ++i) {
        uint8_t v = (i & 1) ? (d[i >> 1] & 0x0F) : (d[i >> 1] >> 4);
        if (!v) continue;
        int rx = x + g->xo + c;
        if (rx < clipL || rx > clipR) continue;
        Point off = cv.turnVec(Point((float)rx, (float)(g->yo + row)));
        int px = (int)lroundf(anchor.x + off.x), py = (int)lroundf(anchor.y + off.y);
        cv.blendPanel(px, py, col, (uint8_t)((uint16_t)v * 17 * alpha / 255));
      }
    }
    x += g->adv;
  }
}

inline void drawCentered(Canvas& cv, const BfFont& f, float dx, float dy, const char* s,
                         Color col, uint8_t alpha = 255) {
  drawText(cv, f, dx, dy, s, col, -textWidth(f, s) / 2, -10000, 10000, alpha);
}

// A rounded bar (pill) between two design-space x values, centred on y.
inline void drawPill(Canvas& cv, float x0, float x1, float cy, float h, Color c, uint8_t alpha) {
  const float r = h * 0.5f;
  Point p[40];
  int n = 0;
  for (int i = 0; i <= 18; ++i) {   // right cap, top to bottom
    float a = -PI_F / 2 + PI_F * (float)i / 18.0f;
    p[n++] = Point(x1 + cosf(a) * r, cy + sinf(a) * r);
  }
  for (int i = 0; i <= 18; ++i) {   // left cap, bottom to top
    float a = PI_F / 2 + PI_F * (float)i / 18.0f;
    p[n++] = Point(x0 + cosf(a) * r, cy + sinf(a) * r);
  }
  cv.fillPolygon(p, n, c, alpha);
}

// An arc band round the face centre. Angles in degrees, 0 = 12 o'clock, clockwise.
// Drawn as a chain of short, slightly overlapping pieces: each piece only touches a
// few rows, where one big ring-shaped polygon would make the filler scan the whole
// screen. Use an opaque colour (alpha 255) so the small overlaps do not show.
inline void drawArc(Canvas& cv, float startDeg, float sweepDeg, float r0, float r1, Color c,
                    uint8_t alpha = 255) {
  if (sweepDeg <= 0.2f) return;
  if (sweepDeg > 360.0f) sweepDeg = 360.0f;
  const int pieces = 1 + (int)(sweepDeg / 8.0f);
  const float step = sweepDeg / (float)pieces;
  for (int i = 0; i < pieces; ++i) {
    float a0 = deg2rad(startDeg + step * (float)i - (i ? 0.4f : 0.0f));
    float a1 = deg2rad(startDeg + step * (float)(i + 1) + (i + 1 < pieces ? 0.4f : 0.0f));
    float am = (a0 + a1) * 0.5f;
    Point q[6] = {
        Point(120 + sinf(a0) * r1, 120 - cosf(a0) * r1),
        Point(120 + sinf(am) * r1, 120 - cosf(am) * r1),
        Point(120 + sinf(a1) * r1, 120 - cosf(a1) * r1),
        Point(120 + sinf(a1) * r0, 120 - cosf(a1) * r0),
        Point(120 + sinf(am) * r0, 120 - cosf(am) * r0),
        Point(120 + sinf(a0) * r0, 120 - cosf(a0) * r0),
    };
    cv.fillPolygon(q, 6, c, alpha);
  }
}

// ---- the menu ----
// Seven round buttons on a ring around his nose, and Close on the nose itself.
enum MenuItem : int8_t { MI_NONE = -1, MI_T1 = 0, MI_T2, MI_T5, MI_T10, MI_NOISE, MI_ALARM, MI_CALM, MI_SETUP, MI_CLOSE, MI_COUNT };

inline Point menuSpot(int i) {
  if (i == MI_CLOSE) return Point(120, 120);
  float a = deg2rad(-90.0f + (360.0f / MI_CLOSE) * (float)i);   // start at the top, go round clockwise
  return Point(120 + cosf(a) * 76.0f, 120 + sinf(a) * 76.0f);
}
constexpr float MENU_R = 26.0f;

inline int menuHit(Point design) {
  for (int i = 0; i < MI_COUNT; ++i) {
    Point d = design - menuSpot(i);
    if (d.x * d.x + d.y * d.y <= (MENU_R + 4) * (MENU_R + 4)) return i;
  }
  return MI_NONE;
}

// alarmLine: the next alarm's time for the Alarm button ("7:00a"), or "OFF"
inline void drawMenu(Canvas& cv, bool noiseOn, bool timerRunning, const char* alarmLine) {
  cv.darken(80);
  static const char* kTop[MI_COUNT] = {"1", "2", "5", "10", "Noise", "Alarm", "Calm", "Setup", ""};
  for (int i = 0; i < MI_COUNT; ++i) {
    Point c = menuSpot(i);
    bool lit = (i == MI_NOISE && noiseOn) || (i == MI_ALARM && strcmp(alarmLine, "OFF") != 0);
    Color fill = i == MI_CLOSE ? rgb(70, 40, 40) : (lit ? rgb(120, 200, 120) : rgb(217, 154, 38));
    cv.fillCircle(c.x, c.y, MENU_R + 1.2f, rgb(30, 18, 18));
    cv.fillCircle(c.x, c.y, MENU_R, fill);
    Color ink = i == MI_CLOSE ? rgb(240, 225, 215) : rgb(40, 20, 15);
    if (i <= MI_T10) {
      drawCentered(cv, BF_BIG, c.x, c.y + 6.0f, kTop[i], ink);
      drawCentered(cv, BF_MSG, c.x, c.y + 20.0f, "min", ink);
    } else if (i == MI_NOISE) {
      drawCentered(cv, BF_MSG, c.x, c.y + 0.5f, "Noise", ink);
      drawCentered(cv, BF_MSG, c.x, c.y + 16.0f, noiseOn ? "ON" : "OFF", ink);
    } else if (i == MI_ALARM) {
      drawCentered(cv, BF_MSG, c.x, c.y + 0.5f, "Alarm", ink);
      drawCentered(cv, BF_MSG, c.x, c.y + 16.0f, alarmLine, ink);
    } else if (i == MI_CALM) {
      drawCentered(cv, BF_MSG, c.x, c.y + 7.0f, "Calm", ink);
    } else if (i == MI_SETUP) {
      drawCentered(cv, BF_MSG, c.x, c.y + 7.0f, "Setup", ink);
    } else {
      drawCentered(cv, BF_MSG, c.x, c.y + 7.0f, timerRunning ? "Stop" : "Close", ink);
    }
  }
}

}  // namespace buddyui
