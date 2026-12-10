#include <unity.h>
#include "wifi-power.h"

void setUp(void) {}
void tearDown(void) {}

void test_idle_sleep_can_be_disabled(void) {
    TEST_ASSERT_FALSE(wifiPowerMaySleep(false, 60000));
    TEST_ASSERT_FALSE(wifiPowerMaySleep(true, 29999));
    TEST_ASSERT_TRUE(wifiPowerMaySleep(true, 30000));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_idle_sleep_can_be_disabled);
    return UNITY_END();
}
