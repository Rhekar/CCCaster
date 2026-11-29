#pragma once

// Stored values 0/1 retain the old frameLimiter setting's meaning.
enum class FrameLimiterMode : unsigned {
    CurrentCaster = 0,
    OriginalGame = 1,
    DeadlineHighResolution = 2,
    DeadlineSleep = 3,
    // Wait for the frame's release at the top of the main loop, before input is read, then keep
    // reading the opponent's input until the input window closes.
    DeadlineFrameStartInputWait = 4,
    // Wait for the frame's release at the top of the main loop, then run as soon as input is ready.
    DeadlineFrameStart = 5,
    // Wait for the frame's release before Present, then keep reading the opponent's input for the
    // next frame until the input window closes.
    DeadlinePresentInputWait = 6,
    // Wait for the frame's release before Present, then run the next frame as soon as input is ready.
    DeadlinePresent = 7
};

inline FrameLimiterMode frameLimiterMode(unsigned value) {
    return value <= 7 ? static_cast<FrameLimiterMode>(value) : FrameLimiterMode::CurrentCaster;
}

inline const char* frameLimiterModeName(FrameLimiterMode mode) {
    switch (mode) {
    case FrameLimiterMode::OriginalGame: return "Original game";
    case FrameLimiterMode::DeadlineHighResolution: return "Deadline + high-resolution timer";
    case FrameLimiterMode::DeadlineSleep: return "Deadline + Sleep";
    case FrameLimiterMode::DeadlineFrameStartInputWait: return "Deadline at frame start + input wait";
    case FrameLimiterMode::DeadlineFrameStart: return "Deadline at frame start, no input wait";
    case FrameLimiterMode::DeadlinePresentInputWait: return "Deadline at Present + input wait";
    case FrameLimiterMode::DeadlinePresent: return "Deadline at Present, no input wait";
    default: return "Current Caster";
    }
}
