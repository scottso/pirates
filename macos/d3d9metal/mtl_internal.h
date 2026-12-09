// Shared by backend.mm, frame.mm and present.mm: what a mtl::Device holds. Objective-C++ with ARC.
#pragma once

#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>

#include <SDL3/SDL.h>

#include <vector>

#include "log.h"
#include "metal_backend.h"

namespace d3d9metal::mtl {

// Frames the CPU may record ahead of the GPU: the Metal drawable count and the retire lists are sized to it.
constexpr int kFramesInFlight = 3;

// One command buffer per frame. Everything the GPU may still read is kept alive by the frame that last used it: a
// released Direct3D object retires its Metal objects into the list of the frame being recorded, and the list is freed
// only in that command buffer's completion handler (the lifetime model of the plan, written against the "Invalid
// Resource" device losses seen with DXVK on MoltenVK).
class FrameRing {
public:
    void Init(id<MTLCommandQueue> queue, bool serial);
    // The command buffer of the frame being recorded; waits for a free slot (the frames-in-flight semaphore) when it
    // starts a new one.
    id<MTLCommandBuffer> Current();
    void Retire(id object);
    // Commits the frame's command buffer and hands the retire list to its completion handler.
    void Commit();
    // Commits and waits for everything submitted so far.
    void WaitIdle();
    uint64_t Index() const { return m_index; }

private:
    id<MTLCommandQueue> m_queue = nil;
    dispatch_semaphore_t m_slots = nullptr;
    id<MTLCommandBuffer> m_current = nil;
    id<MTLCommandBuffer> m_last = nil;
    std::vector<id> m_retired;
    uint64_t m_index = 0;
    bool m_serial = false;
};

struct Device {
    id<MTLDevice> device = nil;
    id<MTLCommandQueue> queue = nil;
    id<MTLLibrary> library = nil;
    SDL_Window* window = nullptr;
    SDL_MetalView view = nullptr;
    CAMetalLayer* layer = nil;

    FrameRing frames;

    int width = 0, height = 0;
    id<MTLTexture> backBuffer = nil;

    // The open render pass on the back buffer, if any, and a clear waiting for the next one.
    id<MTLRenderCommandEncoder> encoder = nil;
    bool drawnInPass = false;
    bool hasPendingClear = false;
    MTLClearColor pendingClear = {0, 0, 0, 1};
    // The back buffer has no defined contents until it is cleared once.
    bool backBufferInitialised = false;

    id<MTLRenderPipelineState> clearPipeline = nil;
    id<MTLRenderPipelineState> presentPipeline = nil;
    id<MTLSamplerState> presentLinear = nil;
    id<MTLSamplerState> presentNearest = nil;

    uint64_t presented = 0;
};

// frame.mm / backend.mm
void EndEncoder(Device* d);
id<MTLRenderCommandEncoder> BeginBackBufferPass(Device* d);
bool CreateBackBuffer(Device* d, int width, int height);

// present.mm
bool CreatePresentPipelines(Device* d);
void PresentBackBuffer(Device* d);

}  // namespace d3d9metal::mtl
