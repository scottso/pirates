// The Metal device, the back buffer, Clear and the readback. Present is in present.mm, the frame ring in frame.mm.
#import "mtl_internal.h"

#include <dlfcn.h>

#include <cstdio>
#include <string>

namespace d3d9metal::mtl {

namespace {

void SetError(char* error, size_t size, const char* text) {
    if (error != nullptr && size > 0) {
        snprintf(error, size, "%s", text);
    }
}

// $PIRATES_D3D9METAL_LIB, then the app bundle's Resources, then the folder this dylib is in.
id<MTLLibrary> LoadLibrary(id<MTLDevice> device) {
    std::vector<std::string> candidates;
    if (const char* chosen = getenv("PIRATES_D3D9METAL_LIB")) {
        candidates.push_back(chosen);
    }
    if (NSString* resources = [[NSBundle mainBundle] resourcePath]) {
        candidates.push_back(std::string(resources.UTF8String) + "/d3d9metal.metallib");
    }
    Dl_info info;
    if (dladdr((void*)&LoadLibrary, &info) != 0 && info.dli_fname != nullptr) {
        std::string path = info.dli_fname;
        candidates.push_back(path.substr(0, path.rfind('/') + 1) + "d3d9metal.metallib");
    }
    for (const std::string& path : candidates) {
        NSError* error = nil;
        NSURL* url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:path.c_str()]];
        id<MTLLibrary> library = [device newLibraryWithURL:url error:&error];
        if (library != nil) {
            Log("metallib %s", path.c_str());
            return library;
        }
        Log("metallib %s: %s", path.c_str(),
            error != nil ? error.localizedDescription.UTF8String : "not found");
    }
    return nil;
}

}  // namespace

const char* DeviceName() {
    static std::string s_name;
    if (s_name.empty()) {
        id<MTLDevice> device = MTLCreateSystemDefaultDevice();
        s_name = device != nil ? device.name.UTF8String : "";
    }
    return s_name.c_str();
}

bool SupportsSampleCount(unsigned samples) {
    if (samples <= 1) {
        return true;
    }
    static id<MTLDevice> s_device = MTLCreateSystemDefaultDevice();
    return s_device != nil && (samples == 2 || samples == 4 || samples == 8) &&
           [s_device supportsTextureSampleCount:samples];
}

unsigned EffectiveSamples(unsigned requested) {
    // Read once, with the other PIRATES_D3D9METAL_ variables.
    static const unsigned s_forced = [] {
        const char* value = getenv("PIRATES_D3D9METAL_MSAA");
        unsigned n = value != nullptr ? (unsigned)atoi(value) : 0;
        return n == 1 || n == 2 || n == 4 || n == 8 ? n : 0u;
    }();
    unsigned samples = s_forced != 0 ? s_forced : requested;
    if (samples > 8) {
        samples = 8;
    }
    const unsigned wanted = samples;
    while (samples > 1 && !SupportsSampleCount(samples)) {
        samples >>= 1;
    }
    static bool s_logged = false;  // one line when the GPU lowers the count
    if (samples != wanted && !s_logged) {
        s_logged = true;
        Log("MSAA: %ux asked for (%s), the GPU supports %ux", wanted, s_forced != 0 ? "PIRATES_D3D9METAL_MSAA" : "present parameters",
            samples < 2 ? 1u : samples);
    }
    return samples < 2 ? 1 : samples;
}

bool CreateBackBuffer(Device* d, int width, int height, unsigned samples) {
    TextureDesc desc = {PixFmt::BGRA8, Swizzle::None, (uint32_t)width, (uint32_t)height, 1, true, samples};
    Texture* texture = TextureCreate(d, desc);
    if (texture == nullptr) {
        return false;
    }
    texture->tex.label = @"back buffer";
    texture->clearColor = true;  // defined contents from the start
    texture->color = MTLClearColorMake(0, 0, 0, 1);
    if (d->backBuffer != nullptr) {
        TextureDestroy(d, d->backBuffer);
    }
    d->backBuffer = texture;
    d->width = width;
    d->height = height;
    d->samples = samples;
    return true;
}

extern "C" void* objc_autoreleasePoolPush(void);
extern "C" void objc_autoreleasePoolPop(void*);

// The pool is a stack: one device at a time, and never call Present/Release from inside another autorelease pool.
void PoolPush(Device* d) {
    if (d->pool == nullptr) {
        d->pool = objc_autoreleasePoolPush();
        d->poolThread = pthread_self();
    }
}

void PoolPop(Device* d) {
    if (d->pool != nullptr && pthread_equal(d->poolThread, pthread_self())) {
        objc_autoreleasePoolPop(d->pool);
        d->pool = nullptr;
    }
}

void PoolCycle(Device* d) {
    PoolPop(d);
    PoolPush(d);
}

void EndEncoder(Device* d) {
    if (d->encoder != nil) {
        [d->encoder endEncoding];
        d->encoder = nil;
        d->passColor = nullptr;
        d->passDepth = nullptr;
        d->drawnInPass = false;
    }
}

