#include "FileSystem.h"

#include <fstream>
#include <iterator>
#include <system_error>

namespace e999
{
    bool FileSystem::Exists(const std::filesystem::path& path)
    {
        std::error_code error;

        return std::filesystem::exists(path, error);
    }

    bool FileSystem::ReadText(
        const std::filesystem::path& path,
        std::string& outText
    )
    {
        outText.clear();

        std::ifstream file(path, std::ios::binary);

        if (!file.is_open())
        {
            return false;
        }

        std::string contents{
            std::istreambuf_iterator<char>(file),
            std::istreambuf_iterator<char>()
        };

        if (file.bad())
        {
            return false;
        }

        outText.swap(contents);
        return true;
    }

    bool FileSystem::WriteText(
        const std::filesystem::path& path,
        const std::string& text
    )
    {
        std::ofstream file(
            path,
            std::ios::binary | std::ios::trunc
        );

        if (!file.is_open())
        {
            return false;
        }

        file << text;

        file.close();

        return !file.fail();
    }
}