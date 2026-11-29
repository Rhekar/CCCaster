#pragma once

#include <cstdint>
#include "FrameLimiterMode.hpp"



namespace DllFrameRate
{

extern int POLL_TIMEOUT;

extern double desiredFps;

extern double actualFps;

void configure(FrameLimiterMode mode);
void gameLoaded(bool startupFramestep);
void applyPendingConfiguration();
void shutdown();
// Game thread: this frame stalled waiting for remote input or RngState.
void remoteInputWaited();

void limitFPS();

// Frame-start deadline modes (and the original deadline modes with CCCASTER_INPUT_WINDOW):
// wait for this frame's release at the top of the game's main loop, before input is read.
// Game thread only.
void waitForFrameStart();

// Timeout for one poll of the input loop. After a release with the input wait it is the rest of
// the input window (1 ms in local play); otherwise the usual POLL_TIMEOUT. The no-input-wait
// modes do not use it after a release (see readsPendingInputOnly).
int inputPollTimeout ( bool local );

// True while the input window after this frame's release is still open.
bool inputWindowOpen();

// True after a release in the no-input-wait modes: the input loop reads only the input that has
// already arrived instead of polling for a fixed time.
bool readsPendingInputOnly();

// The input loop for this frame finished; the next one waits for the next release.
void inputLoopDone();

}

extern "C" __attribute__((visibility("default"))) void setDesiredFPS(double desiredFps_);
