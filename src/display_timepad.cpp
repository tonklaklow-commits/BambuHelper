#include "display_timepad.h"

#if TIMEPAD_UI
#include <math.h>
#include "display_ui.h"
#include "fonts.h"
#include "settings.h"

// ---- Look: change these to restyle ----------------------------------------
static const uint16_t C_BG    = 0x1860;  // #1C0D02
static const uint16_t C_AMBER = 0xFD26;  // #FFA632
static const uint16_t C_DIM   = 0xBBC4;  // #B97A24
static const uint16_t C_TRACK = 0x3901;  // #3A2208

static bool landscape() { return tft.width() >= 320 && tft.height() >= 240; }

// ---- Text fields: repaint only when the text changes ----------------------
enum { F_NAME, F_STATE, F_PCT, F_LEFT, F_JOB, F_LAYER, F_FIL, F_NOZ, F_BED, F_FAN, F_COUNT };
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

// ---- Boot -----------------------------------------------------------------
static const int16_t BAR_W = 200;
static int s_bootStep = -1;

void timepadBootBegin() {
  s_bootStep = -1;
  const int16_t cx = tft.width() / 2, h = tft.height();
  tft.fillScreen(C_BG);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(C_AMBER, C_BG);
  setFont(tft, FONT_LARGE);
  tft.drawString("TIMEPAD", cx, h / 2 + 34);
  setFont(tft, FONT_SMALL);
  tft.setTextColor(C_DIM, C_BG);
  tft.drawString("Aligning timeline", cx, h / 2 + 88);
  tft.drawRect(cx - BAR_W / 2 - 3, h / 2 + 58, BAR_W + 6, 14, C_AMBER);
  timepadBootTick(TIMEPAD_BOOT_MS);
}

void timepadBootTick(unsigned long msLeft) {
  if (msLeft > TIMEPAD_BOOT_MS) msLeft = TIMEPAD_BOOT_MS;
  const int step = (int)((TIMEPAD_BOOT_MS - msLeft) / 75);
  if (step == s_bootStep) return;
  s_bootStep = step;
  const int16_t cx = tft.width() / 2, cy = tft.height() / 2 - 38;
  // Ring of 12 dots with a bright three-dot head running round it.
  for (int i = 0; i < 12; i++) {
    const float a = i * 0.5236f - 1.5708f;
    const int behind = ((step - i) % 12 + 12) % 12;
    const uint16_t c = behind < 3 ? C_AMBER : behind < 6 ? C_DIM : C_TRACK;
    tft.fillCircle(cx + lroundf(42 * cosf(a)), cy + lroundf(42 * sinf(a)), 5, c);
  }
  const int16_t w = (int16_t)((TIMEPAD_BOOT_MS - msLeft) * BAR_W / TIMEPAD_BOOT_MS);
  if (w > 0) tft.fillRect(cx - BAR_W / 2, tft.height() / 2 + 61, w, 8, C_AMBER);
}

// ---- Timeline -------------------------------------------------------------
static const int16_t TL_X = 16, TL_W = 288, TL_Y = 144, TL_TOP = 114, TL_H = 60;

struct Branch { uint8_t startPct; int8_t dir; };
static const Branch BRANCHES[] = { {18, -1}, {40, 1}, {62, -1} };

static int16_t pctX(uint8_t pct) { return TL_X + (int32_t)TL_W * pct / 100; }

// A branch leaves the main line, eases out over 16% and runs on for 8%.
static void drawBranch(const Branch& b, uint8_t pct) {
  const uint16_t c = pct >= b.startPct ? C_DIM : C_TRACK;
  const int16_t x0 = pctX(b.startPct), bend = TL_W * 16 / 100, run = TL_W * 8 / 100;
  int16_t prevY = TL_Y;
  for (int16_t i = 0; i <= bend + run; i++) {
    float t = i >= bend ? 1.0f : (float)i / bend;
    t = t * t * (3 - 2 * t);
    const int16_t y = TL_Y + lroundf(b.dir * 22 * t);
    const int16_t top = y < prevY ? y : prevY;
    tft.fillRect(x0 + i, top - 1, 2, abs(y - prevY) + 3, c);
    prevY = y;
  }
  tft.fillCircle(x0 + bend + run, prevY, 3, c);
}

