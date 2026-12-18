# The engine in Pirates! (gog) against the stock Gamebryo 1.1.2 SDK

Target: the GOG exe, image base 0x400000; every address below is an RVA. "SDK" means the Gamebryo 1.1.2
evaluation SDK (headers and VC7.1 release libraries, `artifacts/extracted/gamebryo_1.1.2_eval/SDK/Win32`).
"1.2.2" means the Gamebryo 1.2.2 source (`artifacts/extracted/gamebryo_1.2_source`).

Labels: **established** = I read the instructions on both sides (image and SDK section, or image and our compile of
the SDK headers). **Inferred** = a conclusion drawn from established facts without reading every instance.

Scratch scripts and outputs: `build/tmp/engdiff/` (`vt.py` vtables, `residue2.py` re-pairing, `exactany.py`
identical-twin search, `secdiff.py` / `sbs.py` instruction diffs, `memref.py` / `vcalls.py` operand scans,
`lay/*.cpp` layout probes compiled with `tools/toolchain/vc71.py`, `mktable.py` the table at the end).

## Summary

| # | Change (as a source edit) | In 1.2.2? | Live in the game? (2026-11-13 verification) |
|---|---|---|---|
| 1 | `NiAVObject` gains a virtual after `UpdateDownwardPass`: an update pass that skips app-culled children | no | **LIVE**, ported (port.patch; NiNode and NiSwitchNode bodies re-read against 0x13AEF0 / 0x160DA0: same) |
| 2 | `NiAVObject::UpdateWorldData` is compiled in the game's LTCG band (0xDB0A0); same semantics | n/a | n/a |
| 3 | `NiD3DShader` gains a virtual before `ResetPasses` (empty; `NiD3DXEffectShader` calls `ID3DXEffect::CommitChanges`), called by `RenderPoints` before the draw | no | **DEAD**: its only call is on `m_spDefaultShader` (renderer +0x898, set only by ctor / InitToDefault / Create), whose body is the empty `ret` |
| 4 | Renderer and effect library compiled against DirectX 9.0c headers; effect passes ported to `BeginPass`/`EndPass` | yes, differently | equivalent: both set the effect's parameters before `BeginPass` (below) |
| 5 | `NiDX9Renderer`: new `NiTexturePtr` at 0x608 (1x1 white texture), new `D3DCAPS9` at 0x644 filled by `InitializeDeviceCaps` from the device; sizeof 0x760 -> 0x8A0 | caps: yes, elsewhere in the class; texture: no | texture **DEAD** (read only through change 6's flag); caps: 1.2.2's own |
| 6 | `NiDX9TextureManager`: new `bool` at 0x10; when set, every texture is replaced by the renderer's white texture | no | **DEAD**: its setter (vtable slot 5, 0x1D2400) is never called |
| 7 | `NiGeometryBufferData`: new dword at 0x30 (before `m_eType`), used as `StartIndex` of `DrawIndexedPrimitive` in `DrawPrimitive`; sizeof 0x44 -> 0x48 | no (1.2.2 adds other fields) | **DEAD** (always 0 at draw); the dropped per-array accumulation differs only for more than one strip array, which no drawn geometry has |
| 8 | `NiD3DShaderDeclaration::PackingParameters`: new first member (the entry's `ShaderParameter`), set by `PackEntry`; `RegisterPackingFunction` added; the game registers four packers, one reads the new member | Register...: yes; member: no | **LIVE**, ported (PackEntry sets it; 1.2.2 reaches the registered packers through the same table keys) |
| 10 | `NiD3DPass::SetupShaderPrograms` (0x1BED60) no longer resets `D3DTSS_TEXTURETRANSFORMFLAGS` to DISABLE per stage when a vertex shader is set (only `TEXCOORDINDEX = i`) | yes, differently (keeps PROJECTED, disables the rest) | live, equivalent for the pass's own stages (below) |
| 11 | `NiDX9SourceTextureData::Create` (0x1CEC10) takes the replacement-data format as `TEX_RGBA8888` (index 5) instead of the renderer's `m_eReplacementDataFormat` | no | equivalent on any device where RGBA8888 is the last RGB/RGBA render-target format (below) |

Everything else in the residue is SDK code that the classifier paired with the wrong section, compiler-generated
static initialisers/destructors, or not established (listed at the end).

---

## 1. The scene-object virtual (NiAVObject, vtable slot 19, +0x4C)

**(a) Edit.** In `NiAVObject`, a new virtual declared immediately after
`virtual void UpdateDownwardPass(float fTime, bool bUpdateControllers);` and before `UpdateSelectedDownwardPass`,
with the same signature. Proposed name and signature (the name is ours):

    virtual void UpdateDownwardPassVisible(float fTime, bool bUpdateControllers);

Semantics: as `UpdateDownwardPass`, but a node does not recurse into children whose `APP_CULLED_MASK` (flags bit 0,
`m_uFlags` at +0x20) is set, and it recurses through the new virtual.

**(b) Evidence (established).**
- The insertion point is slot 19, not slot 27 as NOTES said. NiNode's image vtable (0x2C0BD8) slot by slot against
  the SDK's (`vtside.py`): image 18 = `NiNode::UpdateDownwardPass` (0x13AE40), image 19 = 0x13AEF0 (new), image
  20..26 = the SDK's 19..25 (`UpdateSelectedDownwardPass` .. `UpdateWorldBound`), image 27 = 0xDB0A0 =
  SDK 26 `UpdateWorldData` (inherited from NiAVObject; see change 2), image 28.. = `AttachChild`.. . The
  "between UpdateWorldBound and AttachChild" reading came from 0xDB0A0 being unnamed; it is `UpdateWorldData`.
- Declared in NiAVObject: the NiAVObject vtable (0x2C0640) already has 28 slots (SDK 27), slots 18 and 19 both
  0x1340B0. NiObjectNET's does not grow. Every NiAVObject-derived vtable (nodes, geometry, lights, cameras,
  texture effect, particles) has exactly one more slot; for the derived classes the table that follows starts
  exactly one slot later (the address is a code-referenced vtable start, `vtcheck.py`).
- Base implementation: 0x1340B0 is `NiAVObject::UpdateDownwardPass` (`if (b) UpdateObjectControllers(t, true);
  UpdateWorldData(); UpdateWorldBound();`, vcalls +0x6C/+0x68). Slot 19 holds the same address: the new
  virtual's NiAVObject body is identical and was folded by /OPT:ICF.
- NiNode (0x13AEF0, read): same body as NiNode::UpdateDownwardPass (0x13AE40) plus
  `test byte ptr [child+0x20], 1; jnz skip` before the child call, and the child call goes through +0x4C instead
  of +0x48.
- NiSwitchNode (0x160DA0, read): copy of NiSwitchNode::UpdateDownwardPass (0x160CE0) with the same culled test on
  the active child and the call through +0x4C. NiLODNode uses both (its vtable 0x2C3760 holds 0x160CE0/0x160DA0).
- NiBillboardNode (0x1487D0, read): copy of 0x1487A0 that calls 0x13AEF0 instead of 0x13AE40.
- NiParticleSystem (both slots 0x1AEA60), NiMeshParticleSystem (both 0x1BB830), NiParticleMeshes (both 0x165630,
  vtable at 0x2C3700): an override with a body identical to the class's UpdateDownwardPass, folded.
- Game classes derived from NiNode (FxWidget, FxButton, ... vtables 0x310C40..0x312B20) override slot 18
  (0x107A10) and inherit NiNode's slot 19.
- Object sizes are unchanged (see question 7): only the vtable changed.

**Callers (established, `vcalls.py` + reading).** Engine: 0x13AF3D (NiNode recursion), 0x160E17 (NiSwitchNode
recursion), 0x1487EF (NiBillboardNode -> NiNode, direct call). Game: 0xBBFB6 in 0xBBF50 (chooses
`UpdateDownwardPass` (+0x48) when flag 0x8000 of its owner's +0x20 is set, else the new virtual, both with
`bUpdateControllers = true`), 0xAB518 in 0xAB440 (`(t * k, true)`), 0xE340E in 0xE3330 (`(0.0f, false)`). The
other `call [reg+0x4C]` sites in the image push an int first and are other classes (inferred from the arguments).

**(c) Affected engine functions.** The 41 functions marked A in the table (every virtual call on a scene object
at SDK slot >= 19 is 4 higher), plus the new bodies 0x13AEF0, 0x160DA0, 0x1487D0 (and the folded ones above).

**(d) To reproduce.** In `NiAVObject.h` declare the virtual after `UpdateDownwardPass`; define
`NiAVObject::UpdateDownwardPassVisible` with the body of `NiAVObject::UpdateDownwardPass`; in NiNode, NiSwitchNode
(covers NiLODNode), NiBillboardNode, NiParticleSystem, NiMeshParticleSystem and NiParticleMeshes add an override:
for NiNode and NiSwitchNode a copy of `UpdateDownwardPass` that skips `GetAppCulled()` children and recurses via
`UpdateDownwardPassVisible`; for NiBillboardNode a copy that calls `NiNode::UpdateDownwardPassVisible`; for the
three particle classes the same body as their `UpdateDownwardPass`. Rebuilding shifts every later slot, which is
all the A rows in the table.

## 2. NiAVObject::UpdateWorldData lives in the game band (0xDB0A0)

**(a)** No interface change. The function at 0xDB0A0 (176 bytes) is `NiAVObject::UpdateWorldData`.

**(b) Established.** It sits in slot 27 of NiAVObject and of every derived class that does not override it, and is
called directly by the overrides in NiCamera (0x137480), NiDirectionalLight, NiPointLight, NiLODNode,
NiParticleMeshes, NiParticleSystem, NiScreenSpaceCamera and two more. Body: if no parent, copy `m_kLocal` to
`m_kWorld` (13 dwords, 0x38 -> 0x6C); else world scale = local scale * parent world scale, world translate =
parent translate + parent scale * (parent rotate * local translate), world rotate via a call to 0xDAFC0 with a
register calling convention (LTCG); then `m_spCollisionObject->UpdateWorldData()` (+0x38) if set. The SDK's is in
`NiAVObject_Win32.obj` (71 bytes, `m_kWorld = parent->m_kWorld * m_kLocal` through `NiTransform::operator*`).
**Inferred:** the same computation, compiled with /GL inside the game's own code (either NiAVObject_Win32.cpp was
part of the game's LTCG set, or Firaxis replaced it with an equivalent). I did not read 0xDAFC0.

**(d)** Nothing to port for behaviour. For the matching build it means this one NiMain function comes from our side.

## 3. The shader virtual (NiD3DShader, vtable slot 22, +0x58)

**(a) Edit.** In `NiD3DShader`, a new `virtual void X();` declared before `virtual void ResetPasses();`.
NiD3DShader's body is empty; `NiD3DXEffectShader` overrides it to call `m_pkD3DXEffect->CommitChanges()`.
Proposed name: `CommitChanges()`.

**(b) Established.**
- NiD3DDefaultShader (0x2C86C0), NiBinaryShader (0x2CA170), NiD3DXEffectShader (0x2C9950): slot 22 is new,
  slot 23 is `NiD3DShader::ResetPasses` (0x1DA690, named). NiD3DShaderInterface's vtable (0x2C78D8) has the SDK's
  22 slots, so the virtual is declared in NiD3DShader, not in the interface. (vtcmp's "first differing slot 4" was
  the DX8/DX9 name of `Initialize`, not a change.)
- Slot 22 is 0x97420 (a bare `ret`, shared by every empty `void f()`) in NiD3DDefaultShader and NiBinaryShader, and
  0x1E7040 in NiD3DXEffectShader: `mov eax,[ecx+0x64]; push eax; call [eax->vtbl+0x10C]; ret` - the effect is
  `ID3DXEffect*` at +0x64 and +0x10C is `CommitChanges` in the DirectX 9.0c `ID3DXEffect` (offsets from our compile
  of `d3dx9effect.h`, `lay/fx.c`: Begin 0x104, BeginPass 0x108, CommitChanges 0x10C, EndPass 0x110, End 0x114).
- Only caller found: 0x1C3705 in `NiDX9Renderer::RenderPoints` (real start 0x1C2FA0; Ghidra splits it at
  0x1C34D0). In the pass loop: `SetupRenderingPass`, `SetupShaderPrograms`, the render state's
  `m_spShaderConstantManager->CommitChanges()`, then `m_spDefaultShader->X()`, then `DrawIndexedPrimitive`.
  `DrawPrimitive`, `DrawSkinnedPrimitive` and `RenderLines` do not call it (no `+0x58` call, direct or through a
  register, in the renderer band).
- `NiD3DDefaultShader::UpdatePipeline` (0x1D53A0) calls `ResetPasses` at +0x5C (SDK +0x58): the only B row.

**Live? DEAD (2026-11-13, exhaustive).** The call at 0x1C3705 loads `[renderer+0x898]`: `m_spDefaultShader`. A raw
scan of every 0x898 displacement in .text finds it written only by the ctor (0x1C5706), `InitToDefault` (0x1C061B)
and `Create` (0x1C62CB, the `NiD3DDefaultShader` made at init). Slot 22 of that class is the shared empty `ret`
(0x97420). The effect shader's override is unreachable. Nothing to port.

**Pass order (image vs 1.2.2), every draw path.** Image `DrawPrimitive` (0x1C4270): PreProcessPipeline (+0x14:
effect `SetTechnique`), UpdatePipeline (+0x18), FirstPass (+0x30: `Begin(&n, 3)`), then per pass:
SetupRenderingPass (+0x1C), SetupTransformations (+0x20: the model transform, then every effect parameter through
`NiD3DXEffectParameter::SetParameter` 0x1E33D0), PrepareGeometryForRendering (+0x28), SetupShaderPrograms (+0x24:
`BeginPass(i)`), the constant manager commit (`[renderState+0x227C]->+4`), the draw, NextPass (+0x34: `EndPass`,
`End` after the last); PostProcessPipeline (+0x2C). `DrawSkinnedPrimitive` (0x1C4450) is the same, per partition.
1.2.2 has the same order, sets the parameters in the same `SetupTransformations`, and adds `CommitChanges` right
after `BeginPass` and `EndPass` in `PostRender`. No path in either engine sets an effect parameter between
`BeginPass` and the draw, and no game code sets ID3DXEffect parameters (src/ has none; the game's shaders are NSB
programs, only three .fx files ship). 1.2.2's `Begin` flags add `D3DXFX_DONOTSAVESAMPLERSTATE`, a no-op next to
`DONOTSAVESTATE`. One difference: for a multi-partition skinned mesh on an effect shader, the image calls `BeginPass`
again per partition without `EndPass` (EndPass only in NextPass), 1.2.2 ends each. No game effect is skinned.

**(d) To reproduce.** Declare `virtual void CommitChanges() {}` in NiD3DShader before `ResetPasses`; override in
NiD3DXEffectShader as `m_pkD3DXEffect->CommitChanges();`; in `NiDX9Renderer::RenderPoints` call
`m_spDefaultShader->CommitChanges()` after the constant commit and before `DrawIndexedPrimitive`.
1.2.2 does this differently (BeginPass + CommitChanges inside `NiD3DXEffectShader::SetupShaderPrograms`, also a
`PostRender` virtual), so this is not a 1.2.2 backport.

## 4. DirectX 9.0c headers and the effect pass API

**(a)** NiDX9Renderer and NiD3DXEffectShaderLib were compiled against DirectX 9.0c headers (the eval libraries:
9.0b), and the effect shader was ported to the 9.0c pass API.

**(b) Established.**
- `NiDX9Renderer::CreateDirect3D9` (0x1C0650): `push 0x1f` -> `push 0x20`, `D3D_SDK_VERSION` 31 -> 32.
- `ID3DXEffect` vtable calls 4 or more higher everywhere in the effect library: SetTechnique 0xEC -> 0xF0
  (0x1E6E70), ValidateTechnique 0xF4 -> 0xF8 (0x1E4850), IsParameterUsed 0xFC -> 0x100 (0x1E4A80), OnLostDevice
  -> 0x11C (0x1E1450), OnResetDevice -> 0x120 (0x1E1470), SetStateManager 0x118 -> 0x124 (0x1E1CA0, 0x1E4850).
  All image values agree with the Summer 2004 SDK header (`lay/fx.c`).
- Code change: `NiD3DXEffectShader::SetupShaderPrograms` (0x1E73B0) calls `BeginPass(m_uiCurrentPass)` (+0x108)
  where the SDK called `Pass(i)` (+0x104); `NextPass` (0x1E7050) adds `EndPass()` (+0x110) before the pass count
  test; `FirstPass` (0x1E7000) is the SDK logic (`Begin(&n, 3)`, `End()` when n == 0) at the new offsets.

**(c)** C rows in the table; plus 0x1E7050, 0x1E6680 (`SetParameter_DX9`, related, not read in full).

**(d)** Build with the 9.0c headers (the project's toolchain already uses Summer 2004). In
`NiD3DXEffectShader`: `Pass(i)` -> `BeginPass(i)` in `SetupShaderPrograms`, `EndPass()` at the start of
`NextPass`. Everything else is a recompile.

## 5. NiDX9Renderer layout and InitializeDeviceCaps

**(a) Edits.** In `NiDX9Renderer.h`:
1. `NiTexturePtr m_spWhiteTexture;` (name ours) between `m_spClipperImage` and `m_kD3DShaders`.
2. `D3DCAPS9 m_kD3DCaps9;` between `m_kShaderLibraryVersion` and `m_kD3dMat`.

In the .cpp: `InitToDefault` zeroes the caps (`memset`); `InitializeDeviceCaps` fills them with
`m_pkD3DDevice9->GetDeviceCaps(&m_kD3DCaps9)` (error out on failure) and reads caps from there;
`InitializeTextureDefaults` creates the white texture after the clipper image; the destructor releases it.

**(b) Established.**
- SDK layout from our compile of the SDK header (`lay/dx9r.cpp`): `m_spClipperImage` 0x604, `m_kD3DShaders` 0x608,
  `m_kShaderLibraryVersion` 0x618 (0x28 bytes), `m_kD3dMat` 0x640, `m_kInvView` 0x700, `m_spDefaultShader` 0x758,
  sizeof 0x760. These agree with the SDK library code.
- Image: the ctor (0x1C5530) zeroes a new dword at 0x608 and puts the `NiTPointerList` vtable at 0x60C (list
  0x60C..0x61C); `m_kShaderLibraryVersion` is at 0x61C (`NSBShader::SetupVersionInfo` 0x1E8F90 reads 0x61C..0x640);
  `InitToDefault` (0x1C0210) does `rep stosd` of 0x4C dwords (0x130 = sizeof D3DCAPS9) at 0x644; `m_kD3dMat` is at
  0x780 (16-aligned: 0x644 + 0x130 = 0x774 -> 0x780), so every later member is +0x140 (`m_kInvView` 0x840,
  `m_spDefaultShader` 0x898); `NiDX9Renderer::Create` allocates 0x8A0 (`push 0x8a0` at 0x1C5EF2).
- `InitializeDeviceCaps` (0x1C0930): `m_pkD3DDevice9->GetDeviceCaps(this+0x644)` (+0x1C), error message on
  failure; then reads caps fields from `this+0x644..`. The SDK version took a pointer to the caps in
  `m_pkDeviceDesc` (via `+0x468`/`+0x46C` of the device description). 1.2.2 has the same `GetDeviceCaps(&m_kD3DCaps9)`
  but declares the member right after `m_pkD3DDevice9`, so the image is not the 1.2.2 layout.
- 0x608: refcounted pointer; set only in `InitializeTextureDefaults` (0x1C5740) to a `NiSourceTexture` made from a
  1x1 `NiPixelData` filled with 0xFF (opaque white in the 32-bit format), released in the destructor (0x1C2563),
  read only by the texture manager (change 6).

**(c)** D rows in the table (21, and 3 D+E); related: 0x1C0930, 0x1C2160 (dtor), 0x1C5740, 0x1C5EC0 (Create),
0x1C6C70 (`SetCameraData`, inferred: matrix offsets), 0x1C2FA0 (`RenderPoints`), the `NiD3DSCM_Pixel` functions at
0x2B6670, 0x2B7220, 0x2B8C10, 0x2B8F00 (inferred: same +0x140 matrix offsets as 0x2B6A00, not read).

**(d)** Add the two members at those positions and the four code changes above. The whole renderer must be
rebuilt (any engine or game code touching a member past 0x604 moves).

## 6. NiDX9TextureManager: "textures off"

**(a)** `bool m_bUseWhiteTexture;` (name ours) after `m_pkRenderer`, initialised false; in
`PrepareTextureForRendering`, if set, return the renderer's white texture's D3D texture.

**(b) Established.** Ctor 0x1D23C0 adds `mov byte ptr [esi+0x10], 0`; allocation `push 0x14` at 0x1C6321 (SDK 0x10);
`PrepareTextureForRendering` (0x1D2460) starts with `if (this->+0x10) return renderer->[0x608]->renderer data->...`.

**Live? DEAD (2026-11-13, exhaustive; `build/tmp_engine_verify/rawins.py 0x5d8 0x608`).** The flag's only writer
besides the ctor is a setter, `mov al,[esp+4]; mov [ecx+0x10],al; ret 4` at 0x1D2400. It is slot 5 (+0x14) of the
manager's vtable (0x2C869C: dtor, 0x1D2380, PrepareTextureForRendering, PrecacheTexture, GetFormatFromTexture,
setter). The address occurs nowhere else in the image. The manager is reached only through `renderer+0x5D8`. Every
32-bit 0x5D8 in .text was decoded: the stores in InitToDefault, the dtor and Create, and loads at 0x1BF860
(a renderer virtual forwarding to slot +0xC), 0x1C248E (dtor), 0x1CB60D (`NiD3DTextureStage::ApplyTexture`, slot
+8), 0x1D3D2F (`SaveProjectedTexture`, slot +0x10) and 0x1E3E83 (an effect-parameter texture fetch Ghidra left
outside any function, slot +8). None calls slot +0x14, and no game function loads the manager. `[renderer+0x608]`
is read only by `PrepareTextureForRendering` (0x1D248B) and by `InitializeTextureDefaults` / the dtor. The white
texture is never used. Nothing to port.

**(d)** Add the member, the initialiser and the early return.

## 7. NiGeometryBufferData: a start index

**(a)** A new `unsigned int` (name ours: `m_uiStartIndex`) between `m_uiBaseVertexIndex` and `m_eType`; zeroed by
the constructor; `NiDX9Renderer::DrawPrimitive` passes it as `StartIndex` to `DrawIndexedPrimitive`.

**(b) Established.** SDK layout (`lay/gbd.cpp`): `m_uiBaseVertexIndex` 0x2C, `m_eType` 0x30, `m_uiTriCount` 0x34,
`m_uiNumArrays` 0x38, `m_pusArrayLengths` 0x3C, `m_pusIndexArray` 0x40, sizeof 0x44. Image: the inline ctor at
0x1D8C10 zeroes 0x00..0x30 and 0x38..0x44 and sets 0x34 = 4 (`D3DPT_TRIANGLELIST`, i.e. `m_eType`); every
`new NiGeometryBufferData` is `push 0x48` (0x1D93B0, 0x1D9F00, 0x1D8DC0, 0x1D9230, ...); all fields from `m_eType`
on are +4 in the Pack/PrePack/EndBatch/Draw functions. In `DrawPrimitive` (0x1C4270) the indexed draw pushes
`[gbd+0x30]` as StartIndex for every strip array; the SDK passed a running index that grew by length + 2 per
array (the accumulator is gone). No non-zero writer found in the renderer band. 1.2.2 grows this class with
different fields (`m_bSoftwareVP`, `m_uiMaxVertCount`, `m_uiMaxTriCount`), so this is not 1.2.2.

**(c)** E rows, plus the related `DrawPrimitive` 0x1C4270, `RenderPoints`, the `AddObject` overloads 0x1D8DC0,
0x1D9230, 0x1D92D0, 0x1D9900, 0x1D99F0.

**(d)** Add the member, zero it in the ctor, and in `DrawPrimitive` use it as the start index (dropping the
per-array accumulation).

**Live? DEAD (2026-11-13; `build/tmp_engine_verify/gbdwrite.py`).** Writers: (1) whole image, any register loaded
from `[x+0x38]` (`NiGeometryData::m_pkBuffData`), followed through register copies, then used as the base of a
dword store at +0x30. The only hit is 0x126FD2 in `FTerrainTriShape::RenderImmediate` (0x126F70). (2) Every dword
store at +0x30 in the renderer band 0x1BE000..0x1F0000 (80) was classified. On a buffer data, the only stores are
the zeroing in the inline ctor (0x1D8C10) and in the `AddObject` overloads (0x1D8DC0, 0x1D9230, 0x1D92D0,
0x1D9900, 0x1D99F0: `xor esi,esi`). The rest are other classes (NiVBSet, shader, constant-map and NSB objects, the
RenderLines vertex copy at 0x1C3A5B). FTerrainTriShape writes `m_levels[m_level].startIndex`. `m_level` (+0xCE) is
written only by its ctor (0x126EBE, 0) and by the clamp to `levelCount - 1`. `m_levels[0].startIndex` is 0, so the
field is 0 at every draw; terrain/FLandscapeCells' no-op under PIRATES_MODERN is equivalent.

**How the two engines draw strips.** Image `DrawPrimitive` (0x1C4270), with an index buffer (`[gbd+0x28]`): for
`i < m_uiNumArrays` (+0x3C), primitives = `m_pusArrayLengths[i] - 2` (+0x40), or `m_uiTriCount` (+0x38) without
lengths. Then `DrawIndexedPrimitive(m_eType (+0x34), m_uiBaseVertexIndex (+0x2C), 0, m_uiVertCount (+0x10),
[gbd+0x30], primitives)`: every array starts at the same index. Without an index buffer:
`DrawPrimitive(type, base vertex, tri count)`. The pack side is not changed (PrePackGeometryBuffer 0x1C4C90 and
PackGeometryBuffer 0x1C1730 store the counts, the lengths and the concatenated index array at the +4 offsets, then
pack through the index-buffer manager 0x1D0850 as the SDK does). So for a multi-strip `NiTriStrips` the image draws
strip 0's indices once per array, with each array's length: a Firaxis bug, not a different layout.
`DrawSkinnedPrimitive` (0x1C4450) keeps the SDK's running start index (`lea eax,[edx+ebp+2]` at 0x1C4677).
1.2.2's `DrawPrimitive` and `DrawSkinnedPrimitive` both accumulate `start += count + 2` from 0. They draw
identically whenever `m_uiNumArrays` is 1: `NiTriShape` always, and every shipped `NiTriStripsData` (5,638, none
with more than one strip, engine.md's nifload). The game's own strips have 0 or 1 strip (engine.md). The
EngineExtras.h comment ("1.2.2 draws every index buffer from its first index") is imprecise, not wrong in effect: 1.2.2
draws array 0 from index 0, and there is only ever one array.

## 8. Vertex packing: PackingParameters, RegisterPackingFunction, game packers

**Correction (2026-11-13, terrain u106 / u121):** `RegisterPackingFunction` is not new: the 1.1.2 eval SDK's
`NiD3DShaderDeclaration.h` declares it and its NiDX9Renderer.lib defines it (NOTES.md 2026-11-13 u106). What below
says is "absent from the 1.1.2 SDK" or "added" about it is wrong; the member `m_eInput` and the game's packers stand.

**(a) Edits** in `NiD3DShaderDeclaration`:
1. `PackingParameters` gains a first member `ShaderParameter m_eInput;` (name ours), so every field moves +4
   (sizeof 0x28 -> 0x2C);
2. `PackEntry` sets it from `ShaderRegisterEntry::m_eInput` (+8);
3. a static `Packer RegisterPackingFunction(ShaderParameterType, unsigned int uiREDType, Packer)` that installs a
   packer (or restores the default when given NULL) and returns the old one.

**(b) Established.** All 29 packers (0x1C7220..0x1C81A0, 0x1D68D0..0x1D73F0, listed by
`SetDefaultPackingFunction` 0x1D7A30) read every field 4 higher (`m_ePackType` at +4, `m_usCount` at +0xC, ...)
and nothing else; `PackEntry` (0x1C7E30) has a 0x2C-byte local and stores `[entry+8]` at its offset 0. 0x1C8680
calls `InitializePackingFunctions`, then reads/replaces `ms_pkPackFunctions[eType]->m_kPackFunctions[i]`, or calls
`SetDefaultPackingFunction` for NULL: the logic of 1.2.2's `RegisterPackingFunction` (absent from the 1.1.2 SDK).
The game calls it from 0xEEE00: `(5,1,0xEF750)`, `(5,2,0xEF850)`, `(5,3,0xEF100)`, `(5,4,0xEF9D0)`; 0xEF100 branches
on `params.m_eInput == 0`. 1.2.2's `PackingParameters` is identical to 1.1.2's, so the member is not 1.2.2.

**(c)** F rows (18) and the related packers 0x1C7290, 0x1C7500, 0x1C75D0, 0x1C76A0, 0x1C7790, 0x1C7870, 0x1C7960,
0x1D69C0, 0x1D6A90, 0x1D6D30, 0x1D6E10 (layout only, checked for 0x1C7290), `PackEntry`, 0x1C8680.

**(d)** Add the member first in `PackingParameters`, set it in `PackEntry`, port `RegisterPackingFunction` from
1.2.2 with an `InitializePackingFunctions()` call at its start.

**Live? LIVE, ported (2026-11-13).** The game's registration is src/terrain/TerrainShader.cpp `CreateTerrainShaders`
(`SPTYPE_UBYTE4` = 5 with `RED_NITYPE_FLOAT1..4`). Its packers write `UBYTE4` from 1-4 floats `* 255`. The
float3 one (image 0xEF100) branches on `m_eInput`: position (0) is scaled by the landscape's inverse scales, which
it finds by `g_pLandscapeByVertices[m_pvInData]`; normal (3) is mapped `(n + 1) / 2 * 255`; the rest is `* 255`.
That matches the image's three branches (0xEF100, `cmp eax, 3` at 0xEF361). 1.2.2's `PackEntry` sets `m_eInput`
(port.patch), passes `pkData->GetVertices()` as `m_pvInData` for positions (the lookup key the game registered),
and looks up `ms_pkPackFunctions[m_eType]->m_kPackFunctions[uiDataType]`, the same key as 1.1.2.
`ShaderParameterType` (DX9 branch), `ShaderParameter`, `ShaderParameterUsage`, `RED_NITYPE_*` and NSB's
`NiD3DPackingDefType` are value-identical between the 1.1.2 SDK and 1.2.2 (`build/tmp_engine_verify/enumdiff2.py`,
which compares each `#if` branch separately). `NiDX9ShaderDeclaration::PackUntransformedVB` packs a position entry
through `PackEntry` whatever its type (its `assert(m_eType == SPTYPE_FLOAT3)` is debug-only). Not established: 1.2.2
packs only the elements whose dirty flags are set; whether the image's pack gates the same way was not read.

## 10. NiD3DPass: texture-transform flags left alone with vertex shaders (found 2026-11-13)

`NiD3DPass::SetupShaderPrograms` (0x1BED60) against the eval SDK's (`sbs.py`): with a vertex shader, the SDK loops
over the blend stages setting `D3DTSS_TEXCOORDINDEX = i` (`push 0xb`) and `D3DTSS_TEXTURETRANSFORMFLAGS = DISABLE`
(`push 0x18`, 0). The image keeps only the first. A stage's own flags (from the NSB pass's stage states) survive
into the programmable draw, so `D3DTTFF_PROJECTED`, which ps_1_x texture reads honour, works. 1.2.2 does it
differently: per stage it sets DISABLE, or PROJECTED when the pass's stage group has the PROJECTED bit. For the
pass's own stages the two agree (count bits are ignored with vertex shaders). They differ for stages at or beyond
the pass's stage count: the image leaves whatever the previous draw set there, 1.2.2 resets to DISABLE. Nothing to
port unless a shader samples a stage it does not declare. If a projected look (reflections, EMBM water) is wrong,
check this first.

## 11. NiDX9SourceTextureData::Create: replacement format fixed (found 2026-11-13)

0x1CEC10 against the SDK: where the SDK takes the replacement data's format as
`ppkPixFmts[renderer->m_eReplacementDataFormat]` (`[edi+0x5A0]` as the index into the array at +0x468), the image
reads element 5 (`[esi+0x14]`, `TEX_RGBA8888`) on all three replacement paths (file not found, bad dimensions,
failed convert). 1.2.2 uses `GetReplacementDataFormat()`, which `Initialize` sets to the last RGB/RGBA format
supported as a rendered texture. Formats after 5 are palettised, compressed or bump, so that is 5 on any current
device. Equivalent; nothing to port.

## 12. Shader program files: no "as given" lookup (found on the running game, 2026-11-13, render lane; ported)

The image's `ResolveShaderFileName` (0x1C8860) always builds `<program directory><name><ext>` and asks the game's
`AssetMissing` (fca80) whether that exists. 1.2.2 first tries the name as given through `NiFile::Access`, and the game
installs `AssetFile::Accessible`, which finds a file by name alone. So the bare `VSTerrain_2BP1_11.vsh` that an NSB
pass asks for was "found", and `D3DXAssembleShaderFromFile` got the bare name, which it cannot open from the working
directory. **Every NSB pass therefore ran with no vertex or pixel shader**: terrain invisible (UBYTE4-packed positions
on the fixed-function pipe), canopies red / black, sparkle dense white, hulls unshaded. Established with cdb on
pirates64.exe (`NiD3DShaderProgramCreatorAsm::CreateVertexShaderFromFile` received `"VSShipHull_11.vsh"`) and by the
fix. port.patch: the as-given test is removed (`NiD3DShaderProgramFactory.cpp`). The program directory is
`assets/shaders/fx/DX9` (InitEngine's `SetShaderProgramFileDirectory`, as in the image at d2950).

## 13. Texture-transform flags left alone (render oracle, governor; ported 2026-11-13)

Besides §10, two more places where 1.2.2 resets `D3DTSS_TEXTURETRANSFORMFLAGS` to DISABLE and the image does not:
`NiD3DTextureStage::ApplyTextureTransform` (0x1CB430: returns at once without a transform) and
`NiD3DTextureStage::DisableStage` (0x1CA750: texture, COLOROP and ALPHAOP only). With all three, a stage that was
set PROJECTED keeps it into later draws, as in the original's stream (the governor's characters, stage 3: 104 draws;
oracle diff now equal). port.patch: NiD3DTextureStage.cpp, NiD3DPass.cpp.

## 14. The render-state cache and D3DX's state blocks (render oracle; resync added 2026-11-13)

D3DX effect creation and `ValidateTechnique` record and apply their own state blocks (default sampler states
included) and restore the state they found, all on the device directly. The engine's render-state cache does not see
it: afterwards sampler 0 holds POINT while the cache says LINEAR, and every later bilinear request for stage 0 is
skipped as redundant. **The original has the same defect** (its trace shows the same Capture / Apply sequence around
call 6000). Whether a scene ends up POINT then depends on chance: a stage-0 NEAREST screen-texture draw (HUD) flips the
cache and the next LINEAR request is real. Oracle: the original is POINT in sailing (264 draws) and the land battle (395),
LINEAR in tavern, shipwright, town menu. Ours: `NiD3DRenderState::ReapplyCachedStates()` (new) sends the cached
render, stage and sampler states to the device after effect creation (NiD3DXEffectFactory) and validation
(NiD3DXEffectTechnique, which also validates without the state manager): LINEAR everywhere, what the game asks for.
**Decided (user, 2026-12-09): keep LINEAR**, not the original's accidental POINT ("Whatever we can, we should filter
properly"). The engine is built only for the modern build, so no PIRATES_BUGFIX guard; changelog line in 1.2.
Proven 2026-11-13 (NOTES, render lane third round): the same leftovers are the original's CLAMP addressing on samplers
0..3, stage 1 PROJECTED (dance) and FOGENABLE TRUE with black table fog (sneak menu). With
`ms_bResyncAfterD3DX = false` (test runs: `PIRATES_D3DX_RESYNC=0` under /headlesstest) and §15, five views match the
original in all four state families.

## 15. NiTexturingProperty::Map's default filter (render oracle; ported 2026-11-13)

The image's `Map::Map()` (0x1426D0) sets `FILTER_NEAREST`; 1.2.2's sets `FILTER_BILERP`. Maps made by the default
constructor (`SetBaseTexture` / `SetBaseClampMode` on a property without a base map, and the game's own `new Map`
calls) sampled bilinear in ours. Seen on the screen-transition quad (SetQuadTexture): the original asks POINT for it.
port.patch: NiTexturingProperty.cpp. The constructor with arguments keeps 1.2.2's header default (`FILTER_BILERP`);
whether 1.1.2's header had the same default is not established (its call sites in the image push the value).

## 16. Particle emitters: random draws per particle (render oracle; ported 2026-11-13)

Both engines draw particle randomness from the game thread's CRT `rand()` (the image: IAT 0x6C0304, the same slot as
the game's logic), so every draw the engine makes or skips shifts every later random game decision. Found by the
oracle: tavern frame 2, 35 `EmitParticles` calls, 22 particles, the original 158 draws, ours 146 (frame 3: 18
particles, 126 / 120). Every `rand` reference in the image's engine band was listed (`build/tmp_engine/randsites.py`:
direct `call [rand]` and `mov reg, [rand]`; only the mesh emitter calls NiUnitRandom 0x1A8990 itself) and each
function read against 1.2.2.

