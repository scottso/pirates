#include "resources.h"

#include <cstdlib>

#include "device.h"

namespace d3d9metal {

void LinkAddRef(DeviceLink* link) {
    link->refs++;
}

void LinkRelease(DeviceLink* link) {
    if (--link->refs == 0) {
        delete link;
    }
}

UINT FullChainLevels(UINT width, UINT height) {
    UINT levels = 1;
    while (width > 1 || height > 1) {
        width = width > 1 ? width / 2 : 1;
        height = height > 1 ? height / 2 : 1;
        levels++;
    }
    return levels;
}

ResourceBase::ResourceBase(DeviceLink* link) : m_link(link) {
    LinkAddRef(m_link);
}

ResourceBase::~ResourceBase() {
    LinkRelease(m_link);
}

HRESULT ResourceBase::GetDeviceOf(IDirect3DDevice9** device) const {
    if (device == nullptr || m_link->device == nullptr) {
        return D3DERR_INVALIDCALL;
    }
    m_link->device->AddRef();
    *device = m_link->device;
    return D3D_OK;
}

static HRESULT DeviceOf(DeviceLink* link, IDirect3DDevice9** device) {
    if (device == nullptr || link->device == nullptr) {
        return D3DERR_INVALIDCALL;
    }
    link->device->AddRef();
    *device = link->device;
    return D3D_OK;
}

// Surface

Surface::Surface(DeviceLink* link, const D3DSURFACE_DESC& desc, bool allocate) : ResourceBase(link), m_desc(desc) {
    const FormatInfo* format = FindFormat(desc.Format);
    if (allocate && format != nullptr) {
        // calloc: untouched pages cost nothing.
        m_memory = (uint8_t*)calloc(1, SurfaceBytes(*format, desc.Width, desc.Height));
        m_owns = true;
    }
}

Surface::Surface(DeviceLink* link, IUnknown* container, UINT level, const D3DSURFACE_DESC& desc, uint8_t* memory)
    : ResourceBase(link), m_desc(desc), m_memory(memory), m_container(container),
      m_level(level) {
    m_container->AddRef();
}

Surface::~Surface() {
    if (m_owns) {
        free(m_memory);
    }
    if (m_container != nullptr) {
        m_container->Release();
    }
}

bool Surface::Matches(REFIID riid) const {
    return IsEqualGUID(riid, IID_IDirect3DSurface9) || IsEqualGUID(riid, IID_IDirect3DResource9);
}

UINT Surface::Pitch() const {
    const FormatInfo* format = FindFormat(m_desc.Format);
    return format != nullptr ? SurfacePitch(*format, m_desc.Width) : 0;
}

HRESULT Surface::GetContainer(REFIID riid, void** container) {
    if (container == nullptr || m_container == nullptr) {
        return D3DERR_INVALIDCALL;
    }
    return m_container->QueryInterface(riid, container);
}

HRESULT Surface::GetDesc(D3DSURFACE_DESC* desc) {
    if (desc == nullptr) {
        return D3DERR_INVALIDCALL;
    }
    *desc = m_desc;
    return D3D_OK;
}

HRESULT Surface::LockRect(D3DLOCKED_RECT* locked, const RECT* rect, DWORD flags) {
    const FormatInfo* format = FindFormat(m_desc.Format);
    if (locked == nullptr || format == nullptr) {
        return D3DERR_INVALIDCALL;
    }
    uint8_t* base = m_memory;
    if (m_backBuffer) {
        // BGRA8 rows from Metal; a 16-bit format's Lock is not supported.
        if (m_link->metal == nullptr || format->blockBytes != 4) {
            return D3DERR_INVALIDCALL;
        }
        m_readback.resize((size_t)SurfaceBytes(*format, m_desc.Width, m_desc.Height));
        mtl::ReadBackBuffer(m_link->metal, m_readback.data(), SurfacePitch(*format, m_desc.Width));
        base = m_readback.data();
    }
    if (base == nullptr) {
        return D3DERR_INVALIDCALL;
    }
    UINT pitch = SurfacePitch(*format, m_desc.Width);
    locked->Pitch = (INT)pitch;
    locked->pBits = base;
    if (rect != nullptr) {
        UINT block = format->blockSize;
        locked->pBits = base + (size_t)(rect->top / block) * pitch + (size_t)(rect->left / block) * format->blockBytes;
    }
    return D3D_OK;
}

HRESULT Surface::UnlockRect() {
    return D3D_OK;
}

HRESULT Surface::GetDC(HDC*) {
    return D3DERR_INVALIDCALL;
}

HRESULT Surface::ReleaseDC(HDC) {
    return D3DERR_INVALIDCALL;
}

// Texture

Texture::Texture(DeviceLink* link, UINT width, UINT height, UINT levels, DWORD usage, D3DFORMAT format, D3DPOOL pool)
    : ResourceBase(link) {
    const FormatInfo* info = FindFormat(format);
    if (info == nullptr || !info->texture || width == 0 || height == 0) {
        return;
    }
    UINT full = FullChainLevels(width, height);
    if (levels == 0 || levels > full) {
        levels = full;
    }
    bool shadowed = (usage & (D3DUSAGE_RENDERTARGET | D3DUSAGE_DEPTHSTENCIL)) == 0;
    for (UINT i = 0; i < levels; i++) {
        Level level = {};
        level.desc.Format = format;
        level.desc.Type = D3DRTYPE_SURFACE;
        level.desc.Usage = usage;
        level.desc.Pool = pool;
        level.desc.MultiSampleType = D3DMULTISAMPLE_NONE;
        level.desc.Width = width > 1 ? width : 1;
        level.desc.Height = height > 1 ? height : 1;
        if (shadowed) {
            level.memory = (uint8_t*)calloc(1, SurfaceBytes(*info, level.desc.Width, level.desc.Height));
        }
        m_levels.push_back(level);
        width = width > 1 ? width / 2 : 1;
        height = height > 1 ? height / 2 : 1;
    }
    m_created = true;
}

Texture::~Texture() {
    for (Level& level : m_levels) {
        free(level.memory);
    }
}

bool Texture::Matches(REFIID riid) const {
    return IsEqualGUID(riid, IID_IDirect3DTexture9) || IsEqualGUID(riid, IID_IDirect3DBaseTexture9) ||
           IsEqualGUID(riid, IID_IDirect3DResource9);
}

HRESULT Texture::GetLevelDesc(UINT level, D3DSURFACE_DESC* desc) {
    if (desc == nullptr || level >= m_levels.size()) {
        return D3DERR_INVALIDCALL;
    }
    *desc = m_levels[level].desc;
    return D3D_OK;
}

HRESULT Texture::GetSurfaceLevel(UINT level, IDirect3DSurface9** surface) {
    if (surface == nullptr || level >= m_levels.size()) {
        return D3DERR_INVALIDCALL;
    }
    *surface = new Surface(m_link, static_cast<IDirect3DTexture9*>(this), level, m_levels[level].desc, m_levels[level].memory);
    return D3D_OK;
}

HRESULT Texture::LockRect(UINT level, D3DLOCKED_RECT* locked, const RECT* rect, DWORD flags) {
    if (locked == nullptr || level >= m_levels.size() || m_levels[level].memory == nullptr) {
        return D3DERR_INVALIDCALL;
    }
    const FormatInfo* format = FindFormat(m_levels[level].desc.Format);
    UINT pitch = SurfacePitch(*format, m_levels[level].desc.Width);
    locked->Pitch = (INT)pitch;
    locked->pBits = m_levels[level].memory;
    if (rect != nullptr) {
        UINT block = format->blockSize;
        locked->pBits = m_levels[level].memory + (size_t)(rect->top / block) * pitch +
                        (size_t)(rect->left / block) * format->blockBytes;
    }
    return D3D_OK;
}

HRESULT Texture::UnlockRect(UINT level) {
    return level < m_levels.size() ? D3D_OK : D3DERR_INVALIDCALL;
}

// Buffers

VertexBuffer::VertexBuffer(DeviceLink* link, UINT length, DWORD usage, DWORD fvf, D3DPOOL pool) : ResourceBase(link) {
    m_desc = {D3DFMT_VERTEXDATA, D3DRTYPE_VERTEXBUFFER, usage, pool, length, fvf};
    m_memory = (uint8_t*)calloc(1, length);
}

VertexBuffer::~VertexBuffer() {
    free(m_memory);
}

bool VertexBuffer::Matches(REFIID riid) const {
    return IsEqualGUID(riid, IID_IDirect3DVertexBuffer9) || IsEqualGUID(riid, IID_IDirect3DResource9);
}

HRESULT VertexBuffer::Lock(UINT offset, UINT size, void** data, DWORD flags) {
    if (data == nullptr || offset > m_desc.Size) {
        return D3DERR_INVALIDCALL;
    }
    *data = m_memory + offset;
    return D3D_OK;
}

IndexBuffer::IndexBuffer(DeviceLink* link, UINT length, DWORD usage, D3DFORMAT format, D3DPOOL pool)
    : ResourceBase(link) {
    m_desc = {format, D3DRTYPE_INDEXBUFFER, usage, pool, length};
    m_memory = (uint8_t*)calloc(1, length);
}

IndexBuffer::~IndexBuffer() {
    free(m_memory);
}

bool IndexBuffer::Matches(REFIID riid) const {
    return IsEqualGUID(riid, IID_IDirect3DIndexBuffer9) || IsEqualGUID(riid, IID_IDirect3DResource9);
}

HRESULT IndexBuffer::Lock(UINT offset, UINT size, void** data, DWORD flags) {
    if (data == nullptr || offset > m_desc.Size) {
        return D3DERR_INVALIDCALL;
    }
    *data = m_memory + offset;
    return D3D_OK;
}

// Declarations, shaders and state blocks

VertexDeclaration::VertexDeclaration(DeviceLink* link, const D3DVERTEXELEMENT9* elements, UINT) : m_link(link) {
    LinkAddRef(m_link);
    for (unsigned i = 0; i < 128; i++) {
        m_elements.push_back(elements[i]);
        if (elements[i].Stream == 0xff) {
            break;
        }
    }
}

VertexDeclaration::~VertexDeclaration() {
    LinkRelease(m_link);
}

bool VertexDeclaration::Matches(REFIID riid) const {
    return IsEqualGUID(riid, IID_IDirect3DVertexDeclaration9);
}

HRESULT VertexDeclaration::GetDevice(IDirect3DDevice9** device) {
    return DeviceOf(m_link, device);
}

HRESULT VertexDeclaration::GetDeclaration(D3DVERTEXELEMENT9* elements, UINT* count) {
    if (count == nullptr) {
        return D3DERR_INVALIDCALL;
    }
    if (elements != nullptr) {
        memcpy(elements, m_elements.data(), m_elements.size() * sizeof(D3DVERTEXELEMENT9));
    }
    *count = (UINT)m_elements.size();
    return D3D_OK;
}

// Copies a shader's tokens up to and including D3DSIO_END, skipping the comment blocks' bodies.
static void CopyTokens(const DWORD* tokens, std::vector<DWORD>* into) {
    into->push_back(tokens[0]);
    for (size_t i = 1; i < 1u << 20; i++) {
        DWORD token = tokens[i];
        into->push_back(token);
        if (token == 0x0000ffff) {
            return;
        }
        if ((token & 0xffff) == 0xfffe) {
            DWORD words = (token >> 16) & 0x7fff;
            for (DWORD w = 0; w < words; w++) {
                into->push_back(tokens[++i]);
            }
        }
    }
}

static HRESULT GetFunctionOf(const std::vector<DWORD>& tokens, void* data, UINT* size) {
    if (size == nullptr) {
        return D3DERR_INVALIDCALL;
    }
    UINT bytes = (UINT)(tokens.size() * sizeof(DWORD));
    if (data != nullptr) {
        if (*size < bytes) {
            return D3DERR_INVALIDCALL;
        }
        memcpy(data, tokens.data(), bytes);
    }
    *size = bytes;
    return D3D_OK;
}

VertexShader::VertexShader(DeviceLink* link, const DWORD* tokens) : m_link(link) {
    LinkAddRef(m_link);
    CopyTokens(tokens, &m_tokens);
}

VertexShader::~VertexShader() {
    LinkRelease(m_link);
}

bool VertexShader::Matches(REFIID riid) const {
    return IsEqualGUID(riid, IID_IDirect3DVertexShader9);
}

HRESULT VertexShader::GetDevice(IDirect3DDevice9** device) {
    return DeviceOf(m_link, device);
}

HRESULT VertexShader::GetFunction(void* data, UINT* size) {
    return GetFunctionOf(m_tokens, data, size);
}

PixelShader::PixelShader(DeviceLink* link, const DWORD* tokens) : m_link(link) {
    LinkAddRef(m_link);
    CopyTokens(tokens, &m_tokens);
}

PixelShader::~PixelShader() {
    LinkRelease(m_link);
}

bool PixelShader::Matches(REFIID riid) const {
    return IsEqualGUID(riid, IID_IDirect3DPixelShader9);
}

HRESULT PixelShader::GetDevice(IDirect3DDevice9** device) {
    return DeviceOf(m_link, device);
}

HRESULT PixelShader::GetFunction(void* data, UINT* size) {
    return GetFunctionOf(m_tokens, data, size);
}

StateBlock::StateBlock(DeviceLink* link) : m_link(link) {
    LinkAddRef(m_link);
    memset(&m_state, 0, sizeof(m_state));
}

StateBlock::~StateBlock() {
    if (m_captured && m_link->device != nullptr) {
        m_link->device->ReleaseStateObjects(&m_state);
    }
    LinkRelease(m_link);
}

bool StateBlock::Matches(REFIID riid) const {
    return IsEqualGUID(riid, IID_IDirect3DStateBlock9);
}

HRESULT StateBlock::GetDevice(IDirect3DDevice9** device) {
    return DeviceOf(m_link, device);
}

HRESULT StateBlock::Capture() {
    if (m_link->device == nullptr) {
        return D3DERR_INVALIDCALL;
    }
    if (m_captured) {
        m_link->device->ReleaseStateObjects(&m_state);
    }
    m_link->device->CaptureState(&m_state);
    m_captured = true;
    return D3D_OK;
}

HRESULT StateBlock::Apply() {
    if (!m_captured || m_link->device == nullptr) {
        return D3DERR_INVALIDCALL;
    }
    m_link->device->ApplyState(&m_state);
    return D3D_OK;
}

}  // namespace d3d9metal
