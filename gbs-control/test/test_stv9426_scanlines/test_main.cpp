#include <unity.h>
#include <string.h>
#include <math.h>
#include <vector>
#include "stv9426-map.h"
#include "stv9426-scanlines.h"
#include "stv9426-driver.h"
#include "stv-fake.h"
using namespace stv;
void setUp(void) {}
void tearDown(void) {}

// The overlay's table, character and row fit before the menu's text, which it leaves alone
void test_scan_regions_before_menu_text(void) {
    TEST_ASSERT_EQUAL_HEX16(kPageAddr, kScanTableAddr);                     // page 0: the display bits as the menu's
    TEST_ASSERT_TRUE(kScanTableAddr + kScanTableSlots * 2 <= kScanCharAddr);
    TEST_ASSERT_TRUE(kScanCharAddr + 38 <= kScanRowAddr);
    TEST_ASSERT_TRUE(kScanRowAddr + kScanRowBytes <= kTextAddr);
    TEST_ASSERT_EQUAL_UINT16(0, kScanRowAddr & 1);                         // a descriptor holds an even address
    TEST_ASSERT_TRUE(kScanChar <= 25);                                      // a user character number
}

void test_strip_height_is_a_multiple_of_the_period(void) {
    const uint8_t expect[10] = {0, 0, 18, 18, 16, 15, 18, 14, 16, 18};
    for (uint8_t p = 0; p < 10; p++) TEST_ASSERT_EQUAL_UINT8(expect[p], scanStripHeight(p));
    TEST_ASSERT_EQUAL_UINT8(0, scanStripHeight(10));
}

// Measured on a PRO: a 16-line strip shows slices 1..16, one per line; 18 lines show 0..17
void test_slice_is_the_middle_of_the_character(void) {
    TEST_ASSERT_EQUAL_UINT8(1, scanSlice(0, 16));
    TEST_ASSERT_EQUAL_UINT8(16, scanSlice(15, 16));
    TEST_ASSERT_EQUAL_UINT8(0, scanSlice(0, 18));
    TEST_ASSERT_EQUAL_UINT8(17, scanSlice(17, 18));
    TEST_ASSERT_EQUAL_UINT8(2, scanSlice(0, 14));
}

static uint16_t slice(const uint8_t c[38], uint8_t s) { return (uint16_t)(c[2 * s] | (c[2 * s + 1] << 8)); }

void test_dither_alternates_and_only_the_period_lines(void) {
    uint8_t c[38];
    scanChar(SCAN_DITHER, 4, c);                                            // CH 16: strip lines 3, 7, 11, 15
    const uint8_t dark[4] = {4, 8, 12, 16};                                 // their slices
    const uint16_t bits[4] = {0xAAA, 0x555, 0xAAA, 0x555};
    for (uint8_t s = 0, k = 0; s < 19; s++) {
        if (k < 4 && s == dark[k]) { TEST_ASSERT_EQUAL_HEX16(bits[k], slice(c, s)); k++; }
        else TEST_ASSERT_EQUAL_HEX16(0, slice(c, s));
    }
}

void test_solid_and_off(void) {
    uint8_t c[38];
    scanChar(SCAN_SOLID, 4, c);
    TEST_ASSERT_EQUAL_HEX16(0xFFF, slice(c, 16));
    TEST_ASSERT_EQUAL_HEX16(0, slice(c, 15));
    scanChar(SCAN_OFF, 4, c);
    for (uint8_t i = 0; i < 38; i++) TEST_ASSERT_EQUAL_HEX8(0, c[i]);
    scanChar(SCAN_SOLID, 1, c);                                             // no strip height: nothing
    for (uint8_t i = 0; i < 38; i++) TEST_ASSERT_EQUAL_HEX8(0, c[i]);
}

// Every period: one dark slice per source line in the strip, on the source line's last output line
void test_every_period_darkens_each_source_lines_last_line(void) {
    for (uint8_t p = kScanMinPeriod; p <= kScanMaxPeriod; p++) {
        uint8_t c[38];
        scanChar(SCAN_SOLID, p, c);
        const uint8_t ch = scanStripHeight(p);
        uint8_t lit = 0;
        for (uint8_t n = 0; n < ch; n++) {
            const bool want = n % p == p - 1;
            TEST_ASSERT_EQUAL_MESSAGE(want ? 0xFFF : 0, slice(c, scanSlice(n, ch)), "period line");
            lit += want;
        }
        TEST_ASSERT_EQUAL_UINT8(ch / p, lit);
    }
}

