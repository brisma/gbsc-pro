#include "rate-hold.h"

bool rateHoldChange(uint8_t loadedMode, uint8_t detectedMode) {
    return (loadedMode == 1 && detectedMode == 2) || (loadedMode == 2 && detectedMode == 1);
}

bool RateHold::lookDue(uint32_t now) {
    if (!active_) {
        reset();
        active_ = true;
        since_ = now;
        why_ = RATE_WHY_NONE;
        return true;
    }
    return now - lastLook_ >= kLookGapMs;
}

uint8_t RateHold::look(bool picture, uint32_t now) {
    if (!active_) return RATE_HOLD;
    lastLook_ = now;
    if (looks_ < 0xffff) looks_++;
    if (picture) {
        composites_ = 0;   // "in a row" is across both kinds of look
        if (++pictures_ >= kPictureLooks) { why_ = RATE_WHY_PICTURE; return RATE_FOLLOW; }
    } else {
        pictures_ = 0;
        if (!black_) firstBlack_ = true;
        black_ = true;
    }
    return RATE_HOLD;
}

bool RateHold::peekDue(uint32_t lockedMs, uint32_t now) const {
    if (!active_ || !black_ || lockedMs < kDecoderSettleMs) return false;
    return !peeked_ || now - lastPeek_ >= kPeekEveryMs;
}

uint8_t RateHold::peek(bool compositeOnly, uint32_t now) {
    if (!active_) return RATE_HOLD;
    peeked_ = true;
    lastPeek_ = now;
    if (!compositeOnly) { composites_ = 0; return RATE_HOLD; }
    pictures_ = 0;         // its own sample of the wires was flat
    if (++composites_ >= kCompositeLooks) { why_ = RATE_WHY_COMPOSITE; return RATE_FOLLOW; }
    return RATE_HOLD;
}

bool RateHold::takeFirstBlack() {
    bool f = firstBlack_;
    firstBlack_ = false;
    return f;
}

void RateHold::reset() {
    active_ = black_ = peeked_ = firstBlack_ = false;
    pictures_ = composites_ = 0;
    looks_ = 0;
}
