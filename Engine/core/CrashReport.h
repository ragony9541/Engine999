#pragma once
#include <filesystem>
#include <string>

struct ID3D12Device;

namespace e999::crash
{
    // %LOCALAPPDATA%/Engine999/Crashes. Created on demand.
    std::filesystem::path Folder();
    // Writes <application>-<time>.dmp on an unhandled SEH exception or std::terminate.
    void Install(const wchar_t* application);
    // D3D12 Device Removed Extended Data (auto-breadcrumbs + page faults). Must run before
    // the device is created. E999_DRED=0 disables it.
    void EnableDred();
    void RegisterDevice(ID3D12Device* device);
    // If the registered device was removed, writes the removal reason, the last GPU
    // breadcrumbs and page-fault allocations to a text report and returns its path.
    std::filesystem::path WriteDeviceRemovedReport();
    // Convenience for top-level catch blocks: appends the report path (if any) to a message.
    std::string Describe(const std::string& message);
}
