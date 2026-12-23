#pragma once

// Renderer for the 466x466 Waveshare ESP32-S3-Touch-AMOLED-1.75 clock-face
// buddy. All face geometry is authored in a 240x240 design space; Canvas
// scales it to the panel's native 466x466 as it rasterizes, so edges stay
// sharp instead of being an upscaled 240x240 image.

#include <initializer_list>
#include <math.h>
#include <stdint.h>
#include <string.h>

namespace clockface {

constexpr int WIDTH = 466;
constexpr int HEIGHT = 466;
constexpr float DESIGN_SIZE = 240.0f;
constexpr float SCALE = (float)WIDTH / DESIGN_SIZE;
constexpr float PI_F = 3.14159265358979323846f;

struct Color {
  uint8_t r, g, b;
};

constexpr Color rgb(uint8_t r, uint8_t g, uint8_t b) { return Color{r, g, b}; }

inline uint16_t to565(Color c) {
  return (uint16_t)(((uint16_t)(c.r & 0xF8) << 8) |
                    ((uint16_t)(c.g & 0xFC) << 3) |
                    ((uint16_t)c.b >> 3));
}

inline float clampf(float v, float lo, float hi) {
  return v < lo ? lo : (v > hi ? hi : v);
}
inline float lerpf(float a, float b, float t) { return a + (b - a) * t; }
inline float deg2rad(float d) { return d * PI_F / 180.0f; }

struct Point {
  float x, y;
  Point() : x(0), y(0) {}
  Point(float x_, float y_) : x(x_), y(y_) {}
  Point operator+(const Point& o) const { return Point(x + o.x, y + o.y); }
  Point operator-(const Point& o) const { return Point(x - o.x, y - o.y); }
  Point operator*(float s) const { return Point(x * s, y * s); }
};

inline float length(Point p) { return sqrtf(p.x * p.x + p.y * p.y); }
inline Point normalize(Point p) {
  float l = length(p);
  return l > 0.0001f ? Point(p.x / l, p.y / l) : Point(1, 0);
}
inline Point quadratic(Point a, Point b, Point c, float t) {
  float u = 1.0f - t;
  return a * (u * u) + b * (2.0f * u * t) + c * (t * t);
}
inline Point cubic(Point a, Point b, Point c, Point d, float t) {
  float u = 1.0f - t;
  return a * (u * u * u) + b * (3.0f * u * u * t) +
         c * (3.0f * u * t * t) + d * (t * t * t);
}

// Where the design lands on the panel: a turn (for how the board sits in the head)
// and a small drift (moved every few minutes so no pixel stays lit in one place).
struct Placement {
  float rotationDeg = 0.0f;   // any angle; the round face turns about its centre
  float offsetX = 0.0f;       // panel pixels
  float offsetY = 0.0f;
};

class Canvas {
 public:
  explicit Canvas(uint16_t* framebuffer, const Placement& pl = Placement())
      : fb_(framebuffer) {
    rotated_ = pl.rotationDeg != 0.0f;
    float r = deg2rad(pl.rotationDeg);
    cos_ = cosf(r);
    sin_ = sinf(r);
    offX_ = pl.offsetX;
    offY_ = pl.offsetY;
  }

  // Design space (240) -> panel pixels (466), turned and drifted.
  Point toPanel(Point p) const {
    float x = p.x * SCALE, y = p.y * SCALE;
    if (rotated_) {
      const float c = WIDTH * 0.5f, dx = x - c, dy = y - c;
      x = c + dx * cos_ - dy * sin_;
      y = c + dx * sin_ + dy * cos_;
    }
    return Point(x + offX_, y + offY_);
  }
  // Panel pixels -> design space (for touches).
  Point toDesign(Point p) const {
    float x = p.x - offX_, y = p.y - offY_;
    if (rotated_) {
      const float c = WIDTH * 0.5f, dx = x - c, dy = y - c;
      x = c + dx * cos_ + dy * sin_;
      y = c - dx * sin_ + dy * cos_;
    }
    return Point(x / SCALE, y / SCALE);
  }

  // Turn a panel-pixel vector the way the face is turned (text is drawn this way).
  Point turnVec(Point v) const {
    if (!rotated_) return v;
    return Point(v.x * cos_ - v.y * sin_, v.x * sin_ + v.y * cos_);
  }

  // Blend one panel pixel (used by the text renderer).
  void blendPanel(int x, int y, Color c, uint8_t alpha) { blendPixel(x, y, c, alpha); }

  // Darken the whole frame (behind the menu). keep256: 256 = unchanged.
  void darken(uint16_t keep256) {
    for (int i = 0; i < WIDTH * HEIGHT; ++i) {
      uint16_t v = fb_[i];
      uint16_t r = (uint16_t)((((v >> 11) & 0x1F) * keep256) >> 8);
      uint16_t g = (uint16_t)((((v >> 5) & 0x3F) * keep256) >> 8);
      uint16_t b = (uint16_t)(((v & 0x1F) * keep256) >> 8);
      fb_[i] = (uint16_t)((r << 11) | (g << 5) | b);
    }
  }

  void clear(Color c) {
    uint16_t v = to565(c);
    for (int i = 0; i < WIDTH * HEIGHT; ++i) fb_[i] = v;
  }

  // Filled polygon with 4x vertical supersampling and fractional horizontal
  // coverage. This is what gives the face its smooth, non-jaggy edges.
  void fillPolygon(const Point* pts, int count, Color color, uint8_t alpha = 255,
                   const Point* clip = nullptr, int clipCount = 0) {
    if (!pts || count < 3 || alpha == 0) return;
    // Design space (240) -> panel pixels (466).
    Point scaledPts[160];
    Point scaledClip[160];
    int scaledCount = count > 160 ? 160 : count;
    for (int i = 0; i < scaledCount; ++i) scaledPts[i] = toPanel(pts[i]);
    pts = scaledPts;
    count = scaledCount;
    if (clip && clipCount >= 3) {
      int cn = clipCount > 160 ? 160 : clipCount;
      for (int i = 0; i < cn; ++i) scaledClip[i] = toPanel(clip[i]);
      clip = scaledClip;
      clipCount = cn;
    }
    float minY = pts[0].y, maxY = pts[0].y;
    float minX = pts[0].x, maxX = pts[0].x;
    for (int i = 1; i < count; ++i) {
      if (pts[i].y < minY) minY = pts[i].y;
      if (pts[i].y > maxY) maxY = pts[i].y;
      if (pts[i].x < minX) minX = pts[i].x;
      if (pts[i].x > maxX) maxX = pts[i].x;
    }
    int boundX0 = (int)floorf(minX);
    int boundX1 = (int)ceilf(maxX) - 1;
    if (boundX0 < 0) boundX0 = 0;
    if (boundX1 >= WIDTH) boundX1 = WIDTH - 1;
    int y0 = (int)floorf(minY);
    int y1 = (int)ceilf(maxY) - 1;
    if (y0 < 0) y0 = 0;
    if (y1 >= HEIGHT) y1 = HEIGHT - 1;
    // Entirely off the panel (confetti leaving the edge, the drift): nothing to draw.
    // Without this the row clear below is given a negative length.
    if (boundX0 > boundX1 || y0 > y1) return;

    // Fixed point throughout the rasterizer: coordinates in 1/64 pixel,
    // coverage 256 = fully covered. Float
    // math per pixel or per edge would be software-emulated and slow;
    // here float is used only once per polygon point, up front.
    if (count > 160) count = 160;
    int16_t xs[160];
    int16_t ys[160];
    for (int i = 0; i < count; ++i) {
      xs[i] = toFixed64(pts[i].x);
      ys[i] = toFixed64(pts[i].y);
    }
    int16_t clipXs[160];
    int16_t clipYs[160];
    int clipN = 0;
    if (clip && clipCount >= 3) {
      clipN = clipCount > 160 ? 160 : clipCount;
      for (int i = 0; i < clipN; ++i) {
        clipXs[i] = toFixed64(clip[i].x);
        clipYs[i] = toFixed64(clip[i].y);
      }
    }

    uint16_t coverage[WIDTH];
    int16_t spans[64];
    int16_t clipSpans[64];

    for (int y = y0; y <= y1; ++y) {
      memset(coverage + boundX0, 0,
             sizeof(uint16_t) * (size_t)(boundX1 - boundX0 + 1));
      for (int sub = 0; sub < 4; ++sub) {
        int sy = y * 64 + sub * 16 + 8;  // sub-row center, 1/64 pixel
        int spanCount = polygonSpansFixed(xs, ys, count, sy, spans, 64);
        if (clipN >= 3) {
          int clipSpanCount =
              polygonSpansFixed(clipXs, clipYs, clipN, sy, clipSpans, 64);
          // Intersect subject spans with clip spans in place.
          int16_t merged[64];
          int mergedCount = 0;
          for (int i = 0; i + 1 < spanCount; i += 2) {
            for (int j = 0; j + 1 < clipSpanCount; j += 2) {
              int a = spans[i] > clipSpans[j] ? spans[i] : clipSpans[j];
              int b = spans[i + 1] < clipSpans[j + 1] ? spans[i + 1]
                                                        : clipSpans[j + 1];
              if (b > a && mergedCount + 1 < 64) {
                merged[mergedCount++] = (int16_t)a;
                merged[mergedCount++] = (int16_t)b;
              }
            }
          }
          memcpy(spans, merged, sizeof(int16_t) * (size_t)mergedCount);
          spanCount = mergedCount;
        }
        for (int i = 0; i + 1 < spanCount; i += 2) {
          // One sub-row contributes at most 64 of the 256 coverage
          // units, so a pixel's overlap in 1/64-pixel units is exactly
          // its coverage increment.
          int aFixed = spans[i];
          int bFixed = spans[i + 1];
          if (aFixed < 0) aFixed = 0;
          if (bFixed > WIDTH * 64) bFixed = WIDTH * 64;
          if (bFixed <= aFixed) continue;
          int xa = aFixed >> 6;
          int xb = (bFixed - 1) >> 6;
          if (xa == xb) {
            coverage[xa] = (uint16_t)(coverage[xa] + (bFixed - aFixed));
            continue;
          }
          coverage[xa] =
              (uint16_t)(coverage[xa] + (((xa + 1) << 6) - aFixed));
          for (int x = xa + 1; x < xb; ++x) {
            coverage[x] = (uint16_t)(coverage[x] + 64);
          }
          coverage[xb] = (uint16_t)(coverage[xb] + (bFixed - (xb << 6)));
        }
      }
      for (int x = boundX0; x <= boundX1; ++x) {
        uint16_t cov = coverage[x];
        if (cov == 0) continue;
        if (cov > 256) cov = 256;
        uint32_t a = ((uint32_t)cov * alpha + 128) >> 8;
        if (a > 255) a = 255;
        if (a) blendPixel(x, y, color, (uint8_t)a);
      }
    }
  }

