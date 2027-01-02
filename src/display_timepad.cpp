#include "display_timepad.h"

#if TIMEPAD_UI
#include <math.h>
#include <time.h>
#include <WiFi.h>
#include <Preferences.h>
#include "display_ui.h"
#include "fonts.h"
#include "settings.h"

// ---- Look: change these to restyle ----------------------------------------
static const uint16_t C_BG    = 0x1860;  // #1C0D02
static const uint16_t C_AMBER = 0xFD26;  // #FFA632
static const uint16_t C_LABEL = 0xFC43;  // #FF8A1F  secondary text
static const uint16_t C_TRACK = 0x7A22;  // #7A4512  things not reached yet
static const uint16_t C_SPARK = 0xFF35;  // #FFE6AD  moving highlights
static const FontID TP_BODY = FONT_TP_BODY, TP_LARGE = FONT_TP_LARGE, TP_NUM = FONT_TP_NUM;

// Page the animation tick may draw on; cleared before every frame.
enum Page : uint8_t { PG_NONE, PG_PRINT, PG_IDLE, PG_CLAUDE, PG_WAIT, PG_DONE };
static Page s_page = PG_NONE;
void timepadFrameBegin() { s_page = PG_NONE; }

static bool landscape() { return tft.width() >= 320 && tft.height() >= 240; }

// ---- Text fields: repaint only when the text changes ----------------------
enum { F_NAME, F_STATE, F_PCT, F_LEFT, F_JOB, F_LAYER, F_FIL, F_NOZ, F_BED, F_FAN,
       F_CLOCK, F_DAY, F_DATE, F_AGE, F_5H, F_5H_RESET, F_7D, F_7D_RESET, F_COUNT };
static uint32_t s_field[F_COUNT];

static uint32_t hashText(const char* t, uint16_t color) {
  uint32_t h = 2166136261u ^ color;
  while (*t) { h ^= (uint8_t)*t++; h *= 16777619u; }
  return h ? h : 1;
}

// Shortens to maxW with "..", never cutting inside a UTF-8 character.
static void fitText(const char* in, char* out, size_t n, int16_t maxW) {
  strlcpy(out, in, n);
  if (tft.textWidth(out) <= maxW) return;
  size_t len = strlen(out);
  if (len > n - 3) len = n - 3;
  while (len > 0) {
    len--;
    while (len > 0 && ((uint8_t)out[len] & 0xC0) == 0x80) len--;
    strcpy(out + len, "..");
    if (tft.textWidth(out) <= maxW) return;
  }
}

// align: 0 left, 1 center, 2 right
static void field(uint8_t id, const char* text, FontID font, int16_t x, int16_t y,
                  int16_t w, int16_t h, uint8_t align, uint16_t color, bool force) {
  const uint32_t hash = hashText(text, color);
  if (!force && s_field[id] == hash) return;
  s_field[id] = hash;
  char buf[64];
  setFont(tft, font);
  fitText(text, buf, sizeof(buf), w);
  tft.fillRect(x, y, w, h, C_BG);
  tft.setTextColor(color, C_BG);
  const int16_t cy = y + h / 2;
  if (align == 0)      { tft.setTextDatum(ML_DATUM); tft.drawString(buf, x, cy); }
  else if (align == 1) { tft.setTextDatum(MC_DATUM); tft.drawString(buf, x + w / 2, cy); }
  else                 { tft.setTextDatum(MR_DATUM); tft.drawString(buf, x + w, cy); }
}

// Header rule doubles as the tab marker: left half = printer, right = Claude.
static void drawTabRule(bool claude) {
  tft.fillRect(10, 27, 300, 2, C_TRACK);
  tft.fillRect(claude ? 160 : 10, 26, 150, 3, C_AMBER);
}

