// The back buffer onto the window's drawable, scaled (point when the sizes match, linear otherwise).
#include <metal_stdlib>
using namespace metal;

struct PresentVertex {
    float4 position [[position]];
    float2 uv;
};

vertex PresentVertex presentVertex(uint vertexId [[vertex_id]]) {
    float2 position = float2(vertexId == 1 ? 3.0 : -1.0, vertexId == 2 ? 3.0 : -1.0);
    PresentVertex out;
    out.position = float4(position, 0.0, 1.0);
    out.uv = float2(position.x * 0.5 + 0.5, 0.5 - position.y * 0.5);
    return out;
}

fragment float4 presentFragment(PresentVertex in [[stage_in]], texture2d<float> source [[texture(0)]],
                                sampler filter [[sampler(0)]]) {
    return float4(source.sample(filter, in.uv).rgb, 1.0);
}