Draws per emitted particle, in order (u = rand() / 32767, s = 2u - 1):

| path | Firaxis 1.1.2 (image) | 1.2.2 as shipped |
|---|---|---|
| `NiPSysEmitter::EmitParticles` (0x1AF900) | AddParticle first (full: return, **no draw**); speed u, declination s, planar s, life span u; never skips | life span u **first**; age > life span: **skip** (1 draw, no particle); AddParticle (full: return after 1 draw); speed u, declination s, planar s |
| `NiPSysBoxEmitter` (0x1BA270) | 3: first -> y (height), second -> x (width), third -> z (depth) | 3, order of `NiPoint3(...)` arguments unspecified |
| `NiPSysSphereEmitter` (0x1B1D30) | 3: radius, phi, theta | same |
| `NiPSysCylinderEmitter` (0x1B98F0) | 3: radius, phi, height | same |
| `NiPSysRotationModifier::Initialize` (0x1B2D60) | with rotations and random axis: 2 (phi, theta) | same |
| `NiPSysSpawnModifier::SpawnParticles` / `SpawnParticle` (0x1B2100 / 0x1B21E0) | percentage u (only below the generation limit), count u; per spawned particle after AddParticle: speed chaos, dec chaos, planar chaos, life span | same |
| `NiPSysGravityModifier::Update` (0x1B7170), per particle per update | turbulence != 0: 3 (x, y, z), **also without a gravity object** (axis as given, origin) | same 3, but returns at once without a gravity object; spherical: no-decay + turbulence uses the un-unitised direction, decay + turbulence pulls along the gravity axis |
| `NiPSysTurbulenceFieldModifier`, `NiPSysMeshEmitter` | per particle draws (not compared) | - |
| old `NiParticleSystemController::AddNewParticle` (0x1A9060), new particle | age u, speed u, dec s, planar s, life span u, box y, x, z | same, box order unspecified |
| old, spawned particle; `SpawnParticles` (0x1AA9B0); `NiParticleRotation::Initialize` (0x1AC3B0) | speed chaos, dec chaos, planar chaos, life span; percentage; random axis 2 | same |
| NiUnitRandom / NiSymmetricRandom | `rand() * 3.051851e-05f`; `rand() * 6.103702e-05f - 1` | `rand() / 32767.0f`; `-1 + 2 * rand() / 32767.0f` |