Device* Create(void* sdlWindow, int width, int height, unsigned samples, unsigned presentInterval, char* error,
               size_t errorSize) {
    std::unique_ptr<Device> d(new Device());
    d->window = (SDL_Window*)sdlWindow;
    d->device = MTLCreateSystemDefaultDevice();
    if (d->device == nil) {
        SetError(error, errorSize, "no Metal device");
        return nullptr;
    }
    d->queue = [d->device newCommandQueue];
    d->library = LoadLibrary(d->device);
    if (d->library == nil) {
        SetError(error, errorSize, "d3d9metal.metallib not found (build it with the Metal toolchain; PIRATES_D3D9METAL_LIB)");
        return nullptr;
    }
    Prewarm(d.get(), samples);
    d->view = SDL_Metal_CreateView(d->window);
    if (d->view == nullptr) {
        SetError(error, errorSize, SDL_GetError());
        return nullptr;
    }
    d->layer = (__bridge CAMetalLayer*)SDL_Metal_GetLayer(d->view);
    d->layer.device = d->device;
    d->layer.pixelFormat = MTLPixelFormatBGRA8Unorm;
    d->layer.framebufferOnly = YES;
    // The game's colours are sRGB. A layer with no colour space is shown as device RGB (the display's own primaries,
    // wide gamut on most Macs), so photographic content looks oversaturated; MoltenVK sets sRGB for its
    // swapchain (VK_COLOR_SPACE_SRGB_NONLINEAR_KHR), which is what the DXVK build shows.
    CGColorSpaceRef srgb = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    d->layer.colorspace = srgb;
    CGColorSpaceRelease(srgb);
    d->layer.maximumDrawableCount = kFramesInFlight;
    const char* serial = getenv("PIRATES_D3D9METAL_SERIAL");
    d->frames.Init(d->queue, serial != nullptr && serial[0] == '1');
    if (!CreateBackBuffer(d.get(), width, height, samples) || !CreatePresentPipelines(d.get())) {
        SetError(error, errorSize, "could not create the back buffer or the present pipeline");
        return nullptr;
    }
    d->layer.displaySyncEnabled = presentInterval != 0x80000000u;
    d->stripScan = getenv("PIRATES_D3D9METAL_STRIPSCAN") != nullptr;
    // What unbound texture stages and missing vertex attributes read: transparent black, zeros.
    MTLTextureDescriptor* dummy = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                     width:1
                                                                                    height:1
                                                                                 mipmapped:NO];
    d->dummyTexture = [d->device newTextureWithDescriptor:dummy];
    uint32_t zero = 0;
    [d->dummyTexture replaceRegion:MTLRegionMake2D(0, 0, 1, 1) mipmapLevel:0 withBytes:&zero bytesPerRow:4];
    d->zeroBuffer = [d->device newBufferWithLength:64 options:MTLResourceStorageModeShared];
    memset(d->zeroBuffer.contents, 0, 64);
    SamplerDesc nearest = {1, 1, 0, 3, 3, 1, 0, 0, 0};
    d->dummySampler = GetSampler(d.get(), nearest);
    Log("Metal device \"%s\", back buffer %dx%d, %u sample%s", d->device.name.UTF8String, width, height, samples,
        samples == 1 ? "" : "s");
    if (SsaaEnvEnabled()) {
        uint32_t selector = SsaaSelector(samples);
        if (selector != 0) {
            Log("SSAA (PIRATES_D3D9METAL_SSAA): on, per-sample shading at %ux, texture LOD bias %.1f", samples, SsaaBias(selector));
        } else {
            Log("SSAA (PIRATES_D3D9METAL_SSAA): requested, but the back buffer is not multisampled: off");
        }
    }
    PoolPush(d.get());  // from here every call up to the Present is drained with it
    return d.release();
}

void Destroy(Device* d) {
    if (d == nullptr) {
        return;
    }
    EndEncoder(d);
    d->frames.WaitIdle();
    d->frames.ReportFrameTimes();
    SDL_Metal_DestroyView(d->view);
    PoolPop(d);
    delete d;
}

bool Resize(Device* d, int width, int height, unsigned samples, unsigned presentInterval) {
    EndEncoder(d);
    d->frames.WaitIdle();
    bool same = width == d->width && height == d->height && samples == d->samples;
    bool made = same ? true : CreateBackBuffer(d, width, height, samples);
    d->layer.displaySyncEnabled = presentInterval != 0x80000000u;
    return made;
}

Texture* BackBuffer(Device* d) {
    return d->backBuffer;
}

bool ReadBackBuffer(Device* d, void* destination, size_t pitch) {
    return TextureReadback(d, d->backBuffer, 0, destination, (unsigned)pitch);
}

uint64_t FramesPresented(const Device* d) {
    return d->presented;
}

}  // namespace d3d9metal::mtl
