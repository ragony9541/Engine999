// World-space (engine metres) bounding box of Flow's exported smoke grid, padded by one voxel of
// the index space. Include after PNanoVDB.h with buffer 0 = smoke grid. False when the grid is
// empty (nothing simulated yet).
#ifndef E999_FLUID_VOLUME_BOUNDS_HLSLI
#define E999_FLUID_VOLUME_BOUNDS_HLSLI

bool FluidVolumeBounds(float metresPerFlowUnit, out float3 boundsMin, out float3 boundsMax)
{
    boundsMin = 0.f;
    boundsMax = 0.f;
    pnanovdb_grid_handle_t grid = { pnanovdb_address_null() };
    if (pnanovdb_grid_get_grid_type(0u, grid) != PNANOVDB_GRID_TYPE_FLOAT)
    {
        return false;
    }
    pnanovdb_root_handle_t root = pnanovdb_tree_get_root(0u, pnanovdb_grid_get_tree(0u, grid));
    const int3 indexMin = pnanovdb_root_get_bbox_min(0u, root);
    const int3 indexMax = pnanovdb_root_get_bbox_max(0u, root);
    if (any(indexMax < indexMin))
    {
        return false;
    }
    const float3 a = pnanovdb_grid_index_to_worldf(0u, grid, float3(indexMin) - 1.f) * metresPerFlowUnit;
    const float3 b = pnanovdb_grid_index_to_worldf(0u, grid, float3(indexMax) + 2.f) * metresPerFlowUnit;
    boundsMin = min(a, b);
    boundsMax = max(a, b);
    return all(boundsMax - boundsMin < 1.0e5f);
}

#endif
