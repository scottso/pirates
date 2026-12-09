// The Direct3D 9 resource objects: refcounted, with their contents in CPU memory so that Lock and Unlock work and the
// engine proceeds. Uploading to Metal and drawing from them is M1 (docs/features/macos_port.md, Metal backend).
#pragma once

#include <vector>

#include "common.h"
#include "formats.h"
#include "metal_backend.h"
#include "state.h"

namespace d3d9metal {

class D3D9Device;

// What resources know of their device without keeping it alive: a resource may be released after the device is.
// A reference count of its own; the device clears device and metal when it goes.
struct DeviceLink {
    std::atomic<int> refs{1};
    D3D9Device* device = nullptr;
    mtl::Device* metal = nullptr;
};

void LinkAddRef(DeviceLink* link);
void LinkRelease(DeviceLink* link);

class ResourceBase {
public:
    explicit ResourceBase(DeviceLink* link);
    ~ResourceBase();
    HRESULT GetDeviceOf(IDirect3DDevice9** device) const;
    DeviceLink* Link() const { return m_link; }

protected:
    DeviceLink* m_link;
    DWORD m_priority = 0;
};

// IDirect3DResource9's methods, for every resource interface below.
#define D3D9METAL_RESOURCE_METHODS(Type)                                                                         \
    STDMETHOD(GetDevice)(IDirect3DDevice9** device) override { return GetDeviceOf(device); }                     \
    STDMETHOD(SetPrivateData)(REFGUID, const void*, DWORD, DWORD) override { return D3D_OK; }                    \
    STDMETHOD(GetPrivateData)(REFGUID, void*, DWORD*) override { return D3DERR_NOTFOUND; }                       \
    STDMETHOD(FreePrivateData)(REFGUID) override { return D3D_OK; }                                              \
    STDMETHOD_(DWORD, SetPriority)(DWORD priority) override {                                                    \
        DWORD old = m_priority;                                                                                  \
        m_priority = priority;                                                                                   \
        return old;                                                                                              \
    }                                                                                                            \
    STDMETHOD_(DWORD, GetPriority)() override { return m_priority; }                                             \
    STDMETHOD_(void, PreLoad)() override {}                                                                      \
    STDMETHOD_(D3DRESOURCETYPE, GetType)() override { return Type; }

class Surface final : public Refcounted<IDirect3DSurface9>, public ResourceBase {
public:
    // A surface that owns its memory (an offscreen plain surface, a render target or depth surface).
    Surface(DeviceLink* link, const D3DSURFACE_DESC& desc, bool allocate);
    // A level of a texture: memory is the texture's, and it keeps the texture alive.
    Surface(DeviceLink* link, IUnknown* container, UINT level, const D3DSURFACE_DESC& desc, uint8_t* memory);
    ~Surface() override;

    // The window's back buffer: Lock reads it back from Metal.
    void MakeBackBuffer() { m_backBuffer = true; }
    bool IsBackBuffer() const { return m_backBuffer; }
    const D3DSURFACE_DESC& Desc() const { return m_desc; }
    uint8_t* Memory() const { return m_memory; }
    UINT Pitch() const;

    D3D9METAL_RESOURCE_METHODS(D3DRTYPE_SURFACE)
    STDMETHOD(GetContainer)(REFIID riid, void** container) override;
    STDMETHOD(GetDesc)(D3DSURFACE_DESC* desc) override;
    STDMETHOD(LockRect)(D3DLOCKED_RECT* locked, const RECT* rect, DWORD flags) override;
    STDMETHOD(UnlockRect)() override;
    STDMETHOD(GetDC)(HDC* dc) override;
    STDMETHOD(ReleaseDC)(HDC dc) override;

protected:
    bool Matches(REFIID riid) const override;

private:
    D3DSURFACE_DESC m_desc;
    uint8_t* m_memory = nullptr;
    bool m_owns = false;
    bool m_backBuffer = false;
    std::vector<uint8_t> m_readback;
    IUnknown* m_container = nullptr;
    UINT m_level = 0;
};

class Texture final : public Refcounted<IDirect3DTexture9>, public ResourceBase {
public:
    Texture(DeviceLink* link, UINT width, UINT height, UINT levels, DWORD usage, D3DFORMAT format, D3DPOOL pool);
    ~Texture() override;
    bool Created() const { return m_created; }
    UINT LevelCount() const { return (UINT)m_levels.size(); }

