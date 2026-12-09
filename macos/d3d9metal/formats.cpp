#include "formats.h"

namespace d3d9metal {

namespace {

const FormatInfo s_formats[] = {
    // format               bytes block texture RT     depth
    {D3DFMT_A8R8G8B8, 4, 1, true, true, false},
    {D3DFMT_X8R8G8B8, 4, 1, true, true, false},
    {D3DFMT_R5G6B5, 2, 1, true, true, false},
    {D3DFMT_X1R5G5B5, 2, 1, true, false, false},
    {D3DFMT_A1R5G5B5, 2, 1, true, false, false},
    {D3DFMT_A4R4G4B4, 2, 1, true, false, false},
    {D3DFMT_A8, 1, 1, true, false, false},
    {D3DFMT_L8, 1, 1, true, false, false},
    {D3DFMT_A8L8, 2, 1, true, false, false},
    {D3DFMT_A4L4, 1, 1, true, false, false},
    {D3DFMT_V8U8, 2, 1, true, false, false},
    {D3DFMT_X8L8V8U8, 4, 1, true, false, false},
    {D3DFMT_DXT1, 8, 4, true, false, false},
    {D3DFMT_DXT3, 16, 4, true, false, false},
    {D3DFMT_DXT5, 16, 4, true, false, false},
    {D3DFMT_D24S8, 4, 1, false, false, true},
    {D3DFMT_D16, 2, 1, false, false, true},
};

}  // namespace

const FormatInfo* FindFormat(D3DFORMAT format) {
    for (const FormatInfo& info : s_formats) {
        if (info.format == format) {
            return &info;
        }
    }
    return nullptr;
}

UINT SurfacePitch(const FormatInfo& format, UINT width) {
    UINT blocks = (width + format.blockSize - 1) / format.blockSize;
    return blocks * format.blockBytes;
}

UINT SurfaceBytes(const FormatInfo& format, UINT width, UINT height) {
    UINT rows = (height + format.blockSize - 1) / format.blockSize;
    return SurfacePitch(format, width) * rows;
}

HRESULT CheckFormat(DWORD usage, D3DRESOURCETYPE type, D3DFORMAT format) {
    if (type == D3DRTYPE_VERTEXBUFFER || type == D3DRTYPE_INDEXBUFFER) {
        return format == D3DFMT_VERTEXDATA || type == D3DRTYPE_INDEXBUFFER ? D3D_OK : D3DERR_NOTAVAILABLE;
    }
    if (type != D3DRTYPE_SURFACE && type != D3DRTYPE_TEXTURE) {
        return D3DERR_NOTAVAILABLE;
    }
    const FormatInfo* info = FindFormat(format);
    if (info == nullptr) {
        return D3DERR_NOTAVAILABLE;
    }
    if ((usage & D3DUSAGE_DEPTHSTENCIL) != 0) {
        return info->depthStencil ? D3D_OK : D3DERR_NOTAVAILABLE;
    }
    if ((usage & D3DUSAGE_RENDERTARGET) != 0) {
        return info->renderTarget ? D3D_OK : D3DERR_NOTAVAILABLE;
    }
    if (info->depthStencil && type == D3DRTYPE_TEXTURE) {
        return D3DERR_NOTAVAILABLE;
    }
    return D3D_OK;
}

}  // namespace d3d9metal