  void fillEllipse(float cx, float cy, float rx, float ry, Color color,
                   uint8_t alpha = 255, float rotationDeg = 0.0f,
                   const Point* clip = nullptr, int clipCount = 0,
                   int segments = 56) {
    if (segments > 72) segments = 72;
    Point pts[72];
    float rot = deg2rad(rotationDeg);
    float cr = cosf(rot), sr = sinf(rot);
    // Walk the unit circle by rotation recurrence instead of calling
    // cosf/sinf per segment: on the FPU-less ESP32-C3 those are
    // software routines, and there are many ellipses per frame.
    float step = 2.0f * PI_F / (float)segments;
    float cosStep = cosf(step), sinStep = sinf(step);
    float ux = 1.0f, uy = 0.0f;
    for (int i = 0; i < segments; ++i) {
      float ex = ux * rx;
      float ey = uy * ry;
      pts[i] = Point(cx + ex * cr - ey * sr, cy + ex * sr + ey * cr);
      float nextX = ux * cosStep - uy * sinStep;
      uy = ux * sinStep + uy * cosStep;
      ux = nextX;
    }
    fillPolygon(pts, segments, color, alpha, clip, clipCount);
  }

  void fillCircle(float cx, float cy, float r, Color color, uint8_t alpha = 255) {
    fillEllipse(cx, cy, r, r, color, alpha, 0.0f, nullptr, 0,
                r > 9.0f ? 56 : 24);
  }

  void strokeLine(Point a, Point b, float width, Color color, uint8_t alpha = 255) {
    Point d = normalize(b - a);
    Point n(-d.y, d.x);
    float h = width * 0.5f;
    Point quad[4] = {a + n * h, b + n * h, b - n * h, a - n * h};
    fillPolygon(quad, 4, color, alpha);
    fillCircle(a.x, a.y, h, color, alpha);
    fillCircle(b.x, b.y, h, color, alpha);
  }

  void strokePolyline(const Point* pts, int count, float width, Color color,
                      uint8_t alpha = 255) {
    if (count < 2) return;
    for (int i = 0; i + 1 < count; ++i) {
      Point a = pts[i], b = pts[i + 1];
      Point d = normalize(b - a);
      Point n(-d.y, d.x);
      float h = width * 0.5f;
      Point quad[4] = {a + n * h, b + n * h, b - n * h, a - n * h};
      fillPolygon(quad, 4, color, alpha);
      fillCircle(b.x, b.y, h, color, alpha);
    }
    fillCircle(pts[0].x, pts[0].y, width * 0.5f, color, alpha);
  }

  void strokeQuadratic(Point a, Point b, Point c, float width, Color color,
                       uint8_t alpha = 255, int segments = 22) {
    Point pts[49];
    if (segments > 48) segments = 48;
    for (int i = 0; i <= segments; ++i) {
      pts[i] = quadratic(a, b, c, (float)i / (float)segments);
    }
    strokePolyline(pts, segments + 1, width, color, alpha);
  }

  void strokeCubic(Point a, Point b, Point c, Point d, float width, Color color,
                   uint8_t alpha = 255, int segments = 26) {
    Point pts[49];
    if (segments > 48) segments = 48;
    for (int i = 0; i <= segments; ++i) {
      pts[i] = cubic(a, b, c, d, (float)i / (float)segments);
    }
    strokePolyline(pts, segments + 1, width, color, alpha);
  }

 private:
  uint16_t* fb_;
  bool rotated_ = false;
  float cos_ = 1.0f, sin_ = 0.0f, offX_ = 0.0f, offY_ = 0.0f;

  void blendPixel(int x, int y, Color c, uint8_t alpha) {
    if (x < 0 || x >= WIDTH || y < 0 || y >= HEIGHT || alpha == 0) return;
    uint16_t& dst = fb_[y * WIDTH + x];
    if (alpha == 255) {
      dst = to565(c);
      return;
    }
    uint8_t dr = (uint8_t)(((dst >> 11) & 0x1F) << 3);
    uint8_t dg = (uint8_t)(((dst >> 5) & 0x3F) << 2);
    uint8_t db = (uint8_t)((dst & 0x1F) << 3);
    // Expand the low bits a little so repeated blends do not darken.
    dr |= dr >> 5;
    dg |= dg >> 6;
    db |= db >> 5;
    uint16_t ia = (uint16_t)(255 - alpha);
    Color out;
    out.r = (uint8_t)(((uint16_t)c.r * alpha + (uint16_t)dr * ia) / 255);
    out.g = (uint8_t)(((uint16_t)c.g * alpha + (uint16_t)dg * ia) / 255);
    out.b = (uint8_t)(((uint16_t)c.b * alpha + (uint16_t)db * ia) / 255);
    dst = to565(out);
  }

  static int16_t toFixed64(float v) {
    return (int16_t)(v * 64.0f + (v >= 0.0f ? 0.5f : -0.5f));
  }

  // Scanline intersections in 1/64-pixel units, integer-only.
  static int polygonSpansFixed(const int16_t* xs, const int16_t* ys,
                               int count, int y, int16_t* spans,
                               int maxSpans) {
    int n = 0;
    for (int i = 0, j = count - 1; i < count; j = i++) {
      int yi = ys[i];
      int yj = ys[j];
      if ((yi <= y && yj > y) || (yj <= y && yi > y)) {
        int x = xs[i] + (y - yi) * (xs[j] - xs[i]) / (yj - yi);
        if (n < maxSpans) spans[n++] = (int16_t)x;
      }
    }
    // Insertion sort: span counts are small.
    for (int i = 1; i < n; ++i) {
      int16_t v = spans[i];
      int k = i - 1;
      while (k >= 0 && spans[k] > v) {
        spans[k + 1] = spans[k];
        --k;
      }
      spans[k + 1] = v;
    }
    if (n & 1) --n;  // ignore a dangling intersection from numeric noise
    return n;
  }
};

struct Expression {
  float eyeOpenL = 1.0f;
  float eyeOpenR = 1.0f;
  float gazeX = 0.0f;       // -1..1
  float gazeY = 0.0f;       // -1..1
  float browLift = 0.0f;    // pixels, positive raises brows
  float browTilt = 0.0f;    // positive = inner ends down (stern), negative = sad
  float mouthOpen = 0.82f;  // 0..1
  float mouthSmile = 1.0f;  // -1..1
  float mouthWidth = 1.0f;  // multiplier
  float cheek = 0.35f;      // blush strength 0..1
  uint8_t eyeStyle = 0;     // EYES_NORMAL, EYES_HAPPY (^ ^), EYES_SPIRAL (dizzy), EYES_SQUEEZE (> <)
  float browAsym = 0.0f;    // raises the left brow and lowers the right (thinking)
  float mouthShift = 0.0f;  // moves the mouth sideways (design pixels)
  float sparkle = 0.0f;     // 0..1: stars twinkling round his head (celebrating)
  float bob = 1.0f;         // how much he bobs (laughing bounces)
  float spin = 0.0f;        // seconds, drives the spirals and the twinkle
  float candleReach = 0.0f; // 0..1: the candelabra arm reaching in from the right
  float noseBurn = 0.0f;    // 0..1: his nose glowing red and smoking
  float shake = 0.0f;       // 0..1: whole-face trembling (screaming)
  float breath = 0.0f;      // 0..1: Calm, how full of air he is (he rises a little)
  float hearts = 0.0f;      // 0..1: pupils become hearts, little hearts float up
  float tears = 0.0f;       // 0..1: crying, tears running down his cheeks
  float fogSpread = 0.0f;   // 0..1: how far his breath has fogged the glass
  float fogAlpha = 0.0f;    // 0..1: how thick the fog is (fades at the end)
  float fogWrite = 0.0f;    // 0..1: how much of "HELLO!" his finger has written
};

enum : uint8_t { EYES_NORMAL = 0, EYES_HAPPY, EYES_SPIRAL, EYES_SQUEEZE };

enum class Mood : uint8_t {
  Happy,
  Idle,
  Talk,
  Wink,
  Surprised,
  Sleepy,
  Sad,
  Laugh,      // tapped: eyes squeezed into happy arcs, big open laugh
  Celebrate,  // timer done / quiet room: happy arcs and sparkles
  Thinking,   // one brow up, looking up and aside, mouth pushed to one side
  Dizzy,      // shaken: spiral eyes
  Shh,        // the room is loud: eyes squeezed shut, small "o"
  Worried,    // the room is getting loud
  Scream,     // the candle got his nose
  Love,       // heart eyes
  Unamused,   // flat, unimpressed side-eye
  Cry,        // sad, tears running down
};

inline Expression preset(Mood mood) {
  Expression e;
  switch (mood) {
    case Mood::Happy:
      e.eyeOpenL = e.eyeOpenR = 1.0f;
      e.browLift = 1.0f;
      e.mouthOpen = 0.86f;
      e.mouthSmile = 1.0f;
      e.mouthWidth = 1.0f;
      e.cheek = 0.45f;
      break;
    case Mood::Idle:
      e.eyeOpenL = e.eyeOpenR = 0.96f;
      e.browLift = 0.0f;
      e.mouthOpen = 0.28f;
      e.mouthSmile = 0.72f;
      e.mouthWidth = 0.92f;
      e.cheek = 0.25f;
      break;
    case Mood::Talk:
      e.eyeOpenL = e.eyeOpenR = 1.0f;
      e.browLift = 1.5f;
      e.mouthOpen = 0.45f;
      e.mouthSmile = 0.78f;
      e.mouthWidth = 0.94f;
      e.cheek = 0.35f;
      break;
    case Mood::Wink:
      e.eyeOpenL = 0.04f;
      e.eyeOpenR = 1.0f;
      e.browLift = 2.0f;
      e.mouthOpen = 0.62f;
      e.mouthSmile = 1.0f;
      e.mouthWidth = 1.02f;
      e.cheek = 0.55f;
      break;
    case Mood::Surprised:
      e.eyeOpenL = e.eyeOpenR = 1.14f;
      e.browLift = 6.0f;
      e.mouthOpen = 0.62f;
      e.mouthSmile = 0.05f;
      e.mouthWidth = 0.46f;
      e.cheek = 0.15f;
      break;
    case Mood::Sleepy:
      e.eyeOpenL = e.eyeOpenR = 0.20f;
      e.browLift = -2.0f;
      e.mouthOpen = 0.10f;
      e.mouthSmile = 0.42f;
      e.mouthWidth = 0.78f;
      e.cheek = 0.18f;
      break;
    case Mood::Love:
      e.eyeOpenL = e.eyeOpenR = 1.08f;
      e.browLift = 3.5f;
      e.mouthOpen = 0.7f;
      e.mouthSmile = 1.0f;
      e.mouthWidth = 1.0f;
      e.cheek = 0.95f;
      e.hearts = 1.0f;
      break;
    case Mood::Unamused:
      e.eyeOpenL = e.eyeOpenR = 0.46f;
      e.browLift = -2.5f;
      e.browTilt = 1.0f;
      e.mouthOpen = 0.0f;
      e.mouthSmile = -0.08f;
      e.mouthWidth = 0.58f;
      e.mouthShift = 6.0f;
      e.cheek = 0.0f;
      e.bob = 0.0f;
      break;
    case Mood::Cry:
      e.eyeOpenL = e.eyeOpenR = 0.72f;
      e.browLift = 2.0f;
      e.browTilt = -6.0f;
      e.mouthOpen = 0.22f;
      e.mouthSmile = -0.85f;
      e.mouthWidth = 0.78f;
      e.cheek = 0.6f;
      e.tears = 1.0f;
      e.bob = 0.4f;
      break;
    case Mood::Sad:
      e.eyeOpenL = e.eyeOpenR = 0.82f;
      e.browLift = 1.0f;
      e.browTilt = -5.0f;
      e.mouthOpen = 0.08f;
      e.mouthSmile = -0.72f;
      e.mouthWidth = 0.82f;
      e.cheek = 0.05f;
      break;
    case Mood::Laugh:
      e.eyeStyle = EYES_HAPPY;
      e.browLift = 3.0f;
      e.mouthOpen = 0.95f;
      e.mouthSmile = 1.0f;
      e.mouthWidth = 1.06f;
      e.cheek = 0.7f;
      e.bob = 3.0f;
      break;
    case Mood::Celebrate:
      e.eyeStyle = EYES_HAPPY;
      e.browLift = 4.0f;
      e.mouthOpen = 0.9f;
      e.mouthSmile = 1.0f;
      e.mouthWidth = 1.04f;
      e.cheek = 0.65f;
      e.sparkle = 1.0f;
      e.bob = 2.0f;
      break;
    case Mood::Thinking:
      e.eyeOpenL = e.eyeOpenR = 0.92f;
      e.browAsym = 5.0f;
      e.mouthOpen = 0.0f;
      e.mouthSmile = 0.15f;
      e.mouthWidth = 0.6f;
      e.mouthShift = 14.0f;
      e.cheek = 0.2f;
      break;
    case Mood::Dizzy:
      e.eyeStyle = EYES_SPIRAL;
      e.browLift = 3.0f;
      e.browTilt = -3.0f;
      e.mouthOpen = 0.3f;
      e.mouthSmile = -0.1f;
      e.mouthWidth = 0.7f;
      e.cheek = 0.3f;
      break;
    case Mood::Shh:
      e.eyeStyle = EYES_SQUEEZE;
      e.browLift = -1.0f;
      e.browTilt = 4.0f;
      e.mouthOpen = 0.35f;
      e.mouthSmile = 0.0f;
      e.mouthWidth = 0.42f;
      e.cheek = 0.1f;
      break;
    case Mood::Worried:
      e.eyeOpenL = e.eyeOpenR = 1.05f;
      e.browLift = 3.0f;
      e.browTilt = -5.0f;
      e.mouthOpen = 0.0f;
      e.mouthSmile = -0.45f;
      e.mouthWidth = 0.7f;
      e.cheek = 0.1f;
      break;
    case Mood::Scream:
      e.eyeStyle = EYES_SQUEEZE;
      e.browLift = 7.0f;
      e.browTilt = -4.0f;
      e.mouthOpen = 1.0f;
      e.mouthSmile = -0.15f;
      e.mouthWidth = 0.78f;
      e.cheek = 1.0f;
      e.shake = 1.0f;
      break;
  }
  return e;
}

class Animator {
 public:
  Animator() { reset(0); }

