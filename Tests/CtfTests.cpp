#include "Engine/renderer/D3D12/D3D12CommandContext.h"
#include "Engine/renderer/resources/Texture.h"
#include <d3d12sdklayers.h>
#include <d3dcompiler.h>
#include <array>
#include <cmath>
#include <iostream>
#include <stdexcept>
using Microsoft::WRL::ComPtr;
static void Check(HRESULT hr){if(FAILED(hr))throw std::runtime_error("CTF D3D12 operation failed");}
static void Need(bool value,const char* reason){if(!value)throw std::runtime_error(reason);}
int main(int argc,char** argv){try{
 Need(argc==2,"Pass the CTF fixture CSO path");
 ComPtr<ID3D12Debug> debug;Check(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)));debug->EnableDebugLayer();
 ComPtr<ID3D12Debug1> validation;Check(debug.As(&validation));validation->SetEnableGPUBasedValidation(true);
 e999::D3D12Device device;e999::D3D12CommandContext context(device);auto* gpu=device.GetDevice();
 ComPtr<ID3D12InfoQueue> messages;Check(gpu->QueryInterface(IID_PPV_ARGS(&messages)));
 std::vector<unsigned char> pixels(16*16*4),green(16*16*4);
 for(unsigned y=0;y<16;++y)for(unsigned x=0;x<16;++x){unsigned at=(y*16+x)*4;pixels[at]=static_cast<unsigned char>(x*17);pixels[at+1]=static_cast<unsigned char>(y*17);pixels[at+2]=0;pixels[at+3]=255;green[at]=0;green[at+1]=255;green[at+2]=0;green[at+3]=255;}
 e999::Texture a(device,context,16,16,pixels,e999::TextureColorSpace::Linear),b(device,context,16,16,green,e999::TextureColorSpace::Linear);a.EnableComputeRead(context);b.EnableComputeRead(context);
 D3D12_DESCRIPTOR_HEAP_DESC hd{};hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;hd.NumDescriptors=2;hd.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
 ComPtr<ID3D12DescriptorHeap> heap;Check(gpu->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&heap)));auto cpu=heap->GetCPUDescriptorHandleForHeapStart();
 for(auto* texture:{&a,&b}){D3D12_SHADER_RESOURCE_VIEW_DESC srv{};srv.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;srv.Format=texture->GetViewFormat();srv.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;srv.Texture2D.MipLevels=texture->GetMipCount();gpu->CreateShaderResourceView(texture->GetResource(),&srv,cpu);cpu.ptr+=gpu->GetDescriptorHandleIncrementSize(hd.Type);}
 D3D12_DESCRIPTOR_RANGE range{};range.RangeType=D3D12_DESCRIPTOR_RANGE_TYPE_SRV;range.NumDescriptors=2;
 D3D12_ROOT_PARAMETER parameters[3]{};parameters[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;parameters[0].DescriptorTable={1,&range};parameters[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_UAV;parameters[2].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;parameters[2].Constants={0,0,1};
 D3D12_STATIC_SAMPLER_DESC sampler{};sampler.Filter=D3D12_FILTER_MIN_MAG_MIP_LINEAR;sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D12_TEXTURE_ADDRESS_MODE_WRAP;sampler.MaxLOD=D3D12_FLOAT32_MAX;sampler.ComparisonFunc=D3D12_COMPARISON_FUNC_ALWAYS;
 D3D12_ROOT_SIGNATURE_DESC rd{};rd.NumParameters=3;rd.pParameters=parameters;rd.NumStaticSamplers=1;rd.pStaticSamplers=&sampler;
 ComPtr<ID3DBlob> rootBlob,error,shader;Check(D3D12SerializeRootSignature(&rd,D3D_ROOT_SIGNATURE_VERSION_1,&rootBlob,&error));ComPtr<ID3D12RootSignature> root;Check(gpu->CreateRootSignature(0,rootBlob->GetBufferPointer(),rootBlob->GetBufferSize(),IID_PPV_ARGS(&root)));
 auto path=std::filesystem::path(argv[1]);Check(D3DReadFileToBlob(path.c_str(),&shader));D3D12_COMPUTE_PIPELINE_STATE_DESC pd{};pd.pRootSignature=root.Get();pd.CS={shader->GetBufferPointer(),shader->GetBufferSize()};ComPtr<ID3D12PipelineState> pipeline;Check(gpu->CreateComputePipelineState(&pd,IID_PPV_ARGS(&pipeline)));
 constexpr UINT64 bytes=96*16;D3D12_RESOURCE_DESC bd{};bd.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;bd.Width=bytes;bd.Height=1;bd.DepthOrArraySize=1;bd.MipLevels=1;bd.SampleDesc.Count=1;bd.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;bd.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;D3D12_HEAP_PROPERTIES hp{};hp.Type=D3D12_HEAP_TYPE_DEFAULT;ComPtr<ID3D12Resource> output,readback;Check(gpu->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_NONE,&bd,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,nullptr,IID_PPV_ARGS(&output)));hp.Type=D3D12_HEAP_TYPE_READBACK;bd.Flags=D3D12_RESOURCE_FLAG_NONE;Check(gpu->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_NONE,&bd,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback)));
 for(unsigned mode=0;mode<6;++mode){context.ExecuteCompute([&](ID3D12GraphicsCommandList* list){auto* descriptor=heap.Get();list->SetDescriptorHeaps(1,&descriptor);list->SetComputeRootSignature(root.Get());list->SetPipelineState(pipeline.Get());list->SetComputeRootDescriptorTable(0,heap->GetGPUDescriptorHandleForHeapStart());list->SetComputeRootUnorderedAccessView(1,output->GetGPUVirtualAddress());list->SetComputeRoot32BitConstant(2,mode,0);list->Dispatch(1,1,1);D3D12_RESOURCE_BARRIER barrier{};barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;barrier.Transition={output.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE};list->ResourceBarrier(1,&barrier);list->CopyBufferRegion(readback.Get(),0,output.Get(),0,bytes);std::swap(barrier.Transition.StateBefore,barrier.Transition.StateAfter);list->ResourceBarrier(1,&barrier);});context.WaitForGpu();void* mapped=nullptr;D3D12_RANGE read{0,SIZE_T(bytes)};Check(readback->Map(0,&read,&mapped));auto* values=static_cast<float*>(mapped);double maximum=0;unsigned active=mode==4?17:mode==5?16:32,used=0,gathered=0;for(unsigned lane=0;lane<(mode==5?32:active);++lane){if(mode==5&&lane%2==0)continue;used+=values[lane*4+3]>.5f;gathered+=values[(64+lane)*4]<.99f;for(unsigned c=0;c<3;++c){Need(std::isfinite(values[lane*4+c]),"CTF produced nonfinite output");maximum=std::max(maximum,double(std::abs(values[lane*4+c]-values[(32+lane)*4+c])));}}D3D12_RANGE none{};readback->Unmap(0,&none);std::cout<<"CTF precheck mode="<<mode<<" maxError="<<maximum<<" used="<<used<<" gathered="<<gathered<<'\n';Need(maximum<.0003,"CTF differs from bilinear reference or mixed a different texture");Need(mode==0||mode==4||mode==5?used==active:used==0,"CTF uniform/mip/border guard failed");if(mode==0||mode==5)Need(gathered==active,"No actual wave-shared CTF lookup occurred");std::cout<<"CTF mode="<<mode<<" active="<<active<<" shared="<<gathered<<" maxError="<<maximum<<'\n';}
 for(UINT64 i=0;i<messages->GetNumStoredMessages();++i){SIZE_T size=0;messages->GetMessage(i,nullptr,&size);std::vector<unsigned char> storage(size);auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());Check(messages->GetMessage(i,message,&size));if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR)throw std::runtime_error(message->pDescription);}
 std::cout<<"CTF wave sharing, descriptor isolation, mip/border fallback and partial-wave GPU validation passed.\n";return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}