// Ring of 12 dots with a bright head running round it.
static void drawRing(int16_t cx, int16_t cy, int16_t R, int16_t r, int step) {
  for (int i = 0; i < 12; i++) {
    const float a = i * 0.5236f - 1.5708f;
    const int behind = ((step - i) % 12 + 12) % 12;
    const uint16_t c = behind == 0 ? C_SPARK : behind < 3 ? C_AMBER : behind < 6 ? C_LABEL : C_TRACK;
    tft.fillCircle(cx + lroundf(R * cosf(a)), cy + lroundf(R * sinf(a)), r, c);
  }
}

static void loadUsage();   // Claude page, below

// ---- Boot -----------------------------------------------------------------
static const int16_t BAR_W = 240;
static int s_bootStep = -1;

void timepadBootBegin() {
  loadUsage();
  s_bootStep = -1;
  const int16_t cx = tft.width() / 2, h = tft.height();
  tft.fillScreen(C_BG);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(C_AMBER, C_BG);
  setFont(tft, TP_LARGE);
  tft.drawString("T I M E P A D", cx, h / 2 + 34);
  setFont(tft, TP_BODY);
  tft.setTextColor(C_LABEL, C_BG);
  tft.drawString("Aligning timeline", cx - 12, h / 2 + 90);
  tft.drawRect(cx - BAR_W / 2 - 3, h / 2 + 56, BAR_W + 6, 16, C_AMBER);
  timepadBootTick(TIMEPAD_BOOT_MS);
}

void timepadBootTick(unsigned long msLeft) {
  if (msLeft > TIMEPAD_BOOT_MS) msLeft = TIMEPAD_BOOT_MS;
  const int step = (int)((TIMEPAD_BOOT_MS - msLeft) / 75);
  if (step == s_bootStep) return;
  s_bootStep = step;
  const int16_t cx = tft.width() / 2, h = tft.height();
  drawRing(cx, h / 2 - 38, 42, 5, step);
  for (int i = 0; i < 3; i++)   // "..." after the text
    tft.fillRect(cx + 72 + i * 9, h / 2 + 93, 3, 3, (step / 4) % 4 > i ? C_LABEL : C_BG);
  // Bar fills in 20 blocks, like the draft.
  const int blocks = (int)((TIMEPAD_BOOT_MS - msLeft) * 20 / TIMEPAD_BOOT_MS);
  if (blocks > 0) tft.fillRect(cx - BAR_W / 2, h / 2 + 59, blocks * BAR_W / 20, 10, C_AMBER);
}

// ---- Timeline -------------------------------------------------------------
static const int16_t TL_X = 16, TL_W = 288, TL_Y = 144, TL_TOP = 114, TL_H = 60;

struct Branch { uint8_t startPct; int8_t dir; };
static const Branch BRANCHES[] = { {18, -1}, {40, 1}, {62, -1} };

static int16_t pctX(uint8_t pct) { return TL_X + (int32_t)TL_W * pct / 100; }

// A branch leaves the main line, eases out over 16% and runs on for 8%.
static const int16_t BR_BEND = TL_W * 16 / 100, BR_LEN = BR_BEND + TL_W * 8 / 100;

static int16_t branchY(const Branch& b, int16_t i) {
  if (i < 0) i = 0;
  float t = i >= BR_BEND ? 1.0f : (float)i / BR_BEND;
  t = t * t * (3 - 2 * t);
  return TL_Y + lroundf(b.dir * 22 * t);
}

// Columns [from, to] of a branch.
static void drawBranchPart(const Branch& b, int16_t from, int16_t to, uint16_t c) {
  const int16_t x0 = pctX(b.startPct);
  for (int16_t i = from < 0 ? 0 : from; i <= to && i <= BR_LEN; i++) {
    const int16_t y = branchY(b, i), py = branchY(b, i - 1);
    tft.fillRect(x0 + i, (y < py ? y : py) - 1, 1, abs(y - py) + 3, c);
  }
}

static void drawBranch(const Branch& b, uint8_t pct) {
  const uint16_t c = pct >= b.startPct ? C_LABEL : C_TRACK;
  drawBranchPart(b, 0, BR_LEN, c);
  tft.fillCircle(pctX(b.startPct) + BR_LEN, branchY(b, BR_LEN), 3, c);
}

