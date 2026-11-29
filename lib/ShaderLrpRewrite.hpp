#pragma once

#include <cstdint>
#include <vector>

// Rewrites each lrp in Direct3D 9 pixel shader bytecode (ps_2_0 and later) as an add
// into an unused temp register followed by a mad, which compute the same result:
//
//     lrp dst, a, b, c   ->   add rT, b, -c
//                             mad dst, a, rT, c
//
// Wine's Vulkan renderer (vkd3d-shader) cannot translate lrp and drops every draw that
// uses such a shader. Returns true and fills out when the shader had an lrp and every
// lrp could be rewritten; otherwise returns false and the shader should be used as is.
bool rewriteShaderLrp ( const uint32_t *code, std::vector<uint32_t>& out );
