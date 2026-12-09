#pragma once
// 2D pipeline (V4): tilemap assets (.e999tilemap, text). A tilemap node (primitive 10) draws the grid with tile (0, 0)
// at the node origin, columns to +X and rows to -Y, each tile scale.x by scale.y world units.
//
//   E999TILEMAP 1
//   tileset "Sprites/tiles.png"     image under the project folder, cut into tile-sized cells (row-major indices)
//   tile 16 16                      cell size in pixels
//   size 20 12                      columns rows
//   solid 0 1 2 8-11                tile indices that collide (static boxes when the node has a Static body)
//   oneway 3                        optional: one-way platform tiles (stand on top; jump up through them from below
//                                   or walk in from the side). Needs CPU physics, which 2D scenes always use.
//   data                            rows top to bottom, one index per tile, -1 = empty
//   -1 -1 0 1 ...
#include <array>
#include <cstdint>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

namespace e999
{
    struct TilemapData
    {
        static constexpr unsigned MaxSide = 4096;
        std::string tileset;
        unsigned tileWidth = 16, tileHeight = 16, columns = 0, rows = 0;
        std::set<int> solid, oneWay; // a tile listed in both is one-way
        std::vector<int> tiles; // rows * columns, -1 empty
        int At(unsigned column, unsigned row) const { return column < columns && row < rows ? tiles[std::size_t(row) * columns + column] : -1; }
        bool Solid(unsigned column, unsigned row) const { const int t = At(column, row); return t >= 0 && solid.count(t) != 0 && oneWay.count(t) == 0; }
        bool OneWay(unsigned column, unsigned row) const { const int t = At(column, row); return t >= 0 && oneWay.count(t) != 0; }
        static TilemapData Parse(const std::string& text);
        static TilemapData Load(const std::filesystem::path& path);
        std::string Serialize() const;
        // Horizontal runs of solid (or, with oneWayTiles, one-way) tiles: {column, row, length}.
        std::vector<std::array<unsigned, 3>> SolidRuns(bool oneWayTiles = false) const;
    };
}
