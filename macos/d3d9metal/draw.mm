// Render passes, draws, Clear and StretchRect. A pass is opened lazily for the draw's targets; clears waiting on a
// target become the load actions of its next pass.
#import "mtl_internal.h"

namespace d3d9metal::mtl {

id<MTLRenderCommandEncoder> EnsurePass(Device* d, Texture* color, Texture* depth) {
    if (d->encoder != nil && d->passColor == color && d->passDepth == depth) {
        return d->encoder;
    }
    EndEncoder(d);
    MTLRenderPassDescriptor* pass = [MTLRenderPassDescriptor renderPassDescriptor];
    if (color != nullptr) {
        if (color->msaa != nil) {
            // Draw into the samples; the pass ends with a resolve into the texture everything else reads. The samples are
            // kept (Store as well), so a pass that continues the frame loads them.
            pass.colorAttachments[0].texture = color->msaa;
            pass.colorAttachments[0].resolveTexture = color->tex;
            pass.colorAttachments[0].storeAction = MTLStoreActionStoreAndMultisampleResolve;
        } else {
            pass.colorAttachments[0].texture = color->tex;
            pass.colorAttachments[0].storeAction = MTLStoreActionStore;
        }
        if (color->clearColor) {
            pass.colorAttachments[0].loadAction = MTLLoadActionClear;
            pass.colorAttachments[0].clearColor = color->color;
            color->clearColor = false;
        } else {
            pass.colorAttachments[0].loadAction = MTLLoadActionLoad;
        }
        color->usedFrame = d->frames.Index();
    }
    if (depth != nullptr) {
        pass.depthAttachment.texture = depth->tex;
        pass.depthAttachment.storeAction = MTLStoreActionStore;
        if (depth->clearDepth) {
            pass.depthAttachment.loadAction = MTLLoadActionClear;
            pass.depthAttachment.clearDepth = depth->depthValue;
            depth->clearDepth = false;
        } else {
            pass.depthAttachment.loadAction = MTLLoadActionLoad;
        }
        if (depth->hasStencil) {
            pass.stencilAttachment.texture = depth->tex;
            pass.stencilAttachment.storeAction = MTLStoreActionStore;
            if (depth->clearStencil) {
                pass.stencilAttachment.loadAction = MTLLoadActionClear;
                pass.stencilAttachment.clearStencil = depth->stencilValue;
                depth->clearStencil = false;
            } else {
                pass.stencilAttachment.loadAction = MTLLoadActionLoad;
            }
        }
        depth->usedFrame = d->frames.Index();
    }
    d->encoder = [d->frames.Current() renderCommandEncoderWithDescriptor:pass];
    d->encoder.label = @"pass";
    d->passColor = color;
    d->passDepth = depth;
    d->drawnInPass = false;
    d->stats.passes++;
    return d->encoder;
}

Texture* MatchDepth(Texture* color, Texture* depth) {
    if (color == nullptr || depth == nullptr || color->samples == depth->samples) {
        return depth;
    }
    static bool s_logged = false;
    if (!s_logged) {
        s_logged = true;
        Log("render target with %u samples and depth buffer with %u: no depth is used (invalid in Direct3D 9)", color->samples,
            depth->samples);
    }
    return nullptr;
}

void FlushPendingClear(Device* d, Texture* t) {
    if (t == nullptr) {
        return;
    }
    if (t->isDepth) {
        if (t->clearDepth || t->clearStencil) {
            EnsurePass(d, nullptr, t);
            EndEncoder(d);
        }
    } else if (t->clearColor) {
        EnsurePass(d, t, nullptr);
        EndEncoder(d);
    }
}

void ForgetTexture(Device* d, Texture* t) {
    if (d->encoder != nil && (d->passColor == t || d->passDepth == t)) {
        EndEncoder(d);
    }
}

void FlushPass(Device* d) {
    EndEncoder(d);
}

Stats GetStats(const Device* d) {
    Stats stats = d->stats;
    stats.vertexFunctions = d->vertexFunctions.size();
    stats.fragmentFunctions = d->fragmentFunctions.size();
    stats.pipelineCount = d->pipelines.size();
    return stats;
}

namespace {

MTLPrimitiveType PrimitiveOf(uint8_t p) {
    switch (p) {
        case PrimPointList: return MTLPrimitiveTypePoint;
        case PrimLineList: return MTLPrimitiveTypeLine;
        case PrimLineStrip: return MTLPrimitiveTypeLineStrip;
        case PrimTriangleStrip: return MTLPrimitiveTypeTriangleStrip;
        default: return MTLPrimitiveTypeTriangle;
    }
}

struct ClearConstants {
    float color[4];
    float depth[4];
};

void SetFullViewport(id<MTLRenderCommandEncoder> e, Texture* target) {
    [e setViewport:(MTLViewport){0, 0, (double)target->width, (double)target->height, 0.0, 1.0}];
    [e setCullMode:MTLCullModeNone];
    [e setTriangleFillMode:MTLTriangleFillModeFill];
    [e setDepthBias:0.0f slopeScale:0.0f clamp:0.0f];
}

}  // namespace

void Clear(Device* d, Texture* color, Texture* depth, unsigned flags, uint32_t argb, float z, unsigned stencil,
           const int32_t* rects, unsigned rectCount) {
    Texture* matched = MatchDepth(color, depth);
    if (matched != depth && (flags & (kClearZ | kClearStencil)) != 0) {
        // A depth buffer whose sample count differs from the colour target is still bound in Direct3D 9 and still cleared:
        // clear it on its own, then the colour without it.
        Clear(d, nullptr, depth, flags & ~kClearTarget, argb, z, stencil, rects, rectCount);
        flags &= ~(kClearZ | kClearStencil);
    }
    depth = matched;
    bool doColor = (flags & kClearTarget) != 0 && color != nullptr;
    bool doDepth = (flags & kClearZ) != 0 && depth != nullptr;
    bool doStencil = (flags & kClearStencil) != 0 && depth != nullptr && depth->hasStencil;
    if (!doColor && !doDepth && !doStencil) {
        return;
    }
    MTLClearColor clearColor = MTLClearColorMake(((argb >> 16) & 0xff) / 255.0, ((argb >> 8) & 0xff) / 255.0,
                                                 (argb & 0xff) / 255.0, ((argb >> 24) & 0xff) / 255.0);
    if (rectCount == 0) {
        bool involved = d->encoder != nil && ((doColor && d->passColor == color) ||
                                              ((doDepth || doStencil) && d->passDepth == depth));
        if (!involved || !d->drawnInPass) {
            if (involved) {
                EndEncoder(d);  // nothing drawn: the pass only runs its own load actions
            }
            if (doColor) {
                color->clearColor = true;
                color->color = clearColor;
            }
            if (doDepth) {
                depth->clearDepth = true;
                depth->depthValue = std::min(1.0f, std::max(0.0f, z));
            }
            if (doStencil) {
                depth->clearStencil = true;
                depth->stencilValue = stencil & 0xff;
            }
            return;
        }
    }
    // Rectangles, or a pass that has drawn: a quad.
    d->stats.clearQuads++;
    Texture* target = color != nullptr ? color : nullptr;
    id<MTLRenderCommandEncoder> encoder = EnsurePass(d, target, depth);
    d->drawnInPass = true;
    id<MTLRenderPipelineState> pipeline = GetUtilityPipeline(d, 1, target, depth, doColor ? 0xf : 0);
    if (pipeline == nil) {
        return;
    }
    DepthStencilState ds = {};
    ds.depthEnable = 1;
    ds.depthFunc = 8;
    ds.depthWrite = doDepth;
    ds.stencilEnable = doStencil;
    ds.stencilFunc = 8;
    ds.stencilFail = ds.stencilZFail = ds.stencilPass = 3;  // REPLACE
    ds.stencilMask = ds.stencilWriteMask = 0xff;
    [encoder setRenderPipelineState:pipeline];
    [encoder setDepthStencilState:GetDepthStencil(d, ds, depth)];
    [encoder setStencilReferenceValue:stencil & 0xff];
    Texture* sizeSource = target != nullptr ? target : depth;
    SetFullViewport(encoder, sizeSource);
    ClearConstants constants = {{(float)clearColor.red, (float)clearColor.green, (float)clearColor.blue,
                                 (float)clearColor.alpha},
                                {std::min(1.0f, std::max(0.0f, z)), 0, 0, 0}};
    [encoder setVertexBytes:&constants length:sizeof(constants) atIndex:0];
    [encoder setFragmentBytes:&constants length:sizeof(constants) atIndex:0];
    unsigned count = rectCount == 0 ? 1 : rectCount;
    for (unsigned i = 0; i < count; i++) {
        MTLScissorRect scissor = {0, 0, sizeSource->width, sizeSource->height};
        if (rectCount != 0) {
            int x1 = std::max(0, std::min((int)sizeSource->width, (int)rects[i * 4 + 0]));
            int y1 = std::max(0, std::min((int)sizeSource->height, (int)rects[i * 4 + 1]));
            int x2 = std::max(x1, std::min((int)sizeSource->width, (int)rects[i * 4 + 2]));
            int y2 = std::max(y1, std::min((int)sizeSource->height, (int)rects[i * 4 + 3]));
            if (x2 == x1 || y2 == y1) {
                continue;
            }
            scissor = {(NSUInteger)x1, (NSUInteger)y1, (NSUInteger)(x2 - x1), (NSUInteger)(y2 - y1)};
        }
        [encoder setScissorRect:scissor];
        [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
    }
}

void Draw(Device* d, const DrawCall& c) {
    if (c.color == nullptr || c.vertexCount == 0) {
        return;
    }
    // A pending clear on something this draw reads has to run first (it needs a pass of its own).
    for (unsigned i = 0; i < kFFStages; i++) {
        if (c.textures[i] != nullptr && c.textures[i] != c.color) {
            FlushPendingClear(d, c.textures[i]);
        }
    }
    Texture* color = c.color;
    Texture* depth = MatchDepth(color, c.depth);
    id<MTLRenderPipelineState> pipeline = GetPipeline(d, c, color, depth);
    if (pipeline == nil) {
        d->stats.drawsSkippedNoPso++;
        return;
    }
    // Scissor: inside the target, and not empty.
    MTLScissorRect scissor = {0, 0, color->width, color->height};
    if (c.scissorEnable) {
        int x1 = std::max(0, std::min((int)color->width, c.scissor[0]));
        int y1 = std::max(0, std::min((int)color->height, c.scissor[1]));
        int x2 = std::max(x1, std::min((int)color->width, c.scissor[2]));
        int y2 = std::max(y1, std::min((int)color->height, c.scissor[3]));
        if (x2 == x1 || y2 == y1) {
            return;
        }
        scissor = {(NSUInteger)x1, (NSUInteger)y1, (NSUInteger)(x2 - x1), (NSUInteger)(y2 - y1)};
    }
    id<MTLRenderCommandEncoder> e = EnsurePass(d, color, depth);
    d->drawnInPass = true;
    d->stats.draws++;
    if (Trace()) {
        const DepthStencilState& s = c.depthStencil;
        if (s.stencilEnable) {
            TraceEvent("stencil draw: func %u fail %u zfail %u pass %u ref %u mask %02x wmask %02x, cull %u, ztest %u zwrite %u, "
                       "colour mask %x, target %ux%u, depth %s",
                       s.stencilFunc, s.stencilFail, s.stencilZFail, s.stencilPass, c.stencilRef, s.stencilMask,
                       s.stencilWriteMask, c.cull, s.depthEnable, s.depthEnable ? s.depthWrite : 0, c.blend.writeMask,
                       color->width, color->height, depth == nullptr ? "none" : depth->hasStencil ? "D24S8" : "no stencil");
        }
        if (depth != nullptr && (depth->width != color->width || depth->height != color->height)) {
            TraceEvent("pass size mismatch: colour %ux%u depth %ux%u", color->width, color->height, depth->width,
                       depth->height);
        }
    }
    uint64_t frame = d->frames.Index();

    [e setRenderPipelineState:pipeline];
    [e setDepthStencilState:GetDepthStencil(d, c.depthStencil, depth)];
    [e setStencilReferenceValue:c.stencilRef];
    [e setViewport:(MTLViewport){c.viewport[0], c.viewport[1], c.viewport[2], c.viewport[3],
                                 std::min(1.0, std::max(0.0, (double)c.viewport[4])),
                                 std::min(1.0, std::max(0.0, (double)c.viewport[5]))}];
    [e setScissorRect:scissor];
    // Direct3D: CULL_CCW removes counter-clockwise faces, so clockwise is the front.
    [e setFrontFacingWinding:MTLWindingClockwise];
    [e setCullMode:c.cull == 2 ? MTLCullModeFront : c.cull == 3 ? MTLCullModeBack : MTLCullModeNone];
    // Direct3D's depth bias is in units of depth (0..1); Metal's is in units of the smallest resolvable difference.
    [e setDepthBias:c.depthBias * (depth != nullptr && depth->format == PixFmt::Depth16 ? 65535.0f : 16777215.0f)
         slopeScale:c.slopeScaleDepthBias
              clamp:0.0f];
    [e setTriangleFillMode:c.wireframe ? MTLTriangleFillModeLines : MTLTriangleFillModeFill];
    if (c.blend.enable) {
        uint32_t f = c.blend.factor;
        [e setBlendColorRed:((f >> 16) & 0xff) / 255.0f green:((f >> 8) & 0xff) / 255.0f
                       blue:(f & 0xff) / 255.0f alpha:((f >> 24) & 0xff) / 255.0f];
    }

    // Vertex streams, and the zero buffer for attributes the vertices lack.
    [e setVertexBuffer:d->zeroBuffer offset:0 atIndex:30];
    for (unsigned s = 0; s < kMaxStreams; s++) {
        const StreamBinding& stream = c.streams[s];
        if (stream.buffer != nullptr) {
            stream.buffer->usedFrame = frame;
            [e setVertexBuffer:stream.buffer->buffer offset:stream.offset atIndex:s];
        } else if (stream.data != nullptr) {
            id<MTLBuffer> staging;
            size_t offset;
            void* to = d->ring.Alloc(d, stream.dataSize, 16, &staging, &offset);
            memcpy(to, stream.data, stream.dataSize);
            [e setVertexBuffer:staging offset:offset atIndex:s];
        }
    }
    // A translated stage reads buffer(16) (constants) and buffer(17) (its per-draw block); the fixed-function stage
    // reads buffer(18). Never bound for a stage that does not read it.
    if (c.vs != nullptr) {
        [e setVertexBytes:c.vsConstants length:kSm1VsConstCount * 16 atIndex:kSm1VsConstBuffer];
        [e setVertexBytes:&c.vsExtra length:sizeof(Sm1VsExtra) atIndex:kSm1VsExtraBuffer];
    } else {
        [e setVertexBytes:&c.constants length:sizeof(FFConstants) atIndex:18];
    }
    if (c.ps != nullptr) {
        [e setFragmentBytes:c.psConstants length:kSm1PsConstCount * 16 atIndex:kSm1PsConstBuffer];
        [e setFragmentBytes:&c.psExtra length:sizeof(Sm1PsExtra) atIndex:kSm1PsExtraBuffer];
    } else {
        [e setFragmentBytes:&c.constants length:sizeof(FFConstants) atIndex:18];
    }
    for (unsigned i = 0; i < kFFStages; i++) {
        Texture* t = c.textures[i];
        if (t != nullptr && t != color && t->tex != nil) {
            t->usedFrame = frame;
            [e setFragmentTexture:SampleTexture(t) atIndex:i];
        } else {
            [e setFragmentTexture:d->dummyTexture atIndex:i];
        }
        id<MTLSamplerState> sampler = d->dummySampler;
        if (t != nullptr) {
            if (d->lastSampler[i] == nil || memcmp(&d->lastSamplerDesc[i], &c.samplers[i], sizeof(SamplerDesc)) != 0) {
                d->lastSamplerDesc[i] = c.samplers[i];
                d->lastSampler[i] = GetSampler(d, c.samplers[i]);
            }
            sampler = d->lastSampler[i];
        }
        [e setFragmentSamplerState:sampler atIndex:i];
    }

    MTLPrimitiveType type = PrimitiveOf(c.primitive);
    if (c.primitive == PrimTriangleFan) {
        // Metal has no fans: a list of the same triangles.
        std::vector<uint32_t> list;
        uint32_t n = c.vertexCount;
        auto fetch = [&](uint32_t i) -> uint32_t {
            if (!c.indexed) {
                return c.vertexStart + i;
            }
            const uint8_t* base = c.indexBuffer != nullptr ? (const uint8_t*)c.indexBuffer->buffer.contents
                                                           : (const uint8_t*)c.indexData;
            uint32_t at = c.indexStart + i + (c.indexBuffer != nullptr ? 0 : 0);
            return c.index32 ? ((const uint32_t*)base)[at] : ((const uint16_t*)base)[at];
        };
        for (uint32_t i = 0; i + 2 < n; i++) {
            list.push_back(fetch(0));
            list.push_back(fetch(i + 1));
            list.push_back(fetch(i + 2));
        }
        if (c.indexBuffer != nullptr) {
            c.indexBuffer->usedFrame = frame;
        }
        id<MTLBuffer> staging;
        size_t at;
        void* to = d->ring.Alloc(d, list.size() * 4, 16, &staging, &at);
        memcpy(to, list.data(), list.size() * 4);
        [e drawIndexedPrimitives:MTLPrimitiveTypeTriangle
                      indexCount:list.size()
                       indexType:MTLIndexTypeUInt32
                     indexBuffer:staging
               indexBufferOffset:at
                   instanceCount:1
                      baseVertex:c.indexed ? c.baseVertex : 0
                    baseInstance:0];
        return;
    }
    if (!c.indexed) {
        [e drawPrimitives:type vertexStart:c.vertexStart vertexCount:c.vertexCount];
        return;
    }
    id<MTLBuffer> indexBuffer;
    size_t indexOffset;
    size_t indexSize = c.index32 ? 4 : 2;
    if (c.indexBuffer != nullptr) {
        c.indexBuffer->usedFrame = frame;
        indexBuffer = c.indexBuffer->buffer;
        indexOffset = (size_t)c.indexStart * indexSize;
        if (d->stripScan && c.primitive == PrimTriangleStrip && !c.index32) {
            const uint16_t* indices = (const uint16_t*)((const uint8_t*)c.indexBuffer->buffer.contents) + c.indexStart;
            for (uint32_t i = 0; i < c.vertexCount; i++) {
                if (indices[i] == 0xffff) {
                    Log("strip draw has index 0xFFFF (primitive restart?) at %u of %u", i, c.vertexCount);
                    break;
                }
            }
        }
    } else {
        void* to = d->ring.Alloc(d, c.indexDataSize, 16, &indexBuffer, &indexOffset);
        memcpy(to, c.indexData, c.indexDataSize);
        indexOffset += (size_t)c.indexStart * indexSize;
    }
    [e drawIndexedPrimitives:type
                  indexCount:c.vertexCount
                   indexType:c.index32 ? MTLIndexTypeUInt32 : MTLIndexTypeUInt16
                 indexBuffer:indexBuffer
           indexBufferOffset:indexOffset
               instanceCount:1
                  baseVertex:c.baseVertex
                baseInstance:0];
}

bool CopyTexture(Device* d, Texture* source, unsigned sourceLevel, Texture* destination, unsigned destinationLevel) {
    if (source == nullptr || destination == nullptr || source->format != destination->format) {
        return false;
    }
    if (destination->msaa != nil) {
        // No blit into samples: the quad path of StretchRect (the whole level; its source is a plain texture).
        return sourceLevel == 0 && destinationLevel == 0 && source->width == destination->width &&
               source->height == destination->height && StretchRect(d, source, nullptr, destination, nullptr, false);
    }
    FlushPendingClear(d, source);
    FlushPendingClear(d, destination);
    EndEncoder(d);
    NSUInteger w = std::max(1u, source->width >> sourceLevel), h = std::max(1u, source->height >> sourceLevel);
    id<MTLBlitCommandEncoder> blit = [d->frames.Current() blitCommandEncoder];
    [blit copyFromTexture:source->tex
              sourceSlice:0
              sourceLevel:sourceLevel
             sourceOrigin:MTLOriginMake(0, 0, 0)
               sourceSize:MTLSizeMake(w, h, 1)
                toTexture:destination->tex
         destinationSlice:0
         destinationLevel:destinationLevel
        destinationOrigin:MTLOriginMake(0, 0, 0)];
    [blit endEncoding];
    source->usedFrame = destination->usedFrame = d->frames.Index();
    return true;
}

bool StretchRect(Device* d, Texture* source, const int32_t* sourceRect, Texture* destination,
                 const int32_t* destinationRect, bool linear) {
    if (source == nullptr || destination == nullptr || source == destination || source->isDepth || destination->isDepth) {
        return false;
    }
    int32_t s[4] = {0, 0, (int32_t)source->width, (int32_t)source->height};
    int32_t t[4] = {0, 0, (int32_t)destination->width, (int32_t)destination->height};
    if (sourceRect != nullptr) memcpy(s, sourceRect, sizeof(s));
    if (destinationRect != nullptr) memcpy(t, destinationRect, sizeof(t));
    if (s[2] <= s[0] || s[3] <= s[1] || t[2] <= t[0] || t[3] <= t[1] || s[0] < 0 || s[1] < 0 ||
        s[2] > (int)source->width || s[3] > (int)source->height) {
        return false;
    }
    FlushPendingClear(d, source);
    bool sameSize = (s[2] - s[0]) == (t[2] - t[0]) && (s[3] - s[1]) == (t[3] - t[1]);
    bool inside = t[0] >= 0 && t[1] >= 0 && t[2] <= (int)destination->width && t[3] <= (int)destination->height;
    if (Trace()) {
        bool blit = source->format == destination->format && sameSize && inside && destination->msaa == nil;
        TraceEvent("StretchRect src %ux%u PixFmt %d rect %dx%d -> dst %ux%u PixFmt %d rect %dx%d, %s, %s", source->width,
                   source->height, (int)source->format, s[2] - s[0], s[3] - s[1], destination->width, destination->height,
                   (int)destination->format, t[2] - t[0], t[3] - t[1], blit ? "blit" : "shader",
                   linear ? "linear" : "point");
    }
    // A blit cannot write a multisampled texture: the quad draws into the samples (its pass resolves when it ends). A
    // multisampled source is read through its resolved texture, current because every pass ends with the resolve.
    if (source->format == destination->format && sameSize && inside && destination->msaa == nil) {
        FlushPendingClear(d, destination);
        EndEncoder(d);
        id<MTLBlitCommandEncoder> blit = [d->frames.Current() blitCommandEncoder];
        [blit copyFromTexture:source->tex
                  sourceSlice:0
                  sourceLevel:0
                 sourceOrigin:MTLOriginMake(s[0], s[1], 0)
                   sourceSize:MTLSizeMake(s[2] - s[0], s[3] - s[1], 1)
                    toTexture:destination->tex
             destinationSlice:0
             destinationLevel:0
            destinationOrigin:MTLOriginMake(t[0], t[1], 0)];
        [blit endEncoding];
        source->usedFrame = destination->usedFrame = d->frames.Index();
        return true;
    }
    if (!destination->renderTarget) {
        return false;
    }
    id<MTLRenderPipelineState> pipeline = GetUtilityPipeline(d, 2, destination, nullptr, 0xf);
    if (pipeline == nil) {
        return false;
    }
    id<MTLRenderCommandEncoder> e = EnsurePass(d, destination, nullptr);
    d->drawnInPass = true;
    source->usedFrame = d->frames.Index();
    [e setRenderPipelineState:pipeline];
    [e setViewport:(MTLViewport){(double)t[0], (double)t[1], (double)(t[2] - t[0]), (double)(t[3] - t[1]), 0.0, 1.0}];
    int x1 = std::max(0, t[0]), y1 = std::max(0, t[1]);
    int x2 = std::min((int)destination->width, t[2]), y2 = std::min((int)destination->height, t[3]);
    if (x2 <= x1 || y2 <= y1) {
        return true;
    }
    [e setScissorRect:(MTLScissorRect){(NSUInteger)x1, (NSUInteger)y1, (NSUInteger)(x2 - x1), (NSUInteger)(y2 - y1)}];
    [e setCullMode:MTLCullModeNone];
    [e setTriangleFillMode:MTLTriangleFillModeFill];
    float uv[4] = {(float)s[0] / source->width, (float)s[1] / source->height, (float)s[2] / source->width,
                   (float)s[3] / source->height};
    [e setVertexBytes:uv length:sizeof(uv) atIndex:0];
    [e setFragmentTexture:SampleTexture(source) atIndex:0];
    [e setFragmentSamplerState:linear ? d->presentLinear : d->presentNearest atIndex:0];
    [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
    return true;
}

}  // namespace d3d9metal::mtl
