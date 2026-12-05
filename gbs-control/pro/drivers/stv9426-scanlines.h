// OSD scanlines: the STV9426 draws a dark line on one output line of every source line, over the picture
// (pure, host-testable). The chip has no alpha: FBLK switches the VGA output (U13, TS5V330) between the scaler and
// the OSD per pixel, so the two looks are black pixels on every other OSD pixel of the line (fine pseudo-dither,
// about half as dark) or on all of them (solid).
//
// The STV9426 counts the scaler's own output lines (it runs on HS_OUT / VS_OUT), and a character strip CH <= 18
// lines high shows the middle CH slices of its characters, one per line, no interpolation (measured on a PRO,
// 2026-12-04: CH 16 shows slices 1..16; the datasheet's slice formula of register 3FF2 does not hold below 18). So
// one user character dark on lines (period - 1, 2 * period - 1, ...) of a strip CH lines high (the largest multiple
// of the period <= 18), repeated across the line and down the screen, darkens the same line of every source line
// when the scaler gives each source line exactly `period` output lines.
//
// While the menu is closed the overlay borrows the menu's RAM (the menu rewrites it on power-on):
//   0x000-0x0FF descriptor table (page 0): a spacing strip, then character strips that all show one code row
//   0x10A-0x12F the character (UDC number 7)
//   0x130-0x1AD the code row: 62 cells + end of line
// The menu's text from 0x1D2 is left alone.
#pragma once
#include <stdint.h>

namespace stv {
enum ScanMode : uint8_t { SCAN_OFF = 0, SCAN_DITHER = 1, SCAN_SOLID = 2 };
const uint16_t kScanTableAddr = 0x000;
const uint8_t kScanTableSlots = 128;
const uint8_t kScanChar = 7;                         // UDC number: RAM 38 x 7 = 0x10A
const uint16_t kScanCharAddr = 38 * kScanChar;
const uint16_t kScanRowAddr = 0x130;
const uint8_t kScanRowCells = 62;                    // more than a line holds at LD 63: the line end cuts them
const uint8_t kScanRowBytes = (kScanRowCells + 1) * 2;
const uint8_t kScanMinPeriod = 2, kScanMaxPeriod = 9;

uint8_t scanStripHeight(uint8_t period);             // the largest multiple of period <= 18
uint8_t scanSlice(uint8_t line, uint8_t ch);         // the slice the chip shows on line `line` of a CH-line strip
void scanChar(uint8_t mode, uint8_t period, uint8_t out[38]);   // the character: 19 slices x 12 bits, low byte first
void scanRow(uint8_t out[kScanRowBytes]);            // the character in every cell, transparent background, then end
// Descriptors: a spacing strip of `top` lines (1..255) from the vertical sync, then character strips for `lines`
// output lines, the rest spacing. false: bad arguments
bool scanDescriptors(uint8_t top, uint8_t ch, uint16_t lines, uint8_t out[kScanTableSlots * 2]);

// The period from the scaler: output lines per source line = 1024 / VDS_VSCALE per memory line, x2 for a 15 kHz
// source (240p / 288p / a 480i field: two memory lines per source line). 0 unless it is exactly a whole number
// 2..9: otherwise the lines drift through the picture
uint8_t scanPeriod(uint16_t vscale, bool lineDoubled);
// Lines from the vertical sync to the first strip: the picture's first line plus the user's position (0..7, taken
// modulo the period; 0 = the line the first strip's last line falls on), kept within 1..255
uint8_t scanTop(uint16_t firstLine, uint8_t period, uint8_t position);
}
