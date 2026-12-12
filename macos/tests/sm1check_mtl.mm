// Metal half of sm1check: compile generated MSL and run it on the GPU for the numeric checks.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>

#include "sm1check_mtl.h"

#include <cmath>
#include <cstdio>

static id<MTLDevice> Device() {
    static id<MTLDevice> device = MTLCreateSystemDefaultDevice();
    return device;
}

static id<MTLLibrary> MakeLibrary(const std::string& source, bool specialised, std::string* error) {
    id<MTLDevice> device = Device();
    if (!device) {
        if (error) *error = "no Metal device";
        return nil;
    }
    MTLCompileOptions* options = [MTLCompileOptions new];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    options.fastMathEnabled = NO;   // as the game: off for both stages
#pragma clang diagnostic pop
    if (specialised) options.preprocessorMacros = @{@"SM1_SPECIALISED" : @1};
    options.languageVersion = MTLLanguageVersion2_4;
    NSError* nsError = nil;
    id<MTLLibrary> library = [device newLibraryWithSource:[NSString stringWithUTF8String:source.c_str()]
                                                  options:options
                                                    error:&nsError];
    if (!library && error) *error = nsError ? [[nsError localizedDescription] UTF8String] : "unknown error";
    return library;
}

bool MtlCompile(const std::string& source, bool specialised, std::string* error) {
    @autoreleasepool {
        return MakeLibrary(source, specialised, error) != nil;
    }
}

bool MtlDrawPixel(const MtlDraw& draw, float out[4], bool* discarded, std::string* error) {
    @autoreleasepool {
        id<MTLDevice> device = Device();
        id<MTLLibrary> vsLib = MakeLibrary(draw.vsSource, false, error);
        if (!vsLib) return false;
        id<MTLLibrary> psLib = MakeLibrary(draw.psSource, draw.specialised, error);
        if (!psLib) return false;
        id<MTLFunction> vsFn = [vsLib newFunctionWithName:[NSString stringWithUTF8String:draw.vsEntry.c_str()]];
        id<MTLFunction> psFn = nil;
        if (draw.specialised) {
            MTLFunctionConstantValues* values = [MTLFunctionConstantValues new];
            uint32_t spec = draw.psSpec;
            [values setConstantValue:&spec type:MTLDataTypeUInt atIndex:0];
            NSError* fnError = nil;
            psFn = [psLib newFunctionWithName:[NSString stringWithUTF8String:draw.psEntry.c_str()] constantValues:values error:&fnError];
            if (!psFn && error) *error = std::string("specialised function: ") + [[fnError localizedDescription] UTF8String];
        } else {
            psFn = [psLib newFunctionWithName:[NSString stringWithUTF8String:draw.psEntry.c_str()]];
        }
        if (!vsFn || !psFn) {
            if (error) *error = "entry point not found";
            return false;
        }
        MTLVertexDescriptor* vd = [MTLVertexDescriptor vertexDescriptor];
        vd.attributes[0].format = MTLVertexFormatFloat4;
        vd.attributes[0].offset = 0;
        vd.attributes[0].bufferIndex = 0;
        vd.layouts[0].stride = 16;
        MTLRenderPipelineDescriptor* pd = [MTLRenderPipelineDescriptor new];
        pd.vertexFunction = vsFn;
        pd.fragmentFunction = psFn;
        pd.vertexDescriptor = vd;
        pd.colorAttachments[0].pixelFormat = MTLPixelFormatRGBA32Float;
        NSError* nsError = nil;
        id<MTLRenderPipelineState> pso = [device newRenderPipelineStateWithDescriptor:pd error:&nsError];
        if (!pso) {
            if (error) *error = std::string("pipeline: ") + [[nsError localizedDescription] UTF8String];
            return false;
        }
        MTLTextureDescriptor* td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA32Float
                                                                                      width:1
                                                                                     height:1
                                                                                  mipmapped:NO];
        td.usage = MTLTextureUsageRenderTarget;
        td.storageMode = MTLStorageModeShared;
        id<MTLTexture> target = [device newTextureWithDescriptor:td];
        MTLRenderPassDescriptor* rp = [MTLRenderPassDescriptor renderPassDescriptor];
        rp.colorAttachments[0].texture = target;
        rp.colorAttachments[0].loadAction = MTLLoadActionClear;
        rp.colorAttachments[0].storeAction = MTLStoreActionStore;
        rp.colorAttachments[0].clearColor = MTLClearColorMake(-7, -7, -7, -7);

        MTLSamplerDescriptor* sd = [MTLSamplerDescriptor new];
        sd.minFilter = MTLSamplerMinMagFilterNearest;
        sd.magFilter = MTLSamplerMinMagFilterNearest;
        sd.sAddressMode = sd.tAddressMode = sd.rAddressMode = MTLSamplerAddressModeClampToEdge;
        id<MTLSamplerState> sampler = [device newSamplerStateWithDescriptor:sd];

        id<MTLCommandQueue> queue = [device newCommandQueue];
        id<MTLCommandBuffer> cb = [queue commandBuffer];
        id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:rp];
        [enc setRenderPipelineState:pso];
        static const float verts[3][4] = {{-1, -1, 0, 1}, {3, -1, 0, 1}, {-1, 3, 0, 1}};
        [enc setVertexBytes:verts length:sizeof(verts) atIndex:0];
        [enc setVertexBytes:draw.vsConst length:sizeof(draw.vsConst) atIndex:kSm1VsConstBuffer];
        [enc setVertexBytes:&draw.vsExtra length:sizeof(draw.vsExtra) atIndex:kSm1VsExtraBuffer];
        [enc setFragmentBytes:draw.psConst length:sizeof(draw.psConst) atIndex:kSm1PsConstBuffer];
        [enc setFragmentBytes:&draw.psExtra length:sizeof(draw.psExtra) atIndex:kSm1PsExtraBuffer];
        for (const MtlTexture& t : draw.textures) {
            MTLTextureDescriptor* d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA32Float
                                                                                         width:t.width
                                                                                        height:t.height
                                                                                     mipmapped:NO];
            id<MTLTexture> tex = [device newTextureWithDescriptor:d];
            [tex replaceRegion:MTLRegionMake2D(0, 0, t.width, t.height)
                   mipmapLevel:0
                     withBytes:t.rgba.data()
                   bytesPerRow:t.width * 16];
            [enc setFragmentTexture:tex atIndex:t.stage];
            [enc setFragmentSamplerState:sampler atIndex:t.stage];
        }
        [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
        [enc endEncoding];
        [cb commit];
        [cb waitUntilCompleted];
        if (cb.status != MTLCommandBufferStatusCompleted) {
            if (error) *error = "command buffer failed";
            return false;
        }
        [target getBytes:out bytesPerRow:16 fromRegion:MTLRegionMake2D(0, 0, 1, 1) mipmapLevel:0];
        *discarded = out[0] == -7 && out[1] == -7 && out[2] == -7 && out[3] == -7;
        return true;
    }
}