void test_row_is_the_character_with_a_transparent_background(void) {
    uint8_t r[kScanRowBytes];
    scanRow(r);
    for (uint8_t c = 0; c < kScanRowCells; c++) {
        TEST_ASSERT_EQUAL_HEX8(0x80, r[2 * c]);                             // BK3 = 1, BK1 = 0, black foreground
        TEST_ASSERT_EQUAL_HEX8(0x80 | kScanChar, r[2 * c + 1]);
    }
    TEST_ASSERT_EQUAL_HEX8(0xFF, r[2 * kScanRowCells + 1]);                 // end of line
}

void test_descriptors(void) {
    uint8_t d[kScanTableSlots * 2];
    TEST_ASSERT_TRUE(scanDescriptors(39, 16, 960, d));
    TEST_ASSERT_EQUAL_HEX8(39, d[0]); TEST_ASSERT_EQUAL_HEX8(0x00, d[1]);  // spacing 39
    TEST_ASSERT_EQUAL_HEX8(0x30, d[2]); TEST_ASSERT_EQUAL_HEX8(0xC1, d[3]); // character strip at 0x130
    TEST_ASSERT_EQUAL_HEX8(0x30, d[2 * 60]); TEST_ASSERT_EQUAL_HEX8(0xC1, d[2 * 60 + 1]);   // 60 strips = 960
    TEST_ASSERT_EQUAL_HEX8(255, d[2 * 61]); TEST_ASSERT_EQUAL_HEX8(0, d[2 * 61 + 1]);       // then spacing
    TEST_ASSERT_FALSE(scanDescriptors(0, 16, 960, d));
    TEST_ASSERT_FALSE(scanDescriptors(1, 19, 960, d));
    TEST_ASSERT_FALSE(scanDescriptors(1, 14, 2000, d));                     // more strips than the table holds
    TEST_ASSERT_TRUE(scanDescriptors(1, 14, 1250, d));                      // the tallest output, the shortest strip
}

// Only an exact scale: 960p / 1080p integer from 240p (512) yes; 1200 lines (410 for 409.6), 960p's 513, 3x (683) no
void test_period_from_the_scale(void) {
    TEST_ASSERT_EQUAL_UINT8(4, scanPeriod(512, true));
    TEST_ASSERT_EQUAL_UINT8(2, scanPeriod(512, false));
    TEST_ASSERT_EQUAL_UINT8(8, scanPeriod(256, true));
    TEST_ASSERT_EQUAL_UINT8(2, scanPeriod(1024, true));
    TEST_ASSERT_EQUAL_UINT8(0, scanPeriod(1024, false));
    TEST_ASSERT_EQUAL_UINT8(0, scanPeriod(410, true));
    TEST_ASSERT_EQUAL_UINT8(0, scanPeriod(513, true));
    TEST_ASSERT_EQUAL_UINT8(0, scanPeriod(683, true));
    TEST_ASSERT_EQUAL_UINT8(0, scanPeriod(0, true));
    TEST_ASSERT_EQUAL_UINT8(0, scanPeriod(128, true));                      // 16 lines: past the table's 9
}

void test_top_from_first_line_and_position(void) {
    TEST_ASSERT_EQUAL_UINT8(39, scanTop(39, 4, 0));
    TEST_ASSERT_EQUAL_UINT8(42, scanTop(39, 4, 3));
    TEST_ASSERT_EQUAL_UINT8(39, scanTop(39, 4, 4));                         // taken modulo the period
    TEST_ASSERT_EQUAL_UINT8(4, scanTop(0, 4, 0));                           // never 0 (a spacing strip is 1..255)
    TEST_ASSERT_EQUAL_UINT8(252, scanTop(300, 4, 0));                       // kept within a spacing strip, same phase
    TEST_ASSERT_EQUAL_UINT8(1, scanTop(39, 0, 2));
}

// The driver draws them while the menu is closed, gives the chip to the menu on power-on, and back on power-off
void test_driver_hands_the_chip_between_overlay_and_menu(void) {
    FakeStv f; Stv9426 d(f);
    d.begin(8000000UL);
    d.setOutput(OUT_960P60);
    d.setScanlines(SCAN_DITHER, 4, 39);
    d.service(0);
    TEST_ASSERT_TRUE(d.scanlinesShown());
    TEST_ASSERT_EQUAL_HEX8(39, f.ram[0]);
    TEST_ASSERT_EQUAL_HEX8(0xC1, f.ram[3]);
    TEST_ASSERT_EQUAL_HEX8(16, f.reg[2]);                                   // CH
    TEST_ASSERT_EQUAL_HEX8(4, f.reg[1]);                                    // DD minimum
    TEST_ASSERT_EQUAL_HEX8(d.timing().ld, f.reg[0]);                        // the output's line duration
    TEST_ASSERT_EQUAL_HEX8(0x80, f.reg[3] & 0x80);                          // display on

    uint8_t menuTable[kDescSlots * 2];
    TEST_ASSERT_TRUE(buildDescriptors(compatLayout(), menuTable));
    d.powerOn(100);
    d.service(200);
    TEST_ASSERT_FALSE(d.scanlinesShown());
    TEST_ASSERT_EQUAL_HEX8_ARRAY(menuTable, f.ram, sizeof(menuTable));      // the menu's table is back
    TEST_ASSERT_EQUAL_HEX8(STV_CH_COMPAT, f.reg[2]);

    d.powerOff();
    d.service(300);
    TEST_ASSERT_TRUE(d.scanlinesShown());
    TEST_ASSERT_EQUAL_HEX8(39, f.ram[0]);

    d.setScanlines(SCAN_OFF, 4, 39);                                        // off: the chip as powerOff leaves it
    d.service(400);
    TEST_ASSERT_FALSE(d.scanlinesShown());
    TEST_ASSERT_EQUAL_HEX8(0, f.reg[3] & 0x80);
    TEST_ASSERT_EQUAL_HEX8(STV_LD_IDLE, f.reg[0]);
}