  void reset(uint32_t nowMs) {
    rng_ = 0x9E3779B9u ^ (nowMs * 2654435761u);
    mood_ = Mood::Happy;
    moodUntil_ = nowMs + 6500;
    sequenceIndex_ = 0;
    current_ = preset(mood_);
    target_ = current_;
    gazeTargetX_ = 0.0f;
    gazeTargetY_ = 0.0f;
    nextGaze_ = nowMs + 1800;
    nextBlink_ = nowMs + 2600;
    blinkStart_ = 0;
    blinking_ = false;
    talkUntil_ = 0;
    gagStart_ = 0;
    lastMs_ = nowMs;
    started_ = true;
  }

  // A button press (or any poke) makes him perk up and "talk" for a bit.
  void poke(uint32_t nowMs) {
    mood_ = Mood::Talk;
    moodUntil_ = nowMs + 3600;
    talkUntil_ = moodUntil_;
    nextBlink_ = nowMs + 500;
  }

  // A reaction for a while (a tap, a shake, the timer ending); then back to normal.
  void react(Mood m, uint32_t nowMs, uint32_t forMs) {
    reaction_ = m;
    reactionUntil_ = nowMs + forMs;
    reacting_ = true;
    if (m == Mood::Talk) talkUntil_ = reactionUntil_;
  }
  bool reacting(uint32_t nowMs) const { return reacting_ && (int32_t)(nowMs - reactionUntil_) < 0; }

  // The candle gag: a candelabra arm reaches in from the right, the flame
  // touches his nose, and he screams. About five seconds, start to finish.
  // Triggered on demand only (the sketch calls this on a triple tap).
  void startCandleGag(uint32_t nowMs) {
    if (gagStart_ == 0) gagStart_ = nowMs ? nowMs : 1;
  }
  bool candleGagging() const { return gagStart_ != 0; }

  // The surprise moments he does on his own (fog "HELLO!", heart eyes, the candle,
  // unamused, crying). The sketch turns them off when they'd get in the way.
  void allowSpecials(bool ok) { specialsOk_ = ok; }
  bool takeRandomGag() { bool r = randomGag_; randomGag_ = false; return r; }   // play the scream
  void startFog(uint32_t nowMs) { if (fogStart_ == 0) fogStart_ = nowMs ? nowMs : 1; }
  bool fogging() const { return fogStart_ != 0; }

  // Calm: slow breathing for the class, in 4 s, out 6 s, for `seconds`.
  void startCalm(uint32_t nowMs, float seconds) { calmStart_ = nowMs ? nowMs : 1; calmSecs_ = seconds; }
  void stopCalm() { calmStart_ = 0; }
  bool calming() const { return calmStart_ != 0; }
  // where he is in the current breath: true while breathing in; secondsLeft = of this half
  bool calmPhase(uint32_t nowMs, int& secondsLeft) const {
    const float p = fmodf((float)(nowMs - calmStart_) / 1000.0f, 10.0f);
    secondsLeft = (int)ceilf(p < 4.0f ? 4.0f - p : 10.0f - p);
    return p < 4.0f;
  }
  float calmTime(uint32_t nowMs) const { return fmodf((float)(nowMs - calmStart_) / 1000.0f, 10.0f); }

  // A mood held until released (the noise meter, the timer, bedtime), instead of
  // his usual rotation. Reactions still play over it.
  void hold(Mood m) { held_ = m; holding_ = true; }
  void release() { holding_ = false; }

