// A full-target triangle in one colour and depth: Clear when the pass is already open (or has a rectangle list), which
// the load action cannot do. The depth and stencil are written through the depth-stencil state.
#include <metal_stdlib>
using namespace metal;

struct ClearConstants {
    float4 color;
    float4 depth;  // x
};

vertex float4 clearVertex(uint vertexId [[vertex_id]], constant ClearConstants& constants [[buffer(0)]]) {
    float2 position = float2(vertexId == 1 ? 3.0 : -1.0, vertexId == 2 ? 3.0 : -1.0);
    return float4(position, constants.depth.x, 1.0);
}

fragment float4 clearFragment(constant ClearConstants& constants [[buffer(0)]]) {
    return constants.color;
}