    D3D9METAL_RESOURCE_METHODS(D3DRTYPE_TEXTURE)
    STDMETHOD_(DWORD, SetLOD)(DWORD lod) override {
        DWORD old = m_lod;
        m_lod = lod;
        return old;
    }
    STDMETHOD_(DWORD, GetLOD)() override { return m_lod; }
    STDMETHOD_(DWORD, GetLevelCount)() override { return (DWORD)m_levels.size(); }
    STDMETHOD(SetAutoGenFilterType)(D3DTEXTUREFILTERTYPE) override { return D3D_OK; }
    STDMETHOD_(D3DTEXTUREFILTERTYPE, GetAutoGenFilterType)() override { return D3DTEXF_LINEAR; }
    STDMETHOD_(void, GenerateMipSubLevels)() override {}
    STDMETHOD(GetLevelDesc)(UINT level, D3DSURFACE_DESC* desc) override;
    STDMETHOD(GetSurfaceLevel)(UINT level, IDirect3DSurface9** surface) override;
    STDMETHOD(LockRect)(UINT level, D3DLOCKED_RECT* locked, const RECT* rect, DWORD flags) override;
    STDMETHOD(UnlockRect)(UINT level) override;
    STDMETHOD(AddDirtyRect)(const RECT*) override { return D3D_OK; }

protected:
    bool Matches(REFIID riid) const override;

private:
    struct Level {
        D3DSURFACE_DESC desc;
        uint8_t* memory;
    };
    std::vector<Level> m_levels;
    DWORD m_lod = 0;
    bool m_created = false;
};

class VertexBuffer final : public Refcounted<IDirect3DVertexBuffer9>, public ResourceBase {
public:
    VertexBuffer(DeviceLink* link, UINT length, DWORD usage, DWORD fvf, D3DPOOL pool);
    ~VertexBuffer() override;
    const uint8_t* Data() const { return m_memory; }
    UINT Length() const { return m_desc.Size; }

    D3D9METAL_RESOURCE_METHODS(D3DRTYPE_VERTEXBUFFER)
    STDMETHOD(Lock)(UINT offset, UINT size, void** data, DWORD flags) override;
    STDMETHOD(Unlock)() override { return D3D_OK; }
    STDMETHOD(GetDesc)(D3DVERTEXBUFFER_DESC* desc) override {
        *desc = m_desc;
        return D3D_OK;
    }

protected:
    bool Matches(REFIID riid) const override;

private:
    D3DVERTEXBUFFER_DESC m_desc;
    uint8_t* m_memory;
};

class IndexBuffer final : public Refcounted<IDirect3DIndexBuffer9>, public ResourceBase {
public:
    IndexBuffer(DeviceLink* link, UINT length, DWORD usage, D3DFORMAT format, D3DPOOL pool);
    ~IndexBuffer() override;
    const uint8_t* Data() const { return m_memory; }

    D3D9METAL_RESOURCE_METHODS(D3DRTYPE_INDEXBUFFER)
    STDMETHOD(Lock)(UINT offset, UINT size, void** data, DWORD flags) override;
    STDMETHOD(Unlock)() override { return D3D_OK; }
    STDMETHOD(GetDesc)(D3DINDEXBUFFER_DESC* desc) override {
        *desc = m_desc;
        return D3D_OK;
    }

protected:
    bool Matches(REFIID riid) const override;

private:
    D3DINDEXBUFFER_DESC m_desc;
    uint8_t* m_memory;
};

class VertexDeclaration final : public Refcounted<IDirect3DVertexDeclaration9> {
public:
    VertexDeclaration(DeviceLink* link, const D3DVERTEXELEMENT9* elements, UINT count);
    ~VertexDeclaration() override;
    const std::vector<D3DVERTEXELEMENT9>& Elements() const { return m_elements; }

    STDMETHOD(GetDevice)(IDirect3DDevice9** device) override;
    STDMETHOD(GetDeclaration)(D3DVERTEXELEMENT9* elements, UINT* count) override;

protected:
    bool Matches(REFIID riid) const override;

private:
    DeviceLink* m_link;
    std::vector<D3DVERTEXELEMENT9> m_elements;  // with the D3DDECL_END element
};

// The token stream of a vs_1_1 or ps_1_1 shader (translated at first use in M3).
class VertexShader final : public Refcounted<IDirect3DVertexShader9> {
public:
    VertexShader(DeviceLink* link, const DWORD* tokens);
    ~VertexShader() override;
    const std::vector<DWORD>& Tokens() const { return m_tokens; }

    STDMETHOD(GetDevice)(IDirect3DDevice9** device) override;
    STDMETHOD(GetFunction)(void* data, UINT* size) override;

protected:
    bool Matches(REFIID riid) const override;

private:
    DeviceLink* m_link;
    std::vector<DWORD> m_tokens;
};

class PixelShader final : public Refcounted<IDirect3DPixelShader9> {
public:
    PixelShader(DeviceLink* link, const DWORD* tokens);
    ~PixelShader() override;
    const std::vector<DWORD>& Tokens() const { return m_tokens; }

    STDMETHOD(GetDevice)(IDirect3DDevice9** device) override;
    STDMETHOD(GetFunction)(void* data, UINT* size) override;

protected:
    bool Matches(REFIID riid) const override;

private:
    DeviceLink* m_link;
    std::vector<DWORD> m_tokens;
};

class StateBlock final : public Refcounted<IDirect3DStateBlock9> {
public:
    StateBlock(DeviceLink* link);
    ~StateBlock() override;

    STDMETHOD(GetDevice)(IDirect3DDevice9** device) override;
    STDMETHOD(Capture)() override;
    STDMETHOD(Apply)() override;

protected:
    bool Matches(REFIID riid) const override;

private:
    DeviceLink* m_link;
    DeviceState m_state;
    bool m_captured = false;
};

// Number of levels of a full chain for the size.
UINT FullChainLevels(UINT width, UINT height);

}  // namespace d3d9metal
