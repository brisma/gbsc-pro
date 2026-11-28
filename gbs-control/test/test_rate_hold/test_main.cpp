// Rate hold: a 50 <-> 60 Hz change is followed once a picture shows (on the wires, or on pin 20 alone), and the
// table stays while both are black
#include <unity.h>
#include "rate-hold.h"

void setUp(void) {}
void tearDown(void) {}

void test_only_a_change_between_the_two_sd_rates(void) {
    TEST_ASSERT_TRUE(rateHoldChange(1, 2));
    TEST_ASSERT_TRUE(rateHoldChange(2, 1));
    TEST_ASSERT_FALSE(rateHoldChange(2, 2));
    TEST_ASSERT_FALSE(rateHoldChange(0, 2));    // nothing loaded yet: the first table loads at once
    TEST_ASSERT_FALSE(rateHoldChange(2, 0));    // an unknown reading in between is not a change
    TEST_ASSERT_FALSE(rateHoldChange(2, 4));    // 576i -> 576p: another table, no black stretch to wait for
    TEST_ASSERT_FALSE(rateHoldChange(1, 3));
    TEST_ASSERT_FALSE(rateHoldChange(15, 1));
}

// The 50/60 switch of a console with a picture on: followed at the second look, one look gap later
void test_a_picture_is_followed_at_the_second_look(void) {
    RateHold h;
    TEST_ASSERT_TRUE(h.lookDue(1000));
    TEST_ASSERT_EQUAL_UINT8(RATE_HOLD, h.look(true, 1000));
    TEST_ASSERT_FALSE(h.takeFirstBlack());
    TEST_ASSERT_TRUE(h.holding());
    TEST_ASSERT_FALSE(h.lookDue(1050));
    TEST_ASSERT_TRUE(h.lookDue(1000 + RateHold::kLookGapMs));
    TEST_ASSERT_EQUAL_UINT8(RATE_FOLLOW, h.look(true, 1000 + RateHold::kLookGapMs));
    TEST_ASSERT_EQUAL_UINT8(RATE_WHY_PICTURE, h.why());
    TEST_ASSERT_FALSE(h.takeFirstBlack());
}

// A PlayStation's black stretch at 60 Hz (1.4 to 5 s measured): held to the end, nothing followed
void test_black_holds_until_the_source_goes_back(void) {
    RateHold h;
    uint32_t t = 5000;
    for (; t < 5000 + 5000; t += RateHold::kLookGapMs) {
        TEST_ASSERT_TRUE(h.lookDue(t));
        TEST_ASSERT_EQUAL_UINT8(RATE_HOLD, h.look(false, t));
    }
    TEST_ASSERT_TRUE(h.holding());
    TEST_ASSERT_UINT32_WITHIN(RateHold::kLookGapMs, 5000, h.heldMs(t));
    h.reset();                                   // back in the loaded rate
    TEST_ASSERT_FALSE(h.holding());
    TEST_ASSERT_EQUAL_UINT32(0, h.heldMs(t));
}

// One look with content between black ones (a flash, a transient) is not a picture
void test_a_single_look_with_content_decides_nothing(void) {
    RateHold h;
    uint32_t t = 0;
    const bool seen[] = {false, true, false, true, false, false};
    for (uint8_t i = 0; i < 6; i++, t += RateHold::kLookGapMs) {
        TEST_ASSERT_TRUE(h.lookDue(t));
        TEST_ASSERT_EQUAL_UINT8(RATE_HOLD, h.look(seen[i], t));
    }
    TEST_ASSERT_TRUE(h.lookDue(t));
    TEST_ASSERT_EQUAL_UINT8(RATE_HOLD, h.look(true, t));
    t += RateHold::kLookGapMs;
    TEST_ASSERT_TRUE(h.lookDue(t));
    TEST_ASSERT_EQUAL_UINT8(RATE_FOLLOW, h.look(true, t));
    TEST_ASSERT_EQUAL_UINT8(RATE_WHY_PICTURE, h.why());
}

// Black for as long as it lasts: nothing goes by time
void test_black_never_follows_by_itself(void) {
    RateHold h;
    for (uint32_t t = 100; t < 100 + 600000; t += RateHold::kLookGapMs) {   // ten minutes
        TEST_ASSERT_TRUE(h.lookDue(t));
        TEST_ASSERT_EQUAL_UINT8(RATE_HOLD, h.look(false, t));
    }
    TEST_ASSERT_TRUE(h.holding());
    TEST_ASSERT_EQUAL_UINT8(RATE_WHY_NONE, h.why());
}

