#include "Tilemap.h"
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace e999
{
    TilemapData TilemapData::Parse(const std::string& text)
    {
        std::istringstream in(text);
        std::string word;
        unsigned version = 0;
        if (!(in >> word >> version) || word != "E999TILEMAP" || version != 1) throw std::runtime_error("Not an E999TILEMAP 1 file.");
        TilemapData map;
        bool sized = false, data = false;
        while (!data && in >> word)
        {
            if (word == "tileset") in >> std::quoted(map.tileset);
            else if (word == "tile") in >> map.tileWidth >> map.tileHeight;
            else if (word == "size") { in >> map.columns >> map.rows; sized = true; }
            else if (word == "solid" || word == "oneway")
            {
                auto& set = word == "solid" ? map.solid : map.oneWay;
                std::string line;
                std::getline(in, line);
                std::istringstream items(line);
                std::string item;
                while (items >> item)
                {
                    const auto dash = item.find('-', 1);
                    const int first = std::stoi(item.substr(0, dash)), last = dash == std::string::npos ? first : std::stoi(item.substr(dash + 1));
                    if (first < 0 || last < first || last - first > 65536) throw std::runtime_error("Tilemap " + word + " range is invalid: " + item);
                    for (int t = first; t <= last; ++t) set.insert(t);
                }
            }
            else if (word == "data") data = true;
            else throw std::runtime_error("Unknown tilemap line: " + word);
            if (!in) throw std::runtime_error("Tilemap line is incomplete: " + word);
        }
        if (!sized || !data) throw std::runtime_error("Tilemap needs size and data.");
        if (!map.columns || !map.rows || map.columns > MaxSide || map.rows > MaxSide) throw std::runtime_error("Tilemap size must be 1..4096 tiles on each side.");
        if (!map.tileWidth || !map.tileHeight || map.tileWidth > 4096 || map.tileHeight > 4096) throw std::runtime_error("Tilemap tile size must be 1..4096 pixels.");
        map.tiles.assign(std::size_t(map.columns) * map.rows, -1);
        for (auto& tile : map.tiles)
        {
            if (!(in >> tile)) throw std::runtime_error("Tilemap data has fewer tiles than columns x rows.");
            if (tile < -1 || tile > 1048575) throw std::runtime_error("Tilemap tile index must be -1..1048575.");
        }
        return map;
    }

    TilemapData TilemapData::Load(const std::filesystem::path& path)
    {
        std::ifstream file(path, std::ios::binary);
        if (!file) throw std::runtime_error("Cannot read tilemap " + path.u8string());
        std::ostringstream bytes;
        bytes << file.rdbuf();
        if (bytes.str().size() > 256ull * 1024 * 1024) throw std::runtime_error("Tilemap exceeds 256 MB.");
        return Parse(bytes.str());
    }

    std::string TilemapData::Serialize() const
    {
        std::ostringstream out;
        out << "E999TILEMAP 1\ntileset " << std::quoted(tileset) << "\ntile " << tileWidth << ' ' << tileHeight << "\nsize " << columns << ' ' << rows << "\nsolid";
        for (int t : solid) out << ' ' << t;
        if (!oneWay.empty())
        {
            out << "\noneway";
            for (int t : oneWay) out << ' ' << t;
        }
        out << "\ndata\n";
        for (unsigned r = 0; r < rows; ++r)
        {
            for (unsigned c = 0; c < columns; ++c) out << (c ? " " : "") << At(c, r);
            out << '\n';
        }
        return out.str();
    }

    std::vector<std::array<unsigned, 3>> TilemapData::SolidRuns(bool oneWayTiles) const
    {
        std::vector<std::array<unsigned, 3>> runs;
        const auto wanted = [&](unsigned c, unsigned r) { return oneWayTiles ? OneWay(c, r) : Solid(c, r); };
        for (unsigned r = 0; r < rows; ++r)
            for (unsigned c = 0; c < columns;)
            {
                if (!wanted(c, r)) { ++c; continue; }
                unsigned end = c;
                while (end < columns && wanted(end, r)) ++end;
                runs.push_back({c, r, end - c});
                c = end;
            }
        return runs;
    }
}
