#include "vertex_layout.h"

namespace d3d9metal {

namespace {

using mtl::VtxFmt;

void Add(mtl::VertexLayout* layout, mtl::Attr attr, unsigned stream, unsigned offset, VtxFmt format) {
    if (layout->count >= mtl::AttrCount || stream >= mtl::kMaxStreams) {
        return;
    }
    // One element per slot: a later one for the same slot replaces it.
    for (unsigned i = 0; i < layout->count; i++) {
        if (layout->elements[i].attr == attr) {
            layout->elements[i] = {(uint8_t)attr, (uint8_t)stream, (uint16_t)offset, format};
            return;
        }
    }
    layout->elements[layout->count++] = {(uint8_t)attr, (uint8_t)stream, (uint16_t)offset, format};
}

bool ConvertType(BYTE type, VtxFmt* format, unsigned* components) {
    switch (type) {
        case D3DDECLTYPE_FLOAT1: *format = VtxFmt::Float1; *components = 1; return true;
        case D3DDECLTYPE_FLOAT2: *format = VtxFmt::Float2; *components = 2; return true;
        case D3DDECLTYPE_FLOAT3: *format = VtxFmt::Float3; *components = 3; return true;
        case D3DDECLTYPE_FLOAT4: *format = VtxFmt::Float4; *components = 4; return true;
        case D3DDECLTYPE_D3DCOLOR: *format = VtxFmt::Color; *components = 4; return true;
        case D3DDECLTYPE_UBYTE4: *format = VtxFmt::UByte4; *components = 4; return true;
        case D3DDECLTYPE_SHORT2: *format = VtxFmt::Short2; *components = 2; return true;
        case D3DDECLTYPE_SHORT4: *format = VtxFmt::Short4; *components = 4; return true;
        case D3DDECLTYPE_UBYTE4N: *format = VtxFmt::UByte4N; *components = 4; return true;
        case D3DDECLTYPE_SHORT2N: *format = VtxFmt::Short2N; *components = 2; return true;
        case D3DDECLTYPE_SHORT4N: *format = VtxFmt::Short4N; *components = 4; return true;
        case D3DDECLTYPE_USHORT2N: *format = VtxFmt::UShort2N; *components = 2; return true;
        case D3DDECLTYPE_USHORT4N: *format = VtxFmt::UShort4N; *components = 4; return true;
        case D3DDECLTYPE_FLOAT16_2: *format = VtxFmt::Half2; *components = 2; return true;
        case D3DDECLTYPE_FLOAT16_4: *format = VtxFmt::Half4; *components = 4; return true;
        default: return false;  // UDEC3, DEC3N
    }
}

}  // namespace

UINT FVFStride(DWORD fvf) {
    UINT size = 0;
    switch (fvf & D3DFVF_POSITION_MASK) {
        case D3DFVF_XYZ: size += 12; break;
        case D3DFVF_XYZRHW: size += 16; break;
        case D3DFVF_XYZB1: size += 16; break;
        case D3DFVF_XYZB2: size += 20; break;
        case D3DFVF_XYZB3: size += 24; break;
        case D3DFVF_XYZB4: size += 28; break;
        case D3DFVF_XYZB5: size += 32; break;
        case D3DFVF_XYZW: size += 16; break;
    }
    if (fvf & D3DFVF_NORMAL) size += 12;
    if (fvf & D3DFVF_PSIZE) size += 4;
    if (fvf & D3DFVF_DIFFUSE) size += 4;
    if (fvf & D3DFVF_SPECULAR) size += 4;
    unsigned count = (fvf & D3DFVF_TEXCOUNT_MASK) >> D3DFVF_TEXCOUNT_SHIFT;
    for (unsigned i = 0; i < count; i++) {
        static const UINT sizes[4] = {8, 12, 16, 4};
        size += sizes[(fvf >> (16 + 2 * i)) & 3];
    }
    return size;
}

bool LayoutFromFVF(DWORD fvf, mtl::VertexLayout* layout, VertexFlags* flags) {
    memset(layout, 0, sizeof(*layout));
    *flags = VertexFlags();
    unsigned offset = 0;
    DWORD position = fvf & D3DFVF_POSITION_MASK;
    switch (position) {
        case D3DFVF_XYZ: Add(layout, mtl::AttrPosition, 0, 0, VtxFmt::Float3); offset = 12; break;
        case D3DFVF_XYZW: Add(layout, mtl::AttrPosition, 0, 0, VtxFmt::Float4); offset = 16; break;
        case D3DFVF_XYZRHW:
            Add(layout, mtl::AttrPosition, 0, 0, VtxFmt::Float4);
            flags->positionT = true;
            offset = 16;
            break;
        case D3DFVF_XYZB1:
        case D3DFVF_XYZB2:
        case D3DFVF_XYZB3:
        case D3DFVF_XYZB4:
        case D3DFVF_XYZB5: {
            Add(layout, mtl::AttrPosition, 0, 0, VtxFmt::Float3);
            unsigned weights = (position - D3DFVF_XYZB1) / 2 + 1;
            bool indices = (fvf & (D3DFVF_LASTBETA_UBYTE4 | D3DFVF_LASTBETA_D3DCOLOR)) != 0;
            unsigned floats = indices ? weights - 1 : weights;
            if (floats > 0) {
                Add(layout, mtl::AttrBlendWeight, 0, 12, floats == 1 ? VtxFmt::Float1 : floats == 2 ? VtxFmt::Float2
                                                                 : floats == 3 ? VtxFmt::Float3 : VtxFmt::Float4);
                flags->hasBlendWeight = true;
            }
            if (indices) {
                Add(layout, mtl::AttrBlendIndices, 0, 12 + floats * 4,
                    (fvf & D3DFVF_LASTBETA_D3DCOLOR) ? VtxFmt::Color : VtxFmt::UByte4);
                flags->hasBlendIndices = true;
            }
            offset = 12 + weights * 4;
            break;
        }
        default: return false;
    }
    if (fvf & D3DFVF_NORMAL) {
        Add(layout, mtl::AttrNormal, 0, offset, VtxFmt::Float3);
        flags->hasNormal = true;
        offset += 12;
    }
    if (fvf & D3DFVF_PSIZE) {
        Add(layout, mtl::AttrPointSize, 0, offset, VtxFmt::Float1);
        flags->hasPointSize = true;
        offset += 4;
    }
    if (fvf & D3DFVF_DIFFUSE) {
        Add(layout, mtl::AttrColor0, 0, offset, VtxFmt::Color);
        flags->hasColor0 = true;
        offset += 4;
    }
    if (fvf & D3DFVF_SPECULAR) {
        Add(layout, mtl::AttrColor1, 0, offset, VtxFmt::Color);
        flags->hasColor1 = true;
        offset += 4;
    }
    unsigned count = (fvf & D3DFVF_TEXCOUNT_MASK) >> D3DFVF_TEXCOUNT_SHIFT;
    for (unsigned i = 0; i < count && i < 8; i++) {
        unsigned code = (fvf >> (16 + 2 * i)) & 3;
        static const VtxFmt formats[4] = {VtxFmt::Float2, VtxFmt::Float3, VtxFmt::Float4, VtxFmt::Float1};
        static const unsigned components[4] = {2, 3, 4, 1};
        Add(layout, (mtl::Attr)(mtl::AttrTexcoord0 + i), 0, offset, formats[code]);
        flags->texcoordDeclMask |= components[code] << (3 * i);
        offset += components[code] * 4;
    }
    return true;
}

void LayoutFromDeclaration(const D3DVERTEXELEMENT9* elements, mtl::VertexLayout* layout, VertexFlags* flags,
                           unsigned* ignored) {
    memset(layout, 0, sizeof(*layout));
    *flags = VertexFlags();
    if (ignored != nullptr) {
        *ignored = 0;
    }
    for (unsigned i = 0; i < 128 && elements[i].Stream != 0xff; i++) {
        const D3DVERTEXELEMENT9& e = elements[i];
        VtxFmt format;
        unsigned components;
        int attr = -1;
        if (ConvertType(e.Type, &format, &components)) {
            switch (e.Usage) {
                case D3DDECLUSAGE_POSITION: attr = e.UsageIndex == 0 ? mtl::AttrPosition : -1; break;
                case D3DDECLUSAGE_POSITIONT:
                    attr = e.UsageIndex == 0 ? mtl::AttrPosition : -1;
                    flags->positionT = attr >= 0;
                    break;
                case D3DDECLUSAGE_NORMAL:
                    attr = e.UsageIndex == 0 ? mtl::AttrNormal : -1;
                    flags->hasNormal = flags->hasNormal || attr >= 0;
                    break;
                case D3DDECLUSAGE_TEXCOORD:
                    if (e.UsageIndex < 8) {
                        attr = mtl::AttrTexcoord0 + e.UsageIndex;
                        flags->texcoordDeclMask |= components << (3 * e.UsageIndex);
                    }
                    break;
                case D3DDECLUSAGE_COLOR:
                    if (e.UsageIndex == 0) {
                        attr = mtl::AttrColor0;
                        flags->hasColor0 = true;
                    } else if (e.UsageIndex == 1) {
                        attr = mtl::AttrColor1;
                        flags->hasColor1 = true;
                    }
                    break;
                case D3DDECLUSAGE_FOG:
                    attr = e.UsageIndex == 0 ? mtl::AttrFog : -1;
                    flags->hasFog = flags->hasFog || attr >= 0;
                    break;
                case D3DDECLUSAGE_PSIZE:
                    attr = e.UsageIndex == 0 ? mtl::AttrPointSize : -1;
                    flags->hasPointSize = flags->hasPointSize || attr >= 0;
                    break;
                case D3DDECLUSAGE_BLENDWEIGHT:
                    attr = e.UsageIndex == 0 ? mtl::AttrBlendWeight : -1;
                    flags->hasBlendWeight = flags->hasBlendWeight || attr >= 0;
                    break;
                case D3DDECLUSAGE_BLENDINDICES:
                    attr = e.UsageIndex == 0 ? mtl::AttrBlendIndices : -1;
                    flags->hasBlendIndices = flags->hasBlendIndices || attr >= 0;
                    break;
            }
        }
        if (attr >= 0) {
            Add(layout, (mtl::Attr)attr, e.Stream, e.Offset, format);
        } else if (ignored != nullptr) {
            (*ignored)++;
        }
    }
}

namespace {

struct UsageElement {
    uint8_t usage, usageIndex, stream;
    uint16_t offset;
    VtxFmt format;
};

// The usage (D3DDECLUSAGE) and index of a fixed-function slot, for vertices described by an FVF.
bool UsageOfAttr(unsigned attr, uint8_t* usage, uint8_t* index) {
    *index = 0;
    if (attr == mtl::AttrPosition) *usage = D3DDECLUSAGE_POSITION;
    else if (attr == mtl::AttrNormal) *usage = D3DDECLUSAGE_NORMAL;
    else if (attr >= mtl::AttrTexcoord0 && attr < mtl::AttrTexcoord0 + 8) {
        *usage = D3DDECLUSAGE_TEXCOORD;
        *index = (uint8_t)(attr - mtl::AttrTexcoord0);
    } else if (attr == mtl::AttrColor0) *usage = D3DDECLUSAGE_COLOR;
    else if (attr == mtl::AttrColor1) { *usage = D3DDECLUSAGE_COLOR; *index = 1; }
    else if (attr == mtl::AttrFog) *usage = D3DDECLUSAGE_FOG;
    else if (attr == mtl::AttrPointSize) *usage = D3DDECLUSAGE_PSIZE;
    else if (attr == mtl::AttrBlendWeight) *usage = D3DDECLUSAGE_BLENDWEIGHT;
    else if (attr == mtl::AttrBlendIndices) *usage = D3DDECLUSAGE_BLENDINDICES;
    else return false;
    return true;
}

}  // namespace

unsigned LayoutForShader(const D3DVERTEXELEMENT9* elements, const mtl::VertexLayout& fixedLayout,
                         const std::vector<Sm1Input>& inputs, mtl::VertexLayout* out) {
    UsageElement have[128];  // (no allocation: this runs for every draw with a translated vertex shader)
    unsigned haveCount = 0;
    if (elements != nullptr) {
        for (unsigned i = 0; i < 128 && elements[i].Stream != 0xff; i++) {
            VtxFmt format;
            unsigned components;
            if (ConvertType(elements[i].Type, &format, &components)) {
                have[haveCount++] = {elements[i].Usage, elements[i].UsageIndex, (uint8_t)elements[i].Stream,
                                     (uint16_t)elements[i].Offset, format};
            }
        }
    } else {
        for (unsigned i = 0; i < fixedLayout.count && haveCount < 128; i++) {
            const mtl::VertexElement& e = fixedLayout.elements[i];
            uint8_t usage, index;
            if (UsageOfAttr(e.attr, &usage, &index)) {
                have[haveCount++] = {usage, index, e.stream, e.offset, e.format};
            }
        }
    }
    memset(out, 0, sizeof(*out));
    unsigned missing = 0;
    for (const Sm1Input& input : inputs) {
        const UsageElement* found = nullptr;
        for (unsigned h = 0; h < haveCount; h++) {
            const UsageElement& e = have[h];
            if (e.usage == input.usage && e.usageIndex == input.usageIndex) {
                found = &e;
            }
        }
        if (found != nullptr) {
            Add(out, (mtl::Attr)input.reg, found->stream, found->offset, found->format);
        } else {
            missing++;   // reads the zero buffer
        }
    }
    return missing;
}

void FinishLayout(mtl::VertexLayout* layout, const UINT strides[mtl::kMaxStreams]) {
    uint64_t hash = 1469598103934665603ull;
    auto mix = [&](uint64_t value) {
        hash ^= value;
        hash *= 1099511628211ull;
    };
    unsigned used = 0;
    for (unsigned i = 0; i < layout->count; i++) {
        used |= 1u << layout->elements[i].stream;
    }
    for (unsigned s = 0; s < mtl::kMaxStreams; s++) {
        layout->strides[s] = strides[s];
        if (used & (1u << s)) {
            mix(strides[s]);
        }
    }
    for (unsigned i = 0; i < layout->count; i++) {
        const mtl::VertexElement& e = layout->elements[i];
        mix(e.attr | (e.stream << 8) | ((uint64_t)e.offset << 16) | ((uint64_t)e.format << 32));
    }
    layout->hash = hash;
}

}  // namespace d3d9metal
