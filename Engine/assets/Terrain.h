#pragma once
#include "E999File.h"
#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>
namespace e999 {
// Heightmap terrain (B-4). A text .e999terrain descriptor names a grayscale heightmap
// (8/16-bit PNG/TIFF/BMP via WIC, square little-endian .r16/.raw, or float EXR 0..1) and up to four layers
// blended by an RGBA splat map. E999File::Load turns it into a chunked model, so the editor,
// bounds, rendering and export treat it like any model; physics uses a PxHeightField.
// Paths are relative to the descriptor (forward slashes, no "..").
struct TerrainLayer {std::string albedo,normal;float meters=8,roughness=.85f;};
struct TerrainDescription {
 std::string heightmap,splat;std::vector<TerrainLayer> layers;
 float sizeX=256,sizeZ=256,height=40;unsigned chunk=64;
 static constexpr unsigned MaxLayers=4,MaxSamples=4097;
};
// Samples are quantized 0..32767 (the PhysX heightfield range) and shared by render and collision.
// Row r runs along +X, column c along +Z; image pixel (x,y) maps to row x, column height-1-y.
struct TerrainData {
 TerrainDescription description;unsigned rows=0,columns=0;std::vector<std::int16_t> samples;
 float HeightScale()const{return description.height/32767.f;}
 float RowSpacing()const{return description.sizeX/float(rows-1);}
 float ColumnSpacing()const{return description.sizeZ/float(columns-1);}
 float Sample(unsigned row,unsigned column)const{return float(samples[size_t(row)*columns+column])*HeightScale();}
 // Bilinear height in terrain-local space (origin at the centre, base at y=0).
 float HeightAt(float x,float z)const;
};
bool IsTerrainFile(const std::filesystem::path& path);
TerrainDescription ReadTerrainDescription(const std::filesystem::path& file);
void WriteTerrainDescription(const std::filesystem::path& file,const TerrainDescription& description);
// Cached by path and file times; safe to call from several threads.
std::shared_ptr<const TerrainData> LoadTerrain(const std::filesystem::path& file);
ModelAsset TerrainModel(const TerrainData& terrain);
}
