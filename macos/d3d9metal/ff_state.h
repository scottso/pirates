// The fixed-function pipeline's key and constants, from the device state (ported from DXVK's UpdateFixedFunctionPS
// and UpdateFixedFunctionVS; zlib licence; Copyright (c) 2017 Philip Rebohle and the DXVK contributors).
#pragma once

#include "common.h"
#include "metal_backend.h"
#include "state.h"
#include "vertex_layout.h"

namespace d3d9metal {

D3DMATRIX MultiplyMatrices(const D3DMATRIX& a, const D3DMATRIX& b);

struct FFBuild {
    unsigned activeStages;       // stages that run (the chain ends at the first disabled one)
    unsigned textureStageMask;   // stages whose texture the combiners may sample
    bool lightingUnimplemented;  // lights or texgen modes the pipeline does not do yet (M2)
};

// textureBound: which of the stages have a texture set. renderTargetAlpha: whether the colour target has alpha.
void BuildFFKey(const DeviceState& state, const VertexFlags& vertex, unsigned textureBound, FFKey* key, FFBuild* build);
void BuildFFConstants(const DeviceState& state, const VertexFlags& vertex, FFConstants* constants);

uint64_t HashKey(const FFKey& key, bool vertexSide);

}  // namespace d3d9metal
