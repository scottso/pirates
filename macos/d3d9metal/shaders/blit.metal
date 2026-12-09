// StretchRect: a texture rectangle onto the viewport (the destination rectangle), point or linear by the sampler.
#include <metal_stdlib>
using namespace metal;

struct BlitConstants {
    float4 uvRect;  // u0, v0, u1, v1 of the source rectangle
};

struct BlitVertex {
    float4 position [[position]];
    float2 uv;
};

vertex BlitVertex blitVertex(uint vertexId [[vertex_id]], constant BlitConstants& constants [[buffer(0)]]) {
    float2 position = float2(vertexId == 1 ? 3.0 : -1.0, vertexId == 2 ? 3.0 : -1.0);
    float2 fraction = float2(position.x * 0.5 + 0.5, 0.5 - position.y * 0.5);
    BlitVertex out;
    out.position = float4(position, 0.0, 1.0);
    out.uv = mix(constants.uvRect.xy, constants.uvRect.zw, fraction);
    return out;
}

fragment float4 blitFragment(BlitVertex in [[stage_in]], texture2d<float> source [[texture(0)]],
                             sampler filter [[sampler(0)]]) {
    return source.sample(filter, in.uv);
}
