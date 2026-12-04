#pragma once

struct IDirect3DDevice9;

// Sampling a texture while it is still bound as a render target is undefined in Direct3D 9. The game does it in many
// places: it keeps its three scene targets bound for the whole scene, and the post effects (wall bounce and guard break
// distortion, the pause / retry / win quote text boxes, the sakura bloom, blurs) then sample those same textures. Old
// drivers returned the intended texels, current NVIDIA drivers return black or stale tiles.
//
// This hooks the device's draw calls and the state setters that decide what is bound where. A draw that would sample a
// bound target instead samples a copy of that target taken just before the draw, and the original texture is put back
// straight afterwards. Draws without the problem are not touched.

namespace DllRtHazard
{

// Installs the hooks the first time it is given the game's device, does nothing afterwards
void install ( IDirect3DDevice9 *device );

// The device is about to be reset: forget the bindings and release the copies (they live in the default pool)
void invalidate();

} // namespace DllRtHazard
