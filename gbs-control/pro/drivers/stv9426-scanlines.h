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
// Beam: the solid line with a light dither line on each side (one OSD pixel in four, the same pixels on both sides),
// so the dark gap between source lines fades on both sides as a CRT beam does (the TV5725 scanlines darken one side
// only). 50 % sides in opposite phases measured half the picture's light and a woven texture; 25 % in one phase keeps
// about 62 % and lines the dots up
const uint16_t kBeamSide = 0x888;
enum ScanMode : uint8_t { SCAN_OFF = 0, SCAN_DITHER = 1, SCAN_SOLID = 2, SCAN_BEAM = 3 };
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

// Drift: a scale close to a whole number of lines but not exactly one. 1200 lines from 240p is VSCALE 410 for 409.6:
// 4.995 output lines per source line, so one source line in about 200 gets 4 lines instead of 5. The lines are
// followed instead of drawn at a fixed period: source lines go in blocks of k, one strip CH = k x P - 1 lines high
// each (P the nearest whole period), with a spacing strip after it for what is left to the next block (0, 1 or 2
// lines). The dark lines of a block are at the source lines' own end lines, so a block with a short or long source
// line gets its own character: at most kDriftMaxPatterns of them per screen. The table is longer than the exact
// case's, so the drift layout uses more of the RAM (the menu writes all of it again on power-on):
//   0x000-0x14F descriptor table (page 0, kDriftSlots)
//   0x156-0x1C7 the characters (UDC 9..11)
//   0x1C8-      the code rows, (cells + 1) x 2 bytes each, one per character
const uint8_t kDriftSlots = 168;
const uint8_t kDriftFirstChar = 9;
const uint8_t kDriftMaxPatterns = 3;
const uint8_t kDriftMaxK = 3;
const uint16_t kDriftRowAddr = 0x1C8;
const uint8_t kDriftMaxCells = 63;
// Where a source line ends within its last output line (x 65536). Measured on a PRO at 1200 lines (VSCALE 410,
// 2026-12-05): the edges between source lines sit at 4.39..4.43 + 4.995 x i lines (circular fit, 0.007 spread over
// 12 frames, the same after three preset loads), so 4.41 + 1 - 4.995 = 0.41; 0.40 put the slip where the captures
// had it (96 % of the lines on their last output line at 0.445, all misses just before the slip)
uint32_t const kDriftPhase16 = 26214;

uint32_t scanRate16(uint16_t vscale, bool lineDoubled);   // output lines per source line x 65536, 0 if bypassed
struct ScanDrift {
    uint8_t period, k, ch, patterns;
    uint8_t off[kDriftMaxPatterns][kDriftMaxK];   // a pattern's dark lines from its strip's first line
    uint8_t dark[kDriftMaxPatterns];              // how many (k; fewer in no pattern today)
    uint8_t slots;                                // descriptors used before the filler
    uint8_t desc[kDriftSlots * 2];
};
inline uint16_t scanDriftRowAddr(uint8_t pattern, uint8_t cells) {
    return (uint16_t)(kDriftRowAddr + pattern * (cells + 1) * 2);
}
// rate16 within 2 % of a whole period 4..7; top: lines from the vertical sync to the picture's first line plus the
// position; lines: picture lines to cover; cells: cells per code row. false: not followable (too far from a whole
// period, more characters or descriptors than there is room for)
bool scanDriftPlan(uint32_t rate16, uint32_t phase16, uint16_t top, uint16_t lines, uint8_t cells, ScanDrift& out);
void scanDriftChar(uint8_t mode, const uint8_t* off, uint8_t n, uint8_t ch, uint8_t out[38]);
void scanDriftRow(uint8_t charNum, uint8_t cells, uint8_t* out);   // (cells + 1) x 2 bytes
}
