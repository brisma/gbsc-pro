#include <unity.h>
#include <string.h>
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

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_scan_regions_before_menu_text);
    RUN_TEST(test_strip_height_is_a_multiple_of_the_period);
    RUN_TEST(test_slice_is_the_middle_of_the_character);
    RUN_TEST(test_dither_alternates_and_only_the_period_lines);
    RUN_TEST(test_solid_and_off);
    RUN_TEST(test_every_period_darkens_each_source_lines_last_line);
    RUN_TEST(test_row_is_the_character_with_a_transparent_background);
    RUN_TEST(test_descriptors);
    RUN_TEST(test_period_from_the_scale);
    RUN_TEST(test_top_from_first_line_and_position);
    RUN_TEST(test_driver_hands_the_chip_between_overlay_and_menu);
    RUN_TEST(test_driver_stays_out_of_the_way);
    return UNITY_END();
}
