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

bool CreateBackBuffer(Device* d, int width, int height) {
    MTLTextureDescriptor* descriptor =
        [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                           width:(NSUInteger)width
                                                          height:(NSUInteger)height
                                                       mipmapped:NO];
    descriptor.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
    descriptor.storageMode = MTLStorageModePrivate;
    id<MTLTexture> texture = [d->device newTextureWithDescriptor:descriptor];
    if (texture == nil) {
        return false;
    }
    texture.label = @"back buffer";
    d->frames.Retire(d->backBuffer);
    d->backBuffer = texture;
    d->width = width;
    d->height = height;
    d->backBufferInitialised = false;
    d->hasPendingClear = false;
    return true;
}

void EndEncoder(Device* d) {
    if (d->encoder != nil) {
        [d->encoder endEncoding];
        d->encoder = nil;
        d->drawnInPass = false;
    }
}

id<MTLRenderCommandEncoder> BeginBackBufferPass(Device* d) {
    if (d->encoder != nil) {
        return d->encoder;
    }
    MTLRenderPassDescriptor* pass = [MTLRenderPassDescriptor renderPassDescriptor];
    pass.colorAttachments[0].texture = d->backBuffer;
    pass.colorAttachments[0].storeAction = MTLStoreActionStore;
    if (d->hasPendingClear) {
        pass.colorAttachments[0].loadAction = MTLLoadActionClear;
        pass.colorAttachments[0].clearColor = d->pendingClear;
    } else if (!d->backBufferInitialised) {
        pass.colorAttachments[0].loadAction = MTLLoadActionClear;
        pass.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 1);
    } else {
        pass.colorAttachments[0].loadAction = MTLLoadActionLoad;
    }
    d->hasPendingClear = false;
    d->backBufferInitialised = true;
    d->encoder = [d->frames.Current() renderCommandEncoderWithDescriptor:pass];
    d->encoder.label = @"back buffer pass";
    d->drawnInPass = false;
    return d->encoder;
}

Device* Create(void* sdlWindow, int width, int height, unsigned presentInterval, char* error, size_t errorSize) {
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
    d->view = SDL_Metal_CreateView(d->window);
    if (d->view == nullptr) {
        SetError(error, errorSize, SDL_GetError());
        return nullptr;
    }
    d->layer = (__bridge CAMetalLayer*)SDL_Metal_GetLayer(d->view);
    d->layer.device = d->device;
    d->layer.pixelFormat = MTLPixelFormatBGRA8Unorm;
    d->layer.framebufferOnly = YES;
    d->layer.maximumDrawableCount = kFramesInFlight;
    const char* serial = getenv("PIRATES_D3D9METAL_SERIAL");
    d->frames.Init(d->queue, serial != nullptr && serial[0] == '1');
    if (!CreateBackBuffer(d.get(), width, height) || !CreatePresentPipelines(d.get())) {
        SetError(error, errorSize, "could not create the back buffer or the present pipeline");
        return nullptr;
    }
    d->layer.displaySyncEnabled = presentInterval != 0x80000000u;
    // The pipeline for Clear when the pass is open.
    MTLRenderPipelineDescriptor* clear = [MTLRenderPipelineDescriptor new];
    clear.vertexFunction = [d->library newFunctionWithName:@"clearVertex"];
    clear.fragmentFunction = [d->library newFunctionWithName:@"clearFragment"];
    clear.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
    NSError* pipelineError = nil;
    d->clearPipeline = [d->device newRenderPipelineStateWithDescriptor:clear error:&pipelineError];
    if (d->clearPipeline == nil) {
        SetError(error, errorSize, pipelineError.localizedDescription.UTF8String);
        return nullptr;
    }
    Log("Metal device \"%s\", back buffer %dx%d", d->device.name.UTF8String, width, height);
    return d.release();
}

void Destroy(Device* d) {
    if (d == nullptr) {
        return;
    }
    EndEncoder(d);
    d->frames.WaitIdle();
    SDL_Metal_DestroyView(d->view);
    delete d;
}

