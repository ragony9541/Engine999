#pragma once
#include <chrono>
#include <filesystem>
#include <system_error>
#include <thread>

namespace e999
{
    // Renames freshly written files/folders. Antivirus and indexers briefly hold handles on new
    // files, so MoveFileEx fails with access-denied/sharing violations; retry for up to ~2 s.
    inline void RenameWithRetry(const std::filesystem::path& from, const std::filesystem::path& to)
    {
        for (int attempt = 0;; ++attempt)
        {
            std::error_code error;
            std::filesystem::rename(from, to, error);
            if (!error) return;
            const bool transient = error == std::errc::permission_denied || error.value() == 32 /*ERROR_SHARING_VIOLATION*/ || error.value() == 33 /*ERROR_LOCK_VIOLATION*/;
            if (!transient || attempt >= 40) throw std::filesystem::filesystem_error("rename", from, to, error);
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
    }
}
