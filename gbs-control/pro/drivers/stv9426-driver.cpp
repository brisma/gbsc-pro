#include <stdio.h>
#include "../util/pgm.h"
#include <string.h>
#include <new>
#include "stv9426-driver.h"
#include "stv9426-udc.h"
using namespace stv;

static const uint8_t kDisplayOn = 0x80 | kPageP, kDisplayOff = kPageP;   // 0x3FF3: OSD bit + page P[8:6]

static bool sameLayout(const Layout& a, const Layout& b) {
    if (a.count != b.count) return false;
    for (uint8_t i = 0; i < a.count; i++)
        if (a.strips[i].kind != b.strips[i].kind || a.strips[i].arg != b.strips[i].arg ||
            a.strips[i].zoom != b.strips[i].zoom)
            return false;
    return true;
}

Stv9426::Stv9426(OsdBus& bus) : bus_(bus) { layout_.count = 0; forgetGlyphs(); }

void Stv9426::reg(uint8_t n, uint8_t v) { bus_.write((uint16_t)(0x3FF0 + n), &v, 1); }

void Stv9426::begin(uint32_t xtalHz) {
    xtal_ = xtalHz;
    fm_ = stvFm(xtalHz);
    out_ = OUT_480P;
    fh_ = 0;
    t_ = stvTimingFor(out_, xtal_);
    powered_ = wantOn_ = override_ = displayPending_ = false;
    reg(3, kDisplayOff);
    displayOn_ = false;
    reg(7, fm_);
    reg(4, STV_LOCK_TC);                  // PLL time constants valid for LD 32..63 (datasheet Table 2)
    reg(5, STV_CAPTURE_TC);
    reg(0, STV_LD_IDLE);
    reg(6, stvPp(fm_, xtal_, STV_LD_IDLE, lineHz()));
    reg(1, t_.dd);
    reg(2, STV_CH_COMPAT);
    forgetGlyphs();                       // glyphs are uploaded when a screen first uses them
    layout_.count = 0;                    // force the descriptor write
    setLayout(compatLayout(), STV_CH_COMPAT);
    shadow_.reset();
    for (uint8_t r = 0; r < 3; r++) shadow_.setWidth(r, 28);
    shadow_.flush(bus_);
}

void Stv9426::writeActiveTiming() {
    uint8_t ld = override_ ? ovLd_ : t_.ld;
    reg(0, ld);
    reg(6, stvPp(fm_, xtal_, ld, lineHz()));
    ddWritten_ = dd();
    reg(1, ddWritten_);
    reg(2, override_ ? ovCh_ : ch_);
}

uint8_t Stv9426::dd() const {
    if (override_) return ovDd_;
    int v = stvDdForWindow(t_.ld, win_, align_, 0);
    return (uint8_t)(v > 255 ? 255 : v);
}

// A DD change moves the whole panel: blank it until the next flush, like a layout change (no sideways jump of
// the old screen before the new one is drawn)
void Stv9426::applyDd() {
    if (!powered_) return;
    uint8_t v = dd();
    if (v == ddWritten_) return;
    if (displayOn_) {
        reg(3, kDisplayOff);
        displayOn_ = false;
        displayPending_ = true;
        displayAt_ = lastService_;
    }
    reg(1, v);
    ddWritten_ = v;
}

void Stv9426::setWindow(const StvWindow& w) {
    bool same = w.valid == win_.valid && w.htotal == win_.htotal && w.hsSp == win_.hsSp && w.act0 == win_.act0 &&
                w.act1 == win_.act1;
    const uint8_t ld = scanLd();
    win_ = w;
    if (!same) applyDd();
    if (scanShown_ && scanLd() != ld) scanShown_ = false;   // service() draws them again on the new line
}

// A line's OSD dots on the same scaler pixel columns: the LD whose OSD pixel is nearest a whole number of them (the
// TV5725 counts VDS_HSYNC_RST + 1 pixels a line). The menu keeps the output's own LD
uint8_t Stv9426::scanLd() const {
    const uint16_t clocks = win_.valid && win_.htotal ? (uint16_t)(win_.htotal + 1) : 0;
    return stvLdAligned(lineHz(), xtal_, fm_, clocks);
}

void Stv9426::setHAlign(uint8_t align) {
    if (align == align_) return;
    align_ = align;
    applyDd();
}

void Stv9426::setOutput(StvOutStd s, uint32_t fhHz, uint16_t activeLines, uint16_t firstLine) {
    out_ = s;
    fh_ = fhHz;
    active_ = activeLines;
    first_ = firstLine;
    t_ = stvTimingForRate(s, fhHz, xtal_, activeLines);
    override_ = false;
    if (powered_) writeActiveTiming();
    scanShown_ = false;                   // the scanlines again with the new line duration
}

void Stv9426::setTimingOverride(uint8_t ld, uint8_t dd, uint8_t ch) {
    override_ = true;
    ovLd_ = ld > 63 ? 63 : ld;            // LD bits 7-6 are the sync polarity bits
    ovDd_ = dd;
    ovCh_ = ch > 63 ? 63 : ch;            // CH[5:0]
    if (powered_) writeActiveTiming();
}

