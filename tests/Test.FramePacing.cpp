#ifndef RELEASE
#include <gtest/gtest.h>
#include "pacing/FrameRateManager.hpp"

namespace {
using namespace mbaacc::pacing;
struct Clock : TimingBackend {
    FrameTick frequency, now = 0, overshoot = 0;
    unsigned waits = 0;
    explicit Clock(FrameTick hz) : frequency(hz) {}
    FrameTick Frequency() const override { return frequency; }
    bool Now(FrameTick& tick) override { tick = now; return true; }
    bool WaitUntil(FrameTick deadline) override {
        ++waits; now = deadline + overshoot; return true;
    }
};

TEST(FramePacing, MaintainsSixtyHzGridAcrossJitterAndFractionalCounterTicks) {
    Clock clock(10000003);
    clock.now = FrameTick(1) << 42;
    const FrameTick epoch = clock.now;
    FrameRateManager manager(clock);
    ASSERT_TRUE(manager.Reset());
    FrameSample sample;
    for (FrameTick frame = 1; frame <= 1000000; ++frame) {
        clock.overshoot = frame % 79;
        ASSERT_TRUE(manager.FinishFrame(false, sample));
        ASSERT_EQ(epoch + frame * clock.frequency / 60, sample.deadline);
    }
}

TEST(FramePacing, OrdinaryLateReleaseDoesNotShiftTheNextDeadline) {
    Clock clock(60000);
    FrameRateManager manager(clock);
    ASSERT_TRUE(manager.Reset());
    clock.now = 1500;
    FrameSample sample;

    ASSERT_TRUE(manager.FinishFrame(false, sample));

    EXPECT_EQ(2000, manager.NextDeadline());
    EXPECT_EQ(0u, clock.waits);
}

TEST(FramePacing, FullFrameOverrunDiscardsCatchUpDebt) {
    Clock clock(60000);
    FrameRateManager manager(clock);
    ASSERT_TRUE(manager.Reset());
    clock.now = 2500;
    FrameSample sample;

    ASSERT_TRUE(manager.FinishFrame(false, sample));

    EXPECT_TRUE(sample.rebased);
    EXPECT_EQ(3500, manager.NextDeadline());
}

TEST(FramePacing, FastForwardBypassStartsANewPhaseWithoutWaiting) {
    Clock clock(60000);
    FrameRateManager manager(clock);
    ASSERT_TRUE(manager.Reset());
    clock.now = 250;
    FrameSample sample;

    ASSERT_TRUE(manager.FinishFrame(true, sample));

    EXPECT_EQ(0u, clock.waits);
    EXPECT_EQ(1250, manager.NextDeadline());
}

TEST(FramePacing, RephasedLateReleaseSchedulesFromTheRelease) {
    Clock clock(60000);
    FrameRateManager manager(clock);
    ASSERT_TRUE(manager.Reset());
    clock.now = 1500;
    FrameSample sample;

    ASSERT_TRUE(manager.FinishFrame(false, sample, true));

    EXPECT_EQ(2500, manager.NextDeadline());
}

TEST(FramePacing, RephasedEarlyFrameStillWaitsForItsDeadline) {
    Clock clock(60000);
    FrameRateManager manager(clock);
    ASSERT_TRUE(manager.Reset());
    clock.now = 250;
    FrameSample sample;

    ASSERT_TRUE(manager.FinishFrame(false, sample, true));

    EXPECT_EQ(1000, sample.released);
}

TEST(FramePacing, SupportsFractionalRequestedRates) {
    Clock clock(10000000);
    FrameRateManager manager(clock, 59940);
    ASSERT_TRUE(manager.Reset());
    FrameSample sample;
    for (FrameTick frame = 1; frame <= 60000; ++frame) {
        ASSERT_TRUE(manager.FinishFrame(false, sample));
        ASSERT_EQ(frame * 10000000000LL / 59940, sample.deadline);
    }
}

TEST(FramePacing, RejectsZeroRateWithoutWaiting) {
    Clock clock(10000000);
    FrameRateManager manager(clock, 0);
    FrameSample sample;

    EXPECT_FALSE(manager.FinishFrame(false, sample));
    EXPECT_EQ(0u, clock.waits);
}
}
#endif