static void drawTimeline(uint8_t pct) {
  tft.fillRect(0, TL_TOP, 320, TL_H, C_BG);
  for (const Branch& b : BRANCHES) drawBranch(b, pct);
  const int16_t x = pctX(pct);
  tft.fillRect(TL_X, TL_Y - 1, TL_W, 3, C_TRACK);
  if (x > TL_X) tft.fillRect(TL_X, TL_Y - 2, x - TL_X, 5, C_AMBER);
  tft.fillCircle(x, TL_Y, 12, C_BG);   // clear gap the pulse ring lives in
  tft.fillCircle(x, TL_Y, 7, C_AMBER);
}

// a..b blended by k/16.
static uint16_t mix(uint16_t a, uint16_t b, int k) {
  const int r = (a >> 11) + (((b >> 11) - (a >> 11)) * k) / 16;
  const int g = ((a >> 5) & 63) + ((((b >> 5) & 63) - ((a >> 5) & 63)) * k) / 16;
  const int l = (a & 31) + (((b & 31) - (a & 31)) * k) / 16;
  return (uint16_t)((r << 11) | (g << 5) | l);
}

// ---- Animation: only small moving parts, each erased by its own redraw ----
static uint8_t s_pct = 0;
static bool s_running = false;
static int16_t s_spark = 0, s_brSpark = 0;
static int s_tick = 0;

// Tiny nozzle that lays four layers, bottom right of the print page.
static const int16_t NZ_X0 = 246, NZ_X1 = 300, NZ_BASE = 205;
static int16_t s_nzX = NZ_X0, s_nzLayer = 0, s_nzHold = 0;

static void nozzleReset() {
  s_nzX = NZ_X0; s_nzLayer = 0; s_nzHold = 0;
  tft.fillRect(NZ_X0 - 8, NZ_BASE - 24, NZ_X1 - NZ_X0 + 17, 24, C_BG);
}

static void nozzlePaint(int16_t x, int16_t bottom) {
  // Each row spans the same box, so moving 2 px also wipes the old edge.
  static const struct { int8_t dy, h, half; } ROWS[] = { {-9, 5, 5}, {-4, 2, 3}, {-2, 2, 1} };
  for (const auto& q : ROWS) {
    tft.fillRect(x - 7, bottom + q.dy, 7 - q.half, q.h, C_BG);
    tft.fillRect(x - q.half, bottom + q.dy, q.half * 2 + 1, q.h, C_AMBER);
    tft.fillRect(x + q.half + 1, bottom + q.dy, 7 - q.half, q.h, C_BG);
  }
}

static void nozzleStep() {
  if (s_nzHold > 0) { if (--s_nzHold == 0) nozzleReset(); return; }
  const bool right = (s_nzLayer & 1) == 0;
  const int16_t top = NZ_BASE - 3 * (s_nzLayer + 1);
  tft.fillRect(right ? s_nzX - 1 : s_nzX, top, 2, 3, (s_nzLayer & 1) ? C_AMBER : C_LABEL);
  nozzlePaint(s_nzX, top);
  s_nzX += right ? 2 : -2;
  if (s_nzX > NZ_X1 || s_nzX < NZ_X0) {
    s_nzX = right ? NZ_X1 : NZ_X0;
    if (++s_nzLayer >= 4) { s_nzHold = 45; return; }
    tft.fillRect(s_nzX - 7, top - 3, 15, 3, C_BG);   // the nozzle lifts one layer
  }
}

