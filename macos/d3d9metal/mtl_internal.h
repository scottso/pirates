// Shared by the Objective-C++ files (backend, frame, resources, pipelines, draw, present): what a mtl::Device holds.
// Objective-C++ with ARC.
#pragma once

#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>

#include <SDL3/SDL.h>

#include <pthread.h>

#include <atomic>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "log.h"
#include "metal_backend.h"
#include "pso_cache.h"

namespace d3d9metal::mtl {

// Frames the CPU may record ahead of the GPU: the Metal drawable count and the retire lists are sized to it.
constexpr int kFramesInFlight = 3;
constexpr uint64_t kNoFrame = ~0ull;

struct Texture {
    id<MTLTexture> tex = nil;
    id<MTLTexture> view = nil;       // render targets with a swizzle: what shaders sample
    PixFmt format = PixFmt::None;
    Swizzle swizzle = Swizzle::None;
    uint32_t width = 0, height = 0, levels = 1;
    bool renderTarget = false;
    id<MTLTexture> msaa = nil;       // a multisampled colour target's samples; `tex` is its resolve target
    uint32_t samples = 1;            // of the passes that draw into it (a depth texture's own count)
    bool isDepth = false;
    bool hasStencil = false;
    bool hasAlpha = true;
    uint64_t usedFrame = kNoFrame;   // the last frame whose passes or blits read or write it
    // Clears waiting for the next pass on this target.
    bool clearColor = false, clearDepth = false, clearStencil = false;
    MTLClearColor color = {0, 0, 0, 0};
    double depthValue = 1.0;
    uint32_t stencilValue = 0;
};

struct Shader {
    id<MTLLibrary> library = nil;    // set by the compile handler: read only after Finish
    dispatch_group_t compiled = nil; // left when the library is built (newLibraryWithSource runs in the background)
    std::string entry;
    id<MTLFunction> function = nil;  // a vertex shader's; a pixel shader's are specialised per draw state
    std::unordered_map<uint32_t, id<MTLFunction>> specialised;  // by PixelSpec
    uint32_t coordMask = 0;  // a pixel shader's Sm1Result::coordMask
    uint64_t id = 0;
};

struct Buffer {
    id<MTLBuffer> buffer = nil;
    size_t length = 0;
    uint64_t usedFrame = kNoFrame;
    // Earlier backings of a buffer locked with DISCARD (or written) while a frame still used it, reused once the frame
    // that last used them has completed instead of allocating a new MTLBuffer (a kernel call) every lock.
    struct Spare {
        id<MTLBuffer> buffer;
        uint64_t usedFrame;
    };
    std::vector<Spare> spares;
};

// One command buffer for the frame's render passes, and one before it in the queue for its uploads (blits into
// textures): a released Direct3D object retires its Metal objects into the list of the frame being recorded, and the
// list is freed only in the completion handler (the lifetime model of the plan, written against the "Invalid
// Resource" device losses seen with DXVK on MoltenVK).
class FrameRing {
public:
    void Init(id<MTLCommandQueue> queue, bool serial);
    // The command buffer of the frame being recorded; waits for a free slot (the frames-in-flight semaphore) when it
    // starts a new one.
    id<MTLCommandBuffer> Current();
    // The blit encoder of the frame's upload command buffer (it runs before the frame's render passes).
    id<MTLBlitCommandEncoder> Uploads();
    void Retire(id object);
    // Commits the frame's command buffers and hands the retire list to the completion handler.
    void Commit();
    // The Present's own command buffer (the back buffer onto the drawable), committed after the frame's, once the drawable
    // is there: commits it, and makes it what WaitIdle waits for. `index` is the frame it presents.
    void CommitPresent(id<MTLCommandBuffer> commands, uint64_t index);
    // Commits and waits for everything submitted so far.
    void WaitIdle();
    uint64_t Index() const { return m_index; }
    // PIRATES_D3D9METAL_FRAMETIME: called after the Present's Commit; the CPU interval between Presents and the GPU time
    // of each frame (GPU busy time: the union of its command buffers' GPUStartTime..GPUEndTime intervals) are collected
    // and summarised in the log by ReportFrameTimes (the device's release); a value other than 1 is also a CSV path.
    void MarkPresent(uint64_t index);
    void ReportFrameTimes();
    // Frames below this index have finished on the GPU (they finish in order).
    uint64_t Completed() const { return m_completed->load(); }
    bool GpuMayUse(uint64_t usedFrame) const { return usedFrame != kNoFrame && usedFrame >= Completed(); }

private:
    id<MTLCommandQueue> m_queue = nil;
    dispatch_semaphore_t m_slots = nullptr;
    id<MTLCommandBuffer> m_current = nil;
    id<MTLCommandBuffer> m_uploads = nil;
    id<MTLBlitCommandEncoder> m_uploadBlit = nil;
    id<MTLCommandBuffer> m_last = nil;
    std::vector<id> m_retired;
    uint64_t m_index = 0;
    bool m_serial = false;
    std::shared_ptr<std::atomic<uint64_t>> m_completed = std::make_shared<std::atomic<uint64_t>>(0);
    struct FrameTimes;
    std::shared_ptr<FrameTimes> m_times;
};

// Bump allocation from per-frame slots of shared buffers: DrawPrimitiveUP data, texture staging. A slot is reset when
// its frame starts (the frame three before it has finished by then). A slot keeps the chunks its frames use; the ones past
// those are freed when they have gone unused for kIdleResets resets (one texture-heavy frame does not pin its volume).
class UploadRing {
public:
    // A pointer to `size` bytes in *buffer at *offset (aligned), valid until the frame is done with it.
    void* Alloc(Device* device, size_t size, size_t align, id<MTLBuffer>* buffer, size_t* offset);

private:
    struct Chunk {
        id<MTLBuffer> buffer;
        size_t size;
    };
    struct Slot {
        std::vector<Chunk> chunks;
        size_t chunk = 0, cursor = 0;
        unsigned idle = 0;  // resets in a row that left chunks beyond the ones used unused
    };
    static constexpr unsigned kIdleResets = 60;
    Slot m_slots[kFramesInFlight];
    uint64_t m_frame = kNoFrame;
};

struct Device {
    id<MTLDevice> device = nil;
    id<MTLCommandQueue> queue = nil;
    id<MTLLibrary> library = nil;
    SDL_Window* window = nullptr;
    SDL_MetalView view = nullptr;
    CAMetalLayer* layer = nil;

