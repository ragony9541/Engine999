#pragma once

#include <filesystem>
#include <string>

namespace e999
{
    class FileSystem
    {
    public:
        static bool Exists(const std::filesystem::path& path);

        static bool ReadText(
            const std::filesystem::path& path,
            std::string& outText
        );

        static bool WriteText(
            const std::filesystem::path& path,
            const std::string& text
        );
    };
}