bool Stv9426::setLayout(const Layout& l, uint8_t ch) {
    if (layout_.count && sameLayout(l, layout_) && ch == ch_) return false;
    uint8_t desc[kDescSlots * 2];
    if (!buildDescriptors(l, desc)) return false;
    if (displayOn_) {                     // never show a half-written table, nor the new layout over old text:
        reg(3, kDisplayOff);              // the display comes back from service(), after the next flush
        displayOn_ = false;
        displayPending_ = true;
        displayAt_ = lastService_;
    }
    gen_++;
    if (!bus_.write(kPageAddr, desc, sizeof(desc))) {
        layout_.count = 0;                // not stored: the next setLayout writes it again
    } else {
        layout_ = l;
        ch_ = ch;
        reg(2, override_ ? ovCh_ : ch_);
    }
    return true;
}

void Stv9426::powerOn(uint32_t nowMs) {
    wantOn_ = false;
    scanShown_ = false;                   // the menu's table, characters and timing replace the scanlines below
    gen_++;
    forgetGlyphs();                       // the chip RAM may have been lost while closed
    writeActiveTiming();
    Layout l = layout_;                   // resend descriptors and text: the chip RAM may have been lost while closed
    layout_.count = 0;
    setLayout(l, ch_);
    shadow_.invalidate();
    powered_ = true;
    displayPending_ = true;
    displayAt_ = nowMs + kSettleMs;
}

void Stv9426::powerOff() {
    wantOn_ = false;
    powered_ = false;
    displayPending_ = false;
    if (alwaysOn_) return;                // A/B: always on, the display bit and LD stay
    reg(3, kDisplayOff);
    displayOn_ = false;
    reg(0, STV_LD_IDLE);
    reg(6, stvPp(fm_, xtal_, STV_LD_IDLE, lineHz()));
}

void Stv9426::flush() {
    if (shadow_.dirty()) shadow_.flush(bus_);
}

void Stv9426::service(uint32_t nowMs) {
    lastService_ = nowMs;
    if (wantOn_ && !powered_) powerOn(nowMs);
    wantOn_ = false;
    if (!scanShown_) flush();             // the drift scanlines use the text RAM: the text goes in after powerOn()
    // the display bit only over a stored table and a clean text buffer (an I2C error retries on the next call)
    if (displayPending_ && (int32_t)(nowMs - displayAt_) >= 0 && layout_.count && !shadow_.dirty()) {
        reg(3, kDisplayOn);
        displayOn_ = true;
        displayPending_ = false;
    }
    serviceScanlines();
}

void Stv9426::setScanlines(uint8_t mode, uint8_t period, uint8_t top, uint32_t rate16) {
    if (mode == scanMode_ && period == scanPeriod_ && top == scanTop_ && rate16 == scanRate16_) return;
    scanMode_ = mode;
    scanPeriod_ = period;
    scanTop_ = top ? top : 1;
    scanRate16_ = period ? 0 : rate16;
    if (scanShown_) hideScanlines();      // service() draws the new ones
}

void Stv9426::serviceScanlines() {
    if (powered_ || exclusive_ || alwaysOn_) {   // the menu, a test screen or the A/B mode owns the chip
        scanShown_ = false;
        return;
    }
    const bool want = scanMode_ != SCAN_OFF && (scanPeriod_ != 0 || scanRate16_ != 0);
    if (want && !scanShown_) showScanlines();
    else if (!want && scanShown_) hideScanlines();
}

// The table, character and row overwrite the menu's (page 0 and UDC slots): its glyphs are forgotten, and
// powerOn() sends its table and text again
void Stv9426::showScanlines() {
    if (!scanPeriod_) {
        if (!showDrift()) scanRate16_ = 0;    // not followable: nothing drawn until the next setScanlines()
        return;
    }
    const uint8_t ch = scanStripHeight(scanPeriod_);
    uint8_t c[38], row[kScanRowBytes], desc[kScanTableSlots * 2];
    scanChar(scanMode_, scanPeriod_, c);
    scanRow(row);
    if (!ch || !scanDescriptors(scanTop_, ch, (uint16_t)(activeLines() + scanPeriod_), desc)) return;
    reg(3, kDisplayOff);
    displayOn_ = false;
    forgetGlyphs();                       // (layout_ stays: powerOn() writes the menu's table from it)
    bool ok = bus_.write(kScanCharAddr, c, sizeof(c));
    ok = ok && bus_.write(kScanRowAddr, row, sizeof(row));
    ok = ok && bus_.write(kScanTableAddr, desc, 128);                   // OsdBus lengths are 8-bit: two halves
    ok = ok && bus_.write((uint16_t)(kScanTableAddr + 128), desc + 128, (uint8_t)(sizeof(desc) - 128));
    if (!ok) return;                      // an I2C error: tried again on the next service()
    const uint8_t ld = scanLd();          // within the PLL's range, the dots on whole scaler pixels
    reg(0, ld);
    reg(6, stvPp(fm_, xtal_, ld, lineHz()));
    reg(1, 4);                            // DD minimum: the cells run to the end of the line
    ddWritten_ = 0xFF;
    reg(2, ch);
    reg(3, kDisplayOn);
    displayOn_ = true;
    scanShown_ = true;
}

