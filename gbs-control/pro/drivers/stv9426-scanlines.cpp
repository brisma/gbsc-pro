#include <string.h>
#include "stv9426-scanlines.h"

namespace stv {
static const uint8_t kAttr = 0x80;                   // BK3 = 1, BK1 = 0: transparent background; foreground black
static const uint8_t kEndOfLine = 0xFF;              // character number > 63

uint8_t scanStripHeight(uint8_t period) {
    if (period < kScanMinPeriod || period > kScanMaxPeriod) return 0;
    return (uint8_t)((18 / period) * period);
}

uint8_t scanSlice(uint8_t line, uint8_t ch) { return (uint8_t)(line + (18 - ch) / 2); }

void scanChar(uint8_t mode, uint8_t period, uint8_t out[38]) {
    memset(out, 0, 38);
    const uint8_t ch = scanStripHeight(period);
    if (mode == SCAN_OFF || !ch) return;
    uint8_t dark = 0;
    for (uint8_t n = 0; n < ch; n++) {
        if (n % period != period - 1) continue;
        // pseudo-dither: every other OSD pixel, the phase alternating from one dark line to the next (a diagonal
        // mesh, not columns)
        const uint16_t bits = mode == SCAN_SOLID ? 0xFFF : (dark & 1) ? 0x555 : 0xAAA;
        const uint8_t s = scanSlice(n, ch);
        out[2 * s] = (uint8_t)(bits & 0xFF);
        out[2 * s + 1] = (uint8_t)(bits >> 8);
        dark++;
    }
}

void scanRow(uint8_t out[kScanRowBytes]) {
    for (uint8_t c = 0; c < kScanRowCells; c++) {
        out[2 * c] = kAttr;
        out[2 * c + 1] = (uint8_t)(0x80 | kScanChar);   // SET = 1: a user character
    }
    out[2 * kScanRowCells] = 0x00;
    out[2 * kScanRowCells + 1] = kEndOfLine;
}

bool scanDescriptors(uint8_t top, uint8_t ch, uint16_t lines, uint8_t out[kScanTableSlots * 2]) {
    if (!top || !ch || ch > 18) return false;
    const uint16_t strips = (uint16_t)((lines + ch - 1) / ch);
    if (strips + 1 > kScanTableSlots) return false;
    const uint16_t charDesc = (uint16_t)(0x8000 | 0x4000 | (kScanRowAddr & 0x3FE));   // character strip, DE = 1
    for (uint8_t i = 0; i < kScanTableSlots; i++) {
        uint16_t v = 255;                             // spacing to the next vertical sync
        if (i == 0) v = top;
        else if (i <= strips) v = charDesc;
        out[2 * i] = (uint8_t)(v & 0xFF);
        out[2 * i + 1] = (uint8_t)(v >> 8);
    }
    return true;
}

uint8_t scanPeriod(uint16_t vscale, bool lineDoubled) {
    if (!vscale || vscale >= 1024) return lineDoubled && vscale == 1024 ? 2 : 0;
    const uint32_t num = (uint32_t)1024 * (lineDoubled ? 2 : 1);
    const uint8_t p = (uint8_t)((num + vscale / 2) / vscale);
    if (p < kScanMinPeriod || p > kScanMaxPeriod) return 0;
    // exact only: any error moves the lines through the picture by one line every 1 / error lines (1200 lines from
    // 240 is VSCALE 410 for 409.6: about a line from top to bottom); 512 (960 lines, 1080 integer) is exact
    return (uint32_t)p * vscale == num ? p : 0;
}

uint8_t scanTop(uint16_t firstLine, uint8_t period, uint8_t position) {
    if (!period) return 1;
    uint16_t t = (uint16_t)(firstLine + position % period);
    while (t > 255) t = (uint16_t)(t - period);
    return (uint8_t)(t ? t : period);
}
}
