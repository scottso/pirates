// Render pipeline, depth-stencil and sampler state caches, and the mapping from Direct3D 9 states to Metal's.
#import "mtl_internal.h"

namespace d3d9metal::mtl {

namespace {

MTLBlendFactor BlendFactor(uint8_t d3d, bool targetHasAlpha) {
    switch (d3d) {
        case 1: return MTLBlendFactorZero;
        case 2: return MTLBlendFactorOne;
        case 3: return MTLBlendFactorSourceColor;
        case 4: return MTLBlendFactorOneMinusSourceColor;
        case 5: return MTLBlendFactorSourceAlpha;
        case 6: return MTLBlendFactorOneMinusSourceAlpha;
        // A target with no alpha (X8R8G8B8) reads as 1 in Direct3D.
        case 7: return targetHasAlpha ? MTLBlendFactorDestinationAlpha : MTLBlendFactorOne;
        case 8: return targetHasAlpha ? MTLBlendFactorOneMinusDestinationAlpha : MTLBlendFactorZero;
        case 9: return MTLBlendFactorDestinationColor;
        case 10: return MTLBlendFactorOneMinusDestinationColor;
        case 11: return MTLBlendFactorSourceAlphaSaturated;
        case 12: return MTLBlendFactorSourceAlpha;           // BOTHSRCALPHA (the source half)
        case 13: return MTLBlendFactorOneMinusSourceAlpha;   // BOTHINVSRCALPHA
        case 14: return MTLBlendFactorBlendColor;
        case 15: return MTLBlendFactorOneMinusBlendColor;
        default: return MTLBlendFactorOne;
    }
}

MTLBlendFactor DestFactor(uint8_t d3d, bool targetHasAlpha) {
    if (d3d == 12) return MTLBlendFactorOneMinusSourceAlpha;  // BOTHSRCALPHA: dest = 1 - srcalpha
    if (d3d == 13) return MTLBlendFactorSourceAlpha;          // BOTHINVSRCALPHA: dest = srcalpha
    return BlendFactor(d3d, targetHasAlpha);
}

MTLBlendOperation BlendOp(uint8_t d3d) {
    switch (d3d) {
        case 2: return MTLBlendOperationSubtract;
        case 3: return MTLBlendOperationReverseSubtract;
        case 4: return MTLBlendOperationMin;
        case 5: return MTLBlendOperationMax;
        default: return MTLBlendOperationAdd;
    }
}

MTLColorWriteMask WriteMask(uint8_t d3d) {
    MTLColorWriteMask mask = 0;
    if (d3d & 1) mask |= MTLColorWriteMaskRed;
    if (d3d & 2) mask |= MTLColorWriteMaskGreen;
    if (d3d & 4) mask |= MTLColorWriteMaskBlue;
    if (d3d & 8) mask |= MTLColorWriteMaskAlpha;
    return mask;
}

MTLCompareFunction Compare(uint8_t d3d) {
    switch (d3d) {
        case 1: return MTLCompareFunctionNever;
        case 2: return MTLCompareFunctionLess;
        case 3: return MTLCompareFunctionEqual;
        case 4: return MTLCompareFunctionLessEqual;
        case 5: return MTLCompareFunctionGreater;
        case 6: return MTLCompareFunctionNotEqual;
        case 7: return MTLCompareFunctionGreaterEqual;
        default: return MTLCompareFunctionAlways;
    }
}

MTLStencilOperation StencilOp(uint8_t d3d) {
    switch (d3d) {
        case 2: return MTLStencilOperationZero;
        case 3: return MTLStencilOperationReplace;
        case 4: return MTLStencilOperationIncrementClamp;
        case 5: return MTLStencilOperationDecrementClamp;
        case 6: return MTLStencilOperationInvert;
        case 7: return MTLStencilOperationIncrementWrap;
        case 8: return MTLStencilOperationDecrementWrap;
        default: return MTLStencilOperationKeep;
    }
}

MTLVertexFormat VertexFormat(VtxFmt f) {
    switch (f) {
        case VtxFmt::Float1: return MTLVertexFormatFloat;
        case VtxFmt::Float2: return MTLVertexFormatFloat2;
        case VtxFmt::Float3: return MTLVertexFormatFloat3;
        case VtxFmt::Float4: return MTLVertexFormatFloat4;
        case VtxFmt::Color: return MTLVertexFormatUChar4Normalized_BGRA;
        case VtxFmt::UByte4: return MTLVertexFormatUChar4;
        case VtxFmt::Short2: return MTLVertexFormatShort2;
        case VtxFmt::Short4: return MTLVertexFormatShort4;
        case VtxFmt::UByte4N: return MTLVertexFormatUChar4Normalized;
        case VtxFmt::Short2N: return MTLVertexFormatShort2Normalized;
        case VtxFmt::Short4N: return MTLVertexFormatShort4Normalized;
        case VtxFmt::UShort2N: return MTLVertexFormatUShort2Normalized;
        case VtxFmt::UShort4N: return MTLVertexFormatUShort4Normalized;
        case VtxFmt::Half2: return MTLVertexFormatHalf2;
        case VtxFmt::Half4: return MTLVertexFormatHalf4;
    }
    return MTLVertexFormatFloat4;
}

// Attributes the fixed-function vertex shader declares (fixedfunc.metal VertexIn).
constexpr unsigned kShaderAttributes = 16;

MTLVertexDescriptor* MakeVertexDescriptor(const VertexLayout& layout) {
    MTLVertexDescriptor* descriptor = [MTLVertexDescriptor vertexDescriptor];
    bool have[AttrCount] = {};
    bool streams[kMaxStreams] = {};
    for (unsigned i = 0; i < layout.count; i++) {
        const VertexElement& e = layout.elements[i];
        if (e.attr >= kShaderAttributes) {
            continue;
        }
        have[e.attr] = true;
        streams[e.stream] = true;
        descriptor.attributes[e.attr].format = VertexFormat(e.format);
        descriptor.attributes[e.attr].offset = e.offset;
        descriptor.attributes[e.attr].bufferIndex = e.stream;
    }
    for (unsigned s = 0; s < kMaxStreams; s++) {
        if (streams[s]) {
            descriptor.layouts[s].stride = layout.strides[s];
            descriptor.layouts[s].stepFunction = MTLVertexStepFunctionPerVertex;
            descriptor.layouts[s].stepRate = 1;
        }
    }
    // Missing attributes read zeros from a stride-0 buffer.
    for (unsigned a = 0; a < kShaderAttributes; a++) {
        if (!have[a]) {
            descriptor.attributes[a].format = MTLVertexFormatFloat4;
            descriptor.attributes[a].offset = 0;
            descriptor.attributes[a].bufferIndex = 30;
        }
    }
    descriptor.layouts[30].stride = 16;  // never advanced (constant step); Metal wants a stride
    descriptor.layouts[30].stepFunction = MTLVertexStepFunctionConstant;
    descriptor.layouts[30].stepRate = 0;
    return descriptor;
}

id<MTLFunction> SpecialisedFunction(Device* d, const char* name, const uint32_t* words, unsigned first, unsigned count,
                                    std::unordered_map<uint64_t, Device::FunctionEntry>& cache) {
    uint64_t hash = HashBytes(words, count * sizeof(uint32_t));
    auto found = cache.find(hash);
    if (found != cache.end() && memcmp(found->second.words, words, count * sizeof(uint32_t)) == 0) {
        return found->second.function;
    }
    MTLFunctionConstantValues* values = [MTLFunctionConstantValues new];
    for (unsigned i = 0; i < count; i++) {
        uint32_t value = words[i];
        [values setConstantValue:&value type:MTLDataTypeUInt atIndex:first + i];
    }
    NSError* error = nil;
    id<MTLFunction> function = [d->library newFunctionWithName:[NSString stringWithUTF8String:name]
                                                constantValues:values
                                                         error:&error];
    if (function == nil) {
        Log("%s: %s", name, error.localizedDescription.UTF8String);
        return nil;
    }
    Device::FunctionEntry entry = {};
    memcpy(entry.words, words, count * sizeof(uint32_t));
    entry.function = function;
    cache[hash] = entry;
    return function;
}

void SetBlend(MTLRenderPipelineColorAttachmentDescriptor* attachment, const PsoKey& key) {
    attachment.writeMask = WriteMask(key.writeMask);
    attachment.blendingEnabled = key.blendEnable != 0;
    if (key.blendEnable) {
        bool alpha = key.targetHasAlpha;
        attachment.sourceRGBBlendFactor = BlendFactor(key.srcColor, alpha);
        attachment.destinationRGBBlendFactor = DestFactor(key.srcColor == 12 || key.srcColor == 13 ? key.srcColor : key.dstColor, alpha);
        attachment.rgbBlendOperation = BlendOp(key.opColor);
        attachment.sourceAlphaBlendFactor = BlendFactor(key.srcAlpha, alpha);
        attachment.destinationAlphaBlendFactor = DestFactor(key.srcAlpha == 12 || key.srcAlpha == 13 ? key.srcAlpha : key.dstAlpha, alpha);
        attachment.alphaBlendOperation = BlendOp(key.opAlpha);
    }
}

void SetFormats(MTLRenderPipelineDescriptor* descriptor, Texture* color, Texture* depth) {
    descriptor.colorAttachments[0].pixelFormat = color != nullptr ? ToMetalFormat(color->format) : MTLPixelFormatInvalid;
    if (depth != nullptr) {
        descriptor.depthAttachmentPixelFormat = ToMetalFormat(depth->format);
        if (depth->hasStencil) {
            descriptor.stencilAttachmentPixelFormat = ToMetalFormat(depth->format);
        }
    }
}

}  // namespace

id<MTLRenderPipelineState> GetPipeline(Device* d, const DrawCall& draw, Texture* color, Texture* depth) {
    PsoKey key = MakePsoKey(draw, color->hasAlpha, (uint8_t)color->format, depth != nullptr ? (uint8_t)depth->format : 0);
    auto found = d->pipelines.find(key);
    if (found != d->pipelines.end()) {
        return found->second;
    }
    id<MTLFunction> vertex = draw.vs != nullptr ? VertexFunction(d, draw.vs)
        : SpecialisedFunction(d, "ffVertex", draw.key.vs, 0, FF_VS_WORDS, d->vertexFunctions);
    id<MTLFunction> fragment = draw.ps != nullptr ? PixelFunction(d, draw.ps, key.pixelSpec)
        : SpecialisedFunction(d, "ffFragment", draw.key.ps, FF_VS_WORDS, FF_PS_WORDS, d->fragmentFunctions);
    id<MTLRenderPipelineState> state = nil;
    if (vertex != nil && fragment != nil) {
        MTLRenderPipelineDescriptor* descriptor = [MTLRenderPipelineDescriptor new];
        descriptor.vertexFunction = vertex;
        descriptor.fragmentFunction = fragment;
        descriptor.vertexDescriptor = MakeVertexDescriptor(draw.layout);
        SetFormats(descriptor, color, depth);
        SetBlend(descriptor.colorAttachments[0], key);
        NSError* error = nil;
        CFAbsoluteTime begin = CFAbsoluteTimeGetCurrent();
        state = [d->device newRenderPipelineStateWithDescriptor:descriptor error:&error];
        d->stats.psoCreateSeconds += CFAbsoluteTimeGetCurrent() - begin;
        if (state == nil) {
            Log("pipeline: %s", error.localizedDescription.UTF8String);
        }
        d->stats.psoCreated++;
    }
    d->pipelines[key] = state;
    return state;
}

// kind 1: the clear quad (clearVertex/clearFragment); 2: the StretchRect quad (blitVertex/blitFragment).
id<MTLRenderPipelineState> GetUtilityPipeline(Device* d, int kind, Texture* color, Texture* depth, uint8_t writeMask) {
    PsoKey key;
    memset(&key, 0, sizeof(key));
    key.kind = (uint8_t)kind;
    key.colorFormat = color != nullptr ? (uint8_t)color->format : 0;
    key.depthFormat = depth != nullptr ? (uint8_t)depth->format : 0;
    key.writeMask = writeMask;
    auto found = d->pipelines.find(key);
    if (found != d->pipelines.end()) {
        return found->second;
    }
    MTLRenderPipelineDescriptor* descriptor = [MTLRenderPipelineDescriptor new];
    descriptor.vertexFunction = [d->library newFunctionWithName:kind == 1 ? @"clearVertex" : @"blitVertex"];
    descriptor.fragmentFunction = [d->library newFunctionWithName:kind == 1 ? @"clearFragment" : @"blitFragment"];
    SetFormats(descriptor, color, depth);
    descriptor.colorAttachments[0].writeMask = WriteMask(writeMask);
    NSError* error = nil;
    id<MTLRenderPipelineState> state = [d->device newRenderPipelineStateWithDescriptor:descriptor error:&error];
    if (state == nil) {
        Log("utility pipeline %d: %s", kind, error.localizedDescription.UTF8String);
    }
    d->pipelines[key] = state;
    return state;
}

id<MTLDepthStencilState> GetDepthStencil(Device* d, const DepthStencilState& state, Texture* depth) {
    DepthStencilKey key = MakeDepthStencilKey(state, depth != nullptr ? (uint8_t)depth->format : 0);
    auto found = d->depthStencilStates.find(key);
    if (found != d->depthStencilStates.end()) {
        return found->second;
    }
    MTLDepthStencilDescriptor* descriptor = [MTLDepthStencilDescriptor new];
    if (depth != nullptr) {
        descriptor.depthCompareFunction = state.depthEnable ? Compare(state.depthFunc) : MTLCompareFunctionAlways;
        descriptor.depthWriteEnabled = state.depthEnable && state.depthWrite;
        if (depth->hasStencil && state.stencilEnable) {
            MTLStencilDescriptor* front = [MTLStencilDescriptor new];
            front.stencilCompareFunction = Compare(state.stencilFunc);
            front.stencilFailureOperation = StencilOp(state.stencilFail);
            front.depthFailureOperation = StencilOp(state.stencilZFail);
            front.depthStencilPassOperation = StencilOp(state.stencilPass);
            front.readMask = state.stencilMask;
            front.writeMask = state.stencilWriteMask;
            descriptor.frontFaceStencil = front;
            if (state.twoSided) {
                MTLStencilDescriptor* back = [MTLStencilDescriptor new];
                back.stencilCompareFunction = Compare(state.ccwFunc);
                back.stencilFailureOperation = StencilOp(state.ccwFail);
                back.depthFailureOperation = StencilOp(state.ccwZFail);
                back.depthStencilPassOperation = StencilOp(state.ccwPass);
                back.readMask = state.stencilMask;
                back.writeMask = state.stencilWriteMask;
                descriptor.backFaceStencil = back;
            } else {
                descriptor.backFaceStencil = front;
            }
        }
    }
    id<MTLDepthStencilState> made = [d->device newDepthStencilStateWithDescriptor:descriptor];
    d->depthStencilStates[key] = made;
    return made;
}

id<MTLSamplerState> GetSampler(Device* d, const SamplerDesc& desc) {
    SamplerKey key;
    memset(&key, 0, sizeof(key));
    key.desc = desc;
    auto found = d->samplers.find(key);
    if (found != d->samplers.end()) {
        return found->second;
    }
    auto filter = [](uint8_t f) { return f >= 2 ? MTLSamplerMinMagFilterLinear : MTLSamplerMinMagFilterNearest; };
    auto address = [](uint8_t a) {
        switch (a) {
            case 2: return MTLSamplerAddressModeMirrorRepeat;
            case 3: return MTLSamplerAddressModeClampToEdge;
            case 4: return MTLSamplerAddressModeClampToBorderColor;
            case 5: return MTLSamplerAddressModeMirrorClampToEdge;
            default: return MTLSamplerAddressModeRepeat;
        }
    };
    MTLSamplerDescriptor* descriptor = [MTLSamplerDescriptor new];
    descriptor.minFilter = filter(desc.minFilter);
    descriptor.magFilter = filter(desc.magFilter);
    descriptor.mipFilter = desc.mipFilter == 0 ? MTLSamplerMipFilterNotMipmapped
                         : desc.mipFilter == 1 ? MTLSamplerMipFilterNearest : MTLSamplerMipFilterLinear;
    descriptor.sAddressMode = address(desc.addressU);
    descriptor.tAddressMode = address(desc.addressV);
    descriptor.maxAnisotropy = (desc.minFilter == 3 || desc.magFilter == 3) ? std::max<NSUInteger>(1, std::min<NSUInteger>(16, desc.maxAnisotropy)) : 1;
    descriptor.lodMinClamp = desc.mipFilter == 0 ? 0.0f : (float)desc.maxMipLevel;
    // Metal has three border colours: snap to the nearest.
    uint32_t border = desc.borderColor;
    uint32_t alpha = border >> 24, rgb = ((border >> 16) & 0xff) + ((border >> 8) & 0xff) + (border & 0xff);
    descriptor.borderColor = alpha < 128 ? MTLSamplerBorderColorTransparentBlack
                           : rgb >= 384 ? MTLSamplerBorderColorOpaqueWhite : MTLSamplerBorderColorOpaqueBlack;
    id<MTLSamplerState> made = [d->device newSamplerStateWithDescriptor:descriptor];
    d->samplers[key] = made;
    return made;
}

}  // namespace d3d9metal::mtl
