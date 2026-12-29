#pragma once

#include <cstdint>
#include <string>

#include "display/Framebuffer.h"
#include "modem/ModemStatus.h"

namespace fdve {

// Draws the status screen for a 128x64 display. It only depends on
// ModemStatus and Framebuffer, so the layout can be worked on and tested
// without a display attached.
//
//   +--------------------------------+
//   | RX                      VK5DGR |   rows 0-15: state, callsign (heard in RX, own in TX)
//   |--------------------------------|   colour change on two-colour displays
//   | RADEV2          12 dB          |   SNR, large; an inverted "TX" band when transmitting
//   | SYNC                           |
//   | AF  [=============|     ]      |   level from the radio (microphone when transmitting)
//   +--------------------------------+
//
// The top 16 rows form a self-contained header and row 16 stays empty, so the
// layout also works on two-colour OLEDs (16 rows yellow, 48 rows blue).
//
// A callsign longer than the 8 characters that fit in the header scrolls
// through, one character at a time. timeMs is a running clock in
// milliseconds that drives the scrolling; any monotonic value works.
void renderStatusScreen(const ModemStatus& status, Framebuffer& fb, uint64_t timeMs = 0);

// The part of a callsign shown at time timeMs: the whole callsign when it
// fits in "width" characters, otherwise a window that pauses at the start,
// moves one character every kScrollStepMs, and pauses at the end.
std::string scrollWindow(const std::string& text, size_t width, uint64_t timeMs);
inline constexpr uint64_t kScrollStepMs = 400;
inline constexpr uint64_t kScrollPauseMs = 1600;

// Shown for a moment while the knob changes the headphone volume.
void renderVolumeScreen(int percent, Framebuffer& fb);

// The level the bar shows, as 0.0 to 1.0 of its length: the radio's audio
// while receiving, the microphone while transmitting, over -60 to 0 dBFS.
// Other indicators (LEDs around a knob) use it to show the same thing.
float statusLevelFraction(const ModemStatus& status);

} // namespace fdve
