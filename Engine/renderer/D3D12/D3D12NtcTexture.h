#pragma once
#include "D3D12Device.h"
#include "Engine/assets/NtcAsset.h"
namespace e999 {
class D3D12CommandContext;
// Immutable on-sample inference resources. No decoded RGBA substitute is stored.
class D3D12NtcTexture {
public:
    D3D12NtcTexture(const D3D12Device&,D3D12CommandContext&,const NtcAsset&);
    ID3D12Resource* Latents()const{return m_Latents.Get();}
    ID3D12Resource* Weights()const{return m_Weights.Get();}
    ID3D12Resource* Constants()const{return m_Constants.Get();}
    D3D12_GPU_VIRTUAL_ADDRESS WeightsAddress()const{return m_Weights->GetGPUVirtualAddress();}
    D3D12_GPU_VIRTUAL_ADDRESS ConstantsAddress()const{return m_Constants->GetGPUVirtualAddress();}
    unsigned Width()const{return m_Width;}unsigned Height()const{return m_Height;}
    unsigned Mips()const{return m_Mips;}
    const std::vector<NtcChannelGroup>& ChannelGroups()const{return m_Channels;}
private:
    Microsoft::WRL::ComPtr<ID3D12Resource> m_Latents,m_Weights,m_Constants;
    unsigned m_Width=0,m_Height=0,m_Mips=0;
    std::vector<NtcChannelGroup> m_Channels;
};
}