static void timelineStep() {
  // Spark along the finished part, stopping short of the marker's gap.
  const int16_t end = pctX(s_pct) - 13, len = 12;
  if (end > TL_X + len) {
    tft.fillRect(s_spark, TL_Y - 2, 4, 5, C_AMBER);
    s_spark += 4;
    if (s_spark + len > end) {
      tft.fillRect(s_spark, TL_Y - 2, end - s_spark > 0 ? end - s_spark : 0, 5, C_AMBER);
      s_spark = TL_X;
    }
    tft.fillRect(s_spark, TL_Y - 2, len, 5, C_SPARK);
  }
  // One spark up every branch already passed, skipping the root near the marker.
  for (const Branch& b : BRANCHES) {
    if (s_pct < b.startPct) continue;
    const int16_t root = s_pct < b.startPct + 6 ? 26 : 4;
    if (s_brSpark - 2 >= root) drawBranchPart(b, s_brSpark - 2, s_brSpark - 1, C_LABEL);
    if (s_brSpark >= root) drawBranchPart(b, s_brSpark, s_brSpark + 7 < BR_LEN - 4 ? s_brSpark + 7 : BR_LEN - 4, C_SPARK);
  }
  s_brSpark += 2;
  if (s_brSpark > BR_LEN - 4) {
    for (const Branch& b : BRANCHES)
      if (s_pct >= b.startPct) drawBranchPart(b, BR_LEN - 8, BR_LEN - 4, C_LABEL);
    s_brSpark = -30;   // pause between runs
  }
  const int k = s_tick % 32, up = k < 16 ? k : 31 - k;
  const uint16_t ring = mix(C_BG, C_LABEL, up);
  tft.drawCircle(pctX(s_pct), TL_Y, 10, ring);
  tft.drawCircle(pctX(s_pct), TL_Y, 11, ring);
}

// Highlight running along the filled part of a usage bar.
struct Bar { int16_t y, fill, pos; uint16_t color; };
static Bar s_bar[2];

static void barStep(Bar& b) {
  const int16_t len = 14;
  if (b.fill < len + 6) return;
  tft.fillRect(17 + b.pos, b.y, 3, 12, b.color);
  b.pos += 3;
  if (b.pos + len > b.fill) {
    tft.fillRect(17 + b.pos, b.y, b.fill > b.pos ? b.fill - b.pos : 0, 12, b.color);
    b.pos = 0;
  }
  tft.fillRect(17 + b.pos, b.y, len, 12, C_SPARK);
}

// Time door: nested frames with a glow travelling outwards, opening from a slit.
static const int16_t DOOR_X = 62, DOOR_Y = 120;
static uint16_t s_doorBg = 0, s_doorFg = 0;
static int s_doorOpen = 0;

static void doorStep() {
  if (s_doorOpen < 16) {
    s_doorOpen++;
    tft.fillRect(DOOR_X - 36, DOOR_Y - 75, 72, 150, s_doorBg);
  }
  for (int i = 0; i < 6; i++) {
    const int k = ((s_tick / 3 - i) % 6 + 6) % 6;
    const int16_t w = (72 - (5 - i) * 11) * s_doorOpen / 16, h = 150 - (5 - i) * 20;
    const uint16_t c = mix(s_doorBg, s_doorFg, k == 0 ? 16 : k == 1 ? 11 : k == 2 ? 7 : 4);
    if (w > 1) {
      tft.drawRect(DOOR_X - w / 2, DOOR_Y - h / 2, w, h, c);
      tft.drawRect(DOOR_X - w / 2 + 1, DOOR_Y - h / 2 + 1, w - 2, h - 2, c);
    }
  }
}

// Big face on the Ready page: Claude Code's character up close, two block eyes
// that glance around and blink above the clock.
static const int16_t FACE_H = 172, EYE_W = 40, EYE_H = 88, EYE_Y = 36;
static const int16_t EYE_X[2] = {70, 210};

struct Eyes { int16_t gx, y, h; };   // sideways gaze, top edge, height
static Eyes s_eyes = {0, EYE_Y, EYE_H};
static int16_t s_gazeY = 0;

static void drawFace() {
  tft.fillRect(0, 0, 320, FACE_H, C_LABEL);
  for (int16_t x : EYE_X) tft.fillRect(x + s_eyes.gx, s_eyes.y, EYE_W, s_eyes.h, C_BG);
}

