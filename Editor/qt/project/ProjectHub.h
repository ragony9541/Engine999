#pragma once
// Start-up project hub (shown when the editor starts without a project): a large window with a
// sidebar (Projects / New project / help links), the recent project list (search, open, show in
// Explorer, remove from list) and the template picker with name / location. Returns false when the
// window is closed; `project` is empty when the user picked the temporary test scene.
// `snapshot` (dev flag --save-hub <prefix>): saves both pages as <prefix>0.png / <prefix>1.png without showing them and returns false.
#include <QString>
#include <filesystem>
namespace e999 {
bool ShowProjectHub(std::filesystem::path& project,const QString& snapshot={});
}
