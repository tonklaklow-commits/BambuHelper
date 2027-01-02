#ifndef DISPLAY_TIMEPAD_H
#define DISPLAY_TIMEPAD_H

// TimePad skin: amber boot screen, branching-timeline print screen and a
// flashing "print done" screen. Built only with -D TIMEPAD_UI=1 (see
// boards/timepad_cyd.ini). Landscape 320x240 only: in portrait each draw
// returns false and the stock BambuHelper screen is used instead.

#include "bambu_state.h"

#if TIMEPAD_UI
static const unsigned long TIMEPAD_BOOT_MS = 3000;
void timepadBootBegin();
void timepadBootTick(unsigned long msLeft);
bool timepadDrawPrinting(PrinterSlot& p, bool force);
bool timepadDrawFinished(PrinterSlot& p, bool force);
bool timepadDrawIdle(bool force);   // Ready page and sleep clock
// Animation. FrameBegin runs before each screen draw; the draws above re-arm
// the page they paint. Tick runs every loop and paints only small moving parts.
void timepadFrameBegin();
void timepadTick();

// Claude usage page. Values are pushed over Wi-Fi by timepad-usage.ps1.
// pct -1 = not reported (keeps the last value); resetEpoch 0 = unknown.
void timepadSetClaudeUsage(int fiveHourPct, uint32_t fiveHourReset,
                           int weekPct, uint32_t weekReset);
void timepadToggleClaude();
// Page is open and `screen` (a ScreenState) is one it may cover.
bool timepadClaudeOn(int screen);
void timepadDrawClaude(bool force);
#else
inline bool timepadDrawIdle(bool) { return false; }
inline void timepadFrameBegin() {}
inline void timepadTick() {}
inline bool timepadClaudeOn(int) { return false; }
inline void timepadDrawClaude(bool) {}
inline bool timepadDrawPrinting(PrinterSlot&, bool) { return false; }
inline bool timepadDrawFinished(PrinterSlot&, bool) { return false; }
#endif

#endif
