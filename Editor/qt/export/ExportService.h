#pragma once
#include "Tools/packaging/GamePackage.h"
#include "Engine/authoring/AuthoringSession.h"
#include <vector>
namespace e999 {
struct ExportReport { std::size_t files=0;std::uint64_t bytes=0; };
// NVIDIA runtimes a game needs, judged from its Ruby scripts (comments ignored).
struct RuntimeUse { bool nrc=false, dlss=true, rayReconstruction=true, frameGeneration=false; };
class ExportService {
public:
 static ExportReport Game(const std::filesystem::path& runtime,const std::filesystem::path& project,const std::filesystem::path& output,const package::Progress& progress={});
 static ExportReport EditorKit(const std::filesystem::path& runtime,const std::filesystem::path& output,const package::Progress& progress={});
 // Single-file per-user installer: EditorSetup.exe stub + the editor kit package.
 static ExportReport EditorInstaller(const std::filesystem::path& runtime,const std::filesystem::path& output,const package::Progress& progress={});
 static ExportReport EditorZip(const std::filesystem::path& runtime,const std::filesystem::path& output,const package::Progress& progress={});
 static RuntimeUse UsedRuntimes(const std::string& scripts);
 // Cooks missing / stale BC7 companions of every texture the project uses; returns how many were cooked.
 static unsigned CookTextures(const std::filesystem::path& root,const std::vector<AuthoringObject>& objects);
};
}