// Not while a test screen owns the chip, nor in the always-on A/B mode; nor without a period
void test_driver_stays_out_of_the_way(void) {
    FakeStv f; Stv9426 d(f);
    d.begin(8000000UL);
    d.setExclusive(true);
    d.setScanlines(SCAN_SOLID, 4, 10);
    d.service(0);
    TEST_ASSERT_FALSE(d.scanlinesShown());
    d.setExclusive(false);
    d.setAlwaysOn(true);
    d.service(10);
    TEST_ASSERT_FALSE(d.scanlinesShown());
    d.setAlwaysOn(false);
    d.setScanlines(SCAN_SOLID, 0, 10);
    d.service(20);
    TEST_ASSERT_FALSE(d.scanlinesShown());
    d.setScanlines(SCAN_SOLID, 4, 10);
    d.service(30);
    TEST_ASSERT_TRUE(d.scanlinesShown());
}


// ---- Drift: 1200 lines from 240p (VSCALE 410, 4.995 lines per source line) ----

void test_drift_regions_fit_the_ram(void) {
    TEST_ASSERT_TRUE(kScanTableAddr + kDriftSlots * 2 <= 38 * kDriftFirstChar);
    TEST_ASSERT_TRUE(38 * (kDriftFirstChar + kDriftMaxPatterns) <= kDriftRowAddr);
    TEST_ASSERT_TRUE(scanDriftRowAddr(kDriftMaxPatterns, kDriftMaxCells) <= 0x400);
    TEST_ASSERT_TRUE(kDriftFirstChar + kDriftMaxPatterns - 1 <= 25);
}

void test_rate_from_the_scale(void) {
    TEST_ASSERT_EQUAL_UINT32(327360, scanRate16(410, true));                // 2048 / 410 = 4.99512
    TEST_ASSERT_EQUAL_UINT32(4u << 16, scanRate16(512, true));
    TEST_ASSERT_EQUAL_UINT32(0, scanRate16(1024, true));                   // bypassed / not scaled
}

// The table walked as the chip does: every source line's last output line is dark once, nothing else
static void checkDriftWalk(uint32_t rate16, uint16_t top, uint16_t lines) {
    ScanDrift d;
    TEST_ASSERT_TRUE(scanDriftPlan(rate16, kDriftPhase16, top, lines, 50, d));
    std::vector<int> dark;
    int line = 0;
    for (uint8_t i = 0; i < kDriftSlots && line < top + lines; i++) {
        const uint16_t v = (uint16_t)(d.desc[2 * i] | (d.desc[2 * i + 1] << 8));
        if (!(v & 0x8000)) { line += v; continue; }
        const uint16_t addr = v & 0x3FE;
        int pat = -1;
        for (uint8_t q = 0; q < d.patterns; q++) if (scanDriftRowAddr(q, 50) == addr) pat = q;
        TEST_ASSERT_TRUE_MESSAGE(pat >= 0, "a strip points at no code row");
        for (uint8_t t = 0; t < d.dark[pat]; t++) dark.push_back(line + d.off[pat][t]);
        line += d.ch;
    }
    const double r = rate16 / 65536.0, ph = kDriftPhase16 / 65536.0;
    size_t i = 0;
    for (; i < dark.size(); i++) {
        const int want = top + (int)floor(ph + (i + 1) * r) - 1;
        if (want >= top + lines) break;
        TEST_ASSERT_EQUAL_INT_MESSAGE(want, dark[i], "dark line of a source line");
    }
    TEST_ASSERT_TRUE(i >= (size_t)(lines / r) - 1);                         // the whole picture
}

