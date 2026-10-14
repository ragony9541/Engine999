#include "NeuralBrdfAsset.h"
#include <algorithm>
#include <fstream>
#include <stdexcept>
#include <utility>

namespace e999 {
NeuralBrdfAsset NeuralBrdfAsset::Load(const std::filesystem::path& path) {
    constexpr std::size_t headerBytes=304,maxBytes=65536;
    auto need=[](bool condition,const char* message){if(!condition)throw std::runtime_error(message);};
    std::ifstream file(path,std::ios::binary|std::ios::ate);
    need(bool(file),"Cannot open neural BRDF asset.");
    const auto size=file.tellg();
    need(size>=std::streamoff(headerBytes)&&size<=std::streamoff(maxBytes),"Invalid neural BRDF file size.");
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    file.seekg(0);file.read(reinterpret_cast<char*>(bytes.data()),bytes.size());
    need(bool(file),"Truncated neural BRDF asset.");
    auto u32=[&](std::size_t at){return std::uint32_t(bytes[at])|(std::uint32_t(bytes[at+1])<<8)|(std::uint32_t(bytes[at+2])<<16)|(std::uint32_t(bytes[at+3])<<24);};
    auto u64=[&](std::size_t at){return std::uint64_t(u32(at))|(std::uint64_t(u32(at+4))<<32);};
    need(u32(0)==0xA1C0DE01,"Unsupported neural BRDF format.");
    need(u32(4)==3&&u32(8)==30&&u32(12)==32&&u32(16)==4,"Unsupported neural BRDF architecture.");
    need(u32(20)==0&&u32(24)==0&&u32(288)==0,"Neural BRDF requires FP16 row-major parameters.");
    const auto dataBytes=u64(296);
    need(dataBytes==bytes.size()-headerBytes,"Invalid neural BRDF parameter size.");
    NeuralBrdfAsset result;
    std::vector<std::pair<std::uint64_t,std::uint64_t>> ranges;
    for(std::size_t i=0;i<result.layers.size();++i){
        const auto at=32+i*32;
        auto& layer=result.layers[i];
        layer={u32(at),u32(at+4),u32(at+24),u32(at+28)};
        need(layer.inputs==(i==0?30u:32u)&&layer.outputs==(i==3?4u:32u),"Neural BRDF layer dimensions disagree.");
        const std::uint64_t weightBytes=std::uint64_t(layer.inputs)*layer.outputs*2,biasBytes=std::uint64_t(layer.outputs)*2;
        need(u64(at+8)==weightBytes&&u64(at+16)==biasBytes,"Invalid neural BRDF layer size.");
        for(auto range:{std::pair<std::uint64_t,std::uint64_t>{layer.weightOffset,weightBytes},{layer.biasOffset,biasBytes}}){
            need(range.first%2==0&&range.first<=dataBytes&&range.second<=dataBytes-range.first,"Neural BRDF parameter range is outside the file.");
            ranges.emplace_back(range.first,range.first+range.second);
        }
    }
    std::sort(ranges.begin(),ranges.end());
    for(std::size_t i=1;i<ranges.size();++i)need(ranges[i-1].second<=ranges[i].first,"Overlapping neural BRDF parameters.");
    result.parameters.assign(bytes.begin()+headerBytes,bytes.end());
    for(const auto& range:ranges)for(auto at=range.first;at<range.second;at+=2){
        const auto half=std::uint16_t(result.parameters[at])|(std::uint16_t(result.parameters[at+1])<<8);
        need((half&0x7c00)!=0x7c00,"Nonfinite neural BRDF parameter.");
    }
    return result;
}
}
