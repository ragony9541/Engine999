#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "ImageData.h"
#include <Windows.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>

namespace e999
{
    namespace
    {
        class ComApartment
        {
        public:
            ComApartment() : m_Result(CoInitializeEx(nullptr, COINIT_MULTITHREADED))
            {
                if (FAILED(m_Result) && m_Result != RPC_E_CHANGED_MODE)
                    throw std::runtime_error("COM initialization failed.");
            }
            ~ComApartment() { if (SUCCEEDED(m_Result)) CoUninitialize(); }
        private:
            HRESULT m_Result;
        };

        float Decode(float value)
        {
            return value <= 0.04045f ? value / 12.92f : std::pow((value + 0.055f) / 1.055f, 2.4f);
        }
        float Encode(float value)
        {
            return value <= 0.0031308f ? value * 12.92f : 1.055f * std::pow(value, 1.0f / 2.4f) - 0.055f;
        }
    }

    ImageData ImageData::Load(const std::filesystem::path& path)
    {
        ComApartment apartment;
        const auto check = [&](HRESULT result)
        {
            if (FAILED(result))
                throw std::runtime_error("Image decoding failed: " + path.u8string()
                    + " (HRESULT " + std::to_string(static_cast<unsigned long>(result)) + ")");
        };
        Microsoft::WRL::ComPtr<IWICImagingFactory> factory;
        check(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(factory.GetAddressOf())));
        Microsoft::WRL::ComPtr<IWICBitmapDecoder> decoder;
        check(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
            WICDecodeMetadataCacheOnDemand, decoder.GetAddressOf()));
        Microsoft::WRL::ComPtr<IWICBitmapFrameDecode> frame;
        check(decoder->GetFrame(0, frame.GetAddressOf()));
        ImageData image;
        check(frame->GetSize(&image.width, &image.height));
        if (image.width == 0 || image.height == 0 || image.width > 16384 || image.height > 16384)
            throw std::runtime_error("Unsupported image dimensions: " + path.u8string());
        Microsoft::WRL::ComPtr<IWICFormatConverter> converter;
        check(factory->CreateFormatConverter(converter.GetAddressOf()));
        check(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppRGBA,
            WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom));
        image.pixels.resize(static_cast<std::size_t>(image.width) * image.height * 4);
        check(converter->CopyPixels(nullptr, image.width * 4,
            static_cast<UINT>(image.pixels.size()), image.pixels.data()));
        return image;
    }

    std::vector<ImageData> ImageData::GenerateMipChain(TextureColorSpace colorSpace, float alphaCutoff) const
    {
        if (width == 0 || height == 0 || width > 16384 || height > 16384
            || pixels.size() != static_cast<std::size_t>(width) * height * 4)
            throw std::invalid_argument("Invalid image data.");
        if (!std::isfinite(alphaCutoff) || alphaCutoff < 0 || alphaCutoff > 1)
            throw std::invalid_argument("Invalid alpha cutoff.");
        std::vector<ImageData> levels{ *this };
        while (levels.back().width > 1 || levels.back().height > 1)
        {
            const auto& source = levels.back();
            ImageData next;
            next.width = std::max(1u, source.width / 2);
            next.height = std::max(1u, source.height / 2);
            next.pixels.resize(static_cast<std::size_t>(next.width) * next.height * 4);
            for (std::uint32_t y = 0; y < next.height; ++y)
            {
                const float y0 = static_cast<float>(y) * source.height / next.height;
                const float y1 = static_cast<float>(y + 1) * source.height / next.height;
                for (std::uint32_t x = 0; x < next.width; ++x)
                {
                    const float x0 = static_cast<float>(x) * source.width / next.width;
                    const float x1 = static_cast<float>(x + 1) * source.width / next.width;
                    float sum[4]{};
                    float totalWeight = 0;
                    float alphaWeight = 0;
                    for (auto sy = static_cast<std::uint32_t>(y0); sy < std::min(source.height, static_cast<std::uint32_t>(std::ceil(y1))); ++sy)
                    {
                        for (auto sx = static_cast<std::uint32_t>(x0); sx < std::min(source.width, static_cast<std::uint32_t>(std::ceil(x1))); ++sx)
                        {
                            const float weight = (std::min(x1, static_cast<float>(sx + 1)) - std::max(x0, static_cast<float>(sx)))
                                * (std::min(y1, static_cast<float>(sy + 1)) - std::max(y0, static_cast<float>(sy)));
                            const auto offset = (static_cast<std::size_t>(sy) * source.width + sx) * 4;
                            const float alpha = source.pixels[offset + 3] / 255.0f;
                            alphaWeight += alpha * weight;
                            for (int channel = 0; channel < 4; ++channel)
                            {
                                float value = source.pixels[offset + channel] / 255.0f;
                                if (channel < 3 && colorSpace == TextureColorSpace::SRGB) value = Decode(value);
                                sum[channel] += value * weight * ((channel < 3 && alphaCutoff > 0) ? alpha : 1.0f);
                            }
                            totalWeight += weight;
                        }
                    }
                    const auto offset = (static_cast<std::size_t>(y) * next.width + x) * 4;
                    for (int channel = 0; channel < 4; ++channel)
                    {
                        float value = sum[channel] / ((channel < 3 && alphaCutoff > 0) ? std::max(alphaWeight, 1e-8f) : totalWeight);
                        if (channel < 3 && colorSpace == TextureColorSpace::SRGB) value = Encode(value);
                        next.pixels[offset + channel] = static_cast<std::uint8_t>(std::lround(std::clamp(value, 0.0f, 1.0f) * 255.0f));
                    }
                }
            }
            levels.push_back(std::move(next));
        }
        if (alphaCutoff > 0)
        {
            const auto coverage = [alphaCutoff](const ImageData& image, float scale)
            {
                std::size_t covered = 0;
                for (std::size_t i = 3; i < image.pixels.size(); i += 4)
                {
                    const auto alpha = std::lround(std::min(255.0f, image.pixels[i] * scale));
                    if (static_cast<float>(alpha) / 255.0f >= alphaCutoff) ++covered;
                }
                return static_cast<float>(covered) / (image.width * image.height);
            };
            const float target = coverage(levels.front(), 1);
            for (std::size_t mip = 1; mip < levels.size(); ++mip)
            {
                auto& image = levels[mip];
                float low = 0, high = 256, best = 1;
                float error = std::abs(coverage(image, 1) - target);
                for (int step = 0; step < 20; ++step)
                {
                    const float scale = (low + high) * 0.5f;
                    const float value = coverage(image, scale);
                    const float candidateError = std::abs(value - target);
                    if (candidateError < error || (candidateError == error && std::abs(scale - 1) < std::abs(best - 1)))
                    {
                        best = scale;
                        error = candidateError;
                    }
                    if (value < target) low = scale;
                    else high = scale;
                }
                for (std::size_t i = 3; i < image.pixels.size(); i += 4)
                    image.pixels[i] = static_cast<std::uint8_t>(std::lround(std::min(255.0f, image.pixels[i] * best)));
            }
        }
        return levels;
    }
}


