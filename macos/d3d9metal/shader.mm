// Game shaders: vs_1_x / ps_1_x byte code to MSL (sm1_translate.cpp), compiled with newLibraryWithSource, and the
// runtime cache of the generated source. The cache lives in ~/Library/Caches/pirates64/d3d9metal/ (never in the
// repository); an entry is the MSL plus what the translator reported about it, keyed by a hash of the byte code, the
// translator and layout versions and the options, so a changed translator misses instead of serving stale source. An
// entry that does not parse or fails its checksum is ignored (and replaced); writes are atomic (temporary file and
// rename). The byte code itself is never stored. Metal's own shader cache covers the compile of the same source.
#import "mtl_internal.h"

#include "pso_cache.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <unistd.h>

namespace d3d9metal::mtl {

namespace {

constexpr uint32_t kCacheFormat = 1;

std::atomic<uint64_t> g_nextId{1};

double Now() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

const std::string& CacheDirectory() {
    static const std::string dir = [] {
        const char* off = getenv("PIRATES_D3D9METAL_CACHE");
        if (off != nullptr && strcmp(off, "0") == 0) {
            return std::string();
        }
        NSArray<NSString*>* paths = NSSearchPathForDirectoriesInDomains(NSCachesDirectory, NSUserDomainMask, YES);
        if (paths.count == 0) {
            return std::string();
        }
        NSString* path = [paths[0] stringByAppendingPathComponent:@"pirates64/d3d9metal"];
        if (![[NSFileManager defaultManager] createDirectoryAtPath:path withIntermediateDirectories:YES attributes:nil
                                                             error:nil]) {
            return std::string();
        }
        return std::string(path.UTF8String);
    }();
    return dir;
}

uint64_t CacheKey(const uint32_t* tokens, size_t count, const Sm1Options& options) {
    uint64_t hash = HashBytes(tokens, count * sizeof(uint32_t));
    uint32_t extra[16] = {kCacheFormat, kSm1TranslatorVersion, kSm1LayoutVersion, options.clampPsConstants ? 1u : 0u};
    extra[12] = options.ssaa ? 1u : 0u;
    for (unsigned i = 0; i < kSm1MaxStages; i++) {
        extra[4 + i] = (uint32_t)options.samplerType[i];
    }
    hash ^= HashBytes(extra, sizeof(extra)) + 0x9e3779b97f4a7c15ull + (hash << 6) + (hash >> 2);
    if (options.entryName != nullptr) {
        hash ^= HashBytes(options.entryName, strlen(options.entryName));
    }
    return hash;
}

std::string CachePath(uint64_t key) {
    char name[40];
    snprintf(name, sizeof(name), "/%016llx.msl", (unsigned long long)key);
    return CacheDirectory() + name;
}

union FloatBits {
    float f;
    uint32_t u;
};

std::string Serialize(const Sm1Result& r) {
    std::ostringstream o;
    uint32_t flags = (r.usesTexkill ? 1u : 0u) | (r.writesFog ? 2u : 0u) | (r.writesPts ? 4u : 0u) |
                     (r.writesD0 ? 8u : 0u) | (r.writesD1 ? 16u : 0u) | (r.relativeConstants ? 32u : 0u);
    o << std::hex << (int)r.stage << ' ' << (int)r.major << ' ' << (int)r.minor << ' ' << r.entry << ' '
      << r.texcoordOutMask << ' ' << r.samplerMask << ' ' << r.coordMask << ' ' << r.bumpMask << ' ' << r.lumMask << ' '
      << flags << ' ' << r.inputs.size();
    for (const Sm1Input& i : r.inputs) {
        o << ' ' << (int)i.reg << ' ' << (int)i.usage << ' ' << (int)i.usageIndex;
    }
    o << ' ' << r.defs.size();
    for (const Sm1Def& d : r.defs) {
        o << ' ' << d.reg;
        for (float v : d.value) {
            FloatBits b;
            b.f = v;
            o << ' ' << b.u;
        }
    }
    o << ' ' << r.constRanges.size();
    for (const Sm1ConstRange& c : r.constRanges) {
        o << ' ' << c.first << ' ' << c.count;
    }
    return o.str();
}

bool Deserialize(const std::string& text, Sm1Result* r) {
    std::istringstream in(text);
    in >> std::hex;
    int stage, major, minor;
    uint32_t flags;
    size_t inputs, defs, ranges;
    in >> stage >> major >> minor >> r->entry >> r->texcoordOutMask >> r->samplerMask >> r->coordMask >> r->bumpMask >>
        r->lumMask >> flags >> inputs;
    if (!in || inputs > 64 || (stage != 0 && stage != 1)) {
        return false;
    }
    r->stage = stage == 0 ? Sm1Stage::Vertex : Sm1Stage::Pixel;
    r->major = (uint8_t)major;
    r->minor = (uint8_t)minor;
    r->usesTexkill = flags & 1;
    r->writesFog = flags & 2;
    r->writesPts = flags & 4;
    r->writesD0 = flags & 8;
    r->writesD1 = flags & 16;
    r->relativeConstants = flags & 32;
    for (size_t i = 0; i < inputs; i++) {
        int reg, usage, index;
        in >> reg >> usage >> index;
        r->inputs.push_back({(uint8_t)reg, (uint8_t)usage, (uint8_t)index});
    }
    in >> defs;
    if (!in || defs > 512) {
        return false;
    }
    for (size_t i = 0; i < defs; i++) {
        Sm1Def d;
        unsigned reg;
        in >> reg;
        d.reg = (uint16_t)reg;
        for (float& v : d.value) {
            FloatBits b;
            in >> b.u;
            v = b.f;
        }
        r->defs.push_back(d);
    }
    in >> ranges;
    if (!in || ranges > 512) {
        return false;
    }
    for (size_t i = 0; i < ranges; i++) {
        unsigned first, count;
        in >> first >> count;
        r->constRanges.push_back({(uint16_t)first, (uint16_t)count});
    }
    return (bool)in;
}

// "d3d9metal-cache <format>\n<meta>\n<checksum of the source>\n<source>"
bool ReadCache(uint64_t key, Sm1Result* r) {
    std::ifstream file(CachePath(key), std::ios::binary);
    if (!file) {
        return false;
    }
    std::string magic, meta, sum;
    std::getline(file, magic);
    std::getline(file, meta);
    std::getline(file, sum);
    char expected[40];
    snprintf(expected, sizeof(expected), "d3d9metal-cache %u", kCacheFormat);
    if (magic != expected) {
        return false;
    }
    std::string source((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    char actual[24];
    snprintf(actual, sizeof(actual), "%016llx", (unsigned long long)HashBytes(source.data(), source.size()));
    if (sum != actual || source.empty()) {
        return false;
    }
    Sm1Result parsed;
    if (!Deserialize(meta, &parsed)) {
        return false;
    }
    parsed.msl = std::move(source);
    *r = std::move(parsed);
    return true;
}

bool WriteCache(uint64_t key, const Sm1Result& r) {
    std::string path = CachePath(key);
    char suffix[40];
    snprintf(suffix, sizeof(suffix), ".%d.tmp", (int)getpid());
    std::string temporary = path + suffix;
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        if (!file) {
            return false;
        }
        char sum[24];
        snprintf(sum, sizeof(sum), "%016llx", (unsigned long long)HashBytes(r.msl.data(), r.msl.size()));
        file << "d3d9metal-cache " << kCacheFormat << '\n' << Serialize(r) << '\n' << sum << '\n' << r.msl;
        if (!file.good()) {
            file.close();
            unlink(temporary.c_str());
            return false;
        }
    }
    if (rename(temporary.c_str(), path.c_str()) != 0) {
        unlink(temporary.c_str());
        return false;
    }
    return true;
}

}  // namespace

bool ShaderCreate(Device* d, const uint32_t* tokens, size_t count, Sm1Result* result, Shader** shader,
                  std::string* error) {
    Sm1Options options;   // every sampler 2D: the game binds 2D textures only so far (cube and volume are not implemented; the game does not use them)
    options.ssaa = SsaaEnvEnabled();   // PIRATES_D3D9METAL_SSAA: pixel shaders also get the per-sample variant (entry_ss)
    double begin = Now();
    uint64_t key = CacheKey(tokens, count, options);
    bool cached = !CacheDirectory().empty() && ReadCache(key, result);
    if (cached) {
        d->stats.shaderCacheHits++;
    } else {
        *result = Sm1Result();
        if (!Sm1Translate(tokens, count, options, result, error)) {
            return false;
        }
        if (!CacheDirectory().empty() && WriteCache(key, *result)) {
            d->stats.shaderCacheWrites++;
        }
    }
    double translated = Now();
    d->stats.shaderTranslateSeconds += translated - begin;

    @autoreleasepool {
        MTLCompileOptions* compile = [MTLCompileOptions new];
        compile.languageVersion = MTLLanguageVersion2_4;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        compile.fastMathEnabled = NO;   // the arithmetic is part of matching Direct3D
#pragma clang diagnostic pop
        if (result->stage == Sm1Stage::Pixel) {
            compile.preprocessorMacros = options.ssaa ? @{@"SM1_SPECIALISED" : @1, @"SM1_SSAA" : @1} : @{@"SM1_SPECIALISED" : @1};
        }
        std::unique_ptr<Shader> made(new Shader());
        made->entry = result->entry;
        made->coordMask = result->coordMask;
        // The compile (Apple's compiler, 8-13 ms each) runs in the background; the first draw that needs the shader
        // waits for it (Finish). The handler touches only this shader and the log.
        Shader* raw = made.get();
        made->compiled = dispatch_group_create();
        dispatch_group_enter(made->compiled);
        dispatch_group_t group = made->compiled;
        [d->device newLibraryWithSource:[NSString stringWithUTF8String:result->msl.c_str()]
                                options:compile
                      completionHandler:^(id<MTLLibrary> library, NSError* nsError) {
                          if (library == nil) {
                              Log("MSL compile: %s", nsError.localizedDescription.UTF8String);
                          }
                          raw->library = library;
                          dispatch_group_leave(group);
                      }];
        made->id = g_nextId++;
        *shader = made.release();
    }
    d->stats.shadersCreated++;
    return true;
}

// Waits for the shader's library (once); false when it did not build.
static bool Finish(Device* d, Shader* shader) {
    if (shader->compiled != nil) {
        double begin = Now();
        dispatch_group_wait(shader->compiled, DISPATCH_TIME_FOREVER);
        shader->compiled = nil;
        if (d != nullptr) {
            d->stats.shaderCompileSeconds += Now() - begin;
        }
        if (shader->library != nil && ![shader->library.functionNames containsObject:[NSString stringWithUTF8String:shader->entry.c_str()]]) {
            Log("MSL entry point %s missing", shader->entry.c_str());
            shader->library = nil;
        }
    }
    return shader->library != nil;
}

id<MTLFunction> VertexFunction(Device* d, Shader* shader) {
    if (shader->function == nil && Finish(d, shader)) {
        shader->function = [shader->library newFunctionWithName:[NSString stringWithUTF8String:shader->entry.c_str()]];
    }
    return shader->function;
}

id<MTLFunction> PixelFunction(Device* d, Shader* shader, uint32_t spec) {
    if (!Finish(d, shader)) {
        return nil;
    }
    auto found = shader->specialised.find(spec);
    if (found != shader->specialised.end()) {
        return found->second;
    }
    // Bit 17: the per-sample (supersampling) variant, a second entry point of the same library.
    std::string entry = shader->entry;
    if ((spec >> kSpecSsaaShift) & 1u) {
        entry += "_ss";
    }
    MTLFunctionConstantValues* values = [MTLFunctionConstantValues new];
    [values setConstantValue:&spec type:MTLDataTypeUInt atIndex:0];
    NSError* error = nil;
    id<MTLFunction> function = [shader->library newFunctionWithName:[NSString stringWithUTF8String:entry.c_str()]
                                                     constantValues:values
                                                              error:&error];
    if (function == nil) {
        Log("pixel shader (spec %04x): %s", spec, error.localizedDescription.UTF8String);
    }
    shader->specialised[spec] = function;
    d->stats.pixelVariants++;
    return function;
}

void ShaderDestroy(Device*, Shader* shader) {
    if (shader != nullptr) {
        Finish(nullptr, shader);   // the handler holds a pointer to it
    }
    delete shader;
}

uint32_t ShaderCoordMask(const Shader* shader) {
    return shader != nullptr ? shader->coordMask : 0;
}

uint64_t ShaderId(const Shader* shader) {
    return shader != nullptr ? shader->id : 0;
}

}  // namespace d3d9metal::mtl
