#include "CrashReport.h"
#include <windows.h>
#include <dbghelp.h>
#include <d3d12.h>
#include <wrl/client.h>
#include <atomic>
#include <exception>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace e999::crash
{
    namespace
    {
        std::wstring g_Application = L"Engine999";
        std::atomic<ID3D12Device*> g_Device{nullptr};

        std::wstring Stamp()
        {
            SYSTEMTIME t{}; GetLocalTime(&t);
            wchar_t text[64]{};
            swprintf_s(text, L"%04u%02u%02u-%02u%02u%02u-%u", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, GetCurrentProcessId());
            return text;
        }

        void WriteDump(EXCEPTION_POINTERS* exception)
        {
            std::error_code ignored;
            const auto path = Folder() / (g_Application + L"-" + Stamp() + L".dmp");
            HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file == INVALID_HANDLE_VALUE) return;
            MINIDUMP_EXCEPTION_INFORMATION info{GetCurrentThreadId(), exception, FALSE};
            MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), file,
                MINIDUMP_TYPE(MiniDumpWithThreadInfo | MiniDumpWithIndirectlyReferencedMemory | MiniDumpWithUnloadedModules),
                exception ? &info : nullptr, nullptr, nullptr);
            CloseHandle(file);
            WriteDeviceRemovedReport();
        }

        LONG WINAPI Unhandled(EXCEPTION_POINTERS* exception)
        {
            WriteDump(exception);
            return EXCEPTION_CONTINUE_SEARCH;
        }

        const char* BreadcrumbName(D3D12_AUTO_BREADCRUMB_OP op)
        {
            switch (op)
            {
            case D3D12_AUTO_BREADCRUMB_OP_DISPATCH: return "Dispatch";
            case D3D12_AUTO_BREADCRUMB_OP_DISPATCHRAYS: return "DispatchRays";
            case D3D12_AUTO_BREADCRUMB_OP_DRAWINSTANCED: return "DrawInstanced";
            case D3D12_AUTO_BREADCRUMB_OP_DRAWINDEXEDINSTANCED: return "DrawIndexedInstanced";
            case D3D12_AUTO_BREADCRUMB_OP_COPYBUFFERREGION: return "CopyBufferRegion";
            case D3D12_AUTO_BREADCRUMB_OP_COPYTEXTUREREGION: return "CopyTextureRegion";
            case D3D12_AUTO_BREADCRUMB_OP_RESOURCEBARRIER: return "ResourceBarrier";
            case D3D12_AUTO_BREADCRUMB_OP_BUILDRAYTRACINGACCELERATIONSTRUCTURE: return "BuildRaytracingAccelerationStructure";
            case D3D12_AUTO_BREADCRUMB_OP_EXECUTEINDIRECT: return "ExecuteIndirect";
            case D3D12_AUTO_BREADCRUMB_OP_CLEARUNORDEREDACCESSVIEW: return "ClearUnorderedAccessView";
            case D3D12_AUTO_BREADCRUMB_OP_SETPIPELINESTATE1: return "SetPipelineState1";
            default: return nullptr;
            }
        }
    }

    std::filesystem::path Folder()
    {
        wchar_t local[MAX_PATH]{};
        const DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);
        auto folder = (length && length < MAX_PATH ? std::filesystem::path(local) : std::filesystem::temp_directory_path()) / L"Engine999" / L"Crashes";
        std::error_code ignored;
        std::filesystem::create_directories(folder, ignored);
        return folder;
    }

    void Install(const wchar_t* application)
    {
        if (application && *application) g_Application = application;
        SetUnhandledExceptionFilter(Unhandled);
        std::set_terminate([] { WriteDump(nullptr); std::abort(); });
    }

    void EnableDred()
    {
        wchar_t value[8]{};
        if (GetEnvironmentVariableW(L"E999_DRED", value, 8) && value[0] == L'0') return;
        Microsoft::WRL::ComPtr<ID3D12DeviceRemovedExtendedDataSettings> settings;
        if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&settings))))
        {
            settings->SetAutoBreadcrumbsEnablement(D3D12_DRED_ENABLEMENT_FORCED_ON);
            settings->SetPageFaultEnablement(D3D12_DRED_ENABLEMENT_FORCED_ON);
        }
    }

    void RegisterDevice(ID3D12Device* device) { g_Device = device; }

    std::filesystem::path WriteDeviceRemovedReport()
    {
        ID3D12Device* device = g_Device.load();
        if (!device) return {};
        const HRESULT reason = device->GetDeviceRemovedReason();
        if (SUCCEEDED(reason)) return {};
        const auto path = Folder() / (g_Application + L"-" + Stamp() + L"-device-removed.txt");
        std::ofstream out(path);
        out << "Device removed reason: 0x" << std::hex << std::uppercase << unsigned(reason) << std::dec << "\n";
        Microsoft::WRL::ComPtr<ID3D12DeviceRemovedExtendedData> dred;
        if (FAILED(device->QueryInterface(IID_PPV_ARGS(&dred))))
        {
            out << "DRED unavailable (disabled with E999_DRED=0 or unsupported runtime).\n";
            return path;
        }
        D3D12_DRED_AUTO_BREADCRUMBS_OUTPUT breadcrumbs{};
        if (SUCCEEDED(dred->GetAutoBreadcrumbsOutput(&breadcrumbs)))
        {
            for (auto* node = breadcrumbs.pHeadAutoBreadcrumbNode; node; node = node->pNext)
            {
                const UINT count = node->BreadcrumbCount, completed = node->pLastBreadcrumbValue ? *node->pLastBreadcrumbValue : 0;
                if (completed >= count) continue; // this list finished on the GPU
                out << "\nIncomplete command list: " << (node->pCommandListDebugNameA ? node->pCommandListDebugNameA : "(unnamed)")
                    << " on queue " << (node->pCommandQueueDebugNameA ? node->pCommandQueueDebugNameA : "(unnamed)")
                    << " completed " << completed << "/" << count << "\n";
                for (UINT i = completed > 8 ? completed - 8 : 0; i < count && i < completed + 8; ++i)
                {
                    const char* name = BreadcrumbName(node->pCommandHistory[i]);
                    out << (i == completed ? "  >> " : "     ") << i << ": ";
                    if (name) out << name; else out << "op " << int(node->pCommandHistory[i]);
                    out << "\n";
                }
            }
        }
        D3D12_DRED_PAGE_FAULT_OUTPUT fault{};
        if (SUCCEEDED(dred->GetPageFaultAllocationOutput(&fault)) && fault.PageFaultVA)
        {
            out << "\nPage fault VA: 0x" << std::hex << fault.PageFaultVA << std::dec << "\n";
            for (auto* node = fault.pHeadExistingAllocationNode; node; node = node->pNext)
                out << "  existing allocation: " << (node->ObjectNameA ? node->ObjectNameA : "(unnamed)") << "\n";
            for (auto* node = fault.pHeadRecentFreedAllocationNode; node; node = node->pNext)
                out << "  recently freed: " << (node->ObjectNameA ? node->ObjectNameA : "(unnamed)") << "\n";
        }
        return path;
    }

    std::string Describe(const std::string& message)
    {
        const auto report = WriteDeviceRemovedReport();
        return report.empty() ? message : message + "\nGPU device removed; report: " + report.u8string();
    }
}
