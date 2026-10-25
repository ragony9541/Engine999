#pragma once
// Session log of the editor (a Windows GUI program without a console window): std::cout / std::cerr /
// std::clog and Qt messages are copied into %LOCALAPPDATA%/Engine999/Studio/Logs/NightNine-<time>.log
// (still also written to a redirected stdout / stderr, which tests read). The 20 newest logs are kept.
#include <QString>
namespace e999::studiolog {
void Start();
QString Path();
QString Folder();
}
