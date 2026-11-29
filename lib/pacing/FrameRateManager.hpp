#ifndef MBAACC_FRAME_RATE_MANAGER_HPP
#define MBAACC_FRAME_RATE_MANAGER_HPP

#if defined(_MSC_VER)
typedef __int64 FrameTick;
#else
#include <stdint.h>
typedef int64_t FrameTick;
#endif

namespace mbaacc {
namespace pacing {

// New replacement design, not a reconstruction of 0x0041FD60.
// One owner thread; callbacks must use the same monotonic clock and frequency.
class TimingBackend {
  public:
    virtual ~TimingBackend() {
    }
    virtual FrameTick Frequency() const = 0;
    virtual bool Now(FrameTick& tick) = 0;
    // Must return only at/after deadline, or report failure.
    virtual bool WaitUntil(FrameTick deadline) = 0;
};

struct FrameSample {
    FrameTick deadline;
    FrameTick released;
    FrameTick lateness;
    bool rebased; // Next deadline restarted from this release instead of the grid.
    bool bypassed;
    FrameSample() : deadline(0), released(0), lateness(0), rebased(false), bypassed(false) {
    }
};

class FrameRateManager {
  public:
    explicit FrameRateManager(TimingBackend& backend, unsigned rateMilliHz = 60000);
    // Call before the first managed frame and after focus/device/pause changes.
    // The next completion is scheduled one frame after this timestamp.
    bool Reset();
    // Transfer a completion limiter without adding a fresh interval after
    // backend setup. Tick must be a past completion on this backend's clock.
    bool resetAt(FrameTick completedTick);
    // Call exactly once per intended real-time frame, after update/render work.
    // Bypass is explicit (e.g. rollback replay); it resets the pacing phase.
    // A rendering skip alone does not necessarily imply bypass.
    // Rephase still waits for the current deadline, but schedules the next one
    // from the actual release, so lateness this frame is not caught up. Use it
    // for frames that stalled on an external event (e.g. remote netplay input)
    // so the schedule follows that event instead of hurrying back to the grid.
    bool FinishFrame(bool bypass, FrameSample& sample, bool rephase = false);
    FrameTick NextDeadline() const {
        return nextDeadline_;
    }

  private:
    void StartAt(FrameTick tick);
    void AdvanceDeadline();
    TimingBackend& backend_;
    FrameTick frequency_;
    FrameTick wholeFrameTicks_;
    FrameTick remainderTicks_;
    FrameTick nextDeadline_;
    FrameTick lastObserved_;
    FrameTick fractionalTicks_;
    unsigned rateMilliHz_;
    bool started_;
    FrameRateManager(const FrameRateManager&);
    FrameRateManager& operator=(const FrameRateManager&);
};

} // namespace pacing
} // namespace mbaacc
#endif
