#include "HdrImage.h"
#include "Engine/assets/ExrImage.h"
#include <algorithm>
#define STBI_ONLY_HDR
#define STBI_NO_STDIO
#define STBI_MAX_DIMENSIONS 8192
#define STB_IMAGE_IMPLEMENTATION
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4100 4505)
#endif
#include "ThirdParty/stb/stb_image.h"
#ifdef _MSC_VER
#pragma warning(pop)
#endif
#include <fstream>
#include <stdexcept>
#include <memory>
#include <cmath>
#include <string>

namespace e999
{
    HdrImage HdrImage::Load(const std::filesystem::path& path)
    {
        auto extension = path.extension().wstring();
        std::transform(extension.begin(), extension.end(), extension.begin(), [](wchar_t c) { return wchar_t(towlower(c)); });
        if (extension == L".exr")
        {
            // OpenEXR panorama (linear RGB); small negative values from filtering are clamped.
            const auto exr = LoadExrImage(path, 16 * 1024 * 1024);
            if (exr.width != exr.height * 2) throw std::runtime_error("Expected a 2:1 EXR panorama up to 16 megapixels.");
            HdrImage image;
            image.width = exr.width;
            image.height = exr.height;
            image.pixels.resize(static_cast<size_t>(exr.width) * exr.height * 3);
            for (size_t i = 0; i < static_cast<size_t>(exr.width) * exr.height; ++i)
                for (int c = 0; c < 3; ++c) image.pixels[i * 3 + c] = std::max(exr.rgba[i * 4 + c], 0.0f);
            return image;
        }
        std::ifstream file(path, std::ios::binary | std::ios::ate);
        if (!file) throw std::runtime_error("HDR file open failed.");
        const auto bytes = file.tellg();
        if (bytes <= 0 || bytes > 256 * 1024 * 1024)
            throw std::runtime_error("HDR file size is invalid.");
        std::vector<unsigned char> encoded(static_cast<size_t>(bytes));
        file.seekg(0);
        if (!file.read(reinterpret_cast<char*>(encoded.data()), static_cast<std::streamsize>(bytes)))
            throw std::runtime_error("HDR file read failed.");
        HdrImage image;
        int channels = 0;
        const int length = static_cast<int>(encoded.size());
        if (!stbi_is_hdr_from_memory(encoded.data(), length)
            || !stbi_info_from_memory(encoded.data(), length, &image.width, &image.height, &channels)
            || image.width <= 0 || image.height <= 0 || image.width != image.height * 2
            || static_cast<size_t>(image.width) * image.height > 16 * 1024 * 1024)
            throw std::runtime_error("Expected a 2:1 Radiance HDR panorama up to 16 megapixels.");
        const std::string header(encoded.begin(), encoded.end());
        const auto resolution = header.find("\n-Y ");
        const auto end = resolution == std::string::npos ? std::string::npos : header.find('\n', resolution + 1);
        if (end == std::string::npos) throw std::runtime_error("Unsupported HDR orientation or header.");
        size_t cursor = end + 1;
        for (int row = 0; row < image.height; ++row)
        {
            if (encoded.size() - cursor < 4) throw std::runtime_error("Truncated HDR pixels.");
            if (image.width < 8 || encoded[cursor] != 2 || encoded[cursor+1] != 2 || (encoded[cursor+2] & 128))
            {
                const size_t required = static_cast<size_t>(image.height - row) * image.width * 4;
                if (encoded.size() - cursor < required) throw std::runtime_error("Truncated flat HDR pixels.");
                break;
            }
            if ((static_cast<int>(encoded[cursor+2]) << 8 | encoded[cursor+3]) != image.width)
                throw std::runtime_error("Invalid HDR scanline width.");
            cursor += 4;
            for (int channel = 0; channel < 4; ++channel)
            {
                int written = 0;
                while (written < image.width)
                {
                    if (cursor >= encoded.size()) throw std::runtime_error("Truncated HDR RLE.");
                    const int code = encoded[cursor++];
                    const int count = code > 128 ? code - 128 : code;
                    const size_t payload = code > 128 ? 1 : static_cast<size_t>(count);
                    if (count == 0 || count > image.width - written || payload > encoded.size() - cursor)
                        throw std::runtime_error("Invalid HDR RLE run.");
                    cursor += payload;
                    written += count;
                }
            }
        }
        std::unique_ptr<float, decltype(&stbi_image_free)> decoded(
            stbi_loadf_from_memory(encoded.data(), length, &image.width, &image.height, &channels, 3),
            stbi_image_free);
        if (!decoded) throw std::runtime_error("HDR decoding failed.");
        const size_t count = static_cast<size_t>(image.width) * image.height * 3;
        image.pixels.assign(decoded.get(), decoded.get() + count);
        for (float value : image.pixels)
            if (!std::isfinite(value) || value < 0)
                throw std::runtime_error("HDR contains invalid radiance.");
        return image;
    }
}
