#pragma once
#include <d3d12.h>
#include <wrl/client.h>
#include <array>
#include <memory>
#include <cstdint>

namespace e999 {
// SDK details stay private so SDK-off builds and public graphics headers work.
class D3D12Nrc {
public:
    explicit D3D12Nrc(ID3D12Device*);
    ~D3D12Nrc();
    void Configure(unsigned width,unsigned height,unsigned bounces,float bounds,unsigned iterations);
    void Begin(ID3D12GraphicsCommandList*,unsigned slot,float threshold,float learningRate);
    void Bind(ID3D12GraphicsCommandList*,unsigned slot);
    void QueryAndTrain(ID3D12GraphicsCommandList*);
    void Reset(); // Calling context must drain first.
    void End(ID3D12CommandQueue*);
    unsigned TrainingWidth()const;
    unsigned TrainingHeight()const;
    ID3D12Resource* Counters()const;
    ID3D12Resource* QueryPaths()const;
    std::uint64_t Frames()const;
private:
    struct Impl;
    std::unique_ptr<Impl> m_Impl;
};
}