  Expression update(uint32_t nowMs) {
    if (!started_) reset(nowMs);
    float dt = (float)(nowMs - lastMs_) / 1000.0f;
    if (dt < 0.0f) dt = 0.0f;
    if (dt > 0.25f) dt = 0.25f;   // keeps real-time speed down to ~4 fps; only longer stalls are capped
    lastMs_ = nowMs;

    if ((int32_t)(nowMs - moodUntil_) >= 0) advanceMood(nowMs);
    if (reacting_ && (int32_t)(nowMs - reactionUntil_) >= 0) reacting_ = false;
    const Mood shown = reacting_ ? reaction_ : (holding_ ? held_ : mood_);

    if ((int32_t)(nowMs - nextGaze_) >= 0) {
      // Mostly look around the room; sometimes glance down at the time.
      if (rand01() < 0.22f) {
        gazeTargetX_ = randRange(-0.25f, 0.25f);
        gazeTargetY_ = randRange(0.45f, 0.85f);
      } else {
        gazeTargetX_ = randRange(-0.85f, 0.85f);
        gazeTargetY_ = randRange(-0.55f, 0.55f);
      }
      nextGaze_ = nowMs + (uint32_t)randRange(1100.0f, 3400.0f);
    }

    target_ = preset(shown);
    target_.gazeX = gazeTargetX_;
    target_.gazeY = gazeTargetY_;
    if (shown == Mood::Thinking) { target_.gazeX = -0.75f; target_.gazeY = -0.8f; }   // up and aside
    if (shown == Mood::Shh || shown == Mood::Worried) target_.gazeY = 0.0f;
    if (shown == Mood::Unamused) { target_.gazeX = 0.85f; target_.gazeY = 0.05f; }   // side-eye
    if (shown == Mood::Cry) { target_.gazeX *= 0.3f; target_.gazeY = 0.6f; }

    // Smoothly ease every parameter toward the target expression.
    float k = 1.0f - expf(-dt * 7.5f);
    current_.eyeOpenL = lerpf(current_.eyeOpenL, target_.eyeOpenL, k);
    current_.eyeOpenR = lerpf(current_.eyeOpenR, target_.eyeOpenR, k);
    current_.gazeX = lerpf(current_.gazeX, target_.gazeX, 1.0f - expf(-dt * 10.0f));
    current_.gazeY = lerpf(current_.gazeY, target_.gazeY, 1.0f - expf(-dt * 10.0f));
    current_.browLift = lerpf(current_.browLift, target_.browLift, k);
    current_.browTilt = lerpf(current_.browTilt, target_.browTilt, k);
    current_.mouthOpen = lerpf(current_.mouthOpen, target_.mouthOpen, k);
    current_.mouthSmile = lerpf(current_.mouthSmile, target_.mouthSmile, k);
    current_.mouthWidth = lerpf(current_.mouthWidth, target_.mouthWidth, k);
    current_.cheek = lerpf(current_.cheek, target_.cheek, k);
    current_.browAsym = lerpf(current_.browAsym, target_.browAsym, k);
    current_.mouthShift = lerpf(current_.mouthShift, target_.mouthShift, k);
    current_.sparkle = lerpf(current_.sparkle, target_.sparkle, k);
    current_.bob = lerpf(current_.bob, target_.bob, k);
    current_.hearts = lerpf(current_.hearts, target_.hearts, k);
    current_.tears = lerpf(current_.tears, target_.tears, 1.0f - expf(-dt * 3.0f));
    current_.eyeStyle = target_.eyeStyle;   // a different eye shape switches at once
    current_.spin = (float)nowMs / 1000.0f;

    Expression out = current_;

    // Talking: syllable-like mouth movement from layered sines + pauses.
    // (a leftover talking spell from his rotation does not move the mouth of a reaction or a held mood)
    const bool ownMood = !reacting_ && !holding_;
    (void)ownMood;   // (no more chatty mouth-flapping: "Talk" is just a bright smile now)
    if (shown == Mood::Cry) {   // little sobs
      float t = (float)nowMs / 1000.0f;
      out.mouthOpen += 0.12f * fabsf(sinf(t * 5.5f));
      out.shake = 0.12f;
    }

    // Laughing: "ha-ha-ha", the mouth pumping wide open.
    if (shown == Mood::Laugh) {
      float t = (float)nowMs / 1000.0f;
      out.mouthOpen = 0.72f + 0.26f * fabsf(sinf(t * 9.0f));
    }

    // The candle gag takes over the whole face while it runs.
    if (gagStart_ != 0) {
      float gt = (float)(nowMs - gagStart_) / 1000.0f;
      if (gt >= 5.2f) {
        gagStart_ = 0;
      } else if (gt < 1.4f) {
        // The arm creeps in; he watches the flame come, cross-eyed by the end.
        float u = gt / 1.4f;
        out.candleReach = u * u * (3.0f - 2.0f * u);          // smoothstep
        out.eyeStyle = EYES_NORMAL;
        out.eyeOpenL = out.eyeOpenR = 1.12f;
        out.gazeX = 0.9f * (1.0f - out.candleReach);
        out.gazeY = 0.25f + 0.45f * out.candleReach;
        out.browLift = 2.0f + 4.0f * out.candleReach;
        out.browTilt = -3.0f * out.candleReach;
        out.mouthOpen = 0.25f + 0.3f * out.candleReach;
        out.mouthSmile = 0.1f - 0.3f * out.candleReach;
        out.mouthWidth = 0.55f;
        out.cheek = 0.3f;
      } else if (gt < 1.9f) {
        // Contact. The nose starts to glow.
        float u = (gt - 1.4f) / 0.5f;
        out.candleReach = 1.0f;
        out.noseBurn = u;
        out.eyeStyle = EYES_SQUEEZE;
        out.browLift = 7.0f;
        out.browTilt = -4.0f;
        out.mouthOpen = 0.55f + 0.45f * u;
        out.mouthSmile = -0.32f;
        out.mouthWidth = 0.52f;
        out.cheek = 0.8f;
        out.shake = u * 0.6f;
      } else if (gt < 3.9f) {
        // SCREAM. The arm recoils a little and hovers; he shakes, nose smoking.
        float u = (gt - 1.9f) / 2.0f;
        float recoil = u < 0.18f ? u / 0.18f : 1.0f;
        out.candleReach = 1.0f - 0.42f * recoil;
        out.noseBurn = 1.0f;
        out.eyeStyle = EYES_SQUEEZE;
        out.browLift = 7.0f;
        out.browTilt = -4.0f;
        float t = (float)nowMs / 1000.0f;
        out.mouthOpen = 0.92f + 0.08f * sinf(t * 22.0f);
        out.mouthSmile = -0.32f;
        out.mouthWidth = 0.52f;
        out.cheek = 1.0f;
        out.shake = 1.0f;
      } else {
        // The arm withdraws; he whimpers, nose still red and smoking.
        float u = (gt - 3.9f) / 1.3f;
        out.candleReach = 0.58f * (1.0f - u * u * (3.0f - 2.0f * u));
        out.noseBurn = 1.0f - 0.75f * u;
        out.eyeStyle = EYES_NORMAL;
        out.eyeOpenL = out.eyeOpenR = 0.55f + 0.3f * u;
        out.gazeX = 0.5f * (1.0f - u);
        out.gazeY = 0.5f;
        out.browLift = 4.0f;
        out.browTilt = -5.0f;
        float t = (float)nowMs / 1000.0f;
        out.mouthOpen = 0.18f + 0.1f * fabsf(sinf(t * 7.0f));
        out.mouthSmile = -0.55f;
        out.mouthWidth = 0.66f;
        out.cheek = 0.6f;
        out.shake = 0.35f * (1.0f - u);
      }
      if (gagStart_ != 0) return out;   // no blinking through a scream
    }

    // Fog: he takes a breath, huffs on the glass, writes "HELLO!" in the fog with a
    // finger, admires it, and the fog fades away.  About 9.5 seconds.
    if (fogStart_ != 0) {
      const float t = (float)(nowMs - fogStart_) / 1000.0f;
      if (t >= 9.5f) {
        fogStart_ = 0;
      } else {
        out.eyeStyle = EYES_NORMAL; out.hearts = 0.0f; out.tears = 0.0f;
        out.mouthShift = 0.0f; out.sparkle = 0.0f;
        if (t < 1.1f) {                       // big breath in, cheeks puffing
          float u = t / 1.1f;
          out.mouthOpen = 0.04f; out.mouthSmile = 0.15f; out.mouthWidth = 0.55f;
          out.cheek = 0.4f + 0.5f * u; out.browLift = 2.0f + 2.0f * u;
          out.gazeX = 0.0f; out.gazeY = 0.2f;
        } else if (t < 2.9f) {                // "haaaa" onto the glass
          float u = (t - 1.1f) / 1.8f;
          out.mouthOpen = 0.55f; out.mouthSmile = 0.0f; out.mouthWidth = 0.42f;
          out.cheek = 0.9f; out.browLift = 3.0f;
          out.gazeX = 0.0f; out.gazeY = 0.1f;
          out.fogSpread = 1.0f - (1.0f - u) * (1.0f - u);
          out.fogAlpha = 1.0f;
        } else {                              // writing, then admiring, then it fades
          out.fogSpread = 1.0f;
          float w = clampf((t - 3.1f) / 3.0f, 0.0f, 1.0f);
          out.fogWrite = w;
          out.fogAlpha = t < 7.6f ? 1.0f : 1.0f - (t - 7.6f) / 1.9f;
          out.mouthOpen = 0.55f; out.mouthSmile = 1.0f; out.mouthWidth = 0.95f;
          out.cheek = 0.55f; out.browLift = 2.0f;
          if (w < 1.0f) { out.gazeX = -0.85f + 1.7f * w; out.gazeY = 0.45f; }
          else { out.gazeX = 0.0f; out.gazeY = 0.3f; }
        }
      }
    }

    // Calm: deep breaths. In through the nose (eyes drifting shut, brows up, cheeks
    // warm), out through a round "ooo", and a small relaxed smile between breaths.
    if (calmStart_ != 0) {
      const float t = (float)(nowMs - calmStart_) / 1000.0f;
      if (t >= calmSecs_) {
        calmStart_ = 0;
      } else {
        const float p = fmodf(t, 10.0f);
        const bool inhale = p < 4.0f;
        float lv = inhale ? p / 4.0f : 1.0f - (p - 4.0f) / 6.0f;
        lv = lv * lv * (3.0f - 2.0f * lv);
        out.eyeStyle = EYES_NORMAL;
        out.eyeOpenL = out.eyeOpenR = 0.7f - 0.6f * lv;
        out.gazeX = 0.0f; out.gazeY = 0.35f;
        out.browLift = 1.0f + 4.0f * lv; out.browTilt = -1.0f; out.browAsym = 0.0f;
        out.cheek = 0.3f + 0.55f * lv;
        out.mouthShift = 0.0f; out.sparkle = 0.0f; out.bob = 0.0f;
        if (inhale) {                                   // lips closed: in through the nose
          out.mouthOpen = 0.04f; out.mouthSmile = 0.2f; out.mouthWidth = 0.5f;
        } else if (p < 9.2f) {                          // a round "ooo"
          const float o = sinf(clampf((p - 4.0f) / 5.2f, 0.0f, 1.0f) * PI_F);
          out.mouthOpen = 0.08f + 0.42f * o; out.mouthSmile = 0.0f; out.mouthWidth = 0.5f - 0.12f * o;
        } else {                                        // a small relaxed smile
          out.mouthOpen = 0.06f; out.mouthSmile = 0.75f; out.mouthWidth = 0.75f;
        }
        out.breath = lv;
        return out;                                     // no blinking while he breathes
      }
    }

    // Blinking overlays whatever the mood is doing (not shapes that are already shut).
    if (out.eyeStyle != EYES_NORMAL) blinking_ = false;
    if (out.eyeStyle == EYES_NORMAL && !blinking_ && (int32_t)(nowMs - nextBlink_) >= 0) {
      blinking_ = true;
      blinkStart_ = nowMs;
    }
    if (blinking_) {
      float phase = (float)(nowMs - blinkStart_) / 210.0f;  // 0..1
      if (phase >= 1.0f) {
        blinking_ = false;
        // Occasional double-blink.
        nextBlink_ = nowMs + (rand01() < 0.16f
                                  ? 240
                                  : (uint32_t)randRange(2300.0f, 5200.0f));
      } else {
        float closed = sinf(phase * PI_F);  // smooth down and up
        float factor = 1.0f - 0.97f * closed;
        out.eyeOpenL *= factor;
        out.eyeOpenR *= factor;
      }
    }

    return out;
  }

  Mood mood() const { return mood_; }