static void drawTimeline(uint8_t pct) {
  tft.fillRect(0, TL_TOP, 320, TL_H, C_BG);
  for (const Branch& b : BRANCHES) drawBranch(b, pct);
  const int16_t x = pctX(pct);
  tft.fillRect(TL_X, TL_Y - 1, TL_W, 3, C_TRACK);
  if (x > TL_X) tft.fillRect(TL_X, TL_Y - 2, x - TL_X, 5, C_AMBER);
  tft.fillCircle(x, TL_Y, 9, C_BG);
  tft.fillCircle(x, TL_Y, 7, C_AMBER);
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
    tft.fillRect(10, 27, 300, 2, C_AMBER);
    tft.fillRect(10, 208, 300, 1, C_TRACK);
  }

  char b[48];
  field(F_NAME, p.config.name[0] ? p.config.name : "PRINTER", FONT_BODY, 12, 4, 190, 21, 0, C_AMBER, force);
  field(F_STATE, stateBadgeText(s), FONT_BODY, 206, 4, 102, 21, 2, stateBadgeColor(s), force);

  snprintf(b, sizeof(b), "%u", pct);
  if (force) {
    setFont(tft, FONT_LARGE);
    tft.setTextDatum(ML_DATUM);
    tft.setTextColor(C_AMBER, C_BG);
    tft.drawString("%", 118, 72);
  }
  field(F_PCT, b, FONT_7SEG, 12, 36, 100, 50, 2, C_AMBER, force);

  if (s.remainingMinutes > 0)
    snprintf(b, sizeof(b), "%uh %02um left", s.remainingMinutes / 60, s.remainingMinutes % 60);
  else
    strlcpy(b, "--", sizeof(b));
  field(F_LEFT, b, FONT_LARGE, 150, 40, 158, 26, 2, C_AMBER, force);

  if (s.totalLayers > 0) snprintf(b, sizeof(b), "Layer %u/%u", s.layerNum, s.totalLayers);
  else                   strlcpy(b, "Layer --", sizeof(b));
  field(F_LAYER, b, FONT_BODY, 150, 66, 158, 20, 2, C_DIM, force);

  field(F_JOB, s.subtaskName, FONT_BODY, 12, 91, 296, 20, 0, C_DIM, force);

  if (force || pct != lastPct) { drawTimeline(pct); lastPct = pct; }

  const char* fil = filamentName(s.ams);
  if (fil[0]) snprintf(b, sizeof(b), "Filament %s", fil);
  else        b[0] = '\0';
  field(F_FIL, b, FONT_BODY, 12, 182, 296, 20, 0, C_DIM, force);

  snprintf(b, sizeof(b), "Nozzle %d/%d", (int)lroundf(s.nozzleTemp), (int)lroundf(s.nozzleTarget));
  field(F_NOZ, b, FONT_BODY, 12, 214, 122, 20, 0, C_AMBER, force);
  snprintf(b, sizeof(b), "Bed %d/%d", (int)lroundf(s.bedTemp), (int)lroundf(s.bedTarget));
  field(F_BED, b, FONT_BODY, 136, 214, 94, 20, 1, C_AMBER, force);
  snprintf(b, sizeof(b), "Fan %u%%", s.coolingFanPct);
  field(F_FAN, b, FONT_BODY, 232, 214, 76, 20, 2, C_AMBER, force);
  return true;
}

// ---- Done screen: flashes for 10 s, then stays solid amber ----------------
bool timepadDrawFinished(PrinterSlot& p, bool force) {
  if (!landscape()) return false;
  static unsigned long started = 0;
  static bool lastInv = false;
  if (force) started = millis();
  const unsigned long t = millis() - started;
  const bool inv = t < 10000 && ((t / 700) & 1);
  if (!force && inv == lastInv) return true;
  lastInv = inv;
  const uint16_t bg = inv ? C_BG : C_AMBER, fg = inv ? C_AMBER : C_BG;
  char b[64];
  tft.fillScreen(bg);
  tft.drawRect(8, 8, 304, 224, fg);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(fg, bg);
  setFont(tft, FONT_LARGE);
  tft.drawString("PRINT DONE", 160, 84);
  fitText(p.config.name, b, sizeof(b), 280);
  tft.drawString(b, 160, 116);
  setFont(tft, FONT_BODY);
  fitText(p.state.subtaskName, b, sizeof(b), 280);
  tft.drawString(b, 160, 148);
  if (formatFinishClock(b, sizeof(b), p.state)) tft.drawString(b, 160, 174);
  return true;
}
#endif // TIMEPAD_UI
