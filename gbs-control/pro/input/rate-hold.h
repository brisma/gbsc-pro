// A 50 <-> 60 Hz change of an SD source on the RGB wires: pure.
// A console can leave its rate for a few seconds with a black screen and come back (a PlayStation resets its video
// chip to 60 Hz whenever a PAL game starts or changes scene: 1.4 to 5 s measured). Following it loads two tables and
// moves the output rate twice: the TV drops the picture each time, and the HDMI converter can stay on a wrong format.
// So nothing here goes by time. The change is followed once a picture shows on the wires in the new rate (a 50/60
// switch on the console: at the first looks); while they are black the loaded table stays, and the source going
// back to the loaded rate ends it with nothing loaded. Black wires can also be another console that drives pin 20
// alone (composite video on the same SCART): the decoder listens there meanwhile, and a picture on pin 20 with flat
// wires at two looks in a row follows the change, so the input search finds it. Black on both: nothing to show,
// the table stays.
#pragma once
#include <stdint.h>

enum : uint8_t { RATE_HOLD, RATE_FOLLOW };
enum : uint8_t { RATE_WHY_NONE, RATE_WHY_PICTURE, RATE_WHY_COMPOSITE };

// The loaded and the detected standard are the two SD rates (1 = 60 Hz, 2 = 50 Hz)
bool rateHoldChange(uint8_t loadedMode, uint8_t detectedMode);

class RateHold {
public:
    static const uint8_t kPictureLooks = 2;        // a picture on the wires at two looks in a row
    static const uint8_t kCompositeLooks = 2;      // a picture on pin 20 with flat wires, the same
    static const uint32_t kLookGapMs = 100;        // between two looks at the wires (one costs ~150 ms of I2C reads)
    // The first look at pin 20 once the decoder has held its lock this long (one that locked 0.3 s ago reads a
    // settling as content), then one every kPeekEveryMs
    static const uint32_t kDecoderSettleMs = 1000, kPeekEveryMs = 1000;
    // A syncwatcher pass with the source stable in the other rate. True = sample the wires now and call look()
    bool lookDue(uint32_t now);
    uint8_t look(bool picture, uint32_t now);      // RATE_HOLD or RATE_FOLLOW (why() says which rule)
    bool listenWanted() const { return active_ && black_; }   // from the first black look on
    // lockedMs: how long the decoder has reported a lock on pin 20 (0 = not listening, or no lock)
    bool peekDue(uint32_t lockedMs, uint32_t now) const;
    uint8_t peek(bool compositeOnly, uint32_t now);   // a picture on pin 20 and flat wires at this look
    void reset();                                  // the change was followed, or the source left the other rate
    bool holding() const { return active_; }
    bool takeFirstBlack();                         // true once per hold, after its first black look (one log line)
    uint32_t heldMs(uint32_t now) const { return active_ ? now - since_ : 0; }
    uint16_t looks() const { return looks_; }
    uint8_t why() const { return why_; }
private:
    bool active_ = false, black_ = false, peeked_ = false, firstBlack_ = false;
    uint8_t pictures_ = 0, composites_ = 0, why_ = RATE_WHY_NONE;
    uint16_t looks_ = 0;
    uint32_t since_ = 0, lastLook_ = 0, lastPeek_ = 0;
};

bool rateHoldActive();   // gbs-control.ino: the loaded table is kept through a change of rate right now
