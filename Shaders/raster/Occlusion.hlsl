// Opaque-pass occlusion culling against this frame's depth prepass (D3D12OcclusionCull).
// The prepass depth is the final opaque depth, so a draw whose screen box lies behind it everywhere draws no
// pixel in the opaque pass: culling it changes nothing on screen (no popping, no history).
//
// HiZCS: max (farthest) depth of every TileSize x TileSize pixel tile into a buffer.
// CullCS: per indirect command, its screen box (pixels) and nearest depth from the CPU; visible commands are
// copied, in order of arrival, to the output argument buffer and counted for ExecuteIndirect.

static const uint TileSize = 8;
static const uint MaxTiles = 48; // boxes wider or taller than this many tiles are kept without a test

cbuffer CullConstants : register(b0)
{
    uint commandOffset;   // first command (CullCS)
    uint commandCount;    // commands in this batch (CullCS)
    uint countSlot;       // count buffer slot (CullCS)
    uint tilesX, tilesY;  // HiZ size in tiles
    uint width, height;   // depth size in pixels
    uint countSlots;      // slots HiZCS clears
};

Texture2D<float> sceneDepth : register(t0);
ByteAddressBuffer commands : register(t1);
StructuredBuffer<float4> bounds : register(t2); // 2 per command: (x0, y0, x1, y1) pixels; (near z, always visible, 0, 0)
RWStructuredBuffer<float> tiles : register(u0);
RWByteAddressBuffer visibleCommands : register(u1);
RWByteAddressBuffer counts : register(u2);

[numthreads(8, 8, 1)]
void HiZCS(uint3 id : SV_DispatchThreadID)
{
    if (id.x == 0 && id.y == 0)
        for (uint slot = 0; slot < countSlots; ++slot) counts.Store(slot * 4, 0);
    if (id.x >= tilesX || id.y >= tilesY) return;
    const uint2 origin = id.xy * TileSize;
    const uint2 last = min(origin + TileSize, uint2(width, height));
    float farthest = 0;
    for (uint y = origin.y; y < last.y; ++y)
        for (uint x = origin.x; x < last.x; ++x)
            farthest = max(farthest, sceneDepth.Load(int3(x, y, 0)));
    tiles[id.y * tilesX + id.x] = farthest;
}

[numthreads(64, 1, 1)]
void CullCS(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= commandCount) return;
    const uint command = commandOffset + id.x;
    const float4 box = bounds[command * 2];
    const float4 depth = bounds[command * 2 + 1];
    bool visible = depth.y > 0;
    if (!visible)
    {
        // Every pixel centre the box can cover lies inside its screen rectangle (same jittered matrix as the raster).
        const int2 low = clamp(int2(floor(box.xy / TileSize)), 0, int2(tilesX, tilesY) - 1);
        const int2 high = clamp(int2(floor(box.zw / TileSize)), 0, int2(tilesX, tilesY) - 1);
        if (any(high - low >= int(MaxTiles))) visible = true;
        else
        {
            float farthest = 0;
            for (int y = low.y; y <= high.y; ++y)
                for (int x = low.x; x <= high.x; ++x)
                    farthest = max(farthest, tiles[y * tilesX + x]);
            // A face on the box itself (a cube's front) writes the box's own nearest depth, which the CPU and the
            // rasterizer round differently: compare with a slack of 1e-4 of the distance (1 - z grows ~ 1 / distance).
            visible = 1 - depth.x >= (1 - farthest) * (1 - 1e-4) - 1e-7;
        }
    }
    if (!visible) return;
    uint slot;
    counts.InterlockedAdd(countSlot * 4, 1, slot);
    const uint source = command * 96, target = (commandOffset + slot) * 96;
    [unroll] for (uint i = 0; i < 96; i += 16)
        visibleCommands.Store4(target + i, commands.Load4(source + i));
}
