#pragma once

// Wine's Vulkan renderer cannot translate the D3D9 lrp instruction and drops every draw
// that uses such a pixel shader; the game's TecMagicCircuitDraw effect (the meter gauge
// fill) is one. This hooks pixel shader creation and rewrites lrp (ShaderLrpRewrite)
// before the shader reaches Wine.
namespace DllShaderLrpFix
{

// Hook Direct3DCreate9 so the device's CreatePixelShader can be hooked once it exists.
// Call before the game creates its device. Wine only.
void install();

} // namespace DllShaderLrpFix
