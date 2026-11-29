#include "Win32TimingBackend.hpp"
#include "Win32Api.hpp"
#include "CpuRelax.hpp"

namespace mbaacc {
namespace pacing {
namespace {
typedef HANDLE(WINAPI* CreateTimerFunction)(LPSECURITY_ATTRIBUTES, LPCWSTR, DWORD, ACCESS_MASK);
typedef UINT(WINAPI* TimerPeriodFunction)(UINT);
typedef BOOL(WINAPI* CounterFunction)(LARGE_INTEGER*);
typedef void(WINAPI* SleepFunction)(DWORD);
typedef HANDLE(WINAPI* JoinSchedulingFunction)(LPCWSTR, DWORD*);
typedef BOOL(WINAPI* PriorityFunction)(HANDLE, int);
typedef BOOL(WINAPI* RevertSchedulingFunction)(HANDLE);
const DWORD highResolutionTimerFlag = 0x00000002;
const ACCESS_MASK timerAccess = 0x00100002; // SYNCHRONIZE | TIMER_MODIFY_STATE
} // namespace

Win32TimingBackend::Win32TimingBackend()
    : frequency_(0), spinGuard_(0), timer_(0), multimediaModule_(0), timerPeriodSet_(false),
      counterFunction_(0), sleepFunction_(0), schedulingModule_(0), schedulingHandle_(0) {
}

Win32TimingBackend::~Win32TimingBackend() {
    Shutdown();
}

bool Win32TimingBackend::Initialize(bool preferHighResolution) {
    Shutdown();
    LARGE_INTEGER frequency;
    if (!QueryPerformanceFrequency(&frequency) || frequency.QuadPart < 60)
        return false;
    frequency_ = frequency.QuadPart;
    // Resolve exports rather than reading MBAA's game-virtual IAT. If a host
    // detours the exports themselves, provide a separate TimingBackend using
    // that host's saved originals instead of constructing this backend.
    HMODULE kernel = GetModuleHandleW(L"kernel32.dll");
    counterFunction_ = reinterpret_cast<void*>(GetProcAddress(kernel, "QueryPerformanceCounter"));
    sleepFunction_ = reinterpret_cast<void*>(GetProcAddress(kernel, "Sleep"));
    if (!counterFunction_ || !sleepFunction_) {
        Shutdown();
        return false;
    }
    // Resolve dynamically: the VC8 import library predates CreateWaitableTimerExW.
    CreateTimerFunction createTimer = reinterpret_cast<CreateTimerFunction>(
        GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "CreateWaitableTimerExW"));
    if (preferHighResolution && createTimer)
        timer_ = createTimer(0, 0, highResolutionTimerFlag, timerAccess);
    if (timer_) {
        spinGuard_ = frequency_ / 1000 + (frequency_ % 1000 != 0 ? 1 : 0);
    } else {
        multimediaModule_ = LoadLibraryW(L"winmm.dll");
        TimerPeriodFunction beginPeriod =
            multimediaModule_ ? reinterpret_cast<TimerPeriodFunction>(GetProcAddress(
                                    static_cast<HMODULE>(multimediaModule_), "timeBeginPeriod"))
                              : 0;
        TimerPeriodFunction endPeriod =
            multimediaModule_ ? reinterpret_cast<TimerPeriodFunction>(GetProcAddress(
                                    static_cast<HMODULE>(multimediaModule_), "timeEndPeriod"))
                              : 0;
        if (!beginPeriod || !endPeriod || beginPeriod(1) != 0) {
            Shutdown();
            return false;
        }
        timerPeriodSet_ = true;
        spinGuard_ = frequency_ / 500 + (frequency_ % 500 != 0 ? 1 : 0);
    }
    adaptive_.Reset(frequency_, timer_ ? 1000 : 2000);
    schedulingModule_ = LoadLibraryW(L"avrt.dll");
    if (schedulingModule_) {
        HMODULE module = static_cast<HMODULE>(schedulingModule_);
        JoinSchedulingFunction join = reinterpret_cast<JoinSchedulingFunction>(
            GetProcAddress(module, "AvSetMmThreadCharacteristicsW"));
        PriorityFunction priority =
            reinterpret_cast<PriorityFunction>(GetProcAddress(module, "AvSetMmThreadPriority"));
        RevertSchedulingFunction revert = reinterpret_cast<RevertSchedulingFunction>(
            GetProcAddress(module, "AvRevertMmThreadCharacteristics"));
        DWORD index = 0;
        if (join && priority && revert) {
            schedulingHandle_ = join(L"Games", &index);
            if (schedulingHandle_ && !priority(static_cast<HANDLE>(schedulingHandle_), 1)) {
                revert(static_cast<HANDLE>(schedulingHandle_));
                schedulingHandle_ = 0;
            }
        }
    }
    return true;
}

void Win32TimingBackend::Shutdown() {
    if (schedulingHandle_) {
        RevertSchedulingFunction revert = reinterpret_cast<RevertSchedulingFunction>(GetProcAddress(
            static_cast<HMODULE>(schedulingModule_), "AvRevertMmThreadCharacteristics"));
        revert(static_cast<HANDLE>(schedulingHandle_));
    }
    if (schedulingModule_)
        FreeLibrary(static_cast<HMODULE>(schedulingModule_));
    schedulingModule_ = 0;
    schedulingHandle_ = 0;
    if (timer_)
        CloseHandle(static_cast<HANDLE>(timer_));
    if (timerPeriodSet_) {
        TimerPeriodFunction endPeriod = reinterpret_cast<TimerPeriodFunction>(
            GetProcAddress(static_cast<HMODULE>(multimediaModule_), "timeEndPeriod"));
        endPeriod(1);
    }
    if (multimediaModule_)
        FreeLibrary(static_cast<HMODULE>(multimediaModule_));
    timer_ = 0;
    multimediaModule_ = 0;
    timerPeriodSet_ = false;
    frequency_ = 0;
    counterFunction_ = 0;
    sleepFunction_ = 0;
}

bool Win32TimingBackend::Now(FrameTick& tick) {
    LARGE_INTEGER counter;
    if (!counterFunction_ || !reinterpret_cast<CounterFunction>(counterFunction_)(&counter))
        return false;
    tick = counter.QuadPart;
    return true;
}

bool Win32TimingBackend::WaitUntil(FrameTick deadline) {
    if (!frequency_)
        return false;
    spinGuard_ = adaptive_.GuardTicks();
    FrameTick maximumOvershoot = 0;
    FrameTick coarseDue = 0;
    for (;;) {
        FrameTick now;
        if (!Now(now))
            return false;
        if (coarseDue) {
            if (now - coarseDue > maximumOvershoot)
                maximumOvershoot = now - coarseDue;
            coarseDue = 0;
        }
        if (now >= deadline) {
            adaptive_.Observe(maximumOvershoot);
            return true;
        }
        const FrameTick remaining = deadline - now;
        if (remaining > spinGuard_) {
            const FrameTick available = remaining - spinGuard_;
            // A session may start more than one frame in the future. Keep each
            // kernel wait below 50 ms, then recheck the absolute deadline.
            const FrameTick coarseTicks = available > frequency_ / 20 ? frequency_ / 20 : available;
            if (timer_) {
                // Relative due time in 100 ns units. Split seconds to avoid
                // multiplying a full QPC timestamp. Each wait is at most 50 ms.
                const FrameTick units =
                    (coarseTicks / frequency_) * 10000000 +
                    static_cast<FrameTick>(
                        (static_cast<double>(coarseTicks % frequency_) * 10000000.0) /
                        static_cast<double>(frequency_));
                if (units > 0) {
                    LARGE_INTEGER due;
                    due.QuadPart = -units;
                    coarseDue = now + coarseTicks;
                    if (!SetWaitableTimer(static_cast<HANDLE>(timer_), &due, 0, 0, 0, 0) ||
                        WaitForSingleObject(static_cast<HANDLE>(timer_), 100) != WAIT_OBJECT_0)
                        return false;
                    continue;
                }
            } else {
                const DWORD milliseconds = static_cast<DWORD>(
                    static_cast<double>(coarseTicks) * 1000.0 / static_cast<double>(frequency_));
                if (milliseconds) {
                    coarseDue = now + static_cast<FrameTick>(milliseconds) * frequency_ / 1000;
                    reinterpret_cast<SleepFunction>(sleepFunction_)(milliseconds);
                    continue;
                }
            }
        }
        // The OS can still preempt this thread; lateness is measured by the core.
        cpuRelax();
    }
}

} // namespace pacing
} // namespace mbaacc
