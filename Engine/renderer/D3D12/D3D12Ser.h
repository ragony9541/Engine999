#pragma once
#include <d3d12.h>
#include <wrl/client.h>
#include <array>
#include <cstdint>
namespace e999 {
// Optional RayGeneration path; the ordinary inline-ray compute renderer is retained.
class D3D12Ser {
public:
    D3D12Ser(ID3D12Device*,ID3DBlob* baseRoot,bool omm=false);
    static bool Supported(ID3D12Device*);
    ID3D12RootSignature* Root()const{return m_Root.Get();}
    void Record(ID3D12GraphicsCommandList*,unsigned variant,D3D12_GPU_DESCRIPTOR_HANDLE extension,UINT width,UINT height);
    std::uint64_t Dispatches()const{return m_Dispatches;}
private:
    bool m_Omm=false;
    void Load(unsigned variant);
    Microsoft::WRL::ComPtr<ID3D12Device5> m_Device;
    Microsoft::WRL::ComPtr<ID3D12RootSignature> m_Root;
    std::array<Microsoft::WRL::ComPtr<ID3D12StateObject>,3> m_States;
    std::array<Microsoft::WRL::ComPtr<ID3D12Resource>,3> m_Records;
    std::uint64_t m_Dispatches=0;
    UINT m_ExtensionRoot=0;
};
}