// The decoder is asked to listen from the first black look, not for a change that shows a picture at once
void test_listening_starts_with_the_first_black_look(void) {
    RateHold h;
    TEST_ASSERT_FALSE(h.listenWanted());
    TEST_ASSERT_TRUE(h.lookDue(0));
    TEST_ASSERT_EQUAL_UINT8(RATE_HOLD, h.look(true, 0));
    TEST_ASSERT_FALSE(h.listenWanted());
    TEST_ASSERT_FALSE(h.peekDue(5000, 50));       // no look at pin 20 either
    TEST_ASSERT_TRUE(h.lookDue(100));
    TEST_ASSERT_EQUAL_UINT8(RATE_HOLD, h.look(false, 100));
    TEST_ASSERT_TRUE(h.listenWanted());
    TEST_ASSERT_TRUE(h.takeFirstBlack());        // the hold's one log line: at the first black look, whenever it comes
    TEST_ASSERT_FALSE(h.takeFirstBlack());
    TEST_ASSERT_TRUE(h.lookDue(200));
    h.look(false, 200);
    TEST_ASSERT_FALSE(h.takeFirstBlack());
    h.reset();
    TEST_ASSERT_FALSE(h.listenWanted());
}

// Pin 20 is looked at once the decoder has held its lock for kDecoderSettleMs, then every kPeekEveryMs
void test_pin_20_waits_for_a_settled_decoder(void) {
    RateHold h;
    TEST_ASSERT_TRUE(h.lookDue(0));
    h.look(false, 0);
    TEST_ASSERT_FALSE(h.peekDue(0, 500));                               // not locked
    TEST_ASSERT_FALSE(h.peekDue(RateHold::kDecoderSettleMs - 1, 2500)); // locked a moment ago
    TEST_ASSERT_TRUE(h.peekDue(RateHold::kDecoderSettleMs, 2600));
    TEST_ASSERT_EQUAL_UINT8(RATE_HOLD, h.peek(false, 2600));
    TEST_ASSERT_FALSE(h.peekDue(5000, 2600 + RateHold::kPeekEveryMs - 1));
    TEST_ASSERT_TRUE(h.peekDue(5000, 2600 + RateHold::kPeekEveryMs));
    TEST_ASSERT_FALSE(h.peekDue(0, 2600 + RateHold::kPeekEveryMs));     // the lock went meanwhile
}

// Another console that drives pin 20 alone: a picture there with flat wires at two looks in a row
void test_composite_only_is_followed_at_the_second_look(void) {
    RateHold h;
    TEST_ASSERT_TRUE(h.lookDue(0));
    h.look(false, 0);
    TEST_ASSERT_EQUAL_UINT8(RATE_HOLD, h.peek(true, 3000));
    TEST_ASSERT_EQUAL_UINT8(RATE_HOLD, h.peek(false, 4000));            // black in between: counted again
    TEST_ASSERT_EQUAL_UINT8(RATE_HOLD, h.peek(true, 5000));
    TEST_ASSERT_EQUAL_UINT8(RATE_FOLLOW, h.peek(true, 6000));
    TEST_ASSERT_EQUAL_UINT8(RATE_WHY_COMPOSITE, h.why());
}

// A console in a black stretch: black on the wires and on pin 20 to the end, then its picture
void test_black_on_both_then_the_picture(void) {
    RateHold h;
    uint32_t t = 0;
    for (; t < 8000; t += RateHold::kLookGapMs) {
        TEST_ASSERT_TRUE(h.lookDue(t));
        TEST_ASSERT_EQUAL_UINT8(RATE_HOLD, h.look(false, t));
        if (h.peekDue(t > 1600 ? t - 1600 : 0, t)) TEST_ASSERT_EQUAL_UINT8(RATE_HOLD, h.peek(false, t));
    }
    TEST_ASSERT_TRUE(h.lookDue(t));
    TEST_ASSERT_EQUAL_UINT8(RATE_HOLD, h.look(true, t));
    t += RateHold::kLookGapMs;
    TEST_ASSERT_TRUE(h.lookDue(t));
    TEST_ASSERT_EQUAL_UINT8(RATE_FOLLOW, h.look(true, t));
    TEST_ASSERT_EQUAL_UINT8(RATE_WHY_PICTURE, h.why());
}

