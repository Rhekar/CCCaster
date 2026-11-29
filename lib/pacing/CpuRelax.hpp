#ifndef MBAACC_CPU_RELAX_HPP
#define MBAACC_CPU_RELAX_HPP

#if defined(_MSC_VER)
#include <intrin.h>
#elif defined(__i386__) || defined(__x86_64__)
#include <immintrin.h>
#endif

namespace mbaacc {
namespace pacing {

// Spin-wait hint for one pass of a busy loop: the CPU uses less power and
// gives the other hyper-thread on the core more room. It does not give up the
// time slice; std::this_thread::yield would, and could return past a deadline.
inline void cpuRelax() {
#if defined(_M_IX86) || defined(_M_X64) || defined(__i386__) || defined(__x86_64__)
    _mm_pause();
#elif defined(_MSC_VER) && (defined(_M_ARM) || defined(_M_ARM64))
    __yield();
#elif defined(__arm__) || defined(__aarch64__)
    __asm__ __volatile__("yield");
#endif
    // Other architectures: plain spin, no hint.
}

} // namespace pacing
} // namespace mbaacc
#endif
