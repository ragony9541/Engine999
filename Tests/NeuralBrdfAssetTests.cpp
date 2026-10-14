#include "Engine/assets/NeuralBrdfAsset.h"
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <windows.h>
static void Need(bool condition,const char* message){if(!condition)throw std::runtime_error(message);}
int wmain(int argc,wchar_t** argv){try{
    Need(argc==2,"Pass the pinned RTXNS Disney network.");
    const std::filesystem::path fixture=argv[1];
    const auto model=e999::NeuralBrdfAsset::Load(fixture);
    Need(model.parameters.size()==6472&&model.layers[0].inputs==30&&model.layers[3].outputs==4,"Pinned neural model differs.");
    std::ifstream input(fixture,std::ios::binary|std::ios::ate);std::vector<char> original(static_cast<std::size_t>(input.tellg()));input.seekg(0);input.read(original.data(),original.size());
    const auto folder=std::filesystem::temp_directory_path()/(L"Engine999-NeuralBRDF-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
    std::filesystem::create_directory(folder);const auto path=folder/L"신경 재질.ns.bin";
    struct Cleanup{std::filesystem::path file,folder;~Cleanup(){std::error_code error;std::filesystem::remove(file,error);std::filesystem::remove(folder,error);}} cleanup{path,folder};
    auto write=[&](const std::vector<char>& bytes){std::ofstream out(path,std::ios::binary);out.write(bytes.data(),bytes.size());Need(bool(out),"Cannot write neural fixture.");};
    write(original);Need(e999::NeuralBrdfAsset::Load(path).parameters==model.parameters,"Unicode neural model differs.");
    auto reject=[&](std::vector<char> bytes){write(bytes);bool rejected=false;try{e999::NeuralBrdfAsset::Load(path);}catch(const std::exception&){rejected=true;}Need(rejected,"Malformed neural model accepted.");};
    auto bad=original;bad.pop_back();reject(bad);
    bad=original;bad[8]=31;reject(bad); // incompatible network input count
    bad=original;bad[288]=2;reject(bad); // device-specific layout is not portable
    bad=original;bad[56]=-1;bad[57]=-1;reject(bad); // weight offset outside payload
    bad=original;for(int i=60;i<64;++i)bad[i]=0;reject(bad); // bias overlaps weights
    bad=original;bad[304]=0;bad[305]=char(0x7c);reject(bad); // FP16 infinity
    std::cout<<"Neural BRDF portable model, Unicode, bounds, architecture, overlap and finite values passed.\n";return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
