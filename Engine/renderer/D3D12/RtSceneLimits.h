#pragma once
// Shared CPU/shader descriptor layout. Keep register tokens in sync with capacities.
#define RT_MAX_OBJECTS 1024
#define RT_MAX_MESHES 256
#define RT_SRV_COUNT (2 * RT_MAX_MESHES + 4 * RT_MAX_OBJECTS)
#define RT_INDEX_REGISTER t258
#define RT_ALBEDO_REGISTER t514
#define RT_NORMAL_REGISTER t1538
#define RT_ROUGHNESS_REGISTER t2562
#define RT_METALLIC_REGISTER t3586
#define RT_EMISSIVE_REGISTER t4610
#define RT_NEIGHBOR_REGISTER t4611
#define RT_TRIANGLE_REGISTER t4612
#define RT_STRIDE_REGISTER t4613
#define RT_PREVIOUS_REGISTER t4614
// Local lights live in root-SRV structured buffers (current and previous frame).
#define RT_MAX_LIGHTS 1024
#define RT_LIGHT_REGISTER t4615
#define RT_PREVIOUS_LIGHT_REGISTER t4616
#define RT_LIGHT_SHADER_REGISTER (RT_SRV_COUNT + 7)
#define RT_PREVIOUS_LIGHT_SHADER_REGISTER (RT_SRV_COUNT + 8)

#define RT_DEFORMED_VERTEX_STRIDE 112
#define RT_UAV_COUNT 36
#define RT_NTC_TEXTURES (4 * RT_MAX_OBJECTS)
#define RT_NTC_HEAP_START (RT_SRV_COUNT + RT_UAV_COUNT + 1)

// ReGIR grid: 16^3 camera-centred cells. RTXDI's default of 512 lights per cell
// decorrelates neighbouring pixels; 8 made every pixel of a 4 m cell share the
// same candidates and the whole cell flickered from frame to frame.
#define RT_REGIR_CELLS (16 * 16 * 16)
#define RT_REGIR_LIGHTS_PER_CELL 512
#define RT_REGIR_SLOTS (RT_REGIR_CELLS * RT_REGIR_LIGHTS_PER_CELL)
