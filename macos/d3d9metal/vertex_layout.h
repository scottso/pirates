// Direct3D vertex formats (FVF codes and declarations) as the one element list the Metal side builds its vertex
// descriptor from, plus the facts about the vertex the fixed-function key needs.
#pragma once

#include <vector>

#include "common.h"
#include "metal_backend.h"

namespace d3d9metal {

struct VertexFlags {
    bool positionT = false;
    bool hasNormal = false;
    bool hasColor0 = false;
    bool hasColor1 = false;
    bool hasFog = false;
    bool hasPointSize = false;
    bool hasBlendWeight = false;
    bool hasBlendIndices = false;
    uint32_t texcoordDeclMask = 0;  // three bits per texcoord index: its component count
};

// The elements of an FVF (stream 0). False for a code with no position.
bool LayoutFromFVF(DWORD fvf, mtl::VertexLayout* layout, VertexFlags* flags);
// The elements of a declaration; those with no slot in the fixed-function inputs are dropped (and counted in
// *ignored).
void LayoutFromDeclaration(const D3DVERTEXELEMENT9* elements, mtl::VertexLayout* layout, VertexFlags* flags,
                           unsigned* ignored);
// The vertex size an FVF describes, for the stride of DrawPrimitiveUP-style callers.
UINT FVFStride(DWORD fvf);
// Strides of the streams (from SetStreamSource) and the layout hash.
void FinishLayout(mtl::VertexLayout* layout, const UINT strides[mtl::kMaxStreams]);

}  // namespace d3d9metal
