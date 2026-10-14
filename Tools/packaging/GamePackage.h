#pragma once
#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace e999::package {
using Digest=std::array<unsigned char,32>;
struct Source { std::filesystem::path file; std::string name; };
struct Entry { std::string name; std::uint64_t size=0,offset=0; Digest hash{}; };
struct Index { std::filesystem::path file; std::uint64_t start=0,length=0; Digest hash{}; std::vector<Entry> entries; };
// Return false from progress to cancel. No destination is replaced until commit.
using Progress=std::function<bool(std::size_t,std::size_t,const std::string&)>;
void Build(const std::filesystem::path& launcher,const std::vector<Source>& files,const std::filesystem::path& destination,const Progress& progress={});
Index Read(const std::filesystem::path& package);
void Extract(const Index&,const std::filesystem::path& directory,const Progress& progress={});
std::string Hex(const Digest&);
bool SafeName(const std::string&);
std::wstring Wide(const std::string&);
std::string Utf8(const std::filesystem::path&);
}
