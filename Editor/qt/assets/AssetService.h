#pragma once
#include <filesystem>
#include <string>
#include <vector>
namespace e999 {
struct ImportedAsset {std::string reference;std::vector<std::string> warnings;};
class AssetService {
public:
 static std::string EnsureBasicPlane(const std::filesystem::path&);
 static ImportedAsset Import(const std::filesystem::path& source,const std::filesystem::path& projectRoot);
 static ImportedAsset Reimport(const std::filesystem::path& source,const std::filesystem::path& root,const std::string& reference,bool keepEditedClips=true);
 static void Rename(const std::filesystem::path& root,const std::string& reference,const std::string& name);
};
}