// Repaints the box around the old and new eye, each pixel once, so it never flickers.
static void moveEyes(const Eyes& n) {
  const Eyes o = s_eyes;
  s_eyes = n;
  const int16_t l = min(o.gx, n.gx), rEnd = max(o.gx, n.gx) + EYE_W;
  const int16_t top = min(o.y, n.y), bottom = max(o.y + o.h, n.y + n.h);
  tft.startWrite();
  for (int16_t x : EYE_X) {
    tft.fillRect(x + l, top, rEnd - l, n.y - top, C_LABEL);
    tft.fillRect(x + l, n.y, n.gx - l, n.h, C_LABEL);
    tft.fillRect(x + n.gx, n.y, EYE_W, n.h, C_BG);
    tft.fillRect(x + n.gx + EYE_W, n.y, rEnd - n.gx - EYE_W, n.h, C_LABEL);
    tft.fillRect(x + l, n.y + n.h, rEnd - l, bottom - n.y - n.h, C_LABEL);
  }
  tft.endWrite();
}

// Halfway to the target each step: a quick glance that settles softly.
static int16_t glide(int16_t from, int16_t to) {
  const int16_t d = to - from;
  return from + (d > 0 ? (d + 1) / 2 : (d - 1) / 2);
}

static void faceStep() {
  static const struct { uint16_t ms; int8_t gx, gy; } GAZE[] = {
    {0, 0, 0}, {1400, -34, 0}, {2800, -34, -16}, {3800, 34, -10},
    {5400, 34, 8}, {6600, 0, 18}, {8200, 0, 0}, {9600, -16, -14} };
  static const uint16_t BLINKS[] = {800, 1350, 3750, 6500, 8000, 8350};
  const uint16_t t = millis() % 11000;
  size_t g = 0;
  while (g + 1 < sizeof(GAZE) / sizeof(GAZE[0]) && t >= GAZE[g + 1].ms) g++;
  s_gazeY = glide(s_gazeY, GAZE[g].gy);
  Eyes n = { glide(s_eyes.gx, GAZE[g].gx), (int16_t)(EYE_Y + s_gazeY), EYE_H };
  for (uint16_t b : BLINKS)
    if (t >= b && t < b + 140) { n.y += 60; n.h = 8; break; }   // lids close low
  if (n.gx != s_eyes.gx || n.y != s_eyes.y || n.h != s_eyes.h) moveEyes(n);
}

void timepadTick() {
  static unsigned long last = 0;
  if (s_page == PG_NONE || millis() - last < 40) return;
  last = millis();
  s_tick++;
  switch (s_page) {
    case PG_PRINT:  if (s_running) { timelineStep(); nozzleStep(); } break;
    case PG_CLAUDE: barStep(s_bar[0]); barStep(s_bar[1]); break;
    case PG_DONE:   doorStep(); break;
    case PG_IDLE:   faceStep(); break;
    case PG_WAIT:   if (s_tick % 2 == 0) drawRing(160, 196, 18, 2, s_tick / 2); break;
    default: break;
  }
}

// ---- Print screen ---------------------------------------------------------
static const char* filamentName(const AmsState& a) {
  if (a.activeTray < AMS_MAX_TRAYS && a.trays[a.activeTray].present) return a.trays[a.activeTray].type;
  if (a.activeTray == 253) return a.ovTray.type;
  if (a.activeTray == 254 && a.vtPresent) return a.vtType;
  return "";
}