bool Resize(Device* d, int width, int height, unsigned presentInterval) {
    EndEncoder(d);
    d->frames.WaitIdle();
    bool made = width == d->width && height == d->height ? true : CreateBackBuffer(d, width, height);
    d->layer.displaySyncEnabled = presentInterval != 0x80000000u;
    return made;
}

void ClearBackBuffer(Device* d, uint32_t colorArgb, const int32_t* rects, unsigned rectCount) {
    MTLClearColor color = MTLClearColorMake(((colorArgb >> 16) & 0xff) / 255.0, ((colorArgb >> 8) & 0xff) / 255.0,
                                            (colorArgb & 0xff) / 255.0, ((colorArgb >> 24) & 0xff) / 255.0);
    bool full = rectCount == 0;
    if (!full && rectCount == 1 && rects[0] <= 0 && rects[1] <= 0 && rects[2] >= d->width && rects[3] >= d->height) {
        full = true;
    }
    if (full && (d->encoder == nil || !d->drawnInPass)) {
        // Nothing drawn in this pass yet: the load action does it.
        EndEncoder(d);
        d->pendingClear = color;
        d->hasPendingClear = true;
        d->backBufferInitialised = true;
        return;
    }
    id<MTLRenderCommandEncoder> encoder = BeginBackBufferPass(d);
    [encoder setRenderPipelineState:d->clearPipeline];
    float constants[4] = {(float)color.red, (float)color.green, (float)color.blue, (float)color.alpha};
    [encoder setFragmentBytes:constants length:sizeof(constants) atIndex:0];
    unsigned count = full ? 1 : rectCount;
    for (unsigned i = 0; i < count; i++) {
        MTLScissorRect scissor = {0, 0, (NSUInteger)d->width, (NSUInteger)d->height};
        if (!full) {
            int x1 = std::max(0, std::min(d->width, (int)rects[i * 4 + 0]));
            int y1 = std::max(0, std::min(d->height, (int)rects[i * 4 + 1]));
            int x2 = std::max(x1, std::min(d->width, (int)rects[i * 4 + 2]));
            int y2 = std::max(y1, std::min(d->height, (int)rects[i * 4 + 3]));
            scissor = {(NSUInteger)x1, (NSUInteger)y1, (NSUInteger)(x2 - x1), (NSUInteger)(y2 - y1)};
            if (scissor.width == 0 || scissor.height == 0) {
                continue;
            }
        }
        [encoder setScissorRect:scissor];
        [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
    }
    d->drawnInPass = true;
}

bool ReadBackBuffer(Device* d, void* destination, size_t pitch) {
    // A pending clear or an uncleared buffer becomes a pass first, so that there is something defined to copy.
    if (d->hasPendingClear || !d->backBufferInitialised) {
        BeginBackBufferPass(d);
    }
    EndEncoder(d);
    size_t rowBytes = (size_t)d->width * 4;
    id<MTLBuffer> staging = [d->device newBufferWithLength:rowBytes * (size_t)d->height
                                                   options:MTLResourceStorageModeShared];
    id<MTLBlitCommandEncoder> blit = [d->frames.Current() blitCommandEncoder];
    [blit copyFromTexture:d->backBuffer
                 sourceSlice:0
                 sourceLevel:0
                sourceOrigin:MTLOriginMake(0, 0, 0)
                  sourceSize:MTLSizeMake((NSUInteger)d->width, (NSUInteger)d->height, 1)
                    toBuffer:staging
           destinationOffset:0
      destinationBytesPerRow:rowBytes
    destinationBytesPerImage:rowBytes * (size_t)d->height];
    [blit endEncoding];
    d->frames.WaitIdle();
    for (int y = 0; y < d->height; y++) {
        memcpy((char*)destination + (size_t)y * pitch, (const char*)staging.contents + (size_t)y * rowBytes, rowBytes);
    }
    return true;
}

void Retire(Device* d, void* handle) {
    if (handle != nullptr) {
        d->frames.Retire((id)CFBridgingRelease(handle));
    }
}

uint64_t FramesPresented(const Device* d) {
    return d->presented;
}

}  // namespace d3d9metal::mtl
