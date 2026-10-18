#pragma once
// Shared CPU/shader descriptor layout. HLSL register() needs literal tokens, so
// the register numbers below are spelled out; D3D12RtRenderer.cpp static_asserts
// them against the capacities. Change both together.
//
// Space0 SRV table (root parameter 2, base t2):
//   vertices[RT_MAX_MESHES] | indices[RT_MAX_MESHES] | materialTextures[RT_MAX_TEXTURES]
// Material textures are a deduplicated scene texture table; objects carry four
// texture-table indices, so the object count no longer sizes any descriptor array.
#define RT_MAX_OBJECTS 65536
#define RT_MAX_MESHES 16384
#define RT_MAX_TEXTURES 16384
#define RT_SRV_COUNT (2 * RT_MAX_MESHES + RT_MAX_TEXTURES)
#define RT_INDEX_REGISTER t16386
#define RT_TEXTURE_REGISTER t32770
#define RT_EMISSIVE_REGISTER t49154
#define RT_NEIGHBOR_REGISTER t49155
#define RT_TRIANGLE_REGISTER t49156
#define RT_STRIDE_REGISTER t49157
#define RT_PREVIOUS_REGISTER t49158
// Literal forms of the tokens above, for the CPU-side consistency checks.
#define RT_INDEX_SLOT 16386
#define RT_TEXTURE_SLOT 32770
#define RT_EMISSIVE_SLOT 49154
#define RT_PREVIOUS_SLOT 49158
// Local lights live in root-SRV structured buffers (current and previous frame).
#define RT_MAX_LIGHTS 1024
#define RT_LIGHT_REGISTER t49159
#define RT_PREVIOUS_LIGHT_REGISTER t49160
#define RT_LIGHT_SLOT 49159
#define RT_LIGHT_SHADER_REGISTER (RT_SRV_COUNT + 7)
#define RT_PREVIOUS_LIGHT_SHADER_REGISTER (RT_SRV_COUNT + 8)
// Textured projector decals (C-7): root CBV b0, space7.
#define RT_MAX_DECALS 64
// The physical sky LUT (B-6) occupies the last material-texture slot.
#define RT_SKY_TEXTURE (RT_MAX_TEXTURES - 1)
// Object texture index meaning "no texture"; the shader also checks the flag bits.
#define RT_NO_TEXTURE 0xffffffffu

#define RT_DEFORMED_VERTEX_STRIDE 112
#define RT_UAV_COUNT 36
// NTC companions are indexed by the same material texture-table slot (space4).
#define RT_NTC_TEXTURES RT_MAX_TEXTURES
#define RT_NTC_WEIGHT_REGISTER t16384
#define RT_NTC_CONSTANT_REGISTER t32768
#define RT_NTC_WEIGHT_SLOT 16384
#define RT_NTC_CONSTANT_SLOT 32768
#define RT_NTC_HEAP_START (RT_SRV_COUNT + RT_UAV_COUNT + 1)
// NVIDIA Flow fluid volume (root parameter 28: t0 volume, t1 bounds/fire light, space8).
#define RT_FLUID_HEAP_START (RT_NTC_HEAP_START + 3 * RT_NTC_TEXTURES)
#define RT_HEAP_COUNT (RT_FLUID_HEAP_START + 2)

// ReGIR grid: 16^3 camera-centred cells. RTXDI's default of 512 lights per cell
// decorrelates neighbouring pixels; 8 made every pixel of a 4 m cell share the
// same candidates and the whole cell flickered from frame to frame.
#define RT_REGIR_CELLS (16 * 16 * 16)
#define RT_REGIR_LIGHTS_PER_CELL 512
#define RT_REGIR_SLOTS (RT_REGIR_CELLS * RT_REGIR_LIGHTS_PER_CELL)