 private:
  bool started_ = false;
  uint32_t rng_ = 1;
  uint32_t lastMs_ = 0;
  Mood mood_ = Mood::Happy;
  uint32_t moodUntil_ = 0;
  uint32_t talkUntil_ = 0;
  int sequenceIndex_ = 0;
  Expression current_{};
  Expression target_{};
  float gazeTargetX_ = 0.0f;
  float gazeTargetY_ = 0.0f;
  uint32_t nextGaze_ = 0;
  uint32_t nextBlink_ = 0;
  uint32_t blinkStart_ = 0;
  bool blinking_ = false;
  Mood reaction_ = Mood::Happy;
  uint32_t reactionUntil_ = 0;
  bool reacting_ = false;
  Mood held_ = Mood::Idle;
  bool holding_ = false;
  uint32_t gagStart_ = 0;
  uint32_t calmStart_ = 0;
  float calmSecs_ = 60.0f;
  uint32_t fogStart_ = 0;
  bool specialsOk_ = false;
  bool randomGag_ = false;
  int lastSpecial_ = -1;

 public:
  float rand01() {
    rng_ ^= rng_ << 13;
    rng_ ^= rng_ >> 17;
    rng_ ^= rng_ << 5;
    return (float)(rng_ >> 8) / 16777216.0f;
  }
  float randRange(float lo, float hi) { return lo + (hi - lo) * rand01(); }

