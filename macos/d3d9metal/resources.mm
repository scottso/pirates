// Metal textures and buffers: creation, uploads through the frame's ring and upload command buffer, readback, and the
// renaming that keeps the CPU from writing storage the GPU may still be reading.
#import "mtl_internal.h"

namespace d3d9metal::mtl {

MTLPixelFormat ToMetalFormat(PixFmt format) {
    switch (format) {
        case PixFmt::BGRA8: return MTLPixelFormatBGRA8Unorm;
        case PixFmt::B5G6R5: return MTLPixelFormatB5G6R5Unorm;
        case PixFmt::BGR5A1: return MTLPixelFormatBGR5A1Unorm;
        case PixFmt::A8: return MTLPixelFormatA8Unorm;
        case PixFmt::R8: return MTLPixelFormatR8Unorm;
        case PixFmt::RG8: return MTLPixelFormatRG8Unorm;
        case PixFmt::RG8Snorm: return MTLPixelFormatRG8Snorm;
        case PixFmt::BC1: return MTLPixelFormatBC1_RGBA;
        case PixFmt::BC2: return MTLPixelFormatBC2_RGBA;
        case PixFmt::BC3: return MTLPixelFormatBC3_RGBA;
        case PixFmt::Depth32Stencil8: return MTLPixelFormatDepth32Float_Stencil8;
        case PixFmt::Depth16: return MTLPixelFormatDepth16Unorm;
        default: return MTLPixelFormatInvalid;
    }
}

namespace {

bool IsCompressed(PixFmt f) {
    return f == PixFmt::BC1 || f == PixFmt::BC2 || f == PixFmt::BC3;
}

// Bytes of one pixel (or one 4x4 block) of the Metal format.
unsigned BlockBytes(PixFmt f) {
    switch (f) {
        case PixFmt::BGRA8: return 4;
        case PixFmt::B5G6R5:
        case PixFmt::BGR5A1:
        case PixFmt::RG8:
        case PixFmt::RG8Snorm: return 2;
        case PixFmt::A8:
        case PixFmt::R8: return 1;
        case PixFmt::BC1: return 8;
        case PixFmt::BC2:
        case PixFmt::BC3: return 16;
        default: return 4;
    }
}

MTLTextureSwizzle Channel(char c) {
    switch (c) {
        case 'r': return MTLTextureSwizzleRed;
        case 'g': return MTLTextureSwizzleGreen;
        case 'b': return MTLTextureSwizzleBlue;
        case 'a': return MTLTextureSwizzleAlpha;
        case '1': return MTLTextureSwizzleOne;
        default: return MTLTextureSwizzleZero;
    }
}

MTLTextureSwizzleChannels SwizzleOf(Swizzle swizzle) {
    switch (swizzle) {
        case Swizzle::AlphaOne: return MTLTextureSwizzleChannelsMake(Channel('r'), Channel('g'), Channel('b'), Channel('1'));
        case Swizzle::L8: return MTLTextureSwizzleChannelsMake(Channel('r'), Channel('r'), Channel('r'), Channel('1'));
        case Swizzle::A8L8: return MTLTextureSwizzleChannelsMake(Channel('r'), Channel('r'), Channel('r'), Channel('g'));
        default: return MTLTextureSwizzleChannelsDefault;
    }
}

}  // namespace

// A multisampled texture (a colour target's samples, or a depth buffer): private, a render target only.
static id<MTLTexture> NewMultisampleTexture(Device* d, const TextureDesc& desc) {
    MTLTextureDescriptor* descriptor = [MTLTextureDescriptor new];
    descriptor.textureType = MTLTextureType2DMultisample;
    descriptor.pixelFormat = ToMetalFormat(desc.format);
    descriptor.width = desc.width;
    descriptor.height = desc.height;
    descriptor.mipmapLevelCount = 1;
    descriptor.sampleCount = desc.samples;
    descriptor.storageMode = MTLStorageModePrivate;
    descriptor.usage = MTLTextureUsageRenderTarget;
    return [d->device newTextureWithDescriptor:descriptor];
}

id<MTLTexture> NewTexture(Device* d, const TextureDesc& desc) {
    if (desc.samples > 1 && (desc.format == PixFmt::Depth32Stencil8 || desc.format == PixFmt::Depth16)) {
        return NewMultisampleTexture(d, desc);
    }
    MTLTextureDescriptor* descriptor = [MTLTextureDescriptor new];
    descriptor.textureType = MTLTextureType2D;
    descriptor.pixelFormat = ToMetalFormat(desc.format);
    descriptor.width = desc.width;
    descriptor.height = desc.height;
    descriptor.mipmapLevelCount = desc.levels;
    descriptor.storageMode = MTLStorageModePrivate;
    descriptor.usage = MTLTextureUsageShaderRead | (desc.renderTarget ? MTLTextureUsageRenderTarget : 0);
    if (desc.renderTarget && desc.swizzle != Swizzle::None) {
        descriptor.usage |= MTLTextureUsagePixelFormatView;  // the swizzled sample view (NewSampleView) needs it
    }
    // A swizzle cannot be part of a render target's descriptor: those are sampled through a view (SampleView).
    if (desc.swizzle != Swizzle::None && !desc.renderTarget) {
        descriptor.swizzle = SwizzleOf(desc.swizzle);
    }
    return [d->device newTextureWithDescriptor:descriptor];
}

id<MTLTexture> NewSampleView(id<MTLTexture> texture, const TextureDesc& desc) {
    if (!desc.renderTarget || desc.swizzle == Swizzle::None) {
        return nil;
    }
    // Since macOS 10.15 (the deployment target is 12.0): no availability check.
    return [texture newTextureViewWithPixelFormat:texture.pixelFormat
                                      textureType:MTLTextureType2D
                                           levels:NSMakeRange(0, desc.levels)
                                           slices:NSMakeRange(0, 1)
                                          swizzle:SwizzleOf(desc.swizzle)];
}

Texture* TextureCreate(Device* d, const TextureDesc& desc) {
    bool isDepthFormat = desc.format == PixFmt::Depth32Stencil8 || desc.format == PixFmt::Depth16;
    TextureDesc single = desc;  // a multisampled colour target's resolve target is an ordinary texture
    if (!isDepthFormat) {
        single.samples = 1;
    }
    id<MTLTexture> made = NewTexture(d, single);
    id<MTLTexture> samples = nil;
    if (made != nil && desc.samples > 1 && !isDepthFormat && desc.renderTarget) {
        samples = NewMultisampleTexture(d, desc);
        if (samples == nil) {
            made = nil;
        }
    }
    if (made == nil) {
        Log("TextureCreate %ux%u levels %u format %d failed", desc.width, desc.height, desc.levels, (int)desc.format);
        return nullptr;
    }
    if (Trace() && desc.renderTarget &&
        (desc.format == PixFmt::B5G6R5 || (desc.width == 512 && desc.height == 512) ||
         (desc.width == 256 && desc.height == 256))) {
        TraceEvent("render target %ux%u levels %u chosen PixFmt %d, MTLPixelFormat %d%s", desc.width, desc.height, desc.levels,
                   (int)desc.format, (int)made.pixelFormat, desc.format == PixFmt::B5G6R5 ? " (B5G6R5)" : "");
    }
    Texture* t = new Texture();
    t->tex = made;
    t->view = NewSampleView(made, desc);
    t->msaa = samples;
    t->samples = desc.samples > 1 && desc.renderTarget ? desc.samples : 1;
    t->format = desc.format;
    t->swizzle = desc.swizzle;
    t->width = desc.width;
    t->height = desc.height;
    t->levels = desc.levels;
    t->renderTarget = desc.renderTarget;
    t->isDepth = desc.format == PixFmt::Depth32Stencil8 || desc.format == PixFmt::Depth16;
    t->hasStencil = desc.format == PixFmt::Depth32Stencil8;
    t->hasAlpha = desc.swizzle != Swizzle::AlphaOne;
    if (desc.renderTarget && !t->isDepth) {
        // A new render target's contents are undefined in Direct3D, and the game reads texels it never wrote (the
        // glow blur's StretchRect of the 255 x 255 rectangle samples the 256th column). Starting from zero is what
        // DXVK on MoltenVK gives; the clear becomes the first pass's load action.
        t->clearColor = true;
        t->color = MTLClearColorMake(0.0, 0.0, 0.0, 0.0);
    }
    return t;
}

void TextureDestroy(Device* d, Texture* t) {
    if (t == nullptr) {
        return;
    }
    ForgetTexture(d, t);
    d->frames.Retire(t->tex);
    d->frames.Retire(t->view);
    d->frames.Retire(t->msaa);
    t->tex = nil;
    t->view = nil;
    t->msaa = nil;
    if (t == d->backBuffer) {
        d->backBuffer = nullptr;
    }
    delete t;
}

// Moves the texture to a fresh Metal texture holding the same contents; draws already recorded keep the old one.
static void RenameTexture(Device* d, Texture* t) {
    TextureDesc desc = {t->format, t->swizzle, t->width, t->height, t->levels, t->renderTarget};
    id<MTLTexture> fresh = NewTexture(d, desc);
    if (fresh == nil) {
        return;
    }
    id<MTLBlitCommandEncoder> blit = d->frames.Uploads();
    for (uint32_t level = 0; level < t->levels; level++) {
        uint32_t w = std::max(1u, t->width >> level), h = std::max(1u, t->height >> level);
        [blit copyFromTexture:t->tex
                  sourceSlice:0
                  sourceLevel:level
                 sourceOrigin:MTLOriginMake(0, 0, 0)
                   sourceSize:MTLSizeMake(w, h, 1)
                    toTexture:fresh
             destinationSlice:0
             destinationLevel:level
            destinationOrigin:MTLOriginMake(0, 0, 0)];
    }
    d->frames.Retire(t->tex);
    d->frames.Retire(t->view);
    t->tex = fresh;
    t->view = NewSampleView(fresh, desc);
    t->usedFrame = kNoFrame;
    d->stats.textureRenames++;
}

void TextureUpload(Device* d, Texture* t, unsigned level, unsigned x, unsigned y, unsigned width, unsigned height,
                   const void* rows, unsigned pitch, Conv conv) {
    if (t == nullptr || rows == nullptr || width == 0 || height == 0 || level >= t->levels) {
        return;
    }
    if (t->msaa != nil) {
        // A blit cannot write a multisampled texture: the rows go to a texture of their own and a quad draws them.
        unsigned w = std::min(width, t->width - x), h = std::min(height, t->height - y);
        TextureDesc staging = {t->format, t->swizzle, w, h, 1, false};
        if (x < t->width && y < t->height && w != 0 && h != 0) {
            if (Texture* source = TextureCreate(d, staging)) {
                TextureUpload(d, source, 0, 0, 0, w, h, rows, pitch, conv);
                int32_t target[4] = {(int32_t)x, (int32_t)y, (int32_t)(x + w), (int32_t)(y + h)};
                StretchRect(d, source, nullptr, t, target, false);
                TextureDestroy(d, source);
            }
        }
        return;
    }
    // The upload command buffer runs before this frame's passes: a texture they already use must not change under them.
    // A render target is written by passes, so its upload goes in order with them instead: any clear still waiting
    // (new targets start with one) is encoded first, or the pass that takes it would erase the upload.
    bool inOrder = t->renderTarget;
    if (inOrder) {
        FlushPendingClear(d, t);
        EndEncoder(d);
    } else if (t->usedFrame == d->frames.Index()) {
        RenameTexture(d, t);
    }
    bool compressed = IsCompressed(t->format);
    unsigned blockBytes = BlockBytes(t->format);
    unsigned blocksX = compressed ? (width + 3) / 4 : width;
    unsigned blockRows = compressed ? (height + 3) / 4 : height;
    size_t rowBytes = (size_t)blocksX * blockBytes;
    id<MTLBuffer> staging;
    size_t offset;
    uint8_t* to = (uint8_t*)d->ring.Alloc(d, rowBytes * blockRows, 256, &staging, &offset);
    const uint8_t* from = (const uint8_t*)rows;
    for (unsigned row = 0; row < blockRows; row++) {
        const uint8_t* source = from + (size_t)row * pitch;
        uint8_t* destination = to + row * rowBytes;
        switch (conv) {
            case Conv::None: memcpy(destination, source, rowBytes); break;
            case Conv::A4R4G4B4ToBGRA8:
                for (unsigned i = 0; i < width; i++) {
                    uint16_t v = ((const uint16_t*)source)[i];
                    destination[i * 4 + 0] = (uint8_t)((v & 0xf) * 17);
                    destination[i * 4 + 1] = (uint8_t)(((v >> 4) & 0xf) * 17);
                    destination[i * 4 + 2] = (uint8_t)(((v >> 8) & 0xf) * 17);
                    destination[i * 4 + 3] = (uint8_t)(((v >> 12) & 0xf) * 17);
                }
                break;
            case Conv::A4L4ToRG8:
                for (unsigned i = 0; i < width; i++) {
                    uint8_t v = source[i];
                    destination[i * 2 + 0] = (uint8_t)((v & 0xf) * 17);
                    destination[i * 2 + 1] = (uint8_t)((v >> 4) * 17);
                }
                break;
        }
    }
    id<MTLBlitCommandEncoder> blit = inOrder ? [d->frames.Current() blitCommandEncoder] : d->frames.Uploads();
    NSUInteger w = width, h = height;
    NSUInteger levelW = std::max(1u, t->width >> level), levelH = std::max(1u, t->height >> level);
    w = std::min<NSUInteger>(w, levelW - x);
    h = std::min<NSUInteger>(h, levelH - y);
    [blit copyFromBuffer:staging
            sourceOffset:offset
       sourceBytesPerRow:rowBytes
     sourceBytesPerImage:rowBytes * blockRows
              sourceSize:MTLSizeMake(w, h, 1)
               toTexture:t->tex
        destinationSlice:0
        destinationLevel:level
       destinationOrigin:MTLOriginMake(x, y, 0)];
    if (inOrder) {
        [blit endEncoding];
        t->usedFrame = d->frames.Index();
    }
    d->stats.textureUploads++;
}

bool TextureReadback(Device* d, Texture* t, unsigned level, void* destination, unsigned pitch) {
    if (t == nullptr || t->isDepth || level >= t->levels) {
        return false;
    }
    FlushPendingClear(d, t);
    EndEncoder(d);
    NSUInteger w = std::max(1u, t->width >> level), h = std::max(1u, t->height >> level);
    bool compressed = IsCompressed(t->format);
    size_t rowBytes = (size_t)(compressed ? (w + 3) / 4 : w) * BlockBytes(t->format);
    size_t rows = compressed ? (h + 3) / 4 : h;
    id<MTLBuffer> staging = [d->device newBufferWithLength:rowBytes * rows options:MTLResourceStorageModeShared];
    id<MTLBlitCommandEncoder> blit = [d->frames.Current() blitCommandEncoder];
    [blit copyFromTexture:t->tex
              sourceSlice:0
              sourceLevel:level
             sourceOrigin:MTLOriginMake(0, 0, 0)
               sourceSize:MTLSizeMake(w, h, 1)
                 toBuffer:staging
        destinationOffset:0
   destinationBytesPerRow:rowBytes
 destinationBytesPerImage:rowBytes * rows];
    [blit endEncoding];
    t->usedFrame = d->frames.Index();
    d->frames.WaitIdle();
    for (size_t row = 0; row < rows; row++) {
        memcpy((char*)destination + row * pitch, (const char*)staging.contents + row * rowBytes, rowBytes);
    }
    return true;
}

// ---- Buffers -----------------------------------------------------------------------------------------------------

namespace {

constexpr size_t kPoolMinBytes = 4096;
constexpr size_t kPoolMaxBytes = 64u << 20;  // what released buffers may hold in all (the spares of live buffers, kMaxSpares each, are not counted)
constexpr size_t kMaxSpares = 8;             // earlier backings kept per buffer

size_t BucketOf(size_t length) {
    size_t bucket = kPoolMinBytes;
    while (bucket < length) {
        bucket <<= 1;
    }
    return bucket;
}

}  // namespace

Buffer* BufferCreate(Device* d, size_t length) {
    size_t bucket = BucketOf(length);
    id<MTLBuffer> made = nil;
    auto& pooled = d->bufferPool[bucket];
    for (size_t i = 0; i < pooled.size(); i++) {
        if (!d->frames.GpuMayUse(pooled[i].usedFrame)) {
            made = pooled[i].buffer;
            d->bufferPoolBytes -= bucket;
            pooled.erase(pooled.begin() + i);
            break;
        }
    }
    if (made == nil) {
        made = [d->device newBufferWithLength:bucket options:MTLResourceStorageModeShared];
    }
    if (made == nil) {
        return nullptr;
    }
    Buffer* b = new Buffer();
    b->buffer = made;
    b->length = length;
    return b;
}

void BufferDestroy(Device* d, Buffer* b) {
    if (b == nullptr) {
        return;
    }
    auto release = [&](id<MTLBuffer> buffer) {
        size_t bytes = buffer.length;
        if (bytes == BucketOf(bytes) && d->bufferPoolBytes + bytes <= kPoolMaxBytes) {
            // The frame being recorded may still bind it: it is free once that frame has completed.
            d->bufferPool[bytes].push_back({buffer, d->frames.Index()});
            d->bufferPoolBytes += bytes;
        } else {
            d->frames.Retire(buffer);
        }
    };
    release(b->buffer);
    for (const Buffer::Spare& spare : b->spares) {
        release(spare.buffer);
    }
    b->buffer = nil;
    delete b;
}

void* BufferLock(Device* d, Buffer* b, size_t offset, LockMode mode) {
    if (mode != LockMode::ReadOnly && mode != LockMode::NoOverwrite && d->frames.GpuMayUse(b->usedFrame)) {
        // A frame that has not finished may be reading this: write to another backing instead, one an earlier
        // frame used if that has completed.
        id<MTLBuffer> fresh = nil;
        for (size_t i = 0; i < b->spares.size(); i++) {
            if (!d->frames.GpuMayUse(b->spares[i].usedFrame)) {
                fresh = b->spares[i].buffer;
                b->spares.erase(b->spares.begin() + i);
                break;
            }
        }
        if (fresh == nil) {
            fresh = [d->device newBufferWithLength:BucketOf(b->length) options:MTLResourceStorageModeShared];
        }
        if (fresh != nil) {
            if (mode != LockMode::Discard) {
                memcpy(fresh.contents, b->buffer.contents, b->length);
            }
            if (b->spares.size() < kMaxSpares) {
                b->spares.push_back({b->buffer, b->usedFrame});
            } else {
                d->frames.Retire(b->buffer);
            }
            b->buffer = fresh;
            b->usedFrame = kNoFrame;
            d->stats.bufferRenames++;
        }
    }
    return (uint8_t*)b->buffer.contents + offset;
}

const void* BufferData(const Buffer* b) {
    return b->buffer.contents;
}

}  // namespace d3d9metal::mtl