// "Two in a row" counts across both kinds of look: a look at pin 20 that found the wires flat breaks a run of
// pictures on the wires, and a picture on the wires breaks a run of looks at pin 20
void test_in_a_row_is_across_both_kinds_of_look(void) {
    RateHold h;
    TEST_ASSERT_TRUE(h.lookDue(0));
    h.look(false, 0);
    TEST_ASSERT_EQUAL_UINT8(RATE_HOLD, h.look(true, 100));
    TEST_ASSERT_EQUAL_UINT8(RATE_HOLD, h.peek(true, 200));     // flat wires seen by the look at pin 20
    TEST_ASSERT_EQUAL_UINT8(RATE_HOLD, h.look(true, 300));     // one picture again, not the second
    TEST_ASSERT_EQUAL_UINT8(RATE_HOLD, h.peek(true, 1300));    // and the look at pin 20 starts over as well
    TEST_ASSERT_EQUAL_UINT8(RATE_FOLLOW, h.peek(true, 2300));
    TEST_ASSERT_EQUAL_UINT8(RATE_WHY_COMPOSITE, h.why());
}

// Nothing is decided on a hold that is not running
void test_looks_without_a_hold_decide_nothing(void) {
    RateHold h;
    TEST_ASSERT_EQUAL_UINT8(RATE_HOLD, h.look(true, 0));
    TEST_ASSERT_EQUAL_UINT8(RATE_HOLD, h.look(true, 100));
    TEST_ASSERT_EQUAL_UINT8(RATE_HOLD, h.peek(true, 200));
    TEST_ASSERT_EQUAL_UINT8(RATE_HOLD, h.peek(true, 1200));
    TEST_ASSERT_FALSE(h.holding());
    TEST_ASSERT_FALSE(h.peekDue(5000, 1200));
}

// The gap between looks at pin 20 across the millis() wrap
void test_pin_20_gap_across_the_clock_wrap(void) {
    RateHold h;
    uint32_t t = 0xfffffe00u;
    TEST_ASSERT_TRUE(h.lookDue(t));
    h.look(false, t);
    TEST_ASSERT_TRUE(h.peekDue(2000, t));
    h.peek(false, t);
    TEST_ASSERT_FALSE(h.peekDue(2000, t + RateHold::kPeekEveryMs - 1));   // past the wrap, still inside the gap
    TEST_ASSERT_TRUE(h.peekDue(2000, t + RateHold::kPeekEveryMs));
}

// A new hold starts clean: the looks of the one before do not count
void test_a_new_hold_starts_from_nothing(void) {
    RateHold h;
    TEST_ASSERT_TRUE(h.lookDue(0));
    TEST_ASSERT_EQUAL_UINT8(RATE_HOLD, h.look(true, 0));
    h.reset();
    TEST_ASSERT_TRUE(h.lookDue(50));             // at once, whatever the gap since the last look
    TEST_ASSERT_EQUAL_UINT8(RATE_HOLD, h.look(true, 50));
    TEST_ASSERT_EQUAL_UINT16(1, h.looks());
    TEST_ASSERT_EQUAL_UINT32(0, h.heldMs(50));
}

// millis() wraps after 49 days
void test_the_clock_wrap_changes_nothing(void) {
    RateHold h;
    uint32_t t = 0xffffff00u;
    TEST_ASSERT_TRUE(h.lookDue(t));
    TEST_ASSERT_EQUAL_UINT8(RATE_HOLD, h.look(false, t));
    TEST_ASSERT_FALSE(h.lookDue(t + 50));
    TEST_ASSERT_TRUE(h.lookDue(t + 0x180));      // past the wrap
    TEST_ASSERT_EQUAL_UINT8(RATE_HOLD, h.look(false, t + 0x180));
    TEST_ASSERT_EQUAL_UINT32(0x180, h.heldMs(t + 0x180));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_only_a_change_between_the_two_sd_rates);
    RUN_TEST(test_a_picture_is_followed_at_the_second_look);
    RUN_TEST(test_black_holds_until_the_source_goes_back);
    RUN_TEST(test_a_single_look_with_content_decides_nothing);
    RUN_TEST(test_black_never_follows_by_itself);
    RUN_TEST(test_listening_starts_with_the_first_black_look);
    RUN_TEST(test_pin_20_waits_for_a_settled_decoder);
    RUN_TEST(test_composite_only_is_followed_at_the_second_look);
    RUN_TEST(test_black_on_both_then_the_picture);
    RUN_TEST(test_in_a_row_is_across_both_kinds_of_look);
    RUN_TEST(test_looks_without_a_hold_decide_nothing);
    RUN_TEST(test_pin_20_gap_across_the_clock_wrap);
    RUN_TEST(test_a_new_hold_starts_from_nothing);
    RUN_TEST(test_the_clock_wrap_changes_nothing);
    return UNITY_END();
}