 private:
  void advanceMood(uint32_t nowMs) {
    // About 90% of the time: smiling, blinking and looking around. The rest: one
    // of his surprise moments, picked at random (never the same one twice in a row).
    const bool free = specialsOk_ && !holding_ && !reacting_ && calmStart_ == 0 &&
                      gagStart_ == 0 && fogStart_ == 0;
    if (free && rand01() < 0.10f) {
      int pick;
      do { pick = (int)(rand01() * 5.0f) % 5; } while (pick == lastSpecial_);
      lastSpecial_ = pick;
      switch (pick) {
        case 0: startFog(nowMs); mood_ = Mood::Happy; moodUntil_ = nowMs + 9800; return;
        case 1: mood_ = Mood::Love; moodUntil_ = nowMs + 5500; return;
        case 2: startCandleGag(nowMs); randomGag_ = true; mood_ = Mood::Happy; moodUntil_ = nowMs + 5600; return;
        case 3: mood_ = Mood::Unamused; moodUntil_ = nowMs + 4800; return;
        default: mood_ = Mood::Cry; moodUntil_ = nowMs + 6500; return;
      }
    }
    mood_ = rand01() < 0.5f ? Mood::Happy : Mood::Idle;
    moodUntil_ = nowMs + (uint32_t)randRange(5000.0f, 8000.0f);
    ++sequenceIndex_;
  }
};

namespace detail {

inline const Color kBackground = rgb(24, 18, 20);
inline const Color kOutline = rgb(122, 30, 28);
inline const Color kSkin = rgb(230, 206, 166);   // matches Elegoo Matte Beige PLA
inline const Color kSkinLight = rgb(244, 224, 188);
inline const Color kSkinShadow = rgb(198, 170, 130);
inline const Color kEyeWhite = rgb(252, 249, 243);
inline const Color kPupil = rgb(5, 66, 58);
inline const Color kBrow = rgb(43, 20, 18);
inline const Color kLine = rgb(74, 32, 28);
inline const Color kNose = rgb(217, 154, 38);
inline const Color kNoseEdge = rgb(146, 96, 22);
inline const Color kMouth = rgb(88, 5, 10);
inline const Color kTongue = rgb(169, 74, 79);
inline const Color kHand = rgb(66, 18, 20);
inline const Color kBlush = rgb(236, 146, 128);

// The full-screen head silhouette. Returns the number of sampled points.
inline int facePath(Point* out, int maxPoints, float scale, Point center) {
  struct Seg { Point a, b, c, d; };
  // Full-bleed rounded egg: no top nub and no background margin. The shape
  // covers the whole visible circle of the round display.
  static const Seg kSegs[] = {
      {{120, 0}, {158, 4}, {202, 34}, {226, 82}},
      {{226, 82}, {238, 112}, {240, 142}, {232, 176}},
      {{232, 176}, {218, 214}, {176, 240}, {120, 240}},
      {{120, 240}, {64, 240}, {22, 214}, {8, 176}},
      {{8, 176}, {0, 142}, {2, 112}, {14, 82}},
      {{14, 82}, {38, 34}, {82, 4}, {120, 0}},
  };
  int n = 0;
  for (const Seg& s : kSegs) {
    const int steps = 13;
    for (int i = 0; i < steps && n < maxPoints; ++i) {
      Point p = cubic(s.a, s.b, s.c, s.d, (float)i / (float)steps);
      out[n++] = center + (p - center) * scale;
    }
  }
  return n;
}

inline void drawBrow(Canvas& cv, bool left, const Expression& e, float bobY) {
  float mirror = left ? 1.0f : -1.0f;
  // Centerline in left-brow coordinates, mirrored for the right brow.
  Point p0(55, 62), p1(80, 40), p2(105, 50);
  auto map = [&](Point p) {
    float x = left ? p.x : 240.0f - p.x;
    return Point(x, p.y - e.browLift - (left ? e.browAsym : -e.browAsym * 0.5f) + bobY);
  };
  p0 = map(p0);
  p1 = map(p1);
  p2 = map(p2);
  // Tilt moves the inner end (p2) down for stern, up for sad.
  p2.y += e.browTilt;
  p1.y += e.browTilt * 0.35f;
  (void)mirror;

  const int kSteps = 22;
  Point upper[kSteps + 1];
  Point lower[kSteps + 1];
  for (int i = 0; i <= kSteps; ++i) {
    float t = (float)i / (float)kSteps;
    Point c = quadratic(p0, p1, p2, t);
    Point tangent = normalize(quadratic(p0, p1, p2, clampf(t + 0.02f, 0, 1)) -
                              quadratic(p0, p1, p2, clampf(t - 0.02f, 0, 1)));
    Point normal(-tangent.y, tangent.x);
    // Tapered at both ends, thickest just past the middle, like the drawing.
    float width = 2.2f + 5.6f * sinf(PI_F * powf(t, 0.82f));
    upper[i] = c + normal * (width * 0.5f);
    lower[i] = c - normal * (width * 0.5f);
  }
  Point poly[(kSteps + 1) * 2];
  int n = 0;
  for (int i = 0; i <= kSteps; ++i) poly[n++] = upper[i];
  for (int i = kSteps; i >= 0; --i) poly[n++] = lower[i];
  cv.fillPolygon(poly, n, kBrow);
}

// A heart, centred at (cx, cy), about 2*size across.
inline void drawHeart(Canvas& cv, float cx, float cy, float size, Color color, uint8_t alpha = 255) {
  Point pts[28];
  for (int i = 0; i < 28; ++i) {
    float t = (float)i / 28.0f * 2.0f * PI_F;
    float x = 16.0f * powf(sinf(t), 3.0f);
    float y = 13.0f * cosf(t) - 5.0f * cosf(2 * t) - 2.0f * cosf(3 * t) - cosf(4 * t);
    pts[i] = Point(cx + x * size / 16.0f, cy - (y + 2.0f) * size / 16.0f);
  }
  cv.fillPolygon(pts, 28, color, alpha);
}

inline const Color kHeart = rgb(232, 44, 78);
inline const Color kTear = rgb(120, 190, 245);
inline const Color kFog = rgb(238, 242, 244);
inline const Color kFogWrite = rgb(150, 128, 98);

inline void drawEye(Canvas& cv, float cx, float cy, float open, const Expression& e,
                    float bobY) {
  const float rx = 26.0f;
  if (e.eyeStyle == EYES_HAPPY) {
    // Squeezed-shut happy eyes: a thick upturned arc, "^".
    float y = cy + bobY + 4.0f;
    cv.strokeQuadratic(Point(cx - 19, y + 6), Point(cx, y - 26), Point(cx + 19, y + 6), 6.0f, kBrow);
    return;
  }
  if (e.eyeStyle == EYES_SQUEEZE) {
    // Screwed shut against the noise: ">" on the left eye, "<" on the right.
    float y = cy + bobY + 2.0f;
    float dir = cx < 120.0f ? 1.0f : -1.0f;   // the point aims at the nose
    Point tip(cx + dir * 12.0f, y);
    cv.strokeLine(Point(cx - dir * 13.0f, y - 13.0f), tip, 5.5f, kBrow);
    cv.strokeLine(Point(cx - dir * 13.0f, y + 13.0f), tip, 5.5f, kBrow);
    return;
  }
  if (e.eyeStyle == EYES_SPIRAL) {
    // Dizzy: the eye white with a turning spiral in it.
    float y = cy + bobY;
    cv.fillEllipse(cx, y, rx + 1.1f, 39.1f, kLine, 190);
    cv.fillEllipse(cx, y, rx, 38.0f, kEyeWhite);
    Point sp[48];
    float turn = (cx < 120.0f ? 1.0f : -1.0f) * e.spin * 5.0f;
    for (int i = 0; i < 48; ++i) {
      float t = (float)i / 47.0f;
      float a = turn + t * 2.6f * 2.0f * PI_F;
      float r = 2.0f + t * 18.0f;
      sp[i] = Point(cx + cosf(a) * r, y + 4.0f + sinf(a) * r * 1.25f);
    }
    cv.strokePolyline(sp, 48, 3.2f, kPupil);
    return;
  }
  const float ry = 38.0f * clampf(open, 0.04f, 1.18f);
  cy += bobY;

  // Outline first (slightly larger), then the pale eye white.
  cv.fillEllipse(cx, cy, rx + 1.1f, ry + 1.1f, kLine, 190);
  cv.fillEllipse(cx, cy, rx, ry, kEyeWhite);

  // Pupil: low in the eye like the reference, wandering with gaze.
  float pupilX = cx + e.gazeX * 7.0f;
  float pupilY = cy + 12.0f + e.gazeY * 6.0f;
  pupilX = clampf(pupilX, cx - rx + 9.0f, cx + rx - 9.0f);
  pupilY = clampf(pupilY, cy - ry + 13.0f, cy + ry - 12.0f);
  if (open > 0.25f) {
    if (e.hearts > 0.5f) {   // heart pupils, beating
      float beat = 1.0f + 0.14f * fabsf(sinf(e.spin * 7.0f));
      float hy = cy + 4.0f;
      drawHeart(cv, cx, hy, 15.0f * beat * e.hearts, kHeart);
      cv.fillEllipse(cx - 6.0f, hy - 6.0f, 3.0f, 2.2f, rgb(255, 236, 240), 200, -30.0f);
    } else {
      cv.fillEllipse(pupilX, pupilY, 7.6f, 11.0f, kPupil);
      cv.fillEllipse(pupilX - 2.4f, pupilY - 3.8f, 2.0f, 2.8f, rgb(255, 250, 244), 205);
    }
  }

  // Upper eyelid: skin-colored shape descending as the eye closes.
  float openClamped = clampf(open, 0.0f, 1.0f);
  if (openClamped < 0.985f) {
    float lidY = cy - ry + (1.0f - openClamped) * (2.0f * ry) * 0.92f;
    float s = clampf((lidY - cy) / ry, -1.0f, 1.0f);
    float halfChord = rx * sqrtf(1.0f - s * s);
    Point lid[40];
    int n = 0;
    // Arc over the top of the eye from left intersection to right.
    for (int i = 0; i <= 24; ++i) {
      float t = (float)i / 24.0f;
      float ang = PI_F + t * PI_F;  // pi..2pi is the top half
      Point p(cx + cosf(ang) * (rx + 1.2f), cy + sinf(ang) * (ry + 1.2f));
      if (p.y <= lidY + 1.5f || i == 0 || i == 24) lid[n++] = p;
    }
    // Back along the gently curved lid line.
    for (int i = 1; i < 12; ++i) {
      float t = (float)i / 12.0f;
      float x = lerpf(cx + halfChord, cx - halfChord, t);
      float y = lidY + sinf(t * PI_F) * 3.2f;
      lid[n++] = Point(x, y);
    }
    cv.fillPolygon(lid, n, kSkin);
    // Lid crease line.
    cv.strokeQuadratic(Point(cx - halfChord, lidY),
                       Point(cx, lidY + 6.4f),
                       Point(cx + halfChord, lidY), 1.7f, kLine, 205);
  }

  // Soft under-eye curve from the reference.
  cv.strokeQuadratic(Point(cx - rx + 3.0f, cy + ry - 3.0f),
                     Point(cx, cy + ry + 6.0f),
                     Point(cx + rx - 3.0f, cy + ry - 3.0f),
                     1.25f, kLine, 115);
}

inline void drawMouth(Canvas& cv, const Expression& e, float bobY) {
  float cx = 120.0f + e.mouthShift;
  float halfW = 46.0f * clampf(e.mouthWidth, 0.35f, 1.12f);
  float cornerY = 166.0f + bobY - e.mouthSmile * 3.0f;
  float open = clampf(e.mouthOpen, 0.0f, 1.0f);
  float smile = clampf(e.mouthSmile, -1.0f, 1.0f);

  Point left(cx - halfW, cornerY);
  Point right(cx + halfW, cornerY);

  // Smile creases sweeping out and up from the corners.
  if (smile > 0.15f) {
    float reach = 25.0f * smile;
    cv.strokeQuadratic(left, Point(left.x - reach * 0.55f, cornerY - 3.0f),
                       Point(left.x - reach, cornerY - 9.0f), 1.35f, kLine, 150);
    cv.strokeQuadratic(right, Point(right.x + reach * 0.55f, cornerY - 3.0f),
                       Point(right.x + reach, cornerY - 9.0f), 1.35f, kLine, 150);
  }

  if (e.mouthWidth < 0.62f && open >= 0.07f) {
    // Surprised "O" mouth: a proper oval instead of a squashed grin.
    float ry = 8.0f + open * 17.0f;
    cv.fillEllipse(cx, cornerY + ry + 2.0f, halfW, ry + 1.0f, kLine, 190);
    cv.fillEllipse(cx, cornerY + ry + 2.0f, halfW - 1.0f, ry, kMouth);
    if (open > 0.8f) {
      // Screaming: a strip of top teeth and the tongue at the bottom,
      // clipped to the oval so neither spills onto his chin.
      Point oval[40];
      for (int i = 0; i < 40; ++i) {
        float a = (float)i / 40.0f * 2.0f * PI_F;
        oval[i] = Point(cx + cosf(a) * (halfW - 1.0f),
                        cornerY + ry + 2.0f + sinf(a) * ry);
      }
      cv.fillEllipse(cx, cornerY + 6.0f, halfW * 0.82f, 6.5f,
                     rgb(248, 246, 240), 255, 0.0f, oval, 40);
      cv.fillEllipse(cx, cornerY + 2.0f * ry - 3.0f, halfW * 0.6f, 8.0f,
                     kTongue, 255, 0.0f, oval, 40);
    }
    return;
  }

  if (open < 0.07f) {
    // Closed mouth: a smile (or frown) curve.
    float dip = smile * 17.0f;
    cv.strokeQuadratic(left, Point(cx, cornerY + dip * 2.0f), right, 3.0f, kMouth);
    return;
  }

  // Open mouth outline: shallow top curve, deep rounded bottom.
  float topDip = 9.0f + smile * 4.0f;
  float bottomY = cornerY + 9.0f + open * 40.0f + (smile > 0 ? smile * 3.0f : smile * 8.0f);
  Point mouth[72];
  int n = 0;
  for (int i = 0; i <= 24; ++i) {
    float t = (float)i / 24.0f;
    mouth[n++] = quadratic(left, Point(cx, cornerY + topDip * 2.0f), right, t);
  }
  Point bottomLeft(left.x + 5.0f, cornerY + 9.0f);
  Point bottomRight(right.x - 5.0f, cornerY + 9.0f);
  for (int i = 1; i <= 32; ++i) {
    float t = (float)i / 32.0f;
    mouth[n++] = cubic(bottomRight, Point(right.x - 8.0f, bottomY + 4.0f),
                       Point(left.x + 8.0f, bottomY + 4.0f), bottomLeft, t);
  }
  cv.fillPolygon(mouth, n, kMouth);

  // Tongue, clipped to the mouth shape.
  if (open > 0.24f && smile > -0.2f && e.mouthWidth > 0.62f) {
    float tongueRy = 8.0f + open * 7.0f;
    cv.fillEllipse(cx, bottomY - tongueRy + 5.0f, halfW * 0.52f, tongueRy,
                   kTongue, 255, 0.0f, mouth, n);
    cv.fillEllipse(cx - halfW * 0.16f, bottomY - tongueRy - 1.0f,
                   halfW * 0.20f, tongueRy * 0.42f, rgb(196, 104, 108), 150,
                   0.0f, mouth, n);
  }

  // Lip line along the top edge.
  cv.strokeQuadratic(left, Point(cx, cornerY + topDip * 2.0f), right, 1.6f,
                     kLine, 170);
}

inline Point handPoint(Point center, float angleDeg, float along, float side) {
  float a = deg2rad(angleDeg);
  Point dir(sinf(a), -cosf(a));   // 0 deg = 12 o'clock, clockwise
  Point perp(dir.y, -dir.x);
  return center + dir * along + perp * side;
}

inline void drawHourHand(Canvas& cv, Point center, float angleDeg) {
  // Ornate spade hand like the reference: shaft, decorative rings, arrow tip.
  cv.strokeLine(handPoint(center, angleDeg, -9.0f, 0),
                handPoint(center, angleDeg, 42.0f, 0), 4.2f, kHand);
  Point spade[7] = {
      handPoint(center, angleDeg, 58.0f, 0.0f),
      handPoint(center, angleDeg, 45.0f, 7.0f),
      handPoint(center, angleDeg, 40.0f, 3.1f),
      handPoint(center, angleDeg, 36.0f, 3.1f),
      handPoint(center, angleDeg, 36.0f, -3.1f),
      handPoint(center, angleDeg, 40.0f, -3.1f),
      handPoint(center, angleDeg, 45.0f, -7.0f),
  };
  cv.fillPolygon(spade, 7, kHand);
  // Two little rings on the shaft, as drawn in the reference.
  for (float d : {17.0f, 24.0f}) {
    Point p = handPoint(center, angleDeg, d, 0);
    cv.fillCircle(p.x, p.y, 3.6f, kHand);
    cv.fillCircle(p.x, p.y, 1.7f, kSkin);
  }
}

inline void drawMinuteHand(Canvas& cv, Point center, float angleDeg) {
  // Long slender hand with the little heart/arrow outline near the tip.
  cv.strokeLine(handPoint(center, angleDeg, -11.0f, 0),
                handPoint(center, angleDeg, 79.0f, 0), 2.4f, kHand);
  Point tip = handPoint(center, angleDeg, 81.0f, 0);
  Point left = handPoint(center, angleDeg, 68.0f, 6.0f);
  Point notch = handPoint(center, angleDeg, 72.5f, 0);
  Point right = handPoint(center, angleDeg, 68.0f, -6.0f);
  Point heart[4] = {tip, left, notch, right};
  cv.strokePolyline(heart, 4, 1.7f, kHand);
  cv.strokeLine(right, tip, 1.7f, kHand);
  // Small counterweight tail.
  Point tail = handPoint(center, angleDeg, -13.0f, 0);
  cv.fillCircle(tail.x, tail.y, 3.4f, kHand);
}

inline void drawSecondHand(Canvas& cv, Point center, float angleDeg) {
  cv.strokeLine(handPoint(center, angleDeg, -16.0f, 0),
                handPoint(center, angleDeg, 88.0f, 0), 1.35f, kOutline, 215);
  Point tail = handPoint(center, angleDeg, -18.0f, 0);
  cv.fillCircle(tail.x, tail.y, 3.0f, kOutline, 215);
}

// A four-pointed twinkle star.
inline void drawStar(Canvas& cv, float x, float y, float r, Color c, uint8_t alpha) {
  if (r < 0.5f) return;
  Point p[8];
  for (int i = 0; i < 8; ++i) {
    float a = (float)i * PI_F / 4.0f;
    float rr = (i & 1) ? r * 0.28f : r;
    p[i] = Point(x + sinf(a) * rr, y - cosf(a) * rr);
  }
  cv.fillPolygon(p, 8, c, alpha);
}

inline void drawSparkles(Canvas& cv, const Expression& e) {
  static const float kSpots[][3] = {{38, 38, 9}, {202, 42, 8}, {24, 120, 6},
                                    {216, 118, 7}, {44, 206, 7}, {198, 204, 8}};
  for (int i = 0; i < 6; ++i) {
    float tw = 0.5f + 0.5f * sinf(e.spin * 5.0f + (float)i * 1.9f);
    float r = kSpots[i][2] * e.sparkle * (0.45f + 0.55f * tw);
    drawStar(cv, kSpots[i][0], kSpots[i][1], r, i & 1 ? rgb(255, 236, 160) : rgb(255, 255, 255),
             (uint8_t)(150 + 100 * tw));
  }
}

// A party hat perched on his right temple, striped, with a pompom.
inline void drawPartyHat(Canvas& cv, float bobY) {
  Point base0(140, 40 + bobY), base1(186, 56 + bobY), apex(184, 9 + bobY);
  Point hat[3] = {base0, base1, apex};
  cv.fillPolygon(hat, 3, rgb(52, 120, 200));
  // two gold stripes across the cone
  for (float t : {0.35f, 0.65f}) {
    Point a = base0 + (apex - base0) * t, b = base1 + (apex - base1) * t;
    Point a2 = base0 + (apex - base0) * (t + 0.11f), b2 = base1 + (apex - base1) * (t + 0.11f);
    Point band[4] = {a, b, b2, a2};
    cv.fillPolygon(band, 4, rgb(250, 200, 60));
  }
  cv.strokeLine(base0, base1, 4.0f, rgb(240, 90, 90));
  cv.fillCircle(apex.x, apex.y, 6.0f, rgb(240, 90, 90));
}

// Confetti drifting down over the whole face.
inline void drawConfetti(Canvas& cv, float seconds) {
  static const Color kCols[] = {{240, 90, 90}, {250, 200, 60}, {80, 170, 240}, {120, 210, 120}, {230, 120, 220}};
  for (int i = 0; i < 26; ++i) {
    uint32_t h = (uint32_t)i * 2654435761u;
    float x = (float)(h % 240);
    float speed = 18.0f + (float)((h >> 8) % 20);
    float y = fmodf(seconds * speed + (float)((h >> 16) % 260), 260.0f) - 10.0f;
    x += 6.0f * sinf(seconds * 2.0f + (float)i);
    float a = seconds * 3.0f + (float)i;
    Point d(cosf(a) * 3.2f, sinf(a) * 3.2f), n(-sinf(a) * 1.6f, cosf(a) * 1.6f);
    Point c(x, y);
    Point bit[4] = {c - d - n, c + d - n, c + d + n, c - d + n};
    cv.fillPolygon(bit, 4, kCols[i % 5]);
  }
}


// A candelabra arm (gold, with a lit candle) reaching in from the right,
// Lumiere-style. reach 0 = off-screen, 1 = flame tip on his nose (120,122).
inline void drawCandleArm(Canvas& cv, float reach, float seconds) {
  if (reach <= 0.01f) return;
  const Color kGold = rgb(232, 168, 44);
  const Color kGoldLight = rgb(250, 205, 96);
  const Color kGoldDark = rgb(166, 106, 20);
  const Color kGoldLine = rgb(120, 72, 14);

  // Where the flame tip ends up, and how far right it starts.
  float tipX = lerpf(286.0f, 136.0f, reach);
  float tipY = lerpf(96.0f, 116.0f, reach) + 2.0f * sinf(seconds * 2.1f);
  // Candle and cup hang below the flame.
  float candleTopY = tipY + 17.0f;
  float candleBotY = candleTopY + 30.0f;
  float cupY = candleBotY + 7.0f;

  // The arm: a thick gold curve sweeping in from the bottom-right corner,
  // drawn dark-then-gold-then-highlight so it reads as a rounded tube.
  Point a0(262, 252), a1(238, 196), a2(tipX + 26, cupY + 34), a3(tipX, cupY + 12);
  cv.strokeCubic(a0, a1, a2, a3, 15.0f, kGoldLine);
  cv.strokeCubic(a0, a1, a2, a3, 11.5f, kGold);
  Point h0 = a0 + Point(-2.5f, -2.5f), h1 = a1 + Point(-2.5f, -2.5f);
  Point h2 = a2 + Point(-2.5f, -2.5f), h3 = a3 + Point(-2.5f, -2.5f);
  cv.strokeCubic(h0, h1, h2, h3, 3.5f, kGoldLight, 200);
  // Little leaf flourish where the arm meets the cup.
  cv.fillEllipse(tipX - 9, cupY + 13, 9, 4.5f, kGold, 255, 38.0f);
  cv.fillEllipse(tipX + 9, cupY + 13, 9, 4.5f, kGold, 255, -38.0f);

  // Cup: a gold bowl under the candle.
  Point bowl[5] = {Point(tipX - 21, cupY - 4), Point(tipX + 21, cupY - 4),
                   Point(tipX + 13, cupY + 10), Point(tipX - 13, cupY + 10),
                   Point(tipX - 21, cupY - 4)};
  cv.fillPolygon(bowl, 5, kGold);
  cv.fillEllipse(tipX, cupY - 4, 21, 5.5f, kGoldLight);
  cv.fillEllipse(tipX, cupY - 4, 16, 3.8f, kGoldDark);
  cv.fillEllipse(tipX - 7, cupY + 3, 6, 3.2f, kGoldLight, 170, -16.0f);

  // Candle: cream cylinder with a soft top and a shaded right side.
  Point body[4] = {Point(tipX - 14, candleTopY), Point(tipX + 14, candleTopY),
                   Point(tipX + 14, candleBotY), Point(tipX - 14, candleBotY)};
  cv.fillPolygon(body, 4, rgb(238, 232, 214));
  Point shade[4] = {Point(tipX + 5, candleTopY), Point(tipX + 14, candleTopY),
                    Point(tipX + 14, candleBotY), Point(tipX + 5, candleBotY)};
  cv.fillPolygon(shade, 4, rgb(204, 196, 172));
  cv.fillEllipse(tipX, candleTopY, 14, 4.6f, rgb(248, 244, 230));
  cv.fillEllipse(tipX, candleTopY, 8, 2.6f, rgb(252, 226, 170));
  // A drip of wax down the left side.
  cv.fillEllipse(tipX - 11, candleTopY + 7, 3.2f, 7.5f, rgb(248, 244, 230));

  // Wick and flame, flickering.
  cv.strokeLine(Point(tipX, candleTopY - 1), Point(tipX, candleTopY - 5), 1.6f,
                rgb(60, 40, 30));
  float flick = 1.0f + 0.10f * sinf(seconds * 13.0f) + 0.06f * sinf(seconds * 23.0f + 1.7f);
  float sway = 1.6f * sinf(seconds * 7.0f);
  float flameH = 19.0f * flick;
  float baseY = candleTopY - 4.0f;
  Point outer[24], inner[24];
  for (int i = 0; i < 24; ++i) {
    float t = (float)i / 24.0f * 2.0f * PI_F;
    float sx = sinf(t), cy = cosf(t);
    // Teardrop: narrow at the top (cy near 1), round at the bottom.
    float w = 6.4f * (0.55f + 0.45f * (1.0f - cy) * 0.5f);
    outer[i] = Point(tipX + sway * (cy * 0.5f + 0.5f) + sx * w,
                     baseY - flameH * 0.5f - cy * flameH * 0.5f);
    inner[i] = Point(tipX + sway * (cy * 0.5f + 0.5f) + sx * w * 0.55f,
                     baseY - flameH * 0.34f - cy * flameH * 0.34f);
  }
  cv.fillCircle(tipX, baseY - flameH * 0.45f, 13.0f, rgb(255, 170, 40), 46);
  cv.fillPolygon(outer, 24, rgb(250, 166, 26));
  cv.fillPolygon(inner, 24, rgb(255, 224, 92));
  cv.fillEllipse(tipX, baseY - 2.5f, 2.2f, 3.4f, rgb(255, 248, 210));
}

// His nose glowing red, with little smoke wisps curling off it.
inline void drawNoseBurn(Canvas& cv, Point center, float burn, float seconds) {
  if (burn <= 0.02f) return;
  uint8_t a = (uint8_t)(clampf(burn, 0.0f, 1.0f) * 215.0f);
  cv.fillCircle(center.x, center.y, 14.3f, rgb(224, 52, 32), a);
  cv.fillEllipse(center.x - 4.2f, center.y - 5.0f, 4.6f, 3.0f,
                 rgb(255, 150, 90), (uint8_t)(a * 0.8f), -24.0f);
  cv.fillCircle(center.x, center.y, 2.4f, rgb(90, 20, 16));
  for (int i = 0; i < 3; ++i) {
    float ph = fmodf(seconds * 0.55f + (float)i * 0.37f, 1.0f);
    float x = center.x + 6.0f * sinf(ph * 9.0f + (float)i * 2.1f) + ph * 10.0f;
    float y = center.y - 14.0f - ph * 34.0f;
    float r = 3.0f + ph * 6.0f;
    uint8_t sa = (uint8_t)(burn * (1.0f - ph) * 110.0f);
    cv.fillCircle(x, y, r, rgb(120, 118, 122), sa);
  }
}

}  // namespace detail

// The parts of the face that never change (the brown ring, the skin circle, its
// highlight and shadow, the 9 and 3 o'clock markers). Draw them ONCE into a
// buffer of their own; renderFace then copies it instead of redrawing them every
// frame, which was most of each frame's work.
inline void renderBackground(uint16_t* bg, const Placement& pl = Placement()) {
  using namespace detail;
  Canvas cv(bg, pl);
  cv.clear(kOutline);  // brown ring sits right at the outer edge

  Point outer[80];   // facePath emits 78 points
  Point inner[120];
  int outerCount = facePath(outer, 80, 1.0f, Point(120, 120));
  // Skin is a true circle inset 3px, so the brown ring is an even circle
  // right around the outer edge of the display.
  const int innerCount = 120;
  {
    // Rotation recurrence, as in fillEllipse (no per-point trig).
    float step = 2.0f * PI_F / (float)innerCount;
    float cosStep = cosf(step), sinStep = sinf(step);
    float ux = 1.0f, uy = 0.0f;
    for (int i = 0; i < innerCount; ++i) {
      inner[i] = Point(120.0f + ux * 117.0f, 120.0f + uy * 117.0f);
      float nextX = ux * cosStep - uy * sinStep;
      uy = ux * sinStep + uy * cosStep;
      ux = nextX;
    }
  }
  cv.fillPolygon(outer, outerCount, kOutline);
  cv.fillPolygon(inner, innerCount, kSkin);

  // Gentle modelling so he does not look completely flat.
  cv.fillEllipse(88, 64, 66, 46, kSkinLight, 42, -18.0f, inner, innerCount);
  cv.fillEllipse(126, 232, 90, 30, kSkinShadow, 20, 0.0f, inner, innerCount);

  // 9 and 3 o'clock markers: the little inward triangles from the drawing.
  {
    Point leftTri[3] = {Point(10, 132), Point(23, 126), Point(23, 138)};
    Point rightTri[3] = {Point(230, 132), Point(217, 126), Point(217, 138)};
    cv.strokePolyline(leftTri, 3, 1.5f, kLine, 210);
    cv.strokeLine(leftTri[2], leftTri[0], 1.5f, kLine, 210);
    cv.strokePolyline(rightTri, 3, 1.5f, kLine, 210);
    cv.strokeLine(rightTri[2], rightTri[0], 1.5f, kLine, 210);
  }
}

// Little hearts drifting up from his eyes.
inline void drawFloatingHearts(Canvas& cv, const Expression& e, float bobY) {
  using namespace detail;
  for (int eye = 0; eye < 2; ++eye) {
    float ex = eye ? 148.0f : 92.0f;
    for (int i = 0; i < 3; ++i) {
      float ph = fmodf(e.spin * 0.55f + i / 3.0f + eye * 0.17f, 1.0f);
      float x = ex + (eye ? 16.0f : -16.0f) * ph + 6.0f * sinf(ph * 9.0f + i * 2.0f);
      float y = 52.0f + bobY - ph * 50.0f;
      uint8_t a = (uint8_t)(235.0f * e.hearts * (ph < 0.15f ? ph / 0.15f : 1.0f - (ph - 0.15f) / 0.85f));
      drawHeart(cv, x, y, 5.0f + 4.0f * ph, kHeart, a);
    }
  }
}

// Tears welling under each eye and running down his cheeks.
inline void drawTears(Canvas& cv, const Expression& e, float bobY) {
  using namespace detail;
  const uint8_t a = (uint8_t)(220.0f * clampf(e.tears, 0.0f, 1.0f));
  for (int eye = 0; eye < 2; ++eye) {
    float ex = eye ? 148.0f : 92.0f, side = eye ? 1.0f : -1.0f;
    float lidY = 92.0f + bobY + 38.0f * 0.72f - 2.0f;
    cv.fillEllipse(ex, lidY, 20.0f, 3.2f, kTear, (uint8_t)(a * 0.8f));        // welling up
    for (int k = 0; k < 2; ++k) {
      float ph = fmodf(e.spin * 0.8f + k * 0.5f + eye * 0.23f, 1.0f);
      float x = ex + side * (8.0f + 10.0f * ph);
      float y = lidY + 4.0f + ph * 78.0f;
      float r = 3.4f + 1.4f * ph;
      cv.fillEllipse(x, y, r, r * 1.45f, kTear, a);
      Point tip[3] = {Point(x - r * 0.75f, y - r * 0.6f), Point(x + r * 0.75f, y - r * 0.6f), Point(x, y - r * 2.6f)};
      cv.fillPolygon(tip, 3, kTear, a);
      cv.fillCircle(x - r * 0.35f, y - r * 0.2f, r * 0.32f, rgb(235, 248, 255), a);
    }
    // a faint wet streak down the cheek
    cv.strokeLine(Point(ex + side * 8.0f, lidY + 3.0f), Point(ex + side * 17.0f, lidY + 74.0f), 2.4f, kTear, (uint8_t)(a * 0.35f));
  }
}

// His breath fogs the glass, then "HELLO!" gets written in it with a fingertip.
inline void drawFog(Canvas& cv, const Expression& e) {
  using namespace detail;
  const float A = clampf(e.fogAlpha, 0.0f, 1.0f), S = clampf(e.fogSpread, 0.0f, 1.0f);
  // patchy blooms spreading out from his mouth, plus a thin veil
  static const float kB[][3] = {{120,168,30},{96,150,28},{146,152,27},{120,132,32},{78,172,26},{162,174,26},
    {104,110,30},{140,106,29},{64,134,27},{176,132,27},{120,200,28},{86,204,24},{154,204,24},{70,96,26},
    {170,92,26},{120,84,30},{48,166,22},{192,166,22},{98,64,26},{144,62,26},{56,112,22},{186,110,22},
    {120,226,22},{120,44,26},{72,58,20},{168,56,20}};
  const int n = (int)(sizeof(kB) / sizeof(kB[0]));
  const float vr = 40.0f + 66.0f * S;                 // the veil stays inside the face
  cv.fillCircle(120, 120 + 14.0f * (1.0f - S), vr, kFog, (uint8_t)(60.0f * A));
  for (int i = 0; i < n; ++i) {
    float d = hypotf(kB[i][0] - 120.0f, kB[i][1] - 166.0f) / 125.0f;   // 0 near the mouth
    float g = clampf((S * 1.15f - d) / 0.25f, 0.0f, 1.0f);
    if (g <= 0.0f) continue;
    float r = kB[i][2] * (0.5f + 0.5f * g);
    float room = 108.0f - hypotf(kB[i][0] - 120.0f, kB[i][1] - 120.0f);   // keep inside the face
    if (room < 6.0f) continue;
    if (r > room) r = room;
    cv.fillCircle(kB[i][0], kB[i][1], r, kFog, (uint8_t)(95.0f * A * g));
  }
  if (e.fogWrite <= 0.0f) return;
  // H E L L O !  as finger strokes (design units, letters 34 tall)
  static const float kS[][5] = {   // x0,y0,x1,y1, letter
    {0,0,0,34,0},{22,0,22,34,0},{0,17,22,17,0},
    {50,0,30,0,1},{30,0,30,34,1},{30,34,50,34,1},{30,17,46,17,1},
    {58,0,58,34,2},{58,34,76,34,2},
    {84,0,84,34,3},{84,34,102,34,3},
    {0,0,0,0,4},   // the O (drawn as an oval)
    {141,0,141,23,5},{141,30,141,32.5f,5}};
  const float ox = 51.0f, oy = 112.0f;
  const int ns = (int)(sizeof(kS) / sizeof(kS[0]));
  const float total = (float)ns;
  const float upto = e.fogWrite * total;
  const uint8_t wa = (uint8_t)(225.0f * A);
  for (int i = 0; i < ns; ++i) {
    float f = clampf(upto - i, 0.0f, 1.0f);
    if (f <= 0.0f) break;
    if (kS[i][4] == 4) {   // O: an oval from the top, counter-clockwise
      Point o[33]; int m = 1 + (int)(32 * f);
      for (int j = 0; j < m; ++j) { float a = -PI_F / 2 - (float)j / 32.0f * 2 * PI_F;
        o[j] = Point(ox + 121.0f + 12.0f * cosf(a), oy + 17.0f + 17.0f * sinf(a)); }
      if (m >= 2) cv.strokePolyline(o, m, 6.0f, kFogWrite, wa);
      continue;
    }
    Point a(ox + kS[i][0], oy + kS[i][1]);
    Point b(ox + lerpf(kS[i][0], kS[i][2], f), oy + lerpf(kS[i][1], kS[i][3], f));
    cv.strokeLine(a, b, 6.0f, kFogWrite, wa);
    cv.fillCircle(a.x, a.y, 3.0f, kFogWrite, wa);
    cv.fillCircle(b.x, b.y, 3.0f, kFogWrite, wa);
  }
}

// Render one frame. Angles are degrees clockwise from 12 o'clock.
// `background` is a buffer filled once by renderBackground(); pass nullptr to
// draw the background from scratch (slower, same picture).
inline void renderFace(uint16_t* framebuffer, const Expression& e,
                       float hourAngleDeg, float minuteAngleDeg,
                       float secondAngleDeg, bool showSecondHand,
                       float bobY = 0.0f, const uint16_t* background = nullptr,
                       const Placement& pl = Placement(), bool partyHat = false,
                       bool confetti = false) {
  using namespace detail;
  if (background) memcpy(framebuffer, background, sizeof(uint16_t) * (size_t)WIDTH * HEIGHT);
  else renderBackground(framebuffer, pl);
  Canvas cv(framebuffer, pl);
  bobY *= e.bob;
  if (e.shake > 0.01f) bobY += e.shake * 2.2f * sinf(e.spin * 43.0f);

  if (e.cheek > 0.02f) {
    // The cheeks sit well inside the skin circle, so they need no clipping to it.
    uint8_t a = (uint8_t)(clampf(e.cheek, 0.0f, 1.0f) * 58.0f);
    cv.fillEllipse(52, 156 + bobY, 21, 12, kBlush, a, -12.0f);
    cv.fillEllipse(188, 156 + bobY, 21, 12, kBlush, a, 12.0f);
  }

  drawBrow(cv, true, e, bobY);
  drawBrow(cv, false, e, bobY);
  drawEye(cv, 92, 92, e.eyeOpenL, e, bobY);
  drawEye(cv, 148, 92, e.eyeOpenR, e, bobY);
  drawMouth(cv, e, bobY);
  if (e.tears > 0.02f) drawTears(cv, e, bobY);

  // Clock hands sweep over the face; the golden nose is the pivot cap.
  Point center(120, 122);
  drawHourHand(cv, center, hourAngleDeg);
  drawMinuteHand(cv, center, minuteAngleDeg);
  if (showSecondHand) drawSecondHand(cv, center, secondAngleDeg);

  cv.fillCircle(center.x, center.y, 15.5f, kNoseEdge);
  cv.fillCircle(center.x, center.y, 14.3f, kNose);
  cv.fillEllipse(center.x - 4.2f, center.y - 5.0f, 4.6f, 3.0f,
                 rgb(246, 196, 92), 190, -24.0f);
  cv.fillCircle(center.x, center.y, 2.4f, kHand);

  drawNoseBurn(cv, center, e.noseBurn, e.spin);
  if (partyHat) drawPartyHat(cv, bobY);
  if (e.hearts > 0.05f) drawFloatingHearts(cv, e, bobY);
  if (e.fogAlpha > 0.01f) drawFog(cv, e);
  drawCandleArm(cv, e.candleReach, e.spin);
  if (e.sparkle > 0.03f) drawSparkles(cv, e);
  if (confetti) drawConfetti(cv, e.spin);
}

}  // namespace clockface