bool timepadDrawPrinting(PrinterSlot& p, bool force) {
  if (!landscape()) return false;
  const BambuState& s = p.state;
  static uint8_t lastPct = 255;
  const uint8_t pct = s.progress > 100 ? 100 : s.progress;

  if (force) {
    tft.fillScreen(C_BG);
    drawTabRule(false);
    tft.fillRect(10, 208, 300, 1, C_TRACK);
  }

  char b[48];
  field(F_NAME, p.config.name[0] ? p.config.name : "PRINTER", TP_BODY, 12, 4, 200, 21, 0, C_AMBER, force);
  field(F_STATE, stateBadgeText(s), TP_BODY, 216, 4, 92, 21, 2, stateBadgeColor(s), force);

  snprintf(b, sizeof(b), "%u%%", pct);
  field(F_PCT, b, TP_NUM, 10, 34, 136, 54, 0, C_AMBER, force);

  if (s.remainingMinutes > 0)
    snprintf(b, sizeof(b), "%uh %02um left", s.remainingMinutes / 60, s.remainingMinutes % 60);
  else
    strlcpy(b, "--", sizeof(b));
  field(F_LEFT, b, TP_LARGE, 148, 38, 162, 26, 2, C_AMBER, force);

  if (s.totalLayers > 0) snprintf(b, sizeof(b), "Layer %u/%u", s.layerNum, s.totalLayers);
  else                   strlcpy(b, "Layer --", sizeof(b));
  field(F_LAYER, b, TP_BODY, 148, 66, 162, 20, 2, C_LABEL, force);

  field(F_JOB, s.subtaskName, TP_BODY, 12, 91, 296, 20, 0, C_LABEL, force);

  s_pct = pct;
  s_running = s.gcodeStateId == GCODE_RUNNING;
  if (force || pct != lastPct) {
    drawTimeline(pct);
    lastPct = pct;
    s_spark = TL_X;
    s_brSpark = -30;
  }
  if (force) nozzleReset();

  field(F_FIL, filamentName(s.ams), TP_BODY, 12, 182, 222, 20, 0, C_LABEL, force);

  snprintf(b, sizeof(b), "Nozzle %d\xC2\xB0", (int)lroundf(s.nozzleTemp));
  field(F_NOZ, b, TP_BODY, 12, 214, 112, 20, 0, C_AMBER, force);
  snprintf(b, sizeof(b), "Bed %d\xC2\xB0", (int)lroundf(s.bedTemp));
  field(F_BED, b, TP_BODY, 128, 214, 84, 20, 1, C_AMBER, force);
  snprintf(b, sizeof(b), "Fan %u%%", s.coolingFanPct);
  field(F_FAN, b, TP_BODY, 220, 214, 88, 20, 2, C_AMBER, force);
  s_page = PG_PRINT;
  return true;
}

// ---- Ready page, also the sleep clock: the face above the time -------------
bool timepadDrawIdle(bool force) {
  if (!landscape()) return false;
  if (force) {
    tft.fillRect(0, FACE_H, 320, tft.height() - FACE_H, C_BG);
    drawFace();
  }
  const time_t now = time(nullptr);
  char b[16] = "--:--", day[8] = "", date[12] = "";
  if (now > (time_t)NTP_SYNCED_EPOCH) {
    struct tm t;
    localtime_r(&now, &t);
    int h = t.tm_hour;
    if (!netSettings.use24h) { h %= 12; if (h == 0) h = 12; }
    snprintf(b, sizeof(b), "%02d:%02d", h, t.tm_min);
    strftime(day, sizeof(day), "%a", &t);
    strftime(date, sizeof(date), "%e %b", &t);
  }
  field(F_CLOCK, b, TP_NUM, 14, 178, 184, 56, 0, C_AMBER, force);
  field(F_DAY, day, TP_LARGE, 210, 183, 92, 24, 2, C_LABEL, force);
  field(F_DATE, date, TP_LARGE, 210, 208, 92, 24, 2, C_LABEL, force);
  s_page = PG_IDLE;
  return true;
}

// ---- Done page: flashes for 10 s, then stays amber with the door glowing ---
bool timepadDrawFinished(PrinterSlot& p, bool force) {
  if (!landscape()) return false;
  static unsigned long started = 0;
  static bool lastInv = false;
  if (force) { started = millis(); s_doorOpen = 0; }
  s_page = PG_DONE;
  const unsigned long t = millis() - started;
  const bool inv = t < 10000 && ((t / 1000) & 1);
  if (!force && inv == lastInv) return true;
  lastInv = inv;
  const uint16_t bg = inv ? C_BG : C_AMBER, fg = inv ? C_AMBER : C_BG;
  s_doorBg = bg;
  s_doorFg = fg;
  char b[64];
  tft.fillScreen(bg);
  tft.drawRect(8, 8, 304, 224, fg);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(fg, bg);
  const int16_t cx = 208, w = 190;
  setFont(tft, TP_LARGE);
  tft.drawString("PRINT DONE", cx, 82);
  setFont(tft, TP_BODY);
  fitText(p.config.name, b, sizeof(b), w);
  tft.drawString(b, cx, 112);
  fitText(p.state.subtaskName, b, sizeof(b), w);
  tft.drawString(b, cx, 136);
  if (formatFinishClock(b, sizeof(b), p.state)) tft.drawString(b, cx, 160);
  return true;
}