    FrameRing frames;
    UploadRing ring;

    int width = 0, height = 0;
    unsigned samples = 1;            // of the back buffer and the automatic depth buffer
    Texture* backBuffer = nullptr;

    // The open render pass, if any.
    id<MTLRenderCommandEncoder> encoder = nil;
    Texture* passColor = nullptr;
    Texture* passDepth = nullptr;
    bool drawnInPass = false;

    // Caches.
    std::unordered_map<PsoKey, id<MTLRenderPipelineState>, PsoKeyHash> pipelines;
    std::unordered_map<DepthStencilKey, id<MTLDepthStencilState>, DepthStencilKeyHash> depthStencilStates;
    std::unordered_map<SamplerKey, id<MTLSamplerState>, SamplerKeyHash> samplers;
    struct FunctionEntry {
        uint32_t words[FF_PS_WORDS];
        id<MTLFunction> function;
    };
    std::unordered_map<uint64_t, FunctionEntry> vertexFunctions, fragmentFunctions;
    PsoKey lastPsoKey = {};          // GetPipeline's last hit (nil: none)
    id<MTLRenderPipelineState> lastPso = nil;
    // The sampler state of each stage as of its last draw (GetSampler's memo).
    SamplerDesc lastSamplerDesc[8] = {};
    id<MTLSamplerState> lastSampler[8] = {};
    id<MTLRenderPipelineState> presentPipeline = nil;
    id<MTLSamplerState> presentLinear = nil;
    id<MTLSamplerState> presentNearest = nil;
    id<MTLTexture> dummyTexture = nil;
    id<MTLBuffer> zeroBuffer = nil;
    id<MTLSamplerState> dummySampler = nil;

