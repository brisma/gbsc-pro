#pragma once
#include <stdint.h>

inline bool wifiPowerMaySleep(bool allowed, uint32_t idleMs) {
    return allowed && idleMs >= 30000;
}