// B5G6R5Unorm as a render target on this GPU: clear, alpha blend, read back, and sample (the device maps D3DFMT_R5G6B5 to it).
bool MtlTest565(std::string* report, std::string* error) {
    @autoreleasepool {
        id<MTLDevice> device = Device();
        if (!device) {
            if (error) *error = "no Metal device";
            return false;
        }
        static const char* source =
            "#include <metal_stdlib>\n"
            "using namespace metal;\n"
            "vertex float4 vs(uint vid [[vertex_id]]) {\n"
            "    float2 p = float2((vid << 1) & 2, vid & 2);\n"
            "    return float4(p * 2.0 - 1.0, 0.0, 1.0);\n"
            "}\n"
            "fragment float4 fsBlend() { return float4(0.0, 0.0, 1.0, 0.5); }\n"
            "fragment float4 fsSample(texture2d<float> t [[texture(0)]]) { return t.read(uint2(1, 1)); }\n";
        std::string compileError;
        id<MTLLibrary> library = MakeLibrary(source, false, &compileError);
        if (!library) {
            if (error) *error = compileError;
            return false;
        }
        MTLTextureDescriptor* td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatB5G6R5Unorm
                                                                                      width:4
                                                                                     height:4
                                                                                  mipmapped:NO];
        td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
        td.storageMode = MTLStorageModeShared;
        id<MTLTexture> target = [device newTextureWithDescriptor:td];
        if (!target) {
            if (error) *error = "B5G6R5Unorm texture with render target usage was refused";
            return false;
        }
        MTLRenderPipelineDescriptor* pd = [MTLRenderPipelineDescriptor new];
        pd.vertexFunction = [library newFunctionWithName:@"vs"];
        pd.fragmentFunction = [library newFunctionWithName:@"fsBlend"];
        pd.colorAttachments[0].pixelFormat = MTLPixelFormatB5G6R5Unorm;
        pd.colorAttachments[0].blendingEnabled = YES;
        pd.colorAttachments[0].rgbBlendOperation = MTLBlendOperationAdd;
        pd.colorAttachments[0].alphaBlendOperation = MTLBlendOperationAdd;
        pd.colorAttachments[0].sourceRGBBlendFactor = MTLBlendFactorSourceAlpha;
        pd.colorAttachments[0].sourceAlphaBlendFactor = MTLBlendFactorSourceAlpha;
        pd.colorAttachments[0].destinationRGBBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
        pd.colorAttachments[0].destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
        NSError* nsError = nil;
        id<MTLRenderPipelineState> blendPso = [device newRenderPipelineStateWithDescriptor:pd error:&nsError];
        if (!blendPso) {
            if (error) *error = std::string("565 blend pipeline: ") + [[nsError localizedDescription] UTF8String];
            return false;
        }
        MTLRenderPipelineDescriptor* sd = [MTLRenderPipelineDescriptor new];
        sd.vertexFunction = pd.vertexFunction;
        sd.fragmentFunction = [library newFunctionWithName:@"fsSample"];
        sd.colorAttachments[0].pixelFormat = MTLPixelFormatRGBA32Float;
        id<MTLRenderPipelineState> samplePso = [device newRenderPipelineStateWithDescriptor:sd error:&nsError];
        if (!samplePso) {
            if (error) *error = std::string("565 sample pipeline: ") + [[nsError localizedDescription] UTF8String];
            return false;
        }
        MTLTextureDescriptor* od = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA32Float
                                                                                      width:1
                                                                                     height:1
                                                                                  mipmapped:NO];
        od.usage = MTLTextureUsageRenderTarget;
        od.storageMode = MTLStorageModeShared;
        id<MTLTexture> out = [device newTextureWithDescriptor:od];

        id<MTLCommandQueue> queue = [device newCommandQueue];
        id<MTLCommandBuffer> cb = [queue commandBuffer];
        MTLRenderPassDescriptor* rp = [MTLRenderPassDescriptor renderPassDescriptor];
        rp.colorAttachments[0].texture = target;
        rp.colorAttachments[0].loadAction = MTLLoadActionClear;
        rp.colorAttachments[0].storeAction = MTLStoreActionStore;
        rp.colorAttachments[0].clearColor = MTLClearColorMake(1, 0, 0, 1);
        id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:rp];
        [enc setRenderPipelineState:blendPso];
        [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
        [enc endEncoding];
        rp = [MTLRenderPassDescriptor renderPassDescriptor];
        rp.colorAttachments[0].texture = out;
        rp.colorAttachments[0].loadAction = MTLLoadActionClear;
        rp.colorAttachments[0].storeAction = MTLStoreActionStore;
        rp.colorAttachments[0].clearColor = MTLClearColorMake(-7, -7, -7, -7);
        enc = [cb renderCommandEncoderWithDescriptor:rp];
        [enc setRenderPipelineState:samplePso];
        [enc setFragmentTexture:target atIndex:0];
        [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
        [enc endEncoding];
        [cb commit];
        [cb waitUntilCompleted];
        if (cb.status != MTLCommandBufferStatusCompleted) {
            if (error) *error = "command buffer failed";
            return false;
        }
        uint16_t texel = 0;
        [target getBytes:&texel bytesPerRow:8 fromRegion:MTLRegionMake2D(1, 1, 1, 1) mipmapLevel:0];
        int r5 = (texel >> 11) & 31, g6 = (texel >> 5) & 63, b5 = texel & 31;
        float sampled[4] = {};
        [out getBytes:sampled bytesPerRow:16 fromRegion:MTLRegionMake2D(0, 0, 1, 1) mipmapLevel:0];
        char text[256];
        snprintf(text, sizeof(text),
                 "565 texel %04x (r5 %d g6 %d b5 %d) after clear red + blend (0,0,1,.5); sampled (%.4f %.4f %.4f %.4f); "
                 "Apple GPU family: %s",
                 texel, r5, g6, b5, sampled[0], sampled[1], sampled[2], sampled[3],
                 [device supportsFamily:MTLGPUFamilyApple1] ? "yes" : "no");
        if (report) *report = text;
        // Red 1 blended with blue at alpha 0.5: (0.5, 0, 0.5); 5-bit quantisation puts 15.5 on 15 or 16.
        bool stored = (r5 == 15 || r5 == 16) && g6 <= 1 && (b5 == 15 || b5 == 16);
        bool read = std::fabs(sampled[0] - r5 / 31.0f) < 1e-4f && std::fabs(sampled[1] - g6 / 63.0f) < 1e-4f &&
                    std::fabs(sampled[2] - b5 / 31.0f) < 1e-4f && sampled[3] == 1.0f;
        if (!stored) {
            if (error) *error = "blended 565 value is not (0.5, 0, 0.5)";
            return false;
        }
        if (!read) {
            if (error) *error = "sampled 565 value does not match what was stored";
            return false;
        }
        return true;
    }
}
