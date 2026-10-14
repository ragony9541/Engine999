#include "EditorApplication.h"
#include "StudioApplication.h"
#include <iostream>
#include <string>
int wmain(int argc,wchar_t** argv) {
 try { const std::wstring mode=argc>1?argv[1]:L"";if(mode==L"--smoke-test"||mode==L"--graphics") { e999::EditorApplication editor;return editor.Run(mode==L"--smoke-test"); } e999::StudioApplication studio;return studio.Run(mode==L"--studio-smoke",mode==L"--studio-smoke"?(argc>2?std::filesystem::path(argv[2]):std::filesystem::path{}):(mode.empty()?std::filesystem::path{}:std::filesystem::path(mode))); }
 catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
