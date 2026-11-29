#ifndef MBAACC_WIN32_TIMING_BACKEND_HPP
#define MBAACC_WIN32_TIMING_BACKEND_HPP
#include "FrameRateManager.hpp"
#include "AdaptiveWait.hpp"

namespace mbaacc {
namespace pacing {

class Win32TimingBackend : public TimingBackend {
  public:
    Win32TimingBackend();
    ~Win32TimingBackend();
    bool Initialize(bool preferHighResolution = true);
    void Shutdown();
    FrameTick Frequency() const {
        return frequency_;
    }
    bool Now(FrameTick& tick);
    bool WaitUntil(FrameTick deadline);
    bool UsesHighResolutionTimer() const {
        return timer_ != 0;
    }
    bool UsesMmcss() const {
        return schedulingHandle_ != 0;
    }
    FrameTick SpinGuardTicks() const {
        return adaptive_.GuardTicks();
    }

  private:
    FrameTick frequency_;
    FrameTick spinGuard_; // 1 ms high-res; 2 ms legacy Sleep path.
    void* timer_;
    void* multimediaModule_;
    bool timerPeriodSet_;
    AdaptiveWait adaptive_;
    void* counterFunction_;
    void* sleepFunction_;
    void* schedulingModule_;
    void* schedulingHandle_;
    Win32TimingBackend(const Win32TimingBackend&);
    Win32TimingBackend& operator=(const Win32TimingBackend&);
};

} // namespace pacing
} // namespace mbaacc
#endif
