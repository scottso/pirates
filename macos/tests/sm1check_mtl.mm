// Metal half of sm1check: compile generated MSL and run it on the GPU for the numeric checks.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>

#include "sm1check_mtl.h"

static id<MTLDevice> Device() {
    static id<MTLDevice> device = MTLCreateSystemDefaultDevice();
    return device;
}

static id<MTLLibrary> MakeLibrary(const std::string& source, std::string* error) {
    id<MTLDevice> device = Device();
    if (!device) {
        if (error) *error = "no Metal device";
        return nil;
    }
    MTLCompileOptions* options = [MTLCompileOptions new];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    options.fastMathEnabled = NO;
#pragma clang diagnostic pop
    options.languageVersion = MTLLanguageVersion2_4;
    NSError* nsError = nil;
    id<MTLLibrary> library = [device newLibraryWithSource:[NSString stringWithUTF8String:source.c_str()]
                                                  options:options
                                                    error:&nsError];
    if (!library && error) *error = nsError ? [[nsError localizedDescription] UTF8String] : "unknown error";
    return library;
}

bool MtlCompile(const std::string& source, std::string* error) {
    @autoreleasepool {
        return MakeLibrary(source, error) != nil;
    }
}

bool MtlDrawPixel(const MtlDraw& draw, float out[4], bool* discarded, std::string* error) {
    @autoreleasepool {
        id<MTLDevice> device = Device();
        id<MTLLibrary> vsLib = MakeLibrary(draw.vsSource, error);
        if (!vsLib) return false;
        id<MTLLibrary> psLib = MakeLibrary(draw.psSource, error);
        if (!psLib) return false;
        id<MTLFunction> vsFn = [vsLib newFunctionWithName:[NSString stringWithUTF8String:draw.vsEntry.c_str()]];
        id<MTLFunction> psFn = [psLib newFunctionWithName:[NSString stringWithUTF8String:draw.psEntry.c_str()]];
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
