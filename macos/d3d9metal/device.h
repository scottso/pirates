// IDirect3DDevice9 on Metal. Every method of the interface exists: the state setters store into DeviceState, Clear (the
// back buffer's colour) and Present work, resources are CPU memory, and draws are counted and dropped until M1. The
// methods the game does not use (or that wait for a milestone) are in device_stubs.inc: they log once and return a code
// the engine survives.
#pragma once

#include "common.h"
#include "resources.h"
#include "state.h"

namespace d3d9metal {

class Direct3D;

class D3D9Device final : public Refcounted<IDirect3DDevice9> {
public:
    D3D9Device(Direct3D* parent, UINT adapter, HWND focusWindow, DWORD behaviorFlags);
    ~D3D9Device() override;
    // After construction: the Metal device and the back buffer for the (already filled in) present parameters.
    HRESULT Init(D3DPRESENT_PARAMETERS* parameters);

#include "device_methods.inc"

    // For StateBlock.
    void CaptureState(DeviceState* into);
    void ApplyState(const DeviceState* from);
    void ReleaseStateObjects(DeviceState* state);

    unsigned long DrawCalls() const { return m_drawCalls; }

protected:
    bool Matches(REFIID riid) const override;

private:
    HRESULT BuildBackBuffer(const D3DPRESENT_PARAMETERS* parameters);
    void RetainStateObjects(DeviceState* state);
    void DropSurfaces();
    mtl::Texture* GpuOf(IDirect3DSurface9* surface);
    bool BuildDraw(mtl::DrawCall* draw, D3DPRIMITIVETYPE type, UINT primitives, const UINT* streamStride);

    Direct3D* m_parent;
    UINT m_adapter;
    HWND m_window;
    DWORD m_behavior;
    D3DPRESENT_PARAMETERS m_parameters;
    DeviceLink* m_link;
    mtl::Device* m_metal = nullptr;

    DeviceState m_state;
    Surface* m_backBuffer = nullptr;
    Surface* m_depthStencil = nullptr;       // the auto depth/stencil surface, if there is one
    IDirect3DSurface9* m_renderTarget = nullptr;
    IDirect3DSurface9* m_depthTarget = nullptr;
    bool m_inScene = false;
    unsigned long m_drawCalls = 0;
    unsigned long m_frames = 0;
    D3DCOLOR m_lastClearColor = 0;
    float m_vsScratch[kVertexConstants][4];   // the constants with a shader's def'd ones overlaid (relative addressing)
    unsigned m_clearColorsLogged = 0;
};

}  // namespace d3d9metal
