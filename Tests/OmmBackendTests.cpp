#include "Engine/renderer/D3D12/D3D12Omm.h"
#include "Engine/renderer/D3D12/D3D12CommandContext.h"
#include "Engine/renderer/resources/Texture.h"
#include <d3d12sdklayers.h>
#include <iostream>
#include <stdexcept>
int main(){try{
    e999::D3D12Device device(true);if(!e999::D3D12Omm::Supported(device.GetDevice()))return 77;
    e999::D3D12CommandContext context(device);Microsoft::WRL::ComPtr<ID3D12InfoQueue> messages;device.GetDevice()->QueryInterface(IID_PPV_ARGS(&messages));if(messages)messages->ClearStoredMessages();
    std::vector<unsigned char> rgba(16*16*4,255);std::vector<float> alpha(16*16);for(unsigned y=0;y<16;++y)for(unsigned x=0;x<16;++x){auto value=x<8?0u:255u;rgba[(y*16+x)*4+3]=static_cast<unsigned char>(value);alpha[y*16+x]=value/255.f;}
    e999::Texture texture(device,context,16,16,rgba);texture.EnableComputeRead(context);if(texture.ReadBaseAlpha(device,context)!=alpha)throw std::runtime_error("OMM alpha readback differs from actual GPU texture");
    auto omm=e999::D3D12Omm::Bake(device,context,alpha,16,16,{0,0,1,0,0,1},{0,1,2},.5f,4);context.WaitForGpu();auto attachment=omm->Attachment();if(!omm->Micromaps()||!attachment.opacityMicromapArray||!attachment.opacityMicromapIndexBuffer.StartAddress)throw std::runtime_error("Native OMM array or triangle mapping missing");
    auto opaque=e999::D3D12Omm::Bake(device,context,{1.f},1,1,{0,0,1,0,0,1},{0,1,2},.5f,4);context.WaitForGpu();if(opaque->Micromaps()!=0||opaque->Attachment().opacityMicromapArray!=0)throw std::runtime_error("Uniform OMM special-index case unexpectedly allocated an array");
    if(messages)for(UINT64 i=0;i<messages->GetNumStoredMessages();++i){SIZE_T bytes=0;messages->GetMessage(i,nullptr,&bytes);std::vector<unsigned char> storage(bytes);auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());messages->GetMessage(i,message,&bytes);if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR){std::cerr<<message->pDescription<<'\n';throw std::runtime_error("Native OMM D3D12 validation error");}}
    std::cout<<"Native OMM array build, texture readback and uniform mapping passed; renderer integration still pending.\n";return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