// ---- Claude usage page ----------------------------------------------------
struct UsageWindow { int16_t pct; uint32_t reset; };
static UsageWindow s_5h = { -1, 0 }, s_7d = { -1, 0 };
static unsigned long s_usageMs = 0;
static bool s_usageSeen = false, s_claudeOpen = false;

// Last report, kept in flash so a restart does not empty the page.
struct SavedUsage { uint32_t version; UsageWindow h5, d7; uint32_t at; };
static SavedUsage s_saved = {};
static bool s_restored = false;   // showing a saved report, none received since boot

static uint32_t epochNow() {
  const time_t now = time(nullptr);
  return now > (time_t)NTP_SYNCED_EPOCH ? (uint32_t)now : 0;
}

static void loadUsage() {
  Preferences prefs;
  if (!prefs.begin("timepad", true)) return;   // nothing saved yet
  SavedUsage u = {};
  const bool ok = prefs.getBytesLength("usage") == sizeof(u) &&
                  prefs.getBytes("usage", &u, sizeof(u)) == sizeof(u) && u.version == 1 &&
                  u.h5.pct >= -1 && u.h5.pct <= 100 && u.d7.pct >= -1 && u.d7.pct <= 100;
  prefs.end();
  if (!ok) return;
  s_saved = u;
  s_5h = u.h5;
  s_7d = u.d7;
  s_usageSeen = s_restored = true;
}

// Writes only on a change, or every 10 min to keep the age right: flash wears.
static void saveUsage() {
  const uint32_t now = epochNow();
  const bool same = s_saved.version == 1 &&
                    s_saved.h5.pct == s_5h.pct && s_saved.h5.reset == s_5h.reset &&
                    s_saved.d7.pct == s_7d.pct && s_saved.d7.reset == s_7d.reset;
  if (same && (!now || (s_saved.at && now - s_saved.at < 600))) return;
  SavedUsage u = {};
  u.version = 1; u.h5 = s_5h; u.d7 = s_7d; u.at = now;
  Preferences prefs;
  if (!prefs.begin("timepad", false)) return;
  if (prefs.putBytes("usage", &u, sizeof(u)) == sizeof(u)) s_saved = u;
  prefs.end();
}

void timepadSetClaudeUsage(int p5, uint32_t r5, int p7, uint32_t r7) {
  if (p5 >= 0) s_5h = { (int16_t)(p5 > 100 ? 100 : p5), r5 };
  if (p7 >= 0) s_7d = { (int16_t)(p7 > 100 ? 100 : p7), r7 };
  if (p5 < 0 && p7 < 0) return;
  s_usageMs = millis();
  s_usageSeen = true;
  s_restored = false;
  saveUsage();
}

void timepadToggleClaude() { s_claudeOpen = !s_claudeOpen; }

bool timepadClaudeOn(int screen) {
  static int prev = -1;
  // A print that finishes while the page is open must still show PRINT DONE.
  if (screen == SCREEN_FINISHED && prev != SCREEN_FINISHED) s_claudeOpen = false;
  prev = screen;
  return s_claudeOpen && landscape() &&
         (screen == SCREEN_PRINTING || screen == SCREEN_IDLE ||
          screen == SCREEN_FINISHED || screen == SCREEN_CONNECTING_MQTT);
}

