#include "FrameRateManager.hpp"

namespace mbaacc {
namespace pacing {

FrameRateManager::FrameRateManager(TimingBackend& backend, unsigned rateMilliHz)
    : backend_(backend), frequency_(backend.Frequency()),
      wholeFrameTicks_(frequency_ > 0 && frequency_ <= 0x7fffffffffffffffLL / 1000 && rateMilliHz ? frequency_ * 1000 / rateMilliHz : 0),
      remainderTicks_(wholeFrameTicks_ ? frequency_ * 1000 % rateMilliHz : 0),
      nextDeadline_(0), lastObserved_(0), fractionalTicks_(0), rateMilliHz_(rateMilliHz), started_(false) {}

void FrameRateManager::AdvanceDeadline() {
    nextDeadline_ += wholeFrameTicks_;
    fractionalTicks_ += remainderTicks_;
    if (fractionalTicks_ >= rateMilliHz_) {
        ++nextDeadline_;
        fractionalTicks_ -= rateMilliHz_;
    }
}

void FrameRateManager::StartAt(FrameTick tick) {
    nextDeadline_ = tick;
    lastObserved_ = tick;
    fractionalTicks_ = 0;
    AdvanceDeadline();
    started_ = true;
}

bool FrameRateManager::Reset() {
    FrameTick now;
    started_ = false;
    if (wholeFrameTicks_ == 0 || !backend_.Now(now))
        return false;
    StartAt(now);
    return true;
}

bool FrameRateManager::resetAt(FrameTick completedTick) {
    started_ = false;
    if (wholeFrameTicks_ == 0)
        return false;
    StartAt(completedTick);
    return true;
}

bool FrameRateManager::FinishFrame(bool bypass, FrameSample& sample, bool rephase) {
    sample = FrameSample();
    FrameTick now;
    if (wholeFrameTicks_ == 0 || !backend_.Now(now)) {
        started_ = false;
        return false;
    }
    if (!started_ || now < lastObserved_)
        StartAt(now);
    if (bypass) {
        StartAt(now);
        sample.deadline = now;
        sample.released = now;
        sample.bypassed = true;
        return true;
    }
    sample.deadline = nextDeadline_;
    if (now < nextDeadline_) {
        if (!backend_.WaitUntil(nextDeadline_) || !backend_.Now(now) || now < nextDeadline_) {
            started_ = false;
            return false;
        }
    }
    sample.released = now;
    sample.lateness = now - nextDeadline_;
    lastObserved_ = now;
    // Ceil(ticks per requested frame): one full frame late, including non-divisible clocks.
    if (rephase || sample.lateness >= wholeFrameTicks_ + (remainderTicks_ != 0 ? 1 : 0)) {
        StartAt(now);
        sample.rebased = true;
    } else {
        // Advance from the previous target, never from a normal late wakeup.
        AdvanceDeadline();
    }
    return true;
}

} // namespace pacing
} // namespace mbaacc
