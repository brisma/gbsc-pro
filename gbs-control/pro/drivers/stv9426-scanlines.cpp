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
    if (mode == SCAN_BEAM) {
        // with CH a multiple of the period, line 0 of a strip follows the previous strip's last (dark) line
        for (uint8_t n = 0; n < ch; n++) {
            const uint8_t r = n % period;
            uint16_t bits = 0;
            if (r == period - 1) bits = 0xFFF;                     // the line between source lines
            else if (r == 0 || r == period - 2) bits = kBeamSide;  // the lines after and before it
            if (!bits) continue;
            const uint8_t s = scanSlice(n, ch);
            out[2 * s] = (uint8_t)(bits & 0xFF);
            out[2 * s + 1] = (uint8_t)(bits >> 8);
        }
        return;
    }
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

uint32_t scanRate16(uint16_t vscale, bool lineDoubled) {
    if (!vscale || vscale >= 1024) return 0;
    return (uint32_t)(((uint64_t)1024 * (lineDoubled ? 2 : 1) << 16) / vscale);
}

static void putDark(uint8_t mode, uint8_t n, uint8_t ch, uint8_t idx, uint8_t out[38]) {
    const uint16_t bits = (mode == SCAN_SOLID || mode == SCAN_BEAM) ? 0xFFF : (idx & 1) ? 0x555 : 0xAAA;
    const uint8_t s = scanSlice(n, ch);
    out[2 * s] = (uint8_t)(bits & 0xFF);
    out[2 * s + 1] = (uint8_t)(bits >> 8);
}

void scanDriftChar(uint8_t mode, const uint8_t* off, uint8_t n, uint8_t ch, uint8_t out[38]) {
    memset(out, 0, 38);
    if (mode == SCAN_OFF) return;
    for (uint8_t i = 0; i < n; i++) {
        if (off[i] >= ch) continue;
        if (mode == SCAN_BEAM) {                      // the dither lines that fall inside this strip
            for (int8_t side = -1; side <= 1; side += 2) {
                const int16_t n = (int16_t)off[i] + side;
                if (n < 0 || n >= ch) continue;
                const uint8_t s = scanSlice((uint8_t)n, ch);
                out[2 * s] = (uint8_t)(kBeamSide & 0xFF);
                out[2 * s + 1] = (uint8_t)(kBeamSide >> 8);
            }
        }
        putDark(mode, off[i], ch, i, out);
    }
}

void scanDriftRow(uint8_t charNum, uint8_t cells, uint8_t* out) {
    for (uint8_t c = 0; c < cells; c++) {
        out[2 * c] = kAttr;
        out[2 * c + 1] = (uint8_t)(0x80 | charNum);
    }
    out[2 * cells] = 0x00;
    out[2 * cells + 1] = kEndOfLine;
}

// the last output line of source line i, from the picture's first line
static int32_t endLine(uint32_t rate16, uint32_t phase16, uint32_t i) {
    return (int32_t)(((uint64_t)phase16 + (uint64_t)(i + 1) * rate16) >> 16) - 1;
}

bool scanDriftPlan(uint32_t rate16, uint32_t phase16, uint16_t top, uint16_t lines, uint8_t cells, ScanDrift& out) {
    memset(&out, 0, sizeof(out));
    const uint8_t p = (uint8_t)((rate16 + 32768) >> 16);
    if (p < 4 || p > 7 || cells == 0 || cells > kDriftMaxCells) return false;
    const int32_t err = (int32_t)rate16 - ((int32_t)p << 16);
    if ((err < 0 ? -err : err) * 50 > ((int32_t)p << 16)) return false;   // within 2 %: one slip in 50+ lines
    uint8_t k = kDriftMaxK;                       // dark offsets up to (k - 1) x (p + 1) within CH = k x p - 1 <= 18
    while (k > 1 && (k * p - 1 > 18 || (k - 1) * (p + 1) > k * p - 2)) k--;
    out.period = p;
    out.k = k;
    out.ch = (uint8_t)(k * p - 1);
    const uint32_t n = (uint32_t)(((uint64_t)lines << 16) / rate16) + 2;   // source lines to cover
    const int32_t first = (int32_t)top + endLine(rate16, phase16, 0);
    if (first < 1 || first > 255) return false;
    uint8_t slot = 0;
    auto put = [&](uint16_t v) {
        out.desc[2 * slot] = (uint8_t)(v & 0xFF);
        out.desc[2 * slot + 1] = (uint8_t)(v >> 8);
        slot++;
    };
    put((uint16_t)first);
    for (uint32_t j = 0; j + k <= n; j += k) {
        const int32_t e0 = endLine(rate16, phase16, j);
        uint8_t off[kDriftMaxK];
        for (uint8_t t = 0; t < k; t++) off[t] = (uint8_t)(endLine(rate16, phase16, j + t) - e0);
        uint8_t pat = 0xFF;
        for (uint8_t q = 0; q < out.patterns; q++)
            if (!memcmp(out.off[q], off, k)) { pat = q; break; }
        if (pat == 0xFF) {
            if (out.patterns == kDriftMaxPatterns) return false;
            pat = out.patterns++;
            memcpy(out.off[pat], off, k);
            out.dark[pat] = k;
        }
        const int32_t gap = endLine(rate16, phase16, j + k) - e0 - out.ch;   // lines left before the next block
        if (gap < 0 || gap > 255 || slot + 2 > kDriftSlots - 1) return false;
        put((uint16_t)(0x8000 | 0x4000 | (scanDriftRowAddr(pat, cells) & 0x3FE)));
        if (gap) put((uint16_t)gap);
    }
    out.slots = slot;
    while (slot < kDriftSlots) put(255);            // spacing to the next vertical sync
    return true;
}
}
