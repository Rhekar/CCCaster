#ifndef MBAACC_ADAPTIVE_WAIT_HPP
#define MBAACC_ADAPTIVE_WAIT_HPP
#include "FrameRateManager.hpp"

namespace mbaacc {
namespace pacing {
// Owner-thread only. Update after release, never scan history in the final spin.
class AdaptiveWait {
  public:
    AdaptiveWait() : frequency_(0), minimum_(0), guard_(0), index_(0) {
        for (unsigned i = 0; i < 64; ++i)
            overshoot_[i] = 0;
    }
    void Reset(FrameTick frequency, unsigned minimumUs) {
        frequency_ = frequency;
        minimum_ = (frequency * minimumUs + 999999) / 1000000;
        guard_ = minimum_;
        index_ = 0;
        for (unsigned i = 0; i < 64; ++i)
            overshoot_[i] = 0;
    }
    void Observe(FrameTick overshoot) {
        overshoot_[index_++ % 64] = overshoot > 0 ? overshoot : 0;
        FrameTick maximum = 0;
        for (unsigned i = 0; i < 64; ++i)
            if (overshoot_[i] > maximum)
                maximum = overshoot_[i];
        const FrameTick margin = (frequency_ + 3999) / 4000; // 250 us extra headroom.
        const FrameTick ceiling = (frequency_ * 3 + 999) / 1000;
        const FrameTick desired = maximum + margin;
        guard_ = desired < minimum_ ? minimum_ : desired > ceiling ? ceiling : desired;
    }
    FrameTick GuardTicks() const {
        return guard_;
    }

  private:
    FrameTick frequency_, minimum_, guard_, overshoot_[64];
    unsigned index_;
};
} // namespace pacing
} // namespace mbaacc
#endif
