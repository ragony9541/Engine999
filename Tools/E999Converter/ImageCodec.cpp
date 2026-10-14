#include "ImageCodec.h"
#include <Windows.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <stdexcept>
#include <limits>
#include <string>

namespace e999
{
    namespace
    {
        using Microsoft::WRL::ComPtr;
        void Check(HRESULT result)
        {
            if (FAILED(result)) throw std::runtime_error("Image codec failed (HRESULT " + std::to_string(static_cast<unsigned long>(result)) + ").");
        }
        struct Apartment
        {
            HRESULT result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            Apartment() { if (result != RPC_E_CHANGED_MODE) Check(result); }
            ~Apartment() { if (SUCCEEDED(result)) CoUninitialize(); }
        };
        ComPtr<IWICImagingFactory> Factory()
        {
            ComPtr<IWICImagingFactory> factory;
            Check(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(factory.GetAddressOf())));
            return factory;
        }
    }
    ConverterImage DecodeImage(const void* bytes, std::size_t size)
    {
        if (!bytes || size == 0 || size > 128 * 1024 * 1024) throw std::runtime_error("Invalid embedded image size.");
        Apartment apartment;
        auto factory = Factory();
        ComPtr<IWICStream> stream;
        Check(factory->CreateStream(stream.GetAddressOf()));
        Check(stream->InitializeFromMemory(static_cast<BYTE*>(const_cast<void*>(bytes)), static_cast<DWORD>(size)));
        ComPtr<IWICBitmapDecoder> decoder;
        Check(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, decoder.GetAddressOf()));
        ComPtr<IWICBitmapFrameDecode> frame;
        Check(decoder->GetFrame(0, frame.GetAddressOf()));
        ConverterImage image;
        Check(frame->GetSize(&image.width, &image.height));
        if (!image.width || !image.height || image.width > 8192 || image.height > 8192)
            throw std::runtime_error("Embedded image exceeds 8192x8192 limit.");
        ComPtr<IWICFormatConverter> converter;
        Check(factory->CreateFormatConverter(converter.GetAddressOf()));
        Check(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom));
        image.pixels.resize(static_cast<std::size_t>(image.width) * image.height * 4);
        Check(converter->CopyPixels(nullptr, image.width * 4, static_cast<UINT>(image.pixels.size()), image.pixels.data()));
        return image;
    }
    void SavePng(const std::filesystem::path& path, const ConverterImage& image)
    {
        Apartment apartment;
        auto factory = Factory();
        ComPtr<IWICStream> stream;
        Check(factory->CreateStream(stream.GetAddressOf()));
        Check(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE));
        ComPtr<IWICBitmapEncoder> encoder;
        Check(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.GetAddressOf()));
        Check(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache));
        ComPtr<IWICBitmapFrameEncode> frame;
        Check(encoder->CreateNewFrame(frame.GetAddressOf(), nullptr));
        Check(frame->Initialize(nullptr));
        Check(frame->SetSize(image.width, image.height));
        WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
        Check(frame->SetPixelFormat(&format));
        if (format != GUID_WICPixelFormat32bppBGRA) throw std::runtime_error("BGRA PNG encoding unavailable.");
        auto bgra = image.pixels;
        for (std::size_t i = 0; i < bgra.size(); i += 4) std::swap(bgra[i], bgra[i+2]);
        Check(frame->WritePixels(image.height, image.width * 4, static_cast<UINT>(image.pixels.size()), bgra.data()));
        Check(frame->Commit()); Check(encoder->Commit());
    }
}


