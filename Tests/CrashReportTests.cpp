// Crash diagnostics: minidump on an unhandled exception (child process) and a DRED
// report after a deliberate D3D12 device removal.
#include "Engine/core/CrashReport.h"
#include "Engine/renderer/D3D12/D3D12Device.h"
#include <windows.h>
#include <d3d12.h>
#include <wrl/client.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
using namespace e999;
static void Need(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
static std::filesystem::file_time_type Newest(const std::wstring& extension){std::filesystem::file_time_type newest{};for(auto& entry:std::filesystem::directory_iterator(crash::Folder()))if(entry.path().extension()==extension&&entry.last_write_time()>newest)newest=entry.last_write_time();return newest;}
int wmain(int argc,wchar_t** argv){
    if(argc>1&&std::wstring(argv[1])==L"--crash"){crash::Install(L"CrashReportTests");volatile int* invalid=nullptr;*invalid=1;return 0;}
    try{
        // 1) Minidump from a crashing child process.
        const auto before=Newest(L".dmp");wchar_t self[MAX_PATH]{};GetModuleFileNameW(nullptr,self,MAX_PATH);std::wstring command=std::wstring(L"\"")+self+L"\" --crash";
        STARTUPINFOW startup{sizeof(startup)};PROCESS_INFORMATION process{};Need(CreateProcessW(self,command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&startup,&process),"Cannot start crashing child");
        WaitForSingleObject(process.hProcess,60000);DWORD code=0;GetExitCodeProcess(process.hProcess,&code);CloseHandle(process.hThread);CloseHandle(process.hProcess);
        Need(code!=0,"Crashing child exited cleanly");Need(Newest(L".dmp")>before,"No minidump was written for the crash");
        std::cout<<"Minidump written for crashing child (exit 0x"<<std::hex<<code<<std::dec<<").\n";
        // 2) DRED report after deliberate device removal.
        D3D12Device device;Microsoft::WRL::ComPtr<ID3D12DeviceRemovedExtendedData> dred;
        Need(SUCCEEDED(device.GetDevice()->QueryInterface(IID_PPV_ARGS(&dred))),"DRED is not enabled on the device");
        Need(crash::WriteDeviceRemovedReport().empty(),"Healthy device produced a removal report");
        Microsoft::WRL::ComPtr<ID3D12Device5> device5;Need(SUCCEEDED(device.GetDevice()->QueryInterface(IID_PPV_ARGS(&device5))),"ID3D12Device5 unavailable");
        device5->RemoveDevice();
        const auto report=crash::WriteDeviceRemovedReport();Need(!report.empty()&&std::filesystem::exists(report),"No device-removed report after RemoveDevice");
        std::ifstream in(report);std::string first;std::getline(in,first);Need(first.rfind("Device removed reason: 0x",0)==0,"Report lacks the removal reason");
        std::cout<<"DRED device-removed report: "<<report.u8string()<<"\nCrash dump and DRED report passed.\n";return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