    // Backings of released vertex and index buffers by power-of-two size, reused by later buffers once the frame that
    // last used them has completed (the game creates dozens of buffers a frame).
    struct PooledBuffer {
        id<MTLBuffer> buffer;
        uint64_t usedFrame;
    };
    std::unordered_map<size_t, std::vector<PooledBuffer>> bufferPool;
    size_t bufferPoolBytes = 0;
    Stats stats = {};
    uint64_t presented = 0;
    // The autorelease pool of the frame being recorded (objc_autoreleasePoolPush's token) and the thread that pushed it:
    // nothing else drains a pool on the game thread, so the command buffers, encoders and drawables of every frame
    // would pile up in the thread's root pool. Cycled by Present; see PoolCycle.
    void* pool = nullptr;
    pthread_t poolThread = {};
    bool stripScan = false;
};

// frame.mm / backend.mm
void EndEncoder(Device* d);
// Autorelease pool of the frame (the game thread calls everything between two Presents): PoolCycle drains it and opens the
// next. The strong ivars (encoder, command buffers, upload ring) keep their objects across the drain. A pool can only be
// popped on the thread that pushed it: another thread's call leaves it alone.
void PoolPush(Device* d);
void PoolCycle(Device* d);
void PoolPop(Device* d);
bool CreateBackBuffer(Device* d, int width, int height, unsigned samples);

// draw.mm
// Opens (or keeps) the render pass on these targets, applying their pending clears as load actions.
id<MTLRenderCommandEncoder> EnsurePass(Device* d, Texture* color, Texture* depth);
// A pending clear on a texture that is about to be read or presented becomes a (cleared, empty) pass.
void FlushPendingClear(Device* d, Texture* texture);
void ForgetTexture(Device* d, Texture* texture);

// shader.mm
// The vertex shader's function, made at first use (waits for the library).
id<MTLFunction> VertexFunction(Device* d, Shader* shader);
// The pixel shader's function for a draw state (PixelSpec), built at first use.
id<MTLFunction> PixelFunction(Device* d, Shader* shader, uint32_t spec);

// pipelines.mm
// Samples of a pass on these targets (their depth already matched to the colour: see MatchDepth).
inline uint32_t PassSamples(const Texture* color, const Texture* depth) {
    return color != nullptr ? color->samples : depth != nullptr ? depth->samples : 1;
}
// The depth to bind with this colour target: a depth buffer with another sample count cannot be used with it (invalid in
// Direct3D 9; Metal would fail validation), so none is bound, with one log line.
Texture* MatchDepth(Texture* color, Texture* depth);
id<MTLRenderPipelineState> GetPipeline(Device* d, const DrawCall& draw, Texture* color, Texture* depth);
// Builds the fixed-function pipelines in prewarm.inc on a background thread, for Apple's compiler cache (the
// back-buffer ones at the back buffer's sample count).
void Prewarm(Device* d, unsigned samples);
id<MTLRenderPipelineState> GetUtilityPipeline(Device* d, int kind, Texture* color, Texture* depth, uint8_t writeMask);
id<MTLDepthStencilState> GetDepthStencil(Device* d, const DepthStencilState& state, Texture* depth);
id<MTLSamplerState> GetSampler(Device* d, const SamplerDesc& desc);
MTLPixelFormat ToMetalFormat(PixFmt format);

// resources.mm
id<MTLTexture> NewTexture(Device* d, const TextureDesc& desc);
id<MTLTexture> NewSampleView(id<MTLTexture> texture, const TextureDesc& desc);
inline id<MTLTexture> SampleTexture(const Texture* t) { return t->view != nil ? t->view : t->tex; }

// present.mm
bool CreatePresentPipelines(Device* d);
void PresentBackBuffer(Device* d);

}  // namespace d3d9metal::mtl
