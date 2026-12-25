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
#else
inline bool timepadDrawPrinting(PrinterSlot&, bool) { return false; }
inline bool timepadDrawFinished(PrinterSlot&, bool) { return false; }
#endif

#endif
