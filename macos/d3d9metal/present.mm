// Present: the back buffer onto the window's CAMetalLayer drawable with a scaling pass.
#import "mtl_internal.h"

namespace d3d9metal::mtl {

bool CreatePresentPipelines(Device* d) {
    MTLRenderPipelineDescriptor* descriptor = [MTLRenderPipelineDescriptor new];
    descriptor.vertexFunction = [d->library newFunctionWithName:@"presentVertex"];
    descriptor.fragmentFunction = [d->library newFunctionWithName:@"presentFragment"];
    descriptor.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
    NSError* error = nil;
    d->presentPipeline = [d->device newRenderPipelineStateWithDescriptor:descriptor error:&error];
    if (d->presentPipeline == nil) {
        Log("present pipeline: %s", error.localizedDescription.UTF8String);
        return false;
    }
    MTLSamplerDescriptor* sampler = [MTLSamplerDescriptor new];
    sampler.sAddressMode = sampler.tAddressMode = MTLSamplerAddressModeClampToEdge;
    sampler.minFilter = sampler.magFilter = MTLSamplerMinMagFilterLinear;
    d->presentLinear = [d->device newSamplerStateWithDescriptor:sampler];
    sampler.minFilter = sampler.magFilter = MTLSamplerMinMagFilterNearest;
    d->presentNearest = [d->device newSamplerStateWithDescriptor:sampler];
    return d->presentLinear != nil && d->presentNearest != nil;
}

void PresentBackBuffer(Device* d) {
    // Whatever was recorded for the back buffer, and a clear that nothing drew over.
    FlushPendingClear(d, d->backBuffer);
    EndEncoder(d);

    int pixelWidth = 0, pixelHeight = 0;
    SDL_GetWindowSizeInPixels(d->window, &pixelWidth, &pixelHeight);
    if (pixelWidth > 0 && pixelHeight > 0) {
        CGSize size = d->layer.drawableSize;
        if ((int)size.width != pixelWidth || (int)size.height != pixelHeight) {
            d->layer.drawableSize = CGSizeMake(pixelWidth, pixelHeight);
        }
    }
    // The frame's own command buffers go to the GPU first: nextDrawable can block until the display has released a drawable,
    // and the GPU has no reason to idle meanwhile. The pass onto the drawable is a command buffer of its own after them.
    uint64_t index = d->frames.Index();
    d->backBuffer->usedFrame = index;
    d->frames.Commit();
    id<CAMetalDrawable> drawable = [d->layer nextDrawable];
    if (drawable == nil) {
        // allowsNextDrawableTimeout: the frame is dropped, not waited for.
        Log("no drawable: frame %llu dropped", (unsigned long long)index);
        return;
    }
    MTLRenderPassDescriptor* pass = [MTLRenderPassDescriptor renderPassDescriptor];
    pass.colorAttachments[0].texture = drawable.texture;
    pass.colorAttachments[0].loadAction = MTLLoadActionDontCare;
    pass.colorAttachments[0].storeAction = MTLStoreActionStore;
    id<MTLCommandBuffer> commands = [d->queue commandBuffer];  // retains what it uses: the back buffer, the drawable
    commands.label = [NSString stringWithFormat:@"present %llu", (unsigned long long)index];
    id<MTLRenderCommandEncoder> encoder = [commands renderCommandEncoderWithDescriptor:pass];
    encoder.label = @"present";
    bool sameSize = (int)drawable.texture.width == d->width && (int)drawable.texture.height == d->height;
    [encoder setRenderPipelineState:d->presentPipeline];
    [encoder setFragmentTexture:d->backBuffer->tex atIndex:0];
    [encoder setFragmentSamplerState:sameSize ? d->presentNearest : d->presentLinear atIndex:0];
    [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
    [encoder endEncoding];
    [commands presentDrawable:drawable];
    d->frames.CommitPresent(commands, index);
    d->frames.MarkPresent(index);
    d->presented++;
}

void Present(Device* d) {
    PresentBackBuffer(d);
    PoolCycle(d);
}

}  // namespace d3d9metal::mtl