The difference that moves the stream is the first row: 1.2.2 makes 1 draw for a particle born dead and skips the rest
(4 + 3 for a box emitter, + 2 with a random-axis rotation modifier), 1.1.2 makes all of them and creates the particle,
which the age-death modifier removes at the next update (so it is drawn for one frame). 68 of the 940 shipped emitters
can give a particle a life span below its age (e.g. fx_candle_flame's "P Cloud glow01/02": 0.067 +- 0.5 s; the
lanterns' PCloud: 0.67 +- 1). In the tavern every emitter is a box emitter, the lanterns with a random-axis rotation:
1.1.2 draws 7 per particle (9 for the lanterns): frame 2 = 2 x 9 + 20 x 7 = 158, frame 3 = 18 x 7 = 126, exactly the
original's counts (no game draws in those frames); ours made 6 fewer per dead-born particle (2 at frame 2, 1 at frame 3).
The other rows change which value feeds which quantity or what is drawn in cases the shipped data does not reach
(survey of all 82 particle NIFs, `build/tmp_engine/survey.py`: every gravity modifier has an object, all with
turbulence are planar; no turbulence-field or mesh emitters).

port.patch: NiPSysEmitter.cpp (1.1.2's order, no dead-at-birth skip), NiPSysBoxEmitter.cpp and
NiParticleSystemController.cpp (draw order y, x, z), NiPSysGravityModifier.cpp (no-object path, spherical direction),
NiMath.inl (the reciprocal constants). Test: `nifload --rand <nif> [kf] [frames=M] [seed=N]` (tests/engine/nifload.cpp)
counts rand() per frame and per EmitParticles call. Not ported: the turbulence-field and mesh emitters (not compared;
unused by the game's files).

## 17. Render targets of any size (Pirates! port, modern build only; 2026-11-13)

Not a Firaxis change: an allowance for the modern build's frame captures (the screen flash's capture and the SNAP
pictures are made at the back buffer's size, render/FShadowManager.h `GetFrameCaptureSize`). 1.2.2's
`NiRenderedTexture::Create` returns NULL for a width or height that is not a power of two, and `NiDX9Renderer` sets
`CAPS_POW2_TEXT` ("requires power-of-2 textures") whatever the device. Now `CAPS_POW2_TEXT` is set only when the
device reports `D3DPTEXTURECAPS_POW2` (with or without `NONPOW2CONDITIONAL`), and `NiRenderedTexture::Create` refuses
other sizes only while it is set. Nothing else in the engine or the game reads the flag. A rendered texture's depth
buffer is its own, made at its size (`NiDX9TextureRenderTarget`), and is remade with it after a device reset. The game's
other render targets are all powers of two, so nothing else changes. Source textures (`NiDX9SourceTextureData`) still
require powers of two; the SNAP picture copies its capture into the corner of one. On a device that requires powers
of two the game takes the next ones (and shows the capture scaled). port.patch: NiRenderedTexture.cpp, NiDX9Renderer.cpp.

## 18. Anisotropic filtering for the world, and an unswitched trilinear mode (Pirates! port, modern build only; 2026-11-13)

Not a Firaxis change: the modern build's Texture Filtering setting (render/Renderer.h `eTextureFiltering`, Config.ini
`[Modern] TextureFiltering`). Two additions, both marked "Pirates port" in port.patch:

- `NiD3DTextureStage::SetWorldAnisotropy(level)` (static). While the level is 2 or more, `ApplyTexture` ends with
  `UpgradeMinFilter`: after the stage's own filters are on the device (the stage group's sampler states, or the
  texturing property's filter mode through `ms_akD3DFilterMapping`, and `ModifyFilterMode`), a stage whose cached
  MINFILTER is LINEAR and MIPFILTER is not NONE, with a 2D `NiSourceTexture` that has mipmaps, gets
  MAXANISOTROPY = level and MINFILTER = ANISOTROPIC. MAGFILTER is untouched. Left alone: render targets and
  dynamic textures (not `NiSourceTexture`), cube and volume maps, textures without mipmaps (palettes, LUTs, the
  particle sprites, UI icons, the town backdrops; the ship colour maps are 4 x 4 flat colours and the damage and
  scorch maps have full mip chains, measured 2026-12-12), POINT or NONE stages, and every draw that does not go
  through `NiD3DPass` (screen textures; the D3DX effect path is covered below). The level is clamped to the device's
  `MaxAnisotropy`; without `D3DPTFILTERCAPS_MINFANISOTROPIC` it is 0. Both writes go through the render-state cache
  (`NiD3DRenderState::SetSamplerState`, bSave false, so a stage group's saved value is restored as before). The
  stages changed are kept in a bit mask; a later draw on such a stage that is not upgraded and did not set its own
  MINFILTER gets LINEAR back, and `SetWorldAnisotropy(0)` puts LINEAR back on every one, so what follows (world
  text, screen polygons, the interface camera) sees exactly the states it would have seen without the feature. No
  shader of the game asks for ANISOTROPIC itself (checked in every .nsf / .fx under Assets/Shaders/FX), so an
  ANISOTROPIC in the cache is always ours. The game calls it around the world part of DrawScene
  (render/FrameRender.cpp: from the sky to the trails), so the render-target passes outside it (reflections, glow,
  spyglass, sky reflection) keep LINEAR.
- **The D3DX effect path (the ocean; 2026-12-17).** The sea is drawn by `OceanWaterEMBM_ps11.fx` (stage 0 the wave
  bump map, 256 x 256 with 9 levels, read by `texbem`; 1 the reflection render target, 512 x 512 with one level; 2 and 3
  the water colour map, 9 levels), whose samplers all say LINEAR / LINEAR / LINEAR. `NiD3DXEffectStateManager` notes the
  samplers an effect sets `MINFILTER = LINEAR` on, and `NiD3DXEffectShader` calls
  `NiD3DTextureStage::UpgradeEffectStages` with them right after `BeginPass` and `CommitChanges`. While the world level is
  on (the same level, the same clamp to the device's caps, the same off switch: bilinear and trilinear change nothing),
  the rules in `NiD3DWorldAnisotropy.h` turn a stage to ANISOTROPIC (MAXANISOTROPY = level) when its MIPFILTER is not
  NONE and its bound texture is a 2D texture with more than one level that is not a render target, depth buffer or
  dynamic texture, and **the next stage has no bump mapping**: no `BUMPENVMAT00..11` set and `COLOROP` not `BUMPENVMAP` /
  `BUMPENVMAPLUMINANCE`. That last rule is the exclusion of the bump map: a stage whose texture is read by the
  following stage's dependent lookup (texbem takes its source from the stage before) is never filtered
  anisotropically, because the per-pixel offset it feeds into the reflection lookup speckles dark at low camera angles
  (inherent to the technique, DXVK would do the same) and the ripples gain nothing. It is read from the cached stage
  states, so it holds for the game's effects with bump mapping (the GF3 variant too) and does not name a texture, a
  stage number or a file. Two limits: it assumes the bump source is the immediately preceding stage (as in all three
  shipped effects; a `texbem t2, t0` would not be seen), and the cache can still hold bump state from an earlier effect
  (the ocean's `BUMPENVMAT` stays until a device reset), so an effect that sets none (the dance's) can have its stage 0
  left out after a sea draw; that only excludes more, never filters a bump map. The reflection target is excluded by being a render target with one level.
  Result on the ocean: stages 2 and 3 become ANISOTROPIC, 0 and 1 stay LINEAR. The stages changed share the mask of
  `ApplyTexture`'s upgrades, so `SetWorldAnisotropy(0)` at the end of the world part puts LINEAR back on them through
  the render-state cache, and the effect's next pass sets LINEAR itself anyway. `NiD3DWorldAnisotropy.h` has no engine
  types, so `linux/d3dx/test/d3dx_test.cpp` (`--device`) runs the same code on a device with the ocean effect.
- `NiTexturingProperty::FILTER_TRILERP_ALWAYS`, a seventh filter mode before `FILTER_MAX_MODES`, mapped to
  LINEAR / LINEAR / LINEAR in `InitializeDeviceCaps` and never remapped by the game (its switch remaps
  `FILTER_TRILERP` only). The sharp font atlases (ui/FFont.cpp) use it. Never in a NIF.

Found on the way: the image's `InitializeDeviceCaps` (0x1C0930) fills the filter table, `FILTER_TRILERP`'s mip
filter LINEAR included (`_DAT_00728d28 = 2`), when the renderer is made, which is after `LoadConfigFile` has called
`SetTrilinearFiltering` (d05f0). So the original's Trilinear Filtering switch never took effect: every
`FILTER_TRILERP` texture was trilinear whatever Config.ini said. The modern build applies its setting after
`CreateRenderer` (platform/WinMain.cpp InitEngine) and whenever it changes.

## 19. Vertical sync in a window, and a run-time presentation interval (Pirates! port, modern build only; 2026-12-07)

Not a Firaxis change: the modern build's VSync setting (render/FramePacing.h, Config.ini `[Modern] VSync`).
1.2.2's `NiDX9Renderer` made every windowed device `D3DPRESENT_INTERVAL_IMMEDIATE` whatever was asked (the
present-parameter validation), so the game never had vertical sync in a window or borderless; the scenes' frame
waits capped it. Now a window keeps `D3DPRESENT_INTERVAL_ONE` when asked for it (any other interval still becomes
IMMEDIATE there, as D3D9 allows only those two windowed). `NiDX9Renderer::SetPresentationInterval(e)` resets the
device with another interval as `Recreate(uiWidth, uiHeight)` does with another size (and puts the old one back if the
reset fails). port.patch: NiDX9Renderer.h, NiDX9Renderer.cpp.

## 20. Effect passes keep the stage and sampler state they find (render oracle; ported 2026-12-09)

1.2.2 added three state writes to the D3DX effect path that 1.1.2 and the image do not have:
`NiD3DXEffectStateManager::SetVertexShader` reset every stage's TEXCOORDINDEX to its index and
TEXTURETRANSFORMFLAGS to DISABLE whenever a pass set a vertex shader; `NiD3DXEffectShader::SetupShaderPrograms` did
the same before pass 0 and, after BeginPass, set a NULL texture on every sampler above the last one the pass bound.
The image's SetVertexShader (gog file offset 0x1E7730) is byte for byte the 1.1.2 SDK library's: it forwards the
shader and nothing else; its SetupShaderPrograms (0x1E73B0) is BeginPass and then the FVF / declaration. The
reset undid the states a pass sets before its VertexShader state: the water effect (`OceanWaterEMBM_ps11.fx`) asks
for stage 1 PROJECTED and got DISABLE, so the reflection lookup missed the reflection target and the water showed
only sky at Water Detail 2 and 3 (ships, ports and clouds not reflected; player report, 2026-12-09). Also the
oracle's dance row (stage 1 PROJECTED -> DISABLE). The three writes are removed. port.patch:
NiD3DXEffectStateManager.cpp, NiD3DXEffectShader.cpp. The CommitChanges after BeginPass stays (no state of its own).

## 21. A thread-local "making a GPU texture" scope (Pirates! port, modern build only; 2026-12-12)

Not a Firaxis change: lets the game's file callback tell the engine's texture uploads from every other image read.
`NiFile::TextureUploadScope` (RAII, a thread-local depth) and `NiFile::InTextureUpload()` are added to NiFile.h, and
`NiDX9SourceTextureData::Create` holds a scope around both of its file reads (`LoadTextureFile` and the
`ReadImageFile` fallback). `AssetFile`'s create path (core/AssetIndex.cpp, `FindHighResAsset`) serves the optional
High Res Assets folder only while a scope is open on the calling thread, so the image reads that go through
`NiImageConverter` or `NiSourceTexture::LoadPixelDataFromFile` elsewhere (terrain height / tile maps in
FLandscape, the wake function BMPs, `CreateTgaTexture`, font glyph pixels) never get a file from it. Thread-local
because NIFs and their textures load on the background stream thread. port.patch: NiFile.h,
NiDX9SourceTextureData.cpp.

## 9. NiFile: the game's files by default (2026-11-13, build lane; missed by the first inventory)

`NiFile::GetFile` (fcad0) is `jmp [326594]`, and 326594 holds fcaa0 (`AssetFile::Create`, core/AssetIndex) in
the image: the create callback is the game's from the start (statically initialised, no `SetFileCreateFunc` call
anywhere), so every engine load (NIF, KF, KFM, textures, shaders) opens through the asset index and the FPKs. The
access test was constant-folded the same way: `AssetMissing` (fca80, 0 when the file exists) is called directly
from NiSourceTexture / NiBltSource::LoadBinary, the effect factory and others (539ee6, 54b30c, 561ec7, 5c8932); no
pointer to it is stored. `AssetFile` has stock 1.1.2 NiFile's virtuals (destructor, bool, Read, Write, Seek).

Port: `AssetFile` derives from 1.2.2's NiFile under `PIRATES_MODERN`; core/AssetIndex.cpp installs
`AssetFile::Create` and `AssetFile::Accessible` (true when it exists, 1.2.2's sense) with `SetFileCreateFunc` /
`SetFileAccessFunc` from a static initialiser, before any engine load; port.patch makes `NiFile::GetFileSize`
virtual (NiDX9SourceTextureData asks a file it got from `GetFile` for its size).

---

## Question 4: the 259 "related"

Re-paired with the DX8 libraries excluded and the best of 8 voted candidates (`residue2.py`), then checked
against every SDK section of the same length (`exactany.py`):

| Conclusion | Count |
|---|---|
| SDK code byte for byte, better pairing found | 84 |
| SDK code byte for byte, an identical twin of the paired section (template instantiations, same-shape classes) | 57 |
| CRT static initialisers (in the table at 0x317000) | 15 |
| Tail region 0x2BB000+ (static destructors of game arrays, initialisers) | 29 |
| Engine code that differs | 74 |

Of the 107 from NiAnimation.lib: 72 byte-exact after re-pairing, 15 byte-exact twins, 16 game static-array
destructors at 0x2BDF70..0x2BF470 (they release `NiPointer`s, hence the pairing), 1 initialiser (0x2BAB70),
`NiScreenSpaceCamera::PurgeRendererData` (0x1668C0, an A case), `RegisterPackingFunction` (0x1C8680) and
0x2B8940 (paired with NiCollision, not identified). **None is a different NiAnimation revision or a Firaxis edit.**
Confidence: high for the 87 exact and the 16 destructors (byte comparison / read); 0x2B8940 not established.

The 74 engine functions that differ: the new virtual bodies (0x13AEF0, 0x160DA0), changes 4 to 8 (about 40
renderer and packer functions listed in their sections), and a remainder I did not read: NiCollision 0x13F9E0,
0x19CE10 (6 KB, 90% different: probably a wrong pairing), 0x1BF9E0, 0x1DE620; NiMain 0x13AB00, 0x1416E0, 0x14A440,
0x15D9B0, 0x2B6790/0x2B8480 (`CanConvertPixelData`-like); renderer 0x1BED60, 0x1C8860, 0x1CA9E0, 0x1CEC10,
0x1D6280, 0x1DEA30/0x1DEBB0/0x1DED30/0x1DEEB0 (HLSL constant setters), 0x1DFAF0; NSB 0x1E9330, 0x1EABE0, 0x1EAFA0,
0x1EC630, 0x1ED2B0; effect 0x1E0330/0x1E0F80/0x1E15F0/0x1E8BF0 (template dtors), 0x1E6680; libc/d3dx fragments
0x1DF860, 0x1E3460, 0x2B5FA0, 0x283C2B, 0x283C4E; 0x1B0CE0, 0x1D00E0.

## Question 5: the 359 "none"

| Kind | Count | of which in the tail 0x2BB000+ |
|---|---|---|
| Static initialiser, entry of the CRT table 0x317000..0x31774C | 265 | 237 |
| Destructor registered with `_atexit` (0x1F08C4) by an initialiser | 34 | 34 |
| SDK code byte for byte (no relocation-free 8-byte probe, so the voting saw nothing) | 39 | 0 |
| Other | 21 | 8 |

The 21: eight more global-object destructors (0x2BEF40, 0x2BF0D0, 0x2BF380, 0x2BF3D0, 0x2BF6A0, 0x2BF830,
0x2BF850, 0x2BF8F0), `__onexit` (0x1F089E), ten 41-byte table lookups at 0x1DE120..0x1DF830 (index a static
table by a byte of `this+0x10`, return `== 1`; near the shader-constant code, not identified), 0x1D6210 (a DX9
renderer SDM init: a once-guard, three 0x1D6100 calls and eight `_SDMInit`-style calls; not compared with the SDK's),
0x1EDD90 (an NSB-area destructor). **No "none" function was shown to be new engine functionality**; the 10 lookups
and 0x1D6210 are not established.

## Question 6: D3DX

Untouched as far as measured. In the D3DX band (0x1F1000..0x2BB000) the residue has 164 exact d3dx9 functions and
9 "related": 7 are byte-exact twins, 2 are fragments of longer functions (0x283C4E: 0 differing bytes of 53). The one
original "close" in d3dx (0x24D12E) is a byte-exact twin. The 253 "tiny" and 30 "none" in the band were not
compared. The Gamebryo pieces that sit in that band (0x2B3000..0x2BB000) are covered above.

## Question 7: object sizes

- 139 of the 151 `CreateObject` sections in the SDK libraries are in the image byte for byte, operator new size
  included (122 named or exact, 17 more found by a masked search: NiTriShape, NiTriStrips, NiParticles,
  NiScreenGeometry, NiPosData, ...). Of the 12 others, 10 are from libraries not linked (NiMilesAudio 6, NiPortal 3,
  NiPS2GeometryStreamer 1); NiTextureAccumulator and NiBackToFrontAccumulator `CreateObject` were not found.
  So no streamable class, including every class of change 1, changed size (NiNode 0xEC in both; its member
  offsets also agree in every A function).
- Changed (established): NiDX9Renderer 0x760 -> 0x8A0, NiGeometryBufferData 0x44 -> 0x48, NiDX9TextureManager
  0x10 -> 0x14, `PackingParameters` 0x28 -> 0x2C (stack local in `PackEntry`). SDK values from compiling the SDK
  headers with the original compiler (`lay/*.cpp`, offsets read from the object file).

## The 34 "fewer slots"

Scanner truncation in `build/plan/classes.tsv`. Re-scanning each table up to the next known vtable start
(`vt.py`) gives no class with fewer slots than the SDK. Tables that come out longer than SDK + insertion are
overruns into a following table whose start is referenced by code (NiControllerManager, NiGeomMorpherController,
NiPSysMeshUpdateModifier, NiSequenceStreamHelper, NiSourceCubeMap, NiExtraData, NiD3DTimeSyncController), or game
subclasses with their own virtuals (the tables at 0x30D868, 0x30EFD8, 0x30FE5C, 0x311820 carry the base's RTTI
name). Two tables named NiObject (0x2C7690, 0x2C7880) were not resolved.

---

## The 75 shifted + 67 close, by cause

A = change 1 (scene-object slot); B = change 3 (shader slot); C = change 4 (DirectX 9.0c); D = change 5
(NiDX9Renderer layout); E = change 7 (NiGeometryBufferData layout); F = change 8 (PackingParameters);
M = mispaired by residue.py, the function is SDK code byte for byte (or with one of the above); G = compiler-
generated destructor of a static `NiPointer` array (count and address differ from the paired one, code identical);
U = not established. Counts: A 41, B 1, C 9, D 21, D+E 3, E 8, F 18, M 27, G 12, U 2.

| rva | residue.py | SDK symbol (residue.py pairing) | cause | note |
|---|---|---|---|---|
| 136b00 | shifted | `?LookAtWorldPoint@NiCamera@@QAE_NABVNiPoint3@@0@Z` | A |  |
| 13abb0 | shifted | `?UpdatePropertiesDownward@NiNode@@UAEXPAVNiPropertyState@@@Z` | A |  |
| 13ace0 | shifted | `?PurgeRendererData@NiNode@@UAEXPAVNiRenderer@@@Z` | A |  |
| 13adc0 | shifted | `?CopyMembers@NiNode@@IAEXPAV1@AAVNiCloningProcess@@@Z` | A |  |
| 13ae40 | shifted | `?UpdateDownwardPass@NiNode@@UAEXM_N@Z` | A |  |
| 13afa0 | shifted | `?UpdateSelectedDownwardPass@NiNode@@UAEXM@Z` | A |  |
| 13b080 | shifted | `?UpdateRigidDownwardPass@NiNode@@UAEXM@Z` | A |  |
| 13b500 | shifted | `?UpdateEffectsDownward@NiNode@@UAEXPAVNiDynamicEffectState@@@Z` | A |  |
| 13bf20 | shifted | `?LinkObject@NiNode@@UAEXAAVNiStream@@@Z` | A |  |
| 13e500 | shifted | `?CopyMembers@NiGeometry@@IAEXPAV1@AAVNiCloningProcess@@@Z` | A |  |
| 13e720 | shifted | `?Display@NiGeometry@@UAEXPAVNiCamera@@@Z` | A |  |
| 142d50 | close | `?CreateObject@NiUVData@@SAPAVNiObject@@XZ` | M | is NiTexturingProperty::CreateObject (push 0x48), byte-exact to its own SDK section |
| 1487a0 | shifted | `?UpdateDownwardPass@NiBillboardNode@@UAEXM_N@Z` | A |  |
| 1487d0 | shifted | `?UpdateDownwardPass@NiBillboardNode@@UAEXM_N@Z` | A | the new virtual's NiBillboardNode override |
| 148800 | shifted | `?UpdateSelectedDownwardPass@NiBillboardNode@@UAEXM@Z` | A |  |
| 148830 | shifted | `?UpdateSelectedDownwardPass@NiBillboardNode@@UAEXM@Z` | A |  |
| 1495e0 | close | `??_GNSBLoader@@QAEPAXI@Z` | M | is NiLight deleting destructor (vtable 0x2c1d28 slot 0), byte-exact to ??_GNiLight |
| 14b6f0 | shifted | `?FinishAccumulating@NiTextureAccumulator@@UAEXXZ` | A |  |
| 156430 | shifted | `?FinishAccumulating@NiBackToFrontAccumulator@@UAEXXZ` | A |  |
| 157530 | shifted | `?AddEffect@NiDynamicEffectState@@QAEXPAVNiDynamicEffect@@@Z` | A |  |
| 1575c0 | shifted | `?RemoveEffect@NiDynamicEffectState@@QAEXPAVNiDynamicEffect@@@Z` | A |  |
| 15a490 | close | `?CreateObject@NiVisData@@SAPAVNiObject@@XZ` | M |  |
| 160ce0 | shifted | `?UpdateDownwardPass@NiSwitchNode@@UAEXM_N@Z` | A |  |
| 160e70 | shifted | `?UpdateSelectedDownwardPass@NiSwitchNode@@UAEXM@Z` | A |  |
| 160f40 | shifted | `?UpdateRigidDownwardPass@NiSwitchNode@@UAEXM@Z` | A |  |
| 1613c0 | close | `?CreateObject@NiVisData@@SAPAVNiObject@@XZ` | M |  |
| 1651a0 | shifted | `?SetMeshAt@NiParticleMeshesData@@QAEXGPAVNiAVObject@@@Z` | A |  |
| 1651e0 | shifted | `?SetActiveVertexCount@NiParticleMeshesData@@UAEXG@Z` | A |  |
| 165400 | shifted | `?RemoveParticle@NiParticleMeshesData@@UAEXG@Z` | A |  |
| 165580 | close | `??1NiKeyframeController@@UAE@XZ` | M |  |
| 1657d0 | shifted | `?UpdatePropertiesDownward@NiParticleMeshes@@UAEXPAVNiPropertyState@@@Z` | A |  |
| 165800 | shifted | `?UpdateEffectsDownward@NiParticleMeshes@@UAEXPAVNiDynamicEffectState@@@Z` | A |  |
| 165830 | shifted | `?Display@NiParticleMeshes@@UAEXPAVNiCamera@@@Z` | A |  |
| 165840 | shifted | `?PurgeRendererData@NiParticleMeshes@@UAEXPAVNiRenderer@@@Z` | A |  |
| 165f80 | close | `?CreateObject@NiVisData@@SAPAVNiObject@@XZ` | M |  |
| 166270 | shifted | `?GetViewerStrings@NiVisData@@UAEXPAV?$NiTArray@PAD@@@Z` | M | is NiIntegerExtraData::GetViewerStrings, byte-exact |
| 166450 | shifted | `?GetViewerStrings@NiVisData@@UAEXPAV?$NiTArray@PAD@@@Z` | M | is NiFloatExtraData::GetViewerStrings, byte-exact |
| 16b980 | close | `?FillDerivedVals@NiTCBPosKey@@KAXPAVNiAnimationKey@@I@Z` | U | one fadd has its operands swapped (x component only); behaviour-neutral, cause unknown |
| 176a10 | close | `??1NiKeyframeController@@UAE@XZ` | M |  |
| 176be0 | close | `?CreateObject@NiUVData@@SAPAVNiObject@@XZ` | M |  |
| 1771b0 | close | `??_GNiTextureTransformController@@UAEPAXI@Z` | M |  |
| 180980 | close | `??1NiKeyframeController@@UAE@XZ` | M |  |
| 1aab90 | shifted | `?CreateClone@NiParticleSystemController@@UAEPAVNiObject@@AAVNiCloningProcess@@@Z` | A |  |
| 1ae9c0 | close | `?GetViewerStrings@NiVisData@@UAEXPAV?$NiTArray@PAD@@@Z` | M |  |
| 1aea60 | shifted | `?UpdateDownwardPass@NiParticleSystem@@UAEXM_N@Z` | A |  |
| 1aece0 | shifted | `?UpdateSelectedDownwardPass@NiParticleSystem@@UAEXM@Z` | A |  |
| 1b1ee0 | close | `?GetViewerStrings@NiVisData@@UAEXPAV?$NiTArray@PAD@@@Z` | M |  |
| 1b42d0 | shifted | `?Initialize@NiPSysMeshUpdateModifier@@UAEXPAVNiPSysData@@G@Z` | A |  |
| 1b7af0 | close | `?CreateClone@NiVertWeightsExtraData@@UAEPAVNiObject@@AAVNiCloningProcess@@@Z` | M | NiPSysEmitterSpeedCtlr::CreateClone, byte-exact (checked) |
| 1b7b40 | close | `?CreateObject@NiSequenceStreamHelper@@SAPAVNiObject@@XZ` | M | NiPSysEmitterSpeedCtlr::CreateObject, byte-exact (checked) |
| 1b7c00 | close | `?CreateClone@NiVertWeightsExtraData@@UAEPAVNiObject@@AAVNiCloningProcess@@@Z` | M | NiPSysEmitterPlanarAngleCtlr::CreateClone |
| 1b7c50 | close | `?CreateObject@NiSequenceStreamHelper@@SAPAVNiObject@@XZ` | M | NiPSysEmitterPlanarAngleCtlr::CreateObject |
| 1b7d00 | close | `?CreateClone@NiVertWeightsExtraData@@UAEPAVNiObject@@AAVNiCloningProcess@@@Z` | M | NiPSysEmitterLifeSpanCtlr::CreateClone |
| 1b7d50 | close | `?CreateObject@NiSequenceStreamHelper@@SAPAVNiObject@@XZ` | M | NiPSysEmitterLifeSpanCtlr::CreateObject |
| 1b7e00 | close | `?CreateClone@NiVertWeightsExtraData@@UAEPAVNiObject@@AAVNiCloningProcess@@@Z` | M | NiPSysEmitterInitialRadiusCtlr::CreateClone |
| 1b7e50 | close | `?CreateObject@NiSequenceStreamHelper@@SAPAVNiObject@@XZ` | M | NiPSysEmitterInitialRadiusCtlr::CreateObject |
| 1b7f60 | close | `?CreateClone@NiVertWeightsExtraData@@UAEPAVNiObject@@AAVNiCloningProcess@@@Z` | M | NiPSysEmitterDeclinationCtlr::CreateClone |
| 1b7fb0 | close | `?CreateObject@NiSequenceStreamHelper@@SAPAVNiObject@@XZ` | M | NiPSysEmitterDeclinationCtlr::CreateObject |
| 1b8570 | close | `?CreateObject@NiUVData@@SAPAVNiObject@@XZ` | M | is NiPSysDragModifier::CreateObject (push 0x38), byte-exact |
| 1b9e90 | close | `??_GNSBLoader@@QAEPAXI@Z` | M | deleting destructor in the NiPSysColorModifier / NiPSysColliderManager vtables; not compared to its own symbol |
| 1bb410 | shifted | `?SetActiveVertexCount@NiMeshPSysData@@UAEXG@Z` | A |  |
| 1bb5c0 | shifted | `?RemoveParticle@NiMeshPSysData@@UAEXG@Z` | A |  |
| 1bb920 | shifted | `?UpdatePropertiesDownward@NiMeshParticleSystem@@UAEXPAVNiPropertyState@@@Z` | A |  |
| 1bb950 | shifted | `?UpdateEffectsDownward@NiMeshParticleSystem@@UAEXPAVNiDynamicEffectState@@@Z` | A |  |
| 1bb980 | shifted | `?Display@NiMeshParticleSystem@@UAEXPAVNiCamera@@@Z` | A |  |
| 1bbbe0 | shifted | `?PurgeRendererData@NiMeshParticleSystem@@UAEXPAVNiRenderer@@@Z` | A |  |
| 1c0210 | close | `?InitToDefault@NiDX8Renderer@@IAEXXZ` | D | InitToDefault: +0x140 offsets, plus rep stosd 0x4c dwords at 0x644 (the new D3DCAPS9) |
| 1c0650 | close | `?CreateDirect3D9@NiDX9Renderer@@KAHXZ` | C | push 0x1f -> push 0x20: D3D_SDK_VERSION 31 -> 32 |
| 1c11d0 | close | `?SetModelTransform@NiDX9Renderer@@QAEXABVNiTransform@@_N@Z` | D |  |
| 1c1290 | close | `?SetSkinnedModelTransforms@NiDX9Renderer@@QAEXPBVNiSkinInstance@@PBVPartition@NiSkinPartition@@ABVNiTransform@@@Z` | D |  |
| 1c1700 | shifted | `?PurgeAllD3DShaders@NiDX8Renderer@@UAEXXZ` | D |  |
| 1c1730 | shifted | `?PackGeometryBuffer@NiDX8Renderer@@QAE_NPAVNiGeometryBufferData@@PAVNiGeometryData@@PAVNiSkinInstance@@PAVNiD3DShaderDeclaration@@PAVNiRendererExtraData@@_N@Z` | E |  |
| 1c1a50 | shifted | `?PackSkinnedGeometryBuffer@NiDX8Renderer@@QAE_NPAVNiGeometryBufferData@@PAVNiGeometryData@@PBVNiSkinInstance@@PAVPartition@NiSkinPartition@@PAVNiD3DShaderDeclaration@@PAVNiRendererExtraData@@_N@Z` | E |  |
| 1c1cd0 | shifted | `?PackScreenPolyGeomBuffer@NiDX8Renderer@@IAEXPAVNiScreenPolygon@@MM@Z` | E | also 0x800000/0x7fffff constants flagged only by the diff masking |
| 1c28d0 | shifted | `?PerformPrecache@NiDX8Renderer@@QAEXXZ` | E |  |
| 1c3770 | close | `?RenderLines@NiDX9Renderer@@UAEXPAVNiLines@@@Z` | D |  |
| 1c3dc0 | close | `?EndBatch@NiDX9Renderer@@UAEXXZ` | D+E |  |
| 1c4080 | close | `?AddToBatch@NiDX8Renderer@@IAEXPAVNiGeometry@@@Z` | D |  |
| 1c4450 | close | `?DrawSkinnedPrimitive@NiDX9Renderer@@QAEXPAVNiGeometry@@PAVNiGeometryData@@PBVNiSkinInstance@@ABVNiTransform@@ABVNiBound@@@Z` | D+E |  |
| 1c4710 | shifted | `?RegisterD3DShader@NiDX8Renderer@@UAEXPAVNiD3DShaderInterface@@@Z` | D |  |
| 1c4760 | close | `?PackScreenTextureBuffers@NiDX8Renderer@@IAEXPAVNiScreenTexture@@G@Z` | D+E | screen-texture members 0x740.. -> 0x880.., GBD fields +4 |
| 1c4c90 | shifted | `?PrePackGeometryBuffer@NiDX8Renderer@@IAE_NPAVNiGeometry@@PAVNiGeometryData@@GPBG2GIPAXPAVNiD3DShaderDeclaration@@PAVNiRendererExtraData@@@Z` | E |  |
| 1c4db0 | shifted | `?PrePackSkinnedGeometryBuffer@NiDX8Renderer@@IAE_NPAVNiGeometry@@PAVNiGeometryData@@PAVNiSkinInstance@@IPAXPAVNiD3DShaderDeclaration@@PAVNiRendererExtraData@@II@Z` | E |  |
| 1c5530 | close | `??0NiDX8Renderer@@IAE@XZ` | D | ctor: new smart pointer at 0x608 zeroed, m_kD3DShaders moves 0x608 -> 0x60c |
| 1c5ca0 | close | `?RenderScreenPoly@NiDX9Renderer@@UAEXPAVNiScreenPolygon@@@Z` | D |  |
| 1c5de0 | shifted | `?ReleaseD3DShader@NiDX8Renderer@@UAEXPAVNiD3DShaderInterface@@@Z` | D |  |
| 1c5e10 | shifted | `?PurgeD3DShader@NiDX8Renderer@@UAEXPAVNiD3DShaderInterface@@@Z` | D |  |
| 1c64b0 | shifted | `?Recreate@NiDX9Renderer@@QAE_NXZ` | D |  |
| 1c6be0 | close | `?BeginPaint@NiDX9Renderer@@UAEXXZ` | D |  |
| 1c7220 | shifted | `?Pack_DropInFields@NiD3DShaderDeclaration@@SAIAAVPackingParameters@1@@Z` | F |  |
| 1c73d0 | shifted | `?Pack_FloatToFloat@NiD3DShaderDeclaration@@SAIAAVPackingParameters@1@@Z` | F |  |
| 1c7a40 | shifted | `?Pack_LongToUByteColor@NiD3DShaderDeclaration@@SAIAAVPackingParameters@1@@Z` | F |  |
| 1c7a70 | shifted | `?Pack_ShortToUByteColor@NiD3DShaderDeclaration@@SAIAAVPackingParameters@1@@Z` | F |  |
| 1c7b20 | shifted | `?Pack_ShortToUByteColor@NiD3DShaderDeclaration@@SAIAAVPackingParameters@1@@Z` | F |  |
| 1c7bd0 | shifted | `?Pack_ByteToUByteColor@NiD3DShaderDeclaration@@SAIAAVPackingParameters@1@@Z` | F |  |
| 1c7ca0 | shifted | `?Pack_UnsignedByteToUByteColor@NiD3DShaderDeclaration@@SAIAAVPackingParameters@1@@Z` | F |  |
| 1c81a0 | shifted | `?Pack_FloatToUByteColor@NiD3DShaderDeclaration@@SAIAAVPackingParameters@1@@Z` | F |  |
| 1cf870 | shifted | `?Update@LightEntry@NiDX8LightManager@@QAE_NABVNiLight@@@Z` | A |  |
| 1cfbd0 | shifted | `?UpdateLights@NiDX9LightManager@@IAEXPBVNiDynamicEffectState@@@Z` | A |  |
| 1d29c0 | close | `?PackWorldParallelEffect@NiD3DDefaultShader@@IAEXABVNiMatrix3@@ABVNiPoint3@@PAVNiD3DTextureStage@@@Z` | D |  |
| 1d2b40 | close | `?PackWorldPerspectiveEffect@NiD3DDefaultShader@@IAEXABVNiMatrix3@@ABVNiPoint3@@PAVNiD3DTextureStage@@@Z` | D |  |
| 1d2cd0 | close | `?PackWorldSphereEffect@NiD3DDefaultShader@@IAEXABVNiMatrix3@@ABVNiPoint3@@PAVNiD3DTextureStage@@@Z` | D |  |
| 1d2e10 | close | `?PackSpecularCubeEffect@NiD3DDefaultShader@@IAEXABVNiMatrix3@@ABVNiPoint3@@PAVNiD3DTextureStage@@@Z` | D |  |
| 1d2f50 | close | `?PackDiffuseCubeEffect@NiD3DDefaultShader@@IAEXABVNiMatrix3@@ABVNiPoint3@@PAVNiD3DTextureStage@@@Z` | D |  |
| 1d3810 | close | `?AddClipperStage@NiD3DDefaultShader@@IAEPAVNiD3DTextureStage@@PBVNiTextureEffect@@@Z` | D |  |
| 1d53a0 | shifted | `?UpdatePipeline@NiD3DDefaultShader@@UAEIPAVNiGeometry@@PBVNiSkinInstance@@PAVNiGeometryBufferData@@PBVNiPropertyState@@PBVNiDynamicEffectState@@ABVNiTransform@@ABVNiBound@@@Z` | B | this->ResetPasses() +0x58 -> +0x5c |
| 1d68d0 | close | `?Pack_FloatToShort@NiD3DShaderDeclaration@@SAIAAVPackingParameters@1@@Z` | F |  |
| 1d6b70 | close | `?Pack_ShortToShort@NiD3DShaderDeclaration@@SAIAAVPackingParameters@1@@Z` | F |  |
| 1d6c50 | close | `?Pack_UnsignedShortToShort@NiD3DShaderDeclaration@@SAIAAVPackingParameters@1@@Z` | F |  |
| 1d6ef0 | shifted | `?Pack_FloatToUnsignedByte@NiD3DShaderDeclaration@@SAIAAVPackingParameters@1@@Z` | F |  |
| 1d6fe0 | shifted | `?Pack_LongToUnsignedByte@NiD3DShaderDeclaration@@SAIAAVPackingParameters@1@@Z` | F |  |
| 1d70b0 | shifted | `?Pack_LongToUnsignedByte@NiD3DShaderDeclaration@@SAIAAVPackingParameters@1@@Z` | F |  |
| 1d7180 | shifted | `?Pack_ShortToUnsignedByte@NiD3DShaderDeclaration@@SAIAAVPackingParameters@1@@Z` | F |  |
| 1d7250 | shifted | `?Pack_ShortToUnsignedByte@NiD3DShaderDeclaration@@SAIAAVPackingParameters@1@@Z` | F |  |
| 1d7320 | shifted | `?Pack_ByteToUnsignedByte@NiD3DShaderDeclaration@@SAIAAVPackingParameters@1@@Z` | F |  |
| 1d73f0 | shifted | `?Pack_UnsignedByteToUnsignedByte@NiD3DShaderDeclaration@@SAIAAVPackingParameters@1@@Z` | F |  |
| 1d93b0 | shifted | `?AddObject@NiUnsharedGeometryGroup@@UAEXPAVNiGeometryData@@PAVNiSkinInstance@@PAVPartition@NiSkinPartition@@I@Z` | E | new NiGeometryBufferData: 0x44 -> 0x48; m_eType 0x30 -> 0x34 |
| 1d9f00 | shifted | `?AddObject@NiDynamicGeometryGroup@@UAEXPAVNiGeometryData@@PAVNiSkinInstance@@PAVPartition@NiSkinPartition@@I@Z` | E | same as 1d93b0 |
| 1e1450 | close | `?HandleLostDevice@NiD3DXEffectFile@@QAEXXZ` | C | OnLostDevice -> +0x11c |
| 1e1470 | close | `?HandleLostDevice@NiD3DXEffectFile@@QAEXXZ` | C | OnResetDevice -> +0x120 |
| 1e1ca0 | close | `?DestroyRendererData@NiD3DXEffectFile@@QAEXXZ` | C | SetStateManager +0x118 -> +0x124 |
| 1e4850 | close | `?GetD3DShader@NiD3DXEffectTechnique@@QAEPAVNiD3DXEffectShader@@PAVNiDX9Renderer@@@Z` | C | ValidateTechnique +0xf4 -> +0xf8 |
| 1e4a80 | close | `?IsParameterUsed@NiD3DXEffectParser@@SA_NPAXPBD1@Z` | C | IsParameterUsed +0xfc -> +0x100 |
| 1e6e70 | shifted | `?PreProcessPipeline@NiD3DXEffectShader@@UAEIPAVNiGeometry@@PBVNiSkinInstance@@PAVNiGeometryBufferData@@PBVNiPropertyState@@PBVNiDynamicEffectState@@ABVNiTransform@@ABVNiBound@@@Z` | C | SetTechnique +0xec -> +0xf0 |
| 1e7000 | close | `?FirstPass@NiD3DXEffectShader@@UAEIXZ` | C | Begin +0x100 -> +0x104, End +0x108 -> +0x114 |
| 1e73b0 | shifted | `?SetupShaderPrograms@NiD3DXEffectShader@@UAEIPAVNiGeometry@@PBVNiSkinInstance@@PBVPartition@NiSkinPartition@@PAVNiGeometryBufferData@@PBVNiPropertyState@@PBVNiDynamicEffectState@@ABVNiTransform@@ABVNiBound@@@Z` | C | Pass(i) at +0x104 -> BeginPass(i) at +0x108 |
| 1e8f90 | shifted | `?SetupVersionInfo@NSBShader@@IAEXPAVNiDX8Renderer@@AAVVersionInfo@1@@Z` | D | m_kShaderLibraryVersion 0x618 -> 0x61c |
| 1fbd85 | close | `??0NSFTextFile@@QAE@XZ` | U | 13-byte fragment (zeroes 3 dwords; SDK pairing zeroes 4); not identified |
| 24d12e | close | `??_ESAnimation@D3DXAnimation@@QAEPAXI@Z` | M |  |
| 2b6a00 | close | `?SetupDefinedConstantValue@NiD3DSCM_Vertex@@IAEIIPAVNiD3DShaderConstantMapEntry@@PAVNiGeometry@@PBVNiSkinInstance@@PBVNiPropertyState@@ABVNiTransform@@ABVNiBound@@@Z` | D | renderer matrices 0x640/0x680/0x6c0 -> 0x780/0x7c0/0x800 |
| 2be7e0 | close | (unnamed section) | G |  |
| 2beb10 | close | (unnamed section) | G |  |
| 2beb40 | close | (unnamed section) | G |  |
| 2beb70 | close | (unnamed section) | G |  |
| 2beba0 | close | (unnamed section) | G |  |
| 2bebd0 | close | (unnamed section) | G |  |
| 2becc0 | close | (unnamed section) | G |  |
| 2becf0 | close | (unnamed section) | G |  |
| 2bed70 | close | (unnamed section) | G |  |
| 2bf410 | close | (unnamed section) | G |  |
| 2bf440 | close | (unnamed section) | G |  |
| 2bf750 | close | (unnamed section) | G |  |

How sure: every A row is a `call`/`jmp` through a register-relative vtable slot whose displacement is the SDK's + 4
at an SDK slot >= 19, and nothing else differs (read in the diff); the receiver class was checked against the
vtables for the node, geometry, particle and NiCamera rows and is inferred from the offset for the light-manager,
accumulator, dynamic-effect-state and particle-controller rows (only the two families of changes 1 and 3 have
shifted slots, and +0x58 or higher on a shader would be B). The M rows marked "byte-exact" were compared with their
own SDK symbol; the unmarked M rows are byte-exact against some SDK section (`exactany.py`), symbol not checked.

## Origin: Firaxis or a later NDL drop?

Not established. Changes 4 (partly), 5 (caps) and 8 (`RegisterPackingFunction`) exist in 1.2.2 in a similar form;
changes 1, 3, 6, 7, the packing member and the white texture do not, and where 1.2.2 has the feature it is laid out
or implemented differently. The engine is therefore either a 1.1.x revision newer than the eval SDK with Firaxis
edits on top, or Firaxis backporting; the image does not say which. The file format string is
"Gamebryo File Format, Version 10.1.0.0" (also the eval SDK's).

## Not established

1. ~~Who sets the flag (change 6) and the start index (change 7)~~: settled 2026-11-13, nobody for the flag, only
   FTerrainTriShape (always 0) for the index (sections 6, 7).
2. ~~Whether dropping the accumulation matters~~: settled, no drawn geometry has more than one strip array (section 7).
2a. Of the "related" list below, re-read on 2026-11-13: 0x1BED60 (change 10), 0x1CEC10 (change 11), 0x1C8860
   (`ResolveShaderFileName`, port.patch), 0x1BF9E0 (`SetD3DFilterMode`, port.patch), 0x1CA9E0 (change 5's +0x140
   offsets only), 0x1D6280 (SDM shutdown: an extra out-of-line call, otherwise the same stores), 0x1EAFA0
   (`ProcessVertexMapEntry`: the global's attribute type comes from an out-of-line `GetAttributeType(flags)`
   (0x5DE0C0, presumably what the ten 41-byte lookups at 0x1DE120.. are) instead of the inlined table; register
   allocation otherwise; not read to the end). Still not read: 0x1DEA30..0x1DEEB0 (HLSL constant setters: the
   game's programs are assembly, so unused), 0x1DFAF0, 0x1E9330, 0x1EABE0, 0x1EC630, 0x1ED2B0, 0x1E6680, and the
   NiCollision / NiMain rows.
3. In `RenderPoints` the SDK stores a pointer into `m_pusArrayLengths` (0x3C) and the image into 0x44 (where the
   +4 rule puts `m_pusIndexArray`); either the call changed or the member order differs. Not resolved.
4. The rest of change 2: 0xDAFC0 (the rotation product) not read; equivalence with `NiTransform::operator*` is
   inferred.
5. The 74 "related" engine functions not read individually (list under question 4), in particular 0x19CE10
   (NiCollision, 6 KB), 0x1CA9E0, 0x1E6680, the HLSL constant setters and the NSB destructors. They may hold
   further code changes; the layout changes above explain some of them.
6. 0x16B980 (`NiTCBPosKey::FillDerivedVals`): one `fadd` with swapped operands; behaviour-neutral (IEEE addition
   commutes), cause unknown. 0x1FBD85 not identified.
7. The 10 lookups at 0x1DE120..0x1DF830 and 0x1D6210 ("none"), and the two vtables named NiObject at 0x2C7690 and
   0x2C7880.
8. `NiTextureAccumulator` / `NiBackToFrontAccumulator` `CreateObject` are not in the image byte for byte; not
   looked for further.
9. Naming disagreements in `vtcheck.py` that I take to be identical-code folding, not checked: NiBillboardNode
   slot 24 named `WriteToStream`, NiDX9Renderer slot 51 `RenderShape` vs `RenderTristrips`, `??_G` where the SDK
   table names `??_E` (about 40 classes).
10. Parameter names and the exact declaration of the new virtuals and members are proposals; the image fixes only
    position, signature and behaviour.