// Drift layout (stv::scanDriftPlan): a character and a code row per block pattern, the longer table in 8-bit writes
bool Stv9426::showDrift() {
    const uint8_t ld = scanLd();
    const uint8_t cells = ld < kDriftMaxCells ? ld : kDriftMaxCells;   // >= the cells a line holds after DD 4
    ScanDrift* plan = new (std::nothrow) ScanDrift;   // ~350 bytes: off the loop's stack
    if (!plan) return false;
    if (!scanDriftPlan(scanRate16_, kDriftPhase16, scanTop_, (uint16_t)(activeLines() + 16), cells, *plan)) {
        delete plan;
        return false;
    }
    reg(3, kDisplayOff);
    displayOn_ = false;
    forgetGlyphs();
    bool ok = true;
    uint8_t buf[(kDriftMaxCells + 1) * 2];
    for (uint8_t q = 0; ok && q < plan->patterns; q++) {
        uint8_t c[38];
        scanDriftChar(scanMode_, plan->off[q], plan->dark[q], plan->ch, c);
        ok = bus_.write((uint16_t)(38 * (kDriftFirstChar + q)), c, sizeof(c));
        scanDriftRow((uint8_t)(kDriftFirstChar + q), cells, buf);
        ok = ok && bus_.write(scanDriftRowAddr(q, cells), buf, (uint8_t)((cells + 1) * 2));
    }
    for (uint16_t at = 0; ok && at < sizeof(plan->desc); at += 112) {
        const uint16_t n = sizeof(plan->desc) - at < 112 ? sizeof(plan->desc) - at : 112;
        ok = bus_.write((uint16_t)(kScanTableAddr + at), plan->desc + at, (uint8_t)n);
    }
    const uint8_t ch = plan->ch;
    delete plan;
    if (!ok) return true;                 // an I2C error: tried again on the next service()
    reg(0, ld);
    reg(6, stvPp(fm_, xtal_, ld, lineHz()));
    reg(1, 4);
    ddWritten_ = 0xFF;
    reg(2, ch);
    reg(3, kDisplayOn);
    displayOn_ = true;
    scanShown_ = true;
    return true;
}

void Stv9426::hideScanlines() {
    scanShown_ = false;
    if (powered_ || exclusive_ || alwaysOn_) return;
    reg(3, kDisplayOff);                  // as powerOff()
    displayOn_ = false;
    reg(0, STV_LD_IDLE);
    reg(6, stvPp(fm_, xtal_, STV_LD_IDLE, lineHz()));
}

void Stv9426::romDump(void (*line)(const char* text, void* ctx), void* ctx, uint16_t from, uint16_t lines) {
    char buf[112];
    uint8_t data[32];
    for (uint16_t a = from, n = 0; a < 0x3300 && n < lines; a += 32, n++) {
        bus_.read(a, data, sizeof(data));
        int o = snprintf_P(buf, sizeof(buf), PSTR("%04X:"), a);
        for (uint8_t i = 0; i < 32; i++) o += snprintf_P(buf + o, sizeof(buf) - o, PSTR(" %02X"), data[i]);
        line(buf, ctx);
    }
}

void Stv9426::forgetGlyphs() {
    for (uint8_t i = 0; i < kUdcSlots; i++) slots_[i] = {0xFF, false, 0};
}

void Stv9426::glyphFrame() {
    for (uint8_t i = 0; i < kUdcSlots; i++) slots_[i].pinned = false;
}

uint8_t Stv9426::glyph(uint8_t g) {
    if (g >= UDC_COUNT) return 0x9A;
    glyphClock_++;
    int8_t pick = -1;
    for (uint8_t i = 0; i < kUdcSlots; i++) {
        if (slots_[i].g == g) { pick = (int8_t)i; break; }
    }
    if (pick < 0) {                       // an empty slot, else the least recently used one not on this screen
        for (uint8_t i = 0; i < kUdcSlots; i++) {
            if (slots_[i].pinned) continue;
            if (pick < 0 || slots_[i].g == 0xFF ||
                (slots_[pick].g != 0xFF && (uint16_t)(glyphClock_ - slots_[i].used) > (uint16_t)(glyphClock_ - slots_[pick].used)))
                pick = (int8_t)i;
            if (slots_[pick].g == 0xFF) break;
        }
        if (pick < 0) { glyphMisses_++; return 0x9A; }   // every slot shows something on this screen
        uint8_t b[kUdcBytes];
        stvUdcBytes(g, b);
        if (!bus_.write((uint16_t)(kUdcBytes * (kUdcFirst + pick)), b, sizeof(b))) {
            slots_[pick].g = 0xFF;
            return 0x9A;
        }
        slots_[pick].g = g;
    }
    slots_[pick].pinned = true;
    slots_[pick].used = glyphClock_;
    return (uint8_t)(0x80 | (kUdcFirst + pick));
}