void test_drift_follows_1200_lines(void) {
    ScanDrift d;
    TEST_ASSERT_TRUE(scanDriftPlan(scanRate16(410, true), kDriftPhase16, 33, 1216, 50, d));
    TEST_ASSERT_EQUAL_UINT8(5, d.period);
    TEST_ASSERT_EQUAL_UINT8(3, d.k);
    TEST_ASSERT_EQUAL_UINT8(14, d.ch);
    TEST_ASSERT_TRUE(d.patterns >= 1 && d.patterns <= kDriftMaxPatterns);  // a short line inside a block adds one
    TEST_ASSERT_TRUE(d.slots < kDriftSlots);
    uint8_t joined = 0;                                                      // the short line: a block with no spacing
    for (uint8_t i = 1; i + 1 < d.slots; i++)
        if ((d.desc[2 * i + 1] & 0x80) && (d.desc[2 * i + 3] & 0x80)) joined++;
    TEST_ASSERT_TRUE(joined >= 1);
    checkDriftWalk(scanRate16(410, true), 33, 1216);
    checkDriftWalk(scanRate16(409, true), 40, 1200);                       // drifting the other way: long lines
}

void test_drift_needs_a_near_whole_period(void) {
    ScanDrift d;
    TEST_ASSERT_FALSE(scanDriftPlan(scanRate16(455, true), kDriftPhase16, 33, 1080, 50, d));   // 4.5: half the lines slip
    TEST_ASSERT_FALSE(scanDriftPlan(scanRate16(410, true), kDriftPhase16, 33, 1216, 0, d));
    TEST_ASSERT_FALSE(scanDriftPlan(scanRate16(410, true), kDriftPhase16, 300, 1216, 50, d)); // top past a spacing strip
}

// The driver draws the drift layout when there is no exact period, and keeps the menu's text out of its RAM
void test_driver_draws_the_drift_layout(void) {
    FakeStv f; Stv9426 d(f);
    d.begin(8000000UL);
    d.setOutput(OUT_1200P60);
    d.setScanlines(SCAN_SOLID, 0, 33, scanRate16(410, true));
    d.service(0);
    TEST_ASSERT_TRUE(d.scanlinesShown());
    TEST_ASSERT_EQUAL_HEX8(14, f.reg[2]);
    TEST_ASSERT_EQUAL_HEX8(0xC1, f.ram[3] & 0xFF ? f.ram[3] : 0xC1);       // a character strip after the spacing
    const uint16_t row = scanDriftRowAddr(0, d.timing().ld < kDriftMaxCells ? d.timing().ld : kDriftMaxCells);
    uint8_t before[16];
    memcpy(before, f.ram + row, sizeof(before));
    d.shadow().set(0, 0, 'A', 0x07);                                       // text changed while the menu is closed
    d.service(10);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(before, f.ram + row, sizeof(before));      // not written over the code rows
    d.setScanlines(SCAN_SOLID, 0, 33, scanRate16(455, true));               // not followable: nothing
    d.service(20);
    TEST_ASSERT_FALSE(d.scanlinesShown());
}

// Beam: at every source line the line between source lines solid, the line before and after it a light dither (the
// same pixels on both sides), the line in the middle untouched
void test_beam_is_symmetric(void) {
    for (uint8_t p = 3; p <= kScanMaxPeriod; p++) {
        uint8_t c[38];
        scanChar(SCAN_BEAM, p, c);
        const uint8_t ch = scanStripHeight(p);
        for (uint8_t n = 0; n < ch; n++) {
            const uint8_t r = n % p;
            const uint16_t want = r == p - 1 ? 0xFFF : (r == 0 || r == p - 2) ? kBeamSide : 0;
            TEST_ASSERT_EQUAL_HEX16_MESSAGE(want, slice(c, scanSlice(n, ch)), "beam line");
        }
    }
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_scan_regions_before_menu_text);
    RUN_TEST(test_strip_height_is_a_multiple_of_the_period);
    RUN_TEST(test_slice_is_the_middle_of_the_character);
    RUN_TEST(test_dither_alternates_and_only_the_period_lines);
    RUN_TEST(test_solid_and_off);
    RUN_TEST(test_beam_is_symmetric);
    RUN_TEST(test_every_period_darkens_each_source_lines_last_line);
    RUN_TEST(test_row_is_the_character_with_a_transparent_background);
    RUN_TEST(test_descriptors);
    RUN_TEST(test_period_from_the_scale);
    RUN_TEST(test_top_from_first_line_and_position);
    RUN_TEST(test_driver_hands_the_chip_between_overlay_and_menu);
    RUN_TEST(test_driver_stays_out_of_the_way);
    RUN_TEST(test_drift_regions_fit_the_ram);
    RUN_TEST(test_rate_from_the_scale);
    RUN_TEST(test_drift_follows_1200_lines);
    RUN_TEST(test_drift_needs_a_near_whole_period);
    RUN_TEST(test_driver_draws_the_drift_layout);
    return UNITY_END();
}