static void drawUsageRow(const UsageWindow& u, const char* label, int16_t y,
                         uint8_t fPct, uint8_t fReset, Bar& bar, bool force) {
  const time_t now = time(nullptr);
  const bool synced = now > (time_t)NTP_SYNCED_EPOCH;
  int pct = u.pct;
  if (pct >= 0 && synced && u.reset && (uint32_t)now >= u.reset) pct = 0;   // window rolled over
  const uint16_t color = pct >= 90 ? CLR_RED : C_AMBER;
  char b[40];
  if (force) {
    setFont(tft, TP_BODY);
    tft.setTextDatum(ML_DATUM);
    tft.setTextColor(C_LABEL, C_BG);
    tft.drawString(label, 14, y + 13);
    tft.drawRect(14, y + 30, 292, 18, C_AMBER);
  }
  if (pct < 0) strlcpy(b, "--", sizeof(b));
  else         snprintf(b, sizeof(b), "%d%% used", pct);
  field(fPct, b, TP_LARGE, 150, y, 156, 26, 2, color, force);

  const int16_t fill = pct < 0 ? 0 : 286 * pct / 100;
  if (force || fill != bar.fill || color != bar.color) {
    tft.fillRect(17, y + 33, 286, 12, C_BG);
    if (fill > 0) tft.fillRect(17, y + 33, fill, 12, color);
    bar = { (int16_t)(y + 33), fill, 0, color };
  }

  b[0] = '\0';
  if (pct >= 0 && synced && u.reset > (uint32_t)now) {
    const uint32_t m = (u.reset - (uint32_t)now + 59) / 60;
    if (m >= 1440) snprintf(b, sizeof(b), "Resets in %ud %uh", (unsigned)(m / 1440), (unsigned)(m % 1440 / 60));
    else           snprintf(b, sizeof(b), "Resets in %uh %02um", (unsigned)(m / 60), (unsigned)(m % 60));
  }
  field(fReset, b, TP_BODY, 14, y + 53, 292, 20, 0, C_LABEL, force);
}

void timepadDrawClaude(bool force) {
  static bool lastSeen = false;
  s_page = s_usageSeen ? PG_CLAUDE : PG_WAIT;
  if (s_usageSeen != lastSeen) { lastSeen = s_usageSeen; force = true; }
  if (force) {
    tft.fillScreen(C_BG);
    drawTabRule(true);
    setFont(tft, TP_BODY);
    tft.setTextDatum(ML_DATUM);
    tft.setTextColor(C_AMBER, C_BG);
    tft.drawString("CLAUDE", 12, 14);
  }
  char b[40];
  if (!s_usageSeen) {
    if (!force) return;
    tft.setTextDatum(MC_DATUM);
    setFont(tft, TP_LARGE);
    tft.drawString("No usage data yet", 160, 78);
    setFont(tft, TP_BODY);
    tft.setTextColor(C_LABEL, C_BG);
    tft.drawString("Use Claude Code on your PC", 160, 110);
    snprintf(b, sizeof(b), "TimePad IP: %s", WiFi.localIP().toString().c_str());
    tft.drawString(b, 160, 134);
    return;
  }
  unsigned long mins = (millis() - s_usageMs) / 60000UL;
  bool ageKnown = true;
  if (s_restored) {   // age of a saved report needs the real clock
    const uint32_t now = epochNow();
    ageKnown = now && s_saved.at && now >= s_saved.at;
    if (ageKnown) mins = (now - s_saved.at) / 60;
  }
  if (!ageKnown)        strlcpy(b, "saved", sizeof(b));
  else if (mins < 1)    strlcpy(b, "just now", sizeof(b));
  else if (mins < 60)   snprintf(b, sizeof(b), "%lum ago", mins);
  else if (mins < 2880) snprintf(b, sizeof(b), "%luh ago", mins / 60);
  else                  snprintf(b, sizeof(b), "%lud ago", mins / 1440);
  field(F_AGE, b, TP_BODY, 170, 4, 138, 21, 2, C_LABEL, force);
  drawUsageRow(s_5h, "5-hour limit", 48, F_5H, F_5H_RESET, s_bar[0], force);
  drawUsageRow(s_7d, "Weekly limit", 142, F_7D, F_7D_RESET, s_bar[1], force);
}
#endif // TIMEPAD_UI
