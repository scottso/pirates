// The Direct3D 9 surface formats this backend knows: their layouts (for the CPU shadows that Lock returns), the Metal
// format each becomes and what CheckDeviceFormat reports.
#pragma once

#include "common.h"
#include "metal_backend.h"

namespace d3d9metal {

struct FormatInfo {
    D3DFORMAT format;
    uint8_t blockBytes;   // bytes per pixel, or per 4x4 block when compressed
    uint8_t blockSize;    // 1, or 4 for the DXT formats
    bool texture;         // can be sampled
    bool renderTarget;
    bool depthStencil;
    mtl::PixFmt gpu;
    mtl::Swizzle swizzle;
    mtl::Conv conv;       // the CPU rows are not the Metal rows (the shadow must be kept)
};

const FormatInfo* FindFormat(D3DFORMAT format);
UINT SurfacePitch(const FormatInfo& format, UINT width);
UINT SurfaceBytes(const FormatInfo& format, UINT width, UINT height);

// IDirect3D9::CheckDeviceFormat for what the library supports (RType is a surface, a texture or a buffer; cube and
// volume textures and the YUY2 video format are not offered).
HRESULT CheckFormat(DWORD usage, D3DRESOURCETYPE type, D3DFORMAT format);

}  // namespace d3d9metal
