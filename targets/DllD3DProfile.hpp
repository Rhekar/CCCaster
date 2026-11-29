#pragma once

#include <string>

// Per-frame Direct3D call profile for diagnosing slow rendering. Logging builds only, opt-in
// with CCCASTER_D3D_PROFILE=1, Wine only (on Windows the overlay's D3D hooks own these functions).
//
// Hooks the game device's methods (draws, state changes, resource creation, and Lock/Unlock
// on textures, surfaces and buffers) plus the game's EnterCriticalSection import, and records
// a call count and total time for each per rendered frame. A frame ends when the game calls
// Present; each row is tagged with the pacing trace's current index and frame. Calls from
// other threads are counted together in their own columns.
//
// CCCASTER_D3D_STATE_LOG=1 also installs the hooks and logs the render states, texture-stage
// states and shaders each draw uses: d3d_state_combos.csv lists each distinct combination,
// d3d_state_frames.csv the draws per combination in each frame, and d3d_pixel_shaders.txt the
// token streams of the pixel shaders by id.
namespace DllD3DProfile
{

// Install the hooks on the first call, using the game's device. Called on the game thread
// right before each Present, which also closes the current frame's row.
void frameEnd();

// Append unwritten rows to the profile file.
void flush ( const std::string& path );

} // namespace DllD3DProfile
