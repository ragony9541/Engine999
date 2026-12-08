// Occlusion culling of the raster camera passes against depth (D3D12OcclusionCull).
//
// Depth prepass, two phases:
//   1. the commands whose object was visible in the opaque pass last frame (and deforming meshes) draw first;
//   2. HiZCS over that depth, then every other command is tested against it and drawn when not hidden.
// Phase 2 only removes draws lying behind depth already written this frame, so the prepass depth stays exact;
// last frame's list only decides what goes first.
// Opaque pass: the prepass depth is the final opaque depth, so a draw whose screen box lies behind it everywhere
// draws no pixel: culling it changes nothing on screen (no popping). It also records which objects were visible
// (frame number per object) for the next prepass.
//
// HiZCS: max (farthest) depth of every TileSize x TileSize pixel tile into a buffer.
// CullCS: per indirect command, its screen box (pixels) and nearest depth from the CPU; drawn commands are
// copied, in order of arrival, to the output argument buffer and counted for ExecuteIndirect.

static const uint TileSize = 8;
static const uint MaxTiles = 48; // boxes wider or taller than this many tiles are kept without a test

static const uint ModeTest = 0;      // opaque pass: depth test, records visible objects
static const uint ModePrevious = 1;  // prepass phase 1: objects visible last frame and deforming meshes
static const uint ModeRest = 2;      // prepass phase 2: the others, depth test
static const uint ModeShadow = 3;    // shadow map phase 2: depth test against the map's large casters, no record

cbuffer CullConstants : register(b0)
{
    uint commandOffset;   // first command (CullCS)
    uint commandCount;    // commands in this batch (CullCS)
    uint countSlot;       // count buffer slot (CullCS)
    uint tilesX, tilesY;  // HiZ size in tiles
    uint width, height;   // depth size in pixels
    uint countSlots;      // slots HiZCS / ClearCS clear
    uint mode;            // Mode* (CullCS)
    uint frame;           // frame number (CullCS): ModeTest writes it, the prepass phases look for frame - 1
};

Texture2D<float> sceneDepth : register(t0);
Texture2DArray<float> shadowDepth : register(t0, space1); // HiZArrayCS: the sun shadow array, slice = commandOffset
ByteAddressBuffer commands : register(t1);
// 2 per command: asfloat (x0, y0, x1, y1) pixels; (asfloat near z, always visible, object index, 0).
StructuredBuffer<uint4> bounds : register(t2);
RWStructuredBuffer<float> tiles : register(u0);
RWByteAddressBuffer visibleCommands : register(u1);
RWByteAddressBuffer counts : register(u2);
RWByteAddressBuffer objectFrames : register(u3); // per object: last frame the opaque pass found it visible

[numthreads(64, 1, 1)]
void ClearCS(uint3 id : SV_DispatchThreadID)
{
    if (id.x < countSlots) counts.Store(id.x * 4, 0);
}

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

// HiZArrayCS: the same over one slice of a depth array (shadow maps).
[numthreads(8, 8, 1)]
void HiZArrayCS(uint3 id : SV_DispatchThreadID)
{
    if (id.x == 0 && id.y == 0)
        for (uint slot = 0; slot < countSlots; ++slot) counts.Store(slot * 4, 0);
    if (id.x >= tilesX || id.y >= tilesY) return;
    const uint2 origin = id.xy * TileSize;
    const uint2 last = min(origin + TileSize, uint2(width, height));
    float farthest = 0;
    for (uint y = origin.y; y < last.y; ++y)
        for (uint x = origin.x; x < last.x; ++x)
            farthest = max(farthest, shadowDepth.Load(int4(x, y, commandOffset, 0)));
    tiles[id.y * tilesX + id.x] = farthest;
}

bool DepthVisible(float4 box, float nearest)
{
    // Every pixel centre the box can cover lies inside its screen rectangle (same jittered matrix as the raster).
    const int2 low = clamp(int2(floor(box.xy / TileSize)), 0, int2(tilesX, tilesY) - 1);
    const int2 high = clamp(int2(floor(box.zw / TileSize)), 0, int2(tilesX, tilesY) - 1);
    if (any(high - low >= int(MaxTiles))) return true;
    float farthest = 0;
    for (int y = low.y; y <= high.y; ++y)
        for (int x = low.x; x <= high.x; ++x)
            farthest = max(farthest, tiles[y * tilesX + x]);
    // A face on the box itself (a cube's front) writes the box's own nearest depth, which the CPU and the
    // rasterizer round differently: compare with a slack of 1e-4 of the distance (1 - z grows ~ 1 / distance).
    return 1 - nearest >= (1 - farthest) * (1 - 1e-4) - 1e-7;
}

[numthreads(64, 1, 1)]
void CullCS(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= commandCount) return;
    const uint command = commandOffset + id.x;
    const float4 box = asfloat(bounds[command * 2]);
    const uint4 info = bounds[command * 2 + 1];
    const bool keep = info.y != 0;
    bool visible;
    if (mode == ModePrevious) visible = keep || objectFrames.Load(info.z * 4) == frame - 1;
    else if (mode == ModeRest)
    {
        if (keep || objectFrames.Load(info.z * 4) == frame - 1) return; // drawn in phase 1
        visible = DepthVisible(box, asfloat(info.x));
    }
    else if (mode == ModeShadow) visible = keep || DepthVisible(box, asfloat(info.x));
    else
    {
        visible = keep || DepthVisible(box, asfloat(info.x));
        if (visible) objectFrames.Store(info.z * 4, frame);
    }
    if (!visible) return;
    uint slot;
    counts.InterlockedAdd(countSlot * 4, 1, slot);
    const uint source = command * 96, target = (commandOffset + slot) * 96;
    [unroll] for (uint i = 0; i < 96; i += 16)
        visibleCommands.Store4(target + i, commands.Load4(source + i));
}
