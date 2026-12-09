// A full-target triangle in one colour: Clear when the pass is already open (or has a rectangle list), which the load
// action cannot do.
#include <metal_stdlib>
using namespace metal;

struct ClearConstants {
    float4 color;
};

vertex float4 clearVertex(uint vertexId [[vertex_id]]) {
    float2 position = float2(vertexId == 1 ? 3.0 : -1.0, vertexId == 2 ? 3.0 : -1.0);
    return float4(position, 0.0, 1.0);
}

fragment float4 clearFragment(constant ClearConstants& constants [[buffer(0)]]) {
    return constants.color;
}
