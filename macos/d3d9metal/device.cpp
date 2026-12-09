#include "device.h"

#include <SDL3/SDL.h>

#include <algorithm>

#include "direct3d.h"

namespace d3d9metal {

namespace {

template <class T>
void Assign(T*& slot, T* value) {
    if (value != nullptr) {
        value->AddRef();
    }
    if (slot != nullptr) {
        slot->Release();
    }
    slot = value;
}

template <class T>
void Drop(T*& slot) {
    if (slot != nullptr) {
        slot->Release();
        slot = nullptr;
    }
}

template <class T>
void Take(T* object) {
    if (object != nullptr) {
        object->AddRef();
    }
}

void Identity(D3DMATRIX* matrix) {
    memset(matrix, 0, sizeof(*matrix));
    matrix->_11 = matrix->_22 = matrix->_33 = matrix->_44 = 1.0f;
}

D3DMATRIX Multiply(const D3DMATRIX& a, const D3DMATRIX& b) {
    D3DMATRIX result;
    const float* x = &a._11;
    const float* y = &b._11;
    float* r = &result._11;
    for (int row = 0; row < 4; row++) {
        for (int column = 0; column < 4; column++) {
            r[row * 4 + column] = x[row * 4] * y[column] + x[row * 4 + 1] * y[4 + column] +
                                  x[row * 4 + 2] * y[8 + column] + x[row * 4 + 3] * y[12 + column];
        }
    }
    return result;
}

}  // namespace

void ResetState(DeviceState* state, UINT width, UINT height) {
    memset(state, 0, sizeof(*state));
    DWORD* rs = state->renderStates;
    rs[D3DRS_ZENABLE] = D3DZB_TRUE;
    rs[D3DRS_FILLMODE] = D3DFILL_SOLID;
    rs[D3DRS_SHADEMODE] = D3DSHADE_GOURAUD;
    rs[D3DRS_ZWRITEENABLE] = TRUE;
    rs[D3DRS_SRCBLEND] = D3DBLEND_ONE;
    rs[D3DRS_DESTBLEND] = D3DBLEND_ZERO;
    rs[D3DRS_CULLMODE] = D3DCULL_CCW;
    rs[D3DRS_ZFUNC] = D3DCMP_LESSEQUAL;
    rs[D3DRS_ALPHAFUNC] = D3DCMP_ALWAYS;
    rs[D3DRS_COLORWRITEENABLE] = 0xf;
    rs[D3DRS_LIGHTING] = TRUE;
    rs[D3DRS_CLIPPING] = TRUE;
    rs[D3DRS_SPECULARENABLE] = FALSE;
    rs[D3DRS_AMBIENT] = 0;
    rs[D3DRS_FOGCOLOR] = 0;
    rs[D3DRS_FOGTABLEMODE] = D3DFOG_NONE;
    rs[D3DRS_FOGVERTEXMODE] = D3DFOG_NONE;
    rs[D3DRS_FOGSTART] = 0;
    rs[D3DRS_FOGEND] = 0x3f800000;  // 1.0f
    rs[D3DRS_STENCILFUNC] = D3DCMP_ALWAYS;
    rs[D3DRS_STENCILFAIL] = rs[D3DRS_STENCILZFAIL] = rs[D3DRS_STENCILPASS] = D3DSTENCILOP_KEEP;
    rs[D3DRS_STENCILMASK] = rs[D3DRS_STENCILWRITEMASK] = 0xffffffff;
    rs[D3DRS_COLORVERTEX] = TRUE;
    rs[D3DRS_DIFFUSEMATERIALSOURCE] = D3DMCS_COLOR1;
    rs[D3DRS_AMBIENTMATERIALSOURCE] = D3DMCS_MATERIAL;
    rs[D3DRS_EMISSIVEMATERIALSOURCE] = D3DMCS_MATERIAL;
    rs[D3DRS_SPECULARMATERIALSOURCE] = D3DMCS_COLOR2;
    rs[D3DRS_BLENDOP] = D3DBLENDOP_ADD;
    rs[D3DRS_BLENDFACTOR] = 0xffffffff;
    rs[D3DRS_SRCBLENDALPHA] = D3DBLEND_ONE;
    rs[D3DRS_DESTBLENDALPHA] = D3DBLEND_ZERO;
    rs[D3DRS_BLENDOPALPHA] = D3DBLENDOP_ADD;
    for (unsigned stage = 0; stage < kTextureStages; stage++) {
        DWORD* ts = state->stageStates[stage];
        ts[D3DTSS_COLOROP] = stage == 0 ? D3DTOP_MODULATE : D3DTOP_DISABLE;
        ts[D3DTSS_COLORARG1] = D3DTA_TEXTURE;
        ts[D3DTSS_COLORARG2] = D3DTA_CURRENT;
        ts[D3DTSS_ALPHAOP] = stage == 0 ? D3DTOP_SELECTARG1 : D3DTOP_DISABLE;
        ts[D3DTSS_ALPHAARG1] = D3DTA_TEXTURE;
        ts[D3DTSS_ALPHAARG2] = D3DTA_CURRENT;
        ts[D3DTSS_TEXCOORDINDEX] = stage;
        ts[D3DTSS_TEXTURETRANSFORMFLAGS] = D3DTTFF_DISABLE;
        ts[D3DTSS_RESULTARG] = D3DTA_CURRENT;
    }
    for (unsigned sampler = 0; sampler < kMaxSamplers; sampler++) {
        DWORD* ss = state->samplerStates[sampler];
        ss[D3DSAMP_ADDRESSU] = ss[D3DSAMP_ADDRESSV] = ss[D3DSAMP_ADDRESSW] = D3DTADDRESS_WRAP;
        ss[D3DSAMP_MAGFILTER] = ss[D3DSAMP_MINFILTER] = D3DTEXF_POINT;
        ss[D3DSAMP_MIPFILTER] = D3DTEXF_NONE;
        ss[D3DSAMP_MAXANISOTROPY] = 1;
    }
    for (D3DMATRIX& matrix : state->transforms) {
        Identity(&matrix);
    }
    state->material.Power = 0.0f;
    state->viewport = {0, 0, width, height, 0.0f, 1.0f};
    state->scissor = {0, 0, (LONG)width, (LONG)height};
    for (StreamSource& stream : state->streams) {
        stream.divider = 1;
    }
}

D3D9Device::D3D9Device(Direct3D* parent, UINT adapter, HWND focusWindow, DWORD behaviorFlags)
    : m_parent(parent), m_adapter(adapter), m_window(focusWindow), m_behavior(behaviorFlags) {
    m_parent->AddRef();
    m_link = new DeviceLink();
    m_link->device = this;
    memset(&m_parameters, 0, sizeof(m_parameters));
    memset(&m_state, 0, sizeof(m_state));
}

D3D9Device::~D3D9Device() {
    ReleaseStateObjects(&m_state);
    DropSurfaces();
    // The objects that outlive the device hold the link, and find the device gone.
    m_link->device = nullptr;
    m_link->metal = nullptr;
    mtl::Destroy(m_metal);
    LinkRelease(m_link);
    Log("device released: %lu frames presented, %lu draw calls dropped", m_frames, m_drawCalls);
    DumpUnimplemented();
    m_parent->Release();
}

bool D3D9Device::Matches(REFIID riid) const {
    return IsEqualGUID(riid, IID_IDirect3DDevice9);
}

void D3D9Device::DropSurfaces() {
    Drop(m_renderTarget);
    Drop(m_depthTarget);
    if (m_backBuffer != nullptr) {
        m_backBuffer->Release();
        m_backBuffer = nullptr;
    }
    if (m_depthStencil != nullptr) {
        m_depthStencil->Release();
        m_depthStencil = nullptr;
    }
}

HRESULT D3D9Device::BuildBackBuffer(const D3DPRESENT_PARAMETERS* parameters) {
    D3DSURFACE_DESC desc = {};
    desc.Format = parameters->BackBufferFormat;
    desc.Type = D3DRTYPE_SURFACE;
    desc.Usage = D3DUSAGE_RENDERTARGET;
    desc.Pool = D3DPOOL_DEFAULT;
    desc.Width = parameters->BackBufferWidth;
    desc.Height = parameters->BackBufferHeight;
    m_backBuffer = new Surface(m_link, desc, false);
    m_backBuffer->MakeBackBuffer();
    Take(m_backBuffer);
    m_renderTarget = m_backBuffer;
    if (parameters->EnableAutoDepthStencil) {
        desc.Format = parameters->AutoDepthStencilFormat;
        desc.Usage = D3DUSAGE_DEPTHSTENCIL;
        m_depthStencil = new Surface(m_link, desc, false);
        Take(m_depthStencil);
        m_depthTarget = m_depthStencil;
    }
    return D3D_OK;
}

HRESULT D3D9Device::Init(D3DPRESENT_PARAMETERS* parameters) {
    HWND window = parameters->hDeviceWindow != nullptr ? parameters->hDeviceWindow : m_window;
    if (window == nullptr) {
        return D3DERR_INVALIDCALL;
    }
    m_window = window;
    int pixelWidth = 0, pixelHeight = 0;
    SDL_GetWindowSizeInPixels((SDL_Window*)window, &pixelWidth, &pixelHeight);
    if (parameters->BackBufferWidth == 0) {
        parameters->BackBufferWidth = (UINT)pixelWidth;
    }
    if (parameters->BackBufferHeight == 0) {
        parameters->BackBufferHeight = (UINT)pixelHeight;
    }
    if (parameters->BackBufferFormat == D3DFMT_UNKNOWN) {
        parameters->BackBufferFormat = D3DFMT_X8R8G8B8;
    }
    if (parameters->BackBufferCount == 0) {
        parameters->BackBufferCount = 1;
    }
    parameters->hDeviceWindow = window;
    char error[256] = "";
    m_metal = mtl::Create(window, (int)parameters->BackBufferWidth, (int)parameters->BackBufferHeight,
                          parameters->PresentationInterval, error, sizeof(error));
    if (m_metal == nullptr) {
        Log("CreateDevice failed: %s", error);
        return D3DERR_NOTAVAILABLE;
    }
    m_link->metal = m_metal;
    m_parameters = *parameters;
    ResetState(&m_state, parameters->BackBufferWidth, parameters->BackBufferHeight);
    return BuildBackBuffer(parameters);
}

HRESULT D3D9Device::TestCooperativeLevel() {
    // The device is never lost: Metal has no equivalent of a lost Direct3D 9 device.
    return D3D_OK;
}

UINT D3D9Device::GetAvailableTextureMem() {
    return 2u << 30;
}

HRESULT D3D9Device::EvictManagedResources() {
    return D3D_OK;
}

HRESULT D3D9Device::GetDirect3D(IDirect3D9** d3d) {
    if (d3d == nullptr) {
        return D3DERR_INVALIDCALL;
    }
    m_parent->AddRef();
    *d3d = m_parent;
    return D3D_OK;
}

HRESULT D3D9Device::GetDeviceCaps(D3DCAPS9* caps) {
    if (caps == nullptr) {
        return D3DERR_INVALIDCALL;
    }
    FillCaps(m_adapter, D3DDEVTYPE_HAL, caps);
    return D3D_OK;
}

HRESULT D3D9Device::GetDisplayMode(UINT swapChain, D3DDISPLAYMODE* mode) {
    if (swapChain != 0 || mode == nullptr) {
        return D3DERR_INVALIDCALL;
    }
    return DesktopMode(mode) ? D3D_OK : D3DERR_INVALIDCALL;
}

HRESULT D3D9Device::GetCreationParameters(D3DDEVICE_CREATION_PARAMETERS* parameters) {
    if (parameters == nullptr) {
        return D3DERR_INVALIDCALL;
    }
    parameters->AdapterOrdinal = m_adapter;
    parameters->DeviceType = D3DDEVTYPE_HAL;
    parameters->hFocusWindow = m_window;
    parameters->BehaviorFlags = m_behavior;
    return D3D_OK;
}

HRESULT D3D9Device::SetCursorProperties(UINT, UINT, IDirect3DSurface9*) {
    return D3D_OK;
}

void D3D9Device::SetCursorPosition(int, int, DWORD) {}

BOOL D3D9Device::ShowCursor(BOOL) {
    return FALSE;
}

HRESULT D3D9Device::GetSwapChain(UINT, IDirect3DSwapChain9**) {
    Unimplemented("GetSwapChain");
    return D3DERR_NOTAVAILABLE;
}

UINT D3D9Device::GetNumberOfSwapChains() {
    return 1;
}

HRESULT D3D9Device::Reset(D3DPRESENT_PARAMETERS* parameters) {
    if (parameters == nullptr) {
        return D3DERR_INVALIDCALL;
    }
    int pixelWidth = 0, pixelHeight = 0;
    SDL_GetWindowSizeInPixels((SDL_Window*)m_window, &pixelWidth, &pixelHeight);
    if (parameters->BackBufferWidth == 0) {
        parameters->BackBufferWidth = (UINT)pixelWidth;
    }
    if (parameters->BackBufferHeight == 0) {
        parameters->BackBufferHeight = (UINT)pixelHeight;
    }
    if (parameters->BackBufferFormat == D3DFMT_UNKNOWN) {
        parameters->BackBufferFormat = D3DFMT_X8R8G8B8;
    }
    if (parameters->BackBufferCount == 0) {
        parameters->BackBufferCount = 1;
    }
    if (parameters->hDeviceWindow == nullptr) {
        parameters->hDeviceWindow = m_window;
    }
    if (!mtl::Resize(m_metal, (int)parameters->BackBufferWidth, (int)parameters->BackBufferHeight,
                     parameters->PresentationInterval)) {
        return D3DERR_DEVICELOST;
    }
    m_parameters = *parameters;
    DropSurfaces();
    // Reset returns every state to its default and unbinds everything.
    ReleaseStateObjects(&m_state);
    ResetState(&m_state, parameters->BackBufferWidth, parameters->BackBufferHeight);
    m_inScene = false;
    return BuildBackBuffer(parameters);
}

HRESULT D3D9Device::Present(const RECT*, const RECT*, HWND, const RGNDATA*) {
    mtl::Present(m_metal);
    m_frames++;
    return D3D_OK;
}

HRESULT D3D9Device::GetBackBuffer(UINT swapChain, UINT index, D3DBACKBUFFER_TYPE, IDirect3DSurface9** surface) {
    if (swapChain != 0 || index != 0 || surface == nullptr) {
        return D3DERR_INVALIDCALL;
    }
    m_backBuffer->AddRef();
    *surface = m_backBuffer;
    return D3D_OK;
}

HRESULT D3D9Device::SetDialogBoxMode(BOOL) {
    return D3D_OK;
}

void D3D9Device::SetGammaRamp(UINT, DWORD, const D3DGAMMARAMP*) {}

void D3D9Device::GetGammaRamp(UINT, D3DGAMMARAMP* ramp) {
    for (int i = 0; i < 256; i++) {
        ramp->red[i] = ramp->green[i] = ramp->blue[i] = (WORD)(i * 257);
    }
}

// Resources

HRESULT D3D9Device::CreateTexture(UINT width, UINT height, UINT levels, DWORD usage, D3DFORMAT format, D3DPOOL pool,
                                  IDirect3DTexture9** texture, HANDLE*) {
    if (texture == nullptr) {
        return D3DERR_INVALIDCALL;
    }
    Texture* created = new Texture(m_link, width, height, levels, usage, format, pool);
    if (!created->Created()) {
        Log("CreateTexture %ux%u format %d refused", width, height, (int)format);
        created->Release();
        *texture = nullptr;
        return D3DERR_INVALIDCALL;
    }
    *texture = created;
    return D3D_OK;
}

HRESULT D3D9Device::CreateVertexBuffer(UINT length, DWORD usage, DWORD fvf, D3DPOOL pool, IDirect3DVertexBuffer9** buffer,
                                       HANDLE*) {
    if (buffer == nullptr || length == 0) {
        return D3DERR_INVALIDCALL;
    }
    *buffer = new VertexBuffer(m_link, length, usage, fvf, pool);
    return D3D_OK;
}

HRESULT D3D9Device::CreateIndexBuffer(UINT length, DWORD usage, D3DFORMAT format, D3DPOOL pool,
                                      IDirect3DIndexBuffer9** buffer, HANDLE*) {
    if (buffer == nullptr || length == 0) {
        return D3DERR_INVALIDCALL;
    }
    *buffer = new IndexBuffer(m_link, length, usage, format, pool);
    return D3D_OK;
}

HRESULT D3D9Device::CreateRenderTarget(UINT width, UINT height, D3DFORMAT format, D3DMULTISAMPLE_TYPE multiSample,
                                       DWORD, BOOL lockable, IDirect3DSurface9** surface, HANDLE*) {
    const FormatInfo* info = FindFormat(format);
    if (surface == nullptr || info == nullptr || !info->renderTarget || multiSample != D3DMULTISAMPLE_NONE) {
        return D3DERR_INVALIDCALL;
    }
    D3DSURFACE_DESC desc = {format, D3DRTYPE_SURFACE, D3DUSAGE_RENDERTARGET, D3DPOOL_DEFAULT, D3DMULTISAMPLE_NONE, 0,
                            width, height};
    *surface = new Surface(m_link, desc, lockable != FALSE);
    return D3D_OK;
}

HRESULT D3D9Device::CreateDepthStencilSurface(UINT width, UINT height, D3DFORMAT format,
                                              D3DMULTISAMPLE_TYPE multiSample, DWORD, BOOL,
                                              IDirect3DSurface9** surface, HANDLE*) {
    const FormatInfo* info = FindFormat(format);
    if (surface == nullptr || info == nullptr || !info->depthStencil || multiSample != D3DMULTISAMPLE_NONE) {
        return D3DERR_INVALIDCALL;
    }
    D3DSURFACE_DESC desc = {format, D3DRTYPE_SURFACE, D3DUSAGE_DEPTHSTENCIL, D3DPOOL_DEFAULT, D3DMULTISAMPLE_NONE, 0,
                            width, height};
    *surface = new Surface(m_link, desc, false);
    return D3D_OK;
}

HRESULT D3D9Device::CreateOffscreenPlainSurface(UINT width, UINT height, D3DFORMAT format, D3DPOOL pool,
                                                IDirect3DSurface9** surface, HANDLE*) {
    if (surface == nullptr || FindFormat(format) == nullptr) {
        return D3DERR_INVALIDCALL;
    }
    D3DSURFACE_DESC desc = {format, D3DRTYPE_SURFACE, 0, pool, D3DMULTISAMPLE_NONE, 0, width, height};
    *surface = new Surface(m_link, desc, true);
    return D3D_OK;
}

// Copies of the contents that M0 has: CPU memory to CPU memory.
static void CopyRows(const FormatInfo& format, const uint8_t* source, UINT sourcePitch, uint8_t* destination,
                     UINT destinationPitch, UINT width, UINT height) {
    UINT rows = (height + format.blockSize - 1) / format.blockSize;
    UINT bytes = (width + format.blockSize - 1) / format.blockSize * format.blockBytes;
    for (UINT row = 0; row < rows; row++) {
        memcpy(destination + (size_t)row * destinationPitch, source + (size_t)row * sourcePitch, bytes);
    }
}

HRESULT D3D9Device::UpdateSurface(IDirect3DSurface9* source, const RECT* sourceRect, IDirect3DSurface9* destination,
                                  const POINT* destinationPoint) {
    D3DSURFACE_DESC from, to;
    D3DLOCKED_RECT sourceLock, destinationLock;
    if (source == nullptr || destination == nullptr || FAILED(source->GetDesc(&from)) ||
        FAILED(destination->GetDesc(&to)) || from.Format != to.Format) {
        return D3DERR_INVALIDCALL;
    }
    const FormatInfo* format = FindFormat(from.Format);
    RECT rect = sourceRect != nullptr ? *sourceRect : RECT{0, 0, (LONG)from.Width, (LONG)from.Height};
    POINT at = destinationPoint != nullptr ? *destinationPoint : POINT{0, 0};
    RECT target = {at.x, at.y, at.x + (rect.right - rect.left), at.y + (rect.bottom - rect.top)};
    if (format == nullptr || FAILED(source->LockRect(&sourceLock, &rect, D3DLOCK_READONLY))) {
        return D3D_OK;
    }
    if (SUCCEEDED(destination->LockRect(&destinationLock, &target, 0))) {
        CopyRows(*format, (const uint8_t*)sourceLock.pBits, sourceLock.Pitch, (uint8_t*)destinationLock.pBits,
                 destinationLock.Pitch, rect.right - rect.left, rect.bottom - rect.top);
        destination->UnlockRect();
    }
    source->UnlockRect();
    return D3D_OK;
}

HRESULT D3D9Device::UpdateTexture(IDirect3DBaseTexture9* source, IDirect3DBaseTexture9* destination) {
    if (source == nullptr || destination == nullptr || source->GetType() != D3DRTYPE_TEXTURE ||
        destination->GetType() != D3DRTYPE_TEXTURE) {
        return D3DERR_INVALIDCALL;
    }
    IDirect3DTexture9* from = static_cast<IDirect3DTexture9*>(source);
    IDirect3DTexture9* to = static_cast<IDirect3DTexture9*>(destination);
    for (DWORD level = 0; level < to->GetLevelCount(); level++) {
        D3DSURFACE_DESC target;
        to->GetLevelDesc(level, &target);
        for (DWORD sourceLevel = 0; sourceLevel < from->GetLevelCount(); sourceLevel++) {
            D3DSURFACE_DESC candidate;
            from->GetLevelDesc(sourceLevel, &candidate);
            const FormatInfo* format = FindFormat(candidate.Format);
            D3DLOCKED_RECT sourceLock, destinationLock;
            if (candidate.Width == target.Width && candidate.Height == target.Height && format != nullptr &&
                candidate.Format == target.Format && SUCCEEDED(from->LockRect(sourceLevel, &sourceLock, nullptr, 0))) {
                if (SUCCEEDED(to->LockRect(level, &destinationLock, nullptr, 0))) {
                    CopyRows(*format, (const uint8_t*)sourceLock.pBits, sourceLock.Pitch,
                             (uint8_t*)destinationLock.pBits, destinationLock.Pitch, target.Width, target.Height);
                    to->UnlockRect(level);
                }
                from->UnlockRect(sourceLevel);
                break;
            }
        }
    }
    return D3D_OK;
}

HRESULT D3D9Device::GetRenderTargetData(IDirect3DSurface9* renderTarget, IDirect3DSurface9* destination) {
    if (renderTarget == nullptr || destination == nullptr) {
        return D3DERR_INVALIDCALL;
    }
    if (renderTarget == m_backBuffer) {
        D3DSURFACE_DESC to;
        D3DLOCKED_RECT locked;
        const D3DSURFACE_DESC& from = m_backBuffer->Desc();
        if (FAILED(destination->GetDesc(&to)) || to.Width != from.Width || to.Height != from.Height ||
            to.Format != from.Format) {
            return D3DERR_INVALIDCALL;
        }
        const FormatInfo* format = FindFormat(to.Format);
        if (format == nullptr || format->blockBytes != 4 || FAILED(destination->LockRect(&locked, nullptr, 0))) {
            return D3DERR_INVALIDCALL;
        }
        mtl::ReadBackBuffer(m_metal, locked.pBits, (size_t)locked.Pitch);
        destination->UnlockRect();
        return D3D_OK;
    }
    Unimplemented("GetRenderTargetData(not the back buffer)");
    return D3D_OK;
}

HRESULT D3D9Device::StretchRect(IDirect3DSurface9*, const RECT*, IDirect3DSurface9*, const RECT*,
                                D3DTEXTUREFILTERTYPE) {
    Unimplemented("StretchRect");
    return D3D_OK;
}

HRESULT D3D9Device::ColorFill(IDirect3DSurface9*, const RECT*, D3DCOLOR) {
    Unimplemented("ColorFill");
    return D3D_OK;
}

HRESULT D3D9Device::SetRenderTarget(DWORD index, IDirect3DSurface9* target) {
    if (index != 0) {
        Unimplemented("SetRenderTarget(index > 0)");
        return target == nullptr ? D3D_OK : D3DERR_INVALIDCALL;
    }
    if (target == nullptr) {
        return D3DERR_INVALIDCALL;
    }
    Assign(m_renderTarget, target);
    D3DSURFACE_DESC desc;
    if (SUCCEEDED(target->GetDesc(&desc))) {
        // The viewport and the scissor rectangle go back to the whole of the new target.
        m_state.viewport = {0, 0, desc.Width, desc.Height, 0.0f, 1.0f};
        m_state.scissor = {0, 0, (LONG)desc.Width, (LONG)desc.Height};
    }
    return D3D_OK;
}

HRESULT D3D9Device::GetRenderTarget(DWORD index, IDirect3DSurface9** target) {
    if (target == nullptr) {
        return D3DERR_INVALIDCALL;
    }
    if (index != 0 || m_renderTarget == nullptr) {
        *target = nullptr;
        return D3DERR_NOTFOUND;
    }
    m_renderTarget->AddRef();
    *target = m_renderTarget;
    return D3D_OK;
}

HRESULT D3D9Device::SetDepthStencilSurface(IDirect3DSurface9* depth) {
    Assign(m_depthTarget, depth);
    return D3D_OK;
}

HRESULT D3D9Device::GetDepthStencilSurface(IDirect3DSurface9** depth) {
    if (depth == nullptr) {
        return D3DERR_INVALIDCALL;
    }
    *depth = m_depthTarget;
    if (m_depthTarget == nullptr) {
        return D3DERR_NOTFOUND;
    }
    m_depthTarget->AddRef();
    return D3D_OK;
}

HRESULT D3D9Device::BeginScene() {
    if (m_inScene) {
        return D3DERR_INVALIDCALL;
    }
    m_inScene = true;
    return D3D_OK;
}

HRESULT D3D9Device::EndScene() {
    if (!m_inScene) {
        return D3DERR_INVALIDCALL;
    }
    m_inScene = false;
    return D3D_OK;
}

HRESULT D3D9Device::Clear(DWORD rectCount, const D3DRECT* rects, DWORD flags, D3DCOLOR color, float, DWORD) {
    if ((flags & D3DCLEAR_TARGET) != 0) {
        if (m_renderTarget == m_backBuffer) {
            if (color != m_lastClearColor && m_clearColorsLogged++ < 8) {
                Log("Clear target colour %08x (%u rects)", (unsigned)color, rects != nullptr ? (unsigned)rectCount : 0u);
            }
            m_lastClearColor = color;
            static_assert(sizeof(D3DRECT) == 4 * sizeof(int32_t), "D3DRECT is x1, y1, x2, y2");
            mtl::ClearBackBuffer(m_metal, color, rects != nullptr ? (const int32_t*)rects : nullptr,
                                 rects != nullptr ? rectCount : 0);
        } else {
            Unimplemented("Clear(target: not the back buffer)");
        }
    }
    if ((flags & (D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL)) != 0) {
        Unimplemented("Clear(depth or stencil)");
    }
    return D3D_OK;
}

// State

HRESULT D3D9Device::SetTransform(D3DTRANSFORMSTATETYPE type, const D3DMATRIX* matrix) {
    int slot = TransformSlot(type);
    if (matrix == nullptr) {
        return D3DERR_INVALIDCALL;
    }
    if (slot >= 0) {
        m_state.transforms[slot] = *matrix;
    }
    return D3D_OK;
}

HRESULT D3D9Device::GetTransform(D3DTRANSFORMSTATETYPE type, D3DMATRIX* matrix) {
    int slot = TransformSlot(type);
    if (matrix == nullptr) {
        return D3DERR_INVALIDCALL;
    }
    if (slot >= 0) {
        *matrix = m_state.transforms[slot];
    } else {
        Identity(matrix);
    }
    return D3D_OK;
}

HRESULT D3D9Device::MultiplyTransform(D3DTRANSFORMSTATETYPE type, const D3DMATRIX* matrix) {
    int slot = TransformSlot(type);
    if (matrix == nullptr) {
        return D3DERR_INVALIDCALL;
    }
    if (slot >= 0) {
        m_state.transforms[slot] = Multiply(*matrix, m_state.transforms[slot]);
    }
    return D3D_OK;
}

HRESULT D3D9Device::SetViewport(const D3DVIEWPORT9* viewport) {
    if (viewport == nullptr) {
        return D3DERR_INVALIDCALL;
    }
    m_state.viewport = *viewport;
    return D3D_OK;
}

HRESULT D3D9Device::GetViewport(D3DVIEWPORT9* viewport) {
    if (viewport == nullptr) {
        return D3DERR_INVALIDCALL;
    }
    *viewport = m_state.viewport;
    return D3D_OK;
}

HRESULT D3D9Device::SetMaterial(const D3DMATERIAL9* material) {
    if (material == nullptr) {
        return D3DERR_INVALIDCALL;
    }
    m_state.material = *material;
    return D3D_OK;
}

HRESULT D3D9Device::GetMaterial(D3DMATERIAL9* material) {
    if (material == nullptr) {
        return D3DERR_INVALIDCALL;
    }
    *material = m_state.material;
    return D3D_OK;
}

HRESULT D3D9Device::SetLight(DWORD index, const D3DLIGHT9* light) {
    if (light == nullptr || index >= kMaxLights) {
        return D3DERR_INVALIDCALL;
    }
    m_state.lights[index].light = *light;
    m_state.lights[index].defined = true;
    return D3D_OK;
}

HRESULT D3D9Device::GetLight(DWORD index, D3DLIGHT9* light) {
    if (light == nullptr || index >= kMaxLights || !m_state.lights[index].defined) {
        return D3DERR_INVALIDCALL;
    }
    *light = m_state.lights[index].light;
    return D3D_OK;
}

HRESULT D3D9Device::LightEnable(DWORD index, BOOL enable) {
    if (index >= kMaxLights) {
        return D3DERR_INVALIDCALL;
    }
    LightEntry& entry = m_state.lights[index];
    if (!entry.defined) {
        // Enabling a light that was never set makes the default one.
        memset(&entry.light, 0, sizeof(entry.light));
        entry.light.Type = D3DLIGHT_DIRECTIONAL;
        entry.light.Diffuse = {1.0f, 1.0f, 1.0f, 0.0f};
        entry.light.Direction = {0.0f, 0.0f, 1.0f};
        entry.defined = true;
    }
    entry.enabled = enable != FALSE;
    return D3D_OK;
}

HRESULT D3D9Device::GetLightEnable(DWORD index, BOOL* enable) {
    if (enable == nullptr || index >= kMaxLights || !m_state.lights[index].defined) {
        return D3DERR_INVALIDCALL;
    }
    *enable = m_state.lights[index].enabled;
    return D3D_OK;
}

HRESULT D3D9Device::SetRenderState(D3DRENDERSTATETYPE state, DWORD value) {
    if (state >= kRenderStateCount) {
        return D3DERR_INVALIDCALL;
    }
    m_state.renderStates[state] = value;
    return D3D_OK;
}

HRESULT D3D9Device::GetRenderState(D3DRENDERSTATETYPE state, DWORD* value) {
    if (state >= kRenderStateCount || value == nullptr) {
        return D3DERR_INVALIDCALL;
    }
    *value = m_state.renderStates[state];
    return D3D_OK;
}

void D3D9Device::RetainStateObjects(DeviceState* state) {
    for (StreamSource& stream : state->streams) {
        Take(stream.buffer);
    }
    Take(state->indices);
    Take(state->declaration);
    Take(state->vertexShader);
    Take(state->pixelShader);
    for (IDirect3DBaseTexture9* texture : state->textures) {
        Take(texture);
    }
}

void D3D9Device::ReleaseStateObjects(DeviceState* state) {
    for (StreamSource& stream : state->streams) {
        Drop(stream.buffer);
    }
    Drop(state->indices);
    Drop(state->declaration);
    Drop(state->vertexShader);
    Drop(state->pixelShader);
    for (IDirect3DBaseTexture9*& texture : state->textures) {
        Drop(texture);
    }
}

void D3D9Device::CaptureState(DeviceState* into) {
    *into = m_state;
    RetainStateObjects(into);
}

void D3D9Device::ApplyState(const DeviceState* from) {
    DeviceState next = *from;
    RetainStateObjects(&next);
    ReleaseStateObjects(&m_state);
    m_state = next;
}

HRESULT D3D9Device::CreateStateBlock(D3DSTATEBLOCKTYPE, IDirect3DStateBlock9** block) {
    if (block == nullptr) {
        return D3DERR_INVALIDCALL;
    }
    StateBlock* created = new StateBlock(m_link);
    created->Capture();
    *block = created;
    return D3D_OK;
}

HRESULT D3D9Device::BeginStateBlock() {
    Unimplemented("BeginStateBlock (EndStateBlock captures the whole state)");
    return D3D_OK;
}

HRESULT D3D9Device::EndStateBlock(IDirect3DStateBlock9** block) {
    return CreateStateBlock(D3DSBT_ALL, block);
}

HRESULT D3D9Device::GetTexture(DWORD stage, IDirect3DBaseTexture9** texture) {
    if (texture == nullptr || stage >= kMaxSamplers) {
        return D3DERR_INVALIDCALL;
    }
    *texture = m_state.textures[stage];
    Take(*texture);
    return D3D_OK;
}

HRESULT D3D9Device::SetTexture(DWORD stage, IDirect3DBaseTexture9* texture) {
    if (stage >= kMaxSamplers) {
        // The displacement map and the vertex textures (D3DDMAPSAMPLER, D3DVERTEXTEXTURESAMPLER0..3).
        return D3D_OK;
    }
    Assign(m_state.textures[stage], texture);
    return D3D_OK;
}

HRESULT D3D9Device::GetTextureStageState(DWORD stage, D3DTEXTURESTAGESTATETYPE type, DWORD* value) {
    if (stage >= kTextureStages || type >= kStageStateCount || value == nullptr) {
        return D3DERR_INVALIDCALL;
    }
    *value = m_state.stageStates[stage][type];
    return D3D_OK;
}

HRESULT D3D9Device::SetTextureStageState(DWORD stage, D3DTEXTURESTAGESTATETYPE type, DWORD value) {
    if (stage >= kTextureStages || type >= kStageStateCount) {
        return D3DERR_INVALIDCALL;
    }
    m_state.stageStates[stage][type] = value;
    return D3D_OK;
}

HRESULT D3D9Device::GetSamplerState(DWORD sampler, D3DSAMPLERSTATETYPE type, DWORD* value) {
    if (sampler >= kMaxSamplers || type >= kSamplerStateCount || value == nullptr) {
        return D3DERR_INVALIDCALL;
    }
    *value = m_state.samplerStates[sampler][type];
    return D3D_OK;
}

HRESULT D3D9Device::SetSamplerState(DWORD sampler, D3DSAMPLERSTATETYPE type, DWORD value) {
    if (sampler >= kMaxSamplers || type >= kSamplerStateCount) {
        return D3D_OK;
    }
    m_state.samplerStates[sampler][type] = value;
    return D3D_OK;
}

HRESULT D3D9Device::SetScissorRect(const RECT* rect) {
    if (rect == nullptr) {
        return D3DERR_INVALIDCALL;
    }
    m_state.scissor = *rect;
    return D3D_OK;
}

HRESULT D3D9Device::GetScissorRect(RECT* rect) {
    if (rect == nullptr) {
        return D3DERR_INVALIDCALL;
    }
    *rect = m_state.scissor;
    return D3D_OK;
}

// Drawing: counted and dropped until M1.

void D3D9Device::CountDraw(const char* name) {
    m_drawCalls++;
    Unimplemented(name);
}

HRESULT D3D9Device::DrawPrimitive(D3DPRIMITIVETYPE, UINT, UINT) {
    CountDraw("DrawPrimitive (dropped)");
    return D3D_OK;
}

HRESULT D3D9Device::DrawIndexedPrimitive(D3DPRIMITIVETYPE, INT, UINT, UINT, UINT, UINT) {
    CountDraw("DrawIndexedPrimitive (dropped)");
    return D3D_OK;
}

HRESULT D3D9Device::DrawPrimitiveUP(D3DPRIMITIVETYPE, UINT, const void*, UINT) {
    CountDraw("DrawPrimitiveUP (dropped)");
    return D3D_OK;
}

HRESULT D3D9Device::DrawIndexedPrimitiveUP(D3DPRIMITIVETYPE, UINT, UINT, UINT, const void*, D3DFORMAT, const void*,
                                           UINT) {
    CountDraw("DrawIndexedPrimitiveUP (dropped)");
    return D3D_OK;
}

// Vertex input and shaders

HRESULT D3D9Device::CreateVertexDeclaration(const D3DVERTEXELEMENT9* elements, IDirect3DVertexDeclaration9** declaration) {
    if (elements == nullptr || declaration == nullptr) {
        return D3DERR_INVALIDCALL;
    }
    *declaration = new VertexDeclaration(m_link, elements, 0);
    return D3D_OK;
}

HRESULT D3D9Device::SetVertexDeclaration(IDirect3DVertexDeclaration9* declaration) {
    Assign(m_state.declaration, declaration);
    m_state.fvf = 0;
    return D3D_OK;
}

HRESULT D3D9Device::GetVertexDeclaration(IDirect3DVertexDeclaration9** declaration) {
    if (declaration == nullptr) {
        return D3DERR_INVALIDCALL;
    }
    *declaration = m_state.declaration;
    Take(*declaration);
    return D3D_OK;
}

HRESULT D3D9Device::SetFVF(DWORD fvf) {
    m_state.fvf = fvf;
    if (fvf != 0) {
        Drop(m_state.declaration);
    }
    return D3D_OK;
}

HRESULT D3D9Device::GetFVF(DWORD* fvf) {
    if (fvf == nullptr) {
        return D3DERR_INVALIDCALL;
    }
    *fvf = m_state.fvf;
    return D3D_OK;
}

HRESULT D3D9Device::CreateVertexShader(const DWORD* tokens, IDirect3DVertexShader9** shader) {
    if (tokens == nullptr || shader == nullptr) {
        return D3DERR_INVALIDCALL;
    }
    *shader = new VertexShader(m_link, tokens);
    return D3D_OK;
}

HRESULT D3D9Device::SetVertexShader(IDirect3DVertexShader9* shader) {
    Assign(m_state.vertexShader, shader);
    return D3D_OK;
}

HRESULT D3D9Device::GetVertexShader(IDirect3DVertexShader9** shader) {
    if (shader == nullptr) {
        return D3DERR_INVALIDCALL;
    }
    *shader = m_state.vertexShader;
    Take(*shader);
    return D3D_OK;
}

HRESULT D3D9Device::SetVertexShaderConstantF(UINT start, const float* data, UINT count) {
    if (data == nullptr || start + count > kVertexConstants) {
        return D3DERR_INVALIDCALL;
    }
    memcpy(m_state.vertexConstants[start], data, count * 4 * sizeof(float));
    return D3D_OK;
}

HRESULT D3D9Device::GetVertexShaderConstantF(UINT start, float* data, UINT count) {
    if (data == nullptr || start + count > kVertexConstants) {
        return D3DERR_INVALIDCALL;
    }
    memcpy(data, m_state.vertexConstants[start], count * 4 * sizeof(float));
    return D3D_OK;
}

HRESULT D3D9Device::CreatePixelShader(const DWORD* tokens, IDirect3DPixelShader9** shader) {
    if (tokens == nullptr || shader == nullptr) {
        return D3DERR_INVALIDCALL;
    }
    *shader = new PixelShader(m_link, tokens);
    return D3D_OK;
}

HRESULT D3D9Device::SetPixelShader(IDirect3DPixelShader9* shader) {
    Assign(m_state.pixelShader, shader);
    return D3D_OK;
}

HRESULT D3D9Device::GetPixelShader(IDirect3DPixelShader9** shader) {
    if (shader == nullptr) {
        return D3DERR_INVALIDCALL;
    }
    *shader = m_state.pixelShader;
    Take(*shader);
    return D3D_OK;
}

HRESULT D3D9Device::SetPixelShaderConstantF(UINT start, const float* data, UINT count) {
    if (data == nullptr || start >= kPixelConstants) {
        return data == nullptr ? D3DERR_INVALIDCALL : D3D_OK;
    }
    // ps_1_1 has eight constant registers; the rest of a longer range is dropped.
    memcpy(m_state.pixelConstants[start], data, std::min(count, kPixelConstants - start) * 4 * sizeof(float));
    return D3D_OK;
}

HRESULT D3D9Device::GetPixelShaderConstantF(UINT start, float* data, UINT count) {
    if (data == nullptr || start + count > kPixelConstants) {
        return D3DERR_INVALIDCALL;
    }
    memcpy(data, m_state.pixelConstants[start], count * 4 * sizeof(float));
    return D3D_OK;
}

HRESULT D3D9Device::SetStreamSource(UINT stream, IDirect3DVertexBuffer9* buffer, UINT offset, UINT stride) {
    if (stream >= kMaxStreams) {
        return D3DERR_INVALIDCALL;
    }
    Assign(m_state.streams[stream].buffer, buffer);
    m_state.streams[stream].offset = offset;
    m_state.streams[stream].stride = stride;
    return D3D_OK;
}

HRESULT D3D9Device::GetStreamSource(UINT stream, IDirect3DVertexBuffer9** buffer, UINT* offset, UINT* stride) {
    if (stream >= kMaxStreams || buffer == nullptr) {
        return D3DERR_INVALIDCALL;
    }
    *buffer = m_state.streams[stream].buffer;
    Take(*buffer);
    if (offset != nullptr) {
        *offset = m_state.streams[stream].offset;
    }
    if (stride != nullptr) {
        *stride = m_state.streams[stream].stride;
    }
    return D3D_OK;
}

HRESULT D3D9Device::SetStreamSourceFreq(UINT stream, UINT divider) {
    if (stream >= kMaxStreams) {
        return D3DERR_INVALIDCALL;
    }
    m_state.streams[stream].divider = divider;
    return D3D_OK;
}

HRESULT D3D9Device::GetStreamSourceFreq(UINT stream, UINT* divider) {
    if (stream >= kMaxStreams || divider == nullptr) {
        return D3DERR_INVALIDCALL;
    }
    *divider = m_state.streams[stream].divider;
    return D3D_OK;
}

HRESULT D3D9Device::SetIndices(IDirect3DIndexBuffer9* indices) {
    Assign(m_state.indices, indices);
    return D3D_OK;
}

HRESULT D3D9Device::GetIndices(IDirect3DIndexBuffer9** indices) {
    if (indices == nullptr) {
        return D3DERR_INVALIDCALL;
    }
    *indices = m_state.indices;
    Take(*indices);
    return D3D_OK;
}

#include "device_stubs.inc"

}  // namespace d3d9metal
