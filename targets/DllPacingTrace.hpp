#pragma once

#include <cstdint>
#include <string>

// Pacing tracing is enabled by default in logging and release builds.
// CCCASTER_PACING_TRACE=0 disables tracing in any build.
// Socket reads and trace writes run on the game thread.
// Rows are buffered and appended to CSV at round end and on exit.
namespace PacingTrace
{

enum FrameKind : uint8_t { NormalFrame = 0, RerunFrame = 1 };

bool enabled();

// Start a row for a frame; gameState is the NetplayState value (character select or in game).
void frameStart ( uint32_t index, uint32_t frame, FrameKind kind, uint8_t delay, uint8_t rollback, uint8_t gameState );

// The input wait loop finished; waited is true if any check found the peer not ready.
void pollDone ( bool waited, uint32_t polls );

// Duration of a rollback state save on the current row, in QPC ticks.
void addSaveTicks ( int64_t ticks );

// A rollback was started from the current row, re-running depth frames.
void rollback ( uint32_t depth );

// The peer's inputs for this transition index now reach endFrame (exclusive).
void remoteEndFrame ( uint32_t index, uint32_t endFrame );

// Start of each phase of the game's frame (GoesToGameLoop0) for the current row: the game
// update, building the render list, and drawing. Present follows the drawing.
void updateStart();
void prepStart();
void drawStart();

// Finer probes for the time between the input poll and the game update. callbackEnd marks each
// return from Caster's main-loop callback (the last one before the game loop counts). The game's
// message loop then peeks for and dispatches window messages, each followed by another callback.
// gameLoopStart is the entry to GoesToGameLoop0 (0x0040e390); its first calls update the input
// devices, then inputMapStart is the call to 0x0048e0a0, which maps device input to the players.
void callbackEnd();
void peekStart();
void peekEnd();
void dispatchStart ( uint32_t message );
void dispatchEnd();
void gameLoopStart();
void inputMapStart();

// The real IDirect3DDevice9::Present call for the current row.
void presentStart();
void presentEnd();

// Frame limiter entry and exit for the current row (after Present).
void limiterEnter ( uint8_t mode );
void limiterExit();

// The index and frame of the current row; false (leaving both unchanged) when there is none.
bool currentFrame ( uint32_t& index, uint32_t& frame );

// Append unwritten rows to the trace file.
void flush ( const std::string& path );

int64_t now();

} // namespace PacingTrace
