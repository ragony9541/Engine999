#include "Converter.h"
#include "Tangents.h"
#include "ImageCodec.h"
#include "Engine/assets/E999File.h"
#include "Engine/core/FileRetry.h"
#include "cgltf.h"
#include <DirectXMath.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <cwctype>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <numeric>
#include <random>
#include <set>
#include <stdexcept>

namespace e999
{
    namespace
    {
        using namespace DirectX;
        namespace fs = std::filesystem;
        void Require(bool value, const std::string& message)
        {
            if (!value) throw std::runtime_error(message);
        }
        std::vector<unsigned char> Read(const fs::path& path)
        {
            std::ifstream file(path, std::ios::binary | std::ios::ate);
            Require(static_cast<bool>(file), "Cannot open input GLB.");
            const auto size = file.tellg();
            // Large levels (Bistro ~1 GB, Sponza ~0.6 GB with 2K textures) are accepted up to the E999 file limit.
            Require(size >= 20 && size <= 2047ll * 1024 * 1024, "Input must be a GLB of at most 2047 MiB.");
            std::vector<unsigned char> bytes(static_cast<std::size_t>(size));
            file.seekg(0); file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
            Require(static_cast<bool>(file), "Cannot read input GLB.");
            return bytes;
        }
        std::uint32_t U32(const unsigned char* p)
        {
            return std::uint32_t(p[0]) | (std::uint32_t(p[1]) << 8) | (std::uint32_t(p[2]) << 16) | (std::uint32_t(p[3]) << 24);
        }
        std::vector<float> Attribute(const cgltf_primitive& p, cgltf_attribute_type kind,
            cgltf_type type, std::size_t count, bool required = false)
        {
            const cgltf_accessor* accessor = nullptr;
            for (cgltf_size i = 0; i < p.attributes_count; ++i)
                if (p.attributes[i].type == kind && p.attributes[i].index == 0)
                {
                    Require(!accessor, "Duplicate vertex attribute.");
                    accessor = p.attributes[i].data;
                }
            if (!accessor) { Require(!required, "Missing POSITION attribute."); return {}; }
            const bool color3 = kind == cgltf_attribute_type_color && accessor->type == cgltf_type_vec3;
            Require(accessor->type == type || color3, "Unexpected vertex attribute shape.");
            Require(accessor->count == count && !accessor->is_sparse, "Mismatched or sparse vertex attribute is unsupported.");
            const auto components = cgltf_num_components(accessor->type);
            std::vector<float> values(count * components);
            Require(cgltf_accessor_unpack_floats(accessor, values.data(), values.size()) == values.size(), "Cannot decode vertex attribute.");
            for (float v : values) Require(std::isfinite(v), "Non-finite vertex attribute.");
            if (color3)
            {
                std::vector<float> rgba(count * 4, 1);
                for (std::size_t i = 0; i < count; ++i) std::copy_n(values.data() + i * 3, 3, rgba.data() + i * 4);
                return rgba;
            }
            return values;
        }
        XMVECTOR Vec(const std::array<float, 3>& a) { return XMVectorSet(a[0], a[1], a[2], 0); }
        std::array<float, 3> Store(FXMVECTOR v)
        {
            XMFLOAT3 a; XMStoreFloat3(&a, v); return {a.x, a.y, a.z};
        }
        // Real levels contain zero-area triangles and zero normals: those take a fallback and are counted.
        std::size_t repairedVectors = 0;
        XMVECTOR NormalizeOr(FXMVECTOR v, FXMVECTOR fallback)
        {
            const float length = XMVectorGetX(XMVector3LengthSq(v));
            if (std::isfinite(length) && length > 1e-16f) return XMVector3Normalize(v);
            ++repairedVectors; return fallback;
        }
        XMVECTOR Normalize(FXMVECTOR v)
        {
            const float length = XMVectorGetX(XMVector3LengthSq(v));
            Require(std::isfinite(length) && length > 1e-16f, "Degenerate normal or tangent.");
            return XMVector3Normalize(v);
        }
        // Height map for parallax occlusion mapping, integrated from a tangent-space normal map (glTF: +X right, +Y up).
        // Slopes in texels: dh/dx = -nx/nz, dh/drow = +ny/nz (rows grow downwards). The Poisson equation lap h = div g is
        // solved with wrap-around (tiling) edges, coarse to fine: each level starts from the upsampled coarser height and
        // relaxes with Jacobi steps. Low frequencies (baked curvature of the low-poly shape, integration drift) are removed
        // with a wide blur so only surface relief remains. Returns the relief depth in UV units (0 = flat, no map).
        float HeightFromNormal(const ConverterImage& normal, float strength, ConverterImage& out)
        {
            // Only tiling surface textures (brick, stone, wood, plaster): their opposite edges continue each other. Baked
            // normals of unique props (atlases, Bistro's Vespa / lamps) integrate into blobs that swim under parallax.
            {
                const auto edge = [&](bool columns)
                {
                    const unsigned n = columns ? normal.height : normal.width, last = (columns ? normal.width : normal.height) - 1;
                    double across = 0, inside = 0;
                    for (unsigned i = 0; i < n; ++i) for (int c = 0; c < 3; ++c)
                    {
                        const auto at = [&](unsigned a) { return double(columns ? normal.pixels[(size_t(i) * normal.width + a) * 4 + c] : normal.pixels[(size_t(a) * normal.width + i) * 4 + c]); };
                        across += std::abs(at(0) - at(last)); inside += std::abs(at(last / 2) - at(last / 2 + 1)) + std::abs(at(1) - at(2));
                    }
                    return across <= inside + n * 3.0; // seam no rougher than the interior (plus 1 level per channel)
                };
                if (normal.width < 16 || normal.height < 16 || !edge(true) || !edge(false)) return 0;
            }
            unsigned w = normal.width, h = normal.height, shrink = 1;
            while (std::max(w, h) / shrink > 1024 && (w / shrink) % 2 == 0 && (h / shrink) % 2 == 0) shrink *= 2;
            w /= shrink; h /= shrink;
            if (w < 16 || h < 16) return 0;
            std::vector<float> gx(size_t(w) * h), gy(gx.size());
            for (unsigned y = 0; y < h; ++y) for (unsigned x = 0; x < w; ++x)
            {
                double nx = 0, ny = 0, nz = 0;
                for (unsigned j = 0; j < shrink; ++j) for (unsigned i = 0; i < shrink; ++i)
                {
                    const auto* p = &normal.pixels[(size_t(y * shrink + j) * normal.width + x * shrink + i) * 4];
                    nx += p[0] / 127.5 - 1; ny += p[1] / 127.5 - 1; nz += p[2] / 127.5 - 1;
                }
                nx *= strength; ny *= strength; nz = std::max(nz / (shrink * shrink), .2) * (shrink * shrink);
                gx[size_t(y) * w + x] = float(-nx / nz); gy[size_t(y) * w + x] = float(ny / nz);
            }
            struct Level { unsigned w, h; std::vector<float> gx, gy; };
            std::vector<Level> levels{ {w, h, std::move(gx), std::move(gy)} };
            while (levels.back().w % 2 == 0 && levels.back().h % 2 == 0 && std::min(levels.back().w, levels.back().h) > 8)
            {
                const auto& f = levels.back(); Level c{ f.w / 2, f.h / 2, std::vector<float>(size_t(f.w / 2) * (f.h / 2)), std::vector<float>(size_t(f.w / 2) * (f.h / 2)) };
                for (unsigned y = 0; y < c.h; ++y) for (unsigned x = 0; x < c.w; ++x)
                {
                    float sx = 0, sy = 0; for (unsigned j = 0; j < 2; ++j) for (unsigned i = 0; i < 2; ++i) { sx += f.gx[size_t(2 * y + j) * f.w + 2 * x + i]; sy += f.gy[size_t(2 * y + j) * f.w + 2 * x + i]; }
                    c.gx[size_t(y) * c.w + x] = sx * .5f; c.gy[size_t(y) * c.w + x] = sy * .5f; // mean slope x 2 texels per coarse texel
                }
                levels.push_back(std::move(c));
            }
            std::vector<float> height;
            for (size_t l = levels.size(); l-- > 0;)
            {
                const auto& L = levels[l]; const unsigned lw = L.w, lh = L.h;
                std::vector<float> start(size_t(lw) * lh, 0);
                if (!height.empty()) for (unsigned y = 0; y < lh; ++y) for (unsigned x = 0; x < lw; ++x) start[size_t(y) * lw + x] = height[size_t(y / 2) * (lw / 2) + x / 2] * 2;
                std::vector<float> divergence(start.size());
                for (unsigned y = 0; y < lh; ++y) for (unsigned x = 0; x < lw; ++x)
                {
                    const unsigned xl = (x + lw - 1) % lw, xr = (x + 1) % lw, yu = (y + lh - 1) % lh, yd = (y + 1) % lh;
                    const auto at = [&](const std::vector<float>& g, unsigned a, unsigned b) { return g[size_t(b) * lw + a]; };
                    const float right = (at(L.gx, x, y) + at(L.gx, xr, y)) * .5f, left = (at(L.gx, xl, y) + at(L.gx, x, y)) * .5f;
                    const float down = (at(L.gy, x, y) + at(L.gy, x, yd)) * .5f, up = (at(L.gy, x, yu) + at(L.gy, x, y)) * .5f;
                    divergence[size_t(y) * lw + x] = right - left + down - up;
                }
                const int iterations = l + 1 == levels.size() ? 400 : 40;
                std::vector<float> next(start.size());
                for (int it = 0; it < iterations; ++it)
                {
                    for (unsigned y = 0; y < lh; ++y) for (unsigned x = 0; x < lw; ++x)
                    {
                        const unsigned xl = (x + lw - 1) % lw, xr = (x + 1) % lw, yu = (y + lh - 1) % lh, yd = (y + 1) % lh;
                        next[size_t(y) * lw + x] = (start[size_t(y) * lw + xl] + start[size_t(y) * lw + xr] + start[size_t(yu) * lw + x] + start[size_t(yd) * lw + x] - divergence[size_t(y) * lw + x]) * .25f;
                    }
                    start.swap(next);
                }
                height = std::move(start);
            }
            // High-pass: subtract a wrap-around box blur of radius w/16 (two passes, separable).
            const int radius = int(std::max(2u, std::min(w, h) / 16));
            std::vector<float> blur(height), line(std::max(w, h));
            for (unsigned y = 0; y < h; ++y) { double s = 0; for (int k = -radius; k <= radius; ++k) s += height[size_t(y) * w + (k + int(w)) % int(w)];
                for (unsigned x = 0; x < w; ++x) { line[x] = float(s / (2 * radius + 1)); s += height[size_t(y) * w + (x + radius + 1) % w] - height[size_t(y) * w + (x + w - radius) % w]; }
                for (unsigned x = 0; x < w; ++x) blur[size_t(y) * w + x] = line[x]; }
            for (unsigned x = 0; x < w; ++x) { std::vector<float> column(h); for (unsigned y = 0; y < h; ++y) column[y] = blur[size_t(y) * w + x]; double s = 0; for (int k = -radius; k <= radius; ++k) s += column[(k + int(h)) % int(h)];
                for (unsigned y = 0; y < h; ++y) { blur[size_t(y) * w + x] = float(s / (2 * radius + 1)); s += column[(y + radius + 1) % h] - column[(y + h - radius) % h]; } }
            for (size_t i = 0; i < height.size(); ++i) height[i] -= blur[i];
            std::vector<float> sorted(height); std::sort(sorted.begin(), sorted.end());
            const float low = sorted[sorted.size() / 100], high = sorted[sorted.size() * 99 / 100], range = high - low;
            const float depth = range / float(w); // texels -> UV units
            if (!(depth > .002f)) return 0;
            out.width = w; out.height = h; out.pixels.assign(size_t(w) * h * 4, 255);
            for (size_t i = 0; i < height.size(); ++i) { const auto v = std::uint8_t(std::clamp((height[i] - low) / range, 0.f, 1.f) * 255 + .5f); out.pixels[i * 4] = out.pixels[i * 4 + 1] = out.pixels[i * 4 + 2] = v; }
            // Integrated normal maps often exaggerate depth; a subtle relief reads as texture without swimming.
            return std::clamp(depth * .5f, .004f, .03f);
        }
        struct ImageOutput { std::string name; ConverterImage image; };
        struct Importer
        {
            ModelAsset asset;
            ConversionResult result;
            std::vector<ImageOutput> images;
            std::map<std::pair<const cgltf_image*, int>, std::string> imagePaths;
            std::map<const cgltf_material*, std::uint32_t> materials;
            std::string textureFolder;
            bool heightMaps = true;
            // Decoded textures are written here at once (not kept in memory) and moved into place at the end.
            fs::path spill;
            std::size_t outputBytes = 32, imageBytes = 0;std::map<const cgltf_node*,unsigned> boneIndices;

            // channel >= 0 extracts one channel to grey; invertScale >= 0 stores 255 - value * invertScale
            // (glossiness alpha becomes a roughness map with the glossiness factor baked in).
            std::string Texture(const cgltf_texture_view& view, int channel, float invertScale = -1)
            {
                if (!view.texture) return {};
                // KHR_texture_transform is baked into the primitive's UVs (UvTransform), so only the UV set is checked here.
                Require(view.texcoord == 0 && (!view.has_transform || !view.transform.has_texcoord || view.transform.texcoord == 0),
                    "Only TEXCOORD_0 is supported.");
                const auto& t = *view.texture;
                Require(!t.has_basisu && !t.has_webp && t.image, "Only embedded PNG/JPEG textures are supported.");
                if (t.sampler)
                {
                    Require(t.sampler->wrap_s == cgltf_wrap_mode_repeat && t.sampler->wrap_t == cgltf_wrap_mode_repeat,
                        "Only REPEAT texture wrapping is supported by the renderer.");
                    if (t.sampler->min_filter != cgltf_filter_type_undefined || t.sampler->mag_filter != cgltf_filter_type_undefined)
                        result.warnings.push_back("Texture filtering uses the engine's anisotropic sampler.");
                }
                auto key = std::make_pair(t.image, channel + (invertScale >= 0 ? 16 + int(std::lround(invertScale * 1000)) * 16 : 0));
                if (const auto found = imagePaths.find(key); found != imagePaths.end()) return found->second;
                const auto& image = *t.image;
                Require(!image.uri && image.buffer_view && image.mime_type, "Export textures embedded in GLB, not external URI/data URI images.");
                Require(std::strcmp(image.mime_type, "image/png") == 0 || std::strcmp(image.mime_type, "image/jpeg") == 0,
                    "Only PNG/JPEG images are supported.");
                const auto* data = cgltf_buffer_view_data(image.buffer_view);
                auto decoded = DecodeImage(data, image.buffer_view->size);
                imageBytes += decoded.pixels.size();
                if (channel >= 0)
                    for (std::size_t i = 0; i < decoded.pixels.size(); i += 4)
                    {
                        auto v = decoded.pixels[i + channel];
                        if (invertScale >= 0) v = static_cast<std::uint8_t>(std::clamp(255.0f - v * invertScale, 0.0f, 255.0f) + .5f);
                        decoded.pixels[i] = decoded.pixels[i+1] = decoded.pixels[i+2] = v;
                        decoded.pixels[i+3] = 255;
                    }
                const auto name = "texture_" + std::to_string(images.size()) + ".png";
                const auto relative = textureFolder + "/" + name;
                SavePng(spill / name, decoded);images.push_back({name, {}});
                imagePaths.emplace(key, relative);
                return relative;
            }
            // Parallax height map derived from the material's normal map (HeightFromNormal), shared per source image.
            std::map<std::pair<const cgltf_image*, int>, std::pair<std::string, float>> heights;
            std::map<std::string, ConverterImage> heightImages; // generated height maps kept for displacement
            std::string HeightTexture(const cgltf_texture_view& view, float strength, float& scale)
            {
                scale = 0;
                if (!view.texture || !view.texture->image || !view.texture->image->buffer_view) return {};
                const auto key = std::make_pair(view.texture->image, int(std::lround(strength * 1000)));
                if (const auto found = heights.find(key); found != heights.end()) { scale = found->second.second; return found->second.first; }
                const auto* data = cgltf_buffer_view_data(view.texture->image->buffer_view);
                ConverterImage height; std::string relative;
                scale = HeightFromNormal(DecodeImage(data, view.texture->image->buffer_view->size), strength, height);
                if (scale > 0)
                {
                    const auto name = "texture_" + std::to_string(images.size()) + ".png"; relative = textureFolder + "/" + name;
                    imageBytes += height.pixels.size(); SavePng(spill / name, height); images.push_back({name, {}}); heightImages.emplace(relative, height);
                }
                heights.emplace(key, std::make_pair(relative, scale));
                return relative;
            }
            // Layer maps (v9): channels taken from up to four glTF texture views into one linear RGBA PNG at the largest
            // source size (bilinear, wrapping). A channel without a texture is `constant` (0..1). sRGB sources are linearised.
            struct PackChannel { const cgltf_texture_view* view = nullptr; int channel = 0; bool srgb = false; float constant = 1; float scale = 1; }; // scale: around 0.5 (tangent-space normal XY)
            std::map<const cgltf_image*, ConverterImage> packSources;
            const ConverterImage& PackSource(const cgltf_texture_view& view)
            {
                Require(view.texcoord == 0 && (!view.has_transform || !view.transform.has_texcoord || view.transform.texcoord == 0), "Only TEXCOORD_0 is supported.");
                const auto& t = *view.texture;
                Require(!t.has_basisu && !t.has_webp && t.image && !t.image->uri && t.image->buffer_view && t.image->mime_type, "Export textures embedded in GLB, not external URI/data URI images.");
                Require(std::strcmp(t.image->mime_type, "image/png") == 0 || std::strcmp(t.image->mime_type, "image/jpeg") == 0, "Only PNG/JPEG images are supported.");
                auto found = packSources.find(t.image);
                if (found == packSources.end()) found = packSources.emplace(t.image, DecodeImage(cgltf_buffer_view_data(t.image->buffer_view), t.image->buffer_view->size)).first;
                return found->second;
            }
            std::string Pack(const std::array<PackChannel, 4>& channels)
            {
                unsigned w = 0, h = 0; bool any = false;
                for (auto& c : channels) if (c.view && c.view->texture) { const auto& image = PackSource(*c.view); w = std::max(w, image.width); h = std::max(h, image.height); any = true; }
                if (!any) return {};
                ConverterImage out; out.width = w; out.height = h; out.pixels.resize(size_t(w) * h * 4);
                for (int k = 0; k < 4; ++k)
                {
                    const auto& c = channels[k];
                    const ConverterImage* image = c.view && c.view->texture ? &PackSource(*c.view) : nullptr;
                    for (unsigned y = 0; y < h; ++y) for (unsigned x = 0; x < w; ++x)
                    {
                        float v = c.constant;
                        if (image)
                        {
                            const float fx = (x + .5f) * image->width / w - .5f, fy = (y + .5f) * image->height / h - .5f;
                            const int x0 = int(std::floor(fx)), y0 = int(std::floor(fy)); const float ax = fx - x0, ay = fy - y0;
                            auto at = [&](int px, int py) { px = (px % int(image->width) + int(image->width)) % int(image->width); py = (py % int(image->height) + int(image->height)) % int(image->height);
                                float s = image->pixels[(size_t(py) * image->width + px) * 4 + c.channel] / 255.f; return c.srgb ? (s <= .04045f ? s / 12.92f : std::pow((s + .055f) / 1.055f, 2.4f)) : s; };
                            v = (at(x0, y0) * (1 - ax) + at(x0 + 1, y0) * ax) * (1 - ay) + (at(x0, y0 + 1) * (1 - ax) + at(x0 + 1, y0 + 1) * ax) * ay; if (c.scale != 1) v = .5f + (v - .5f) * c.scale;
                        }
                        out.pixels[(size_t(y) * w + x) * 4 + k] = std::uint8_t(std::clamp(v, 0.f, 1.f) * 255 + .5f);
                    }
                }
                const auto name = "texture_" + std::to_string(images.size()) + ".png"; const auto relative = textureFolder + "/" + name;
                imageBytes += out.pixels.size(); SavePng(spill / name, out); images.push_back({name, {}});
                return relative;
            }            std::uint32_t Material(const cgltf_material* source)
            {
                if (const auto found = materials.find(source); found != materials.end()) return found->second;
                AssetMaterial m;
                m.name = source && source->name ? source->name : "Default";
                m.roughness = m.metallic = 1;
                if (source)
                {
                    const auto& s = *source;
                    // No translucent E999 material: BLEND becomes an alpha test at 0.5 (foliage, decals, cloth edges).
                    // BLEND: Raster alpha blending (sorted); shadows and RT treat it as an alpha test at 0.5.
                    // Spec-gloss changes what the base colour means; other optional extensions are layered on top of
                    // metallic-roughness and are dropped (with a warning) so real levels import.

                    if (s.has_transmission || s.has_volume || s.has_specular || s.has_iridescence || s.has_diffuse_transmission || s.has_dispersion || s.unlit || s.extensions_count)
                        result.warnings.push_back("Material extensions (specular / transmission / volume / iridescence / dispersion / unlit) were ignored; the metallic-roughness base is used.");
                    if (s.has_ior && s.ior.ior != 1.5f) result.warnings.push_back("Custom material IOR was ignored (opaque materials use 1.5).");
                    // Clear coat / sheen / anisotropy factors and their maps (packed, see AssetMaterial version 9).
                    if (s.has_clearcoat)
                    {
                        m.clearcoat = std::clamp(s.clearcoat.clearcoat_factor, 0.0f, 1.0f); m.clearcoatRoughness = std::clamp(s.clearcoat.clearcoat_roughness_factor, 0.0f, 1.0f);
                        // v10: the clear coat normal map XY (its scale baked in) goes into the coat map BA.
                        const auto& coatNormal = s.clearcoat.clearcoat_normal_texture; m.coatNormal = coatNormal.texture != nullptr;
                        m.coatTexture = Pack({PackChannel{&s.clearcoat.clearcoat_texture, 0}, PackChannel{&s.clearcoat.clearcoat_roughness_texture, 1}, m.coatNormal ? PackChannel{&coatNormal, 0, false, .5f, coatNormal.scale} : PackChannel{nullptr, 0, false, 0}, m.coatNormal ? PackChannel{&coatNormal, 1, false, .5f, coatNormal.scale} : PackChannel{nullptr, 0, false, 1}});
                    }
                    if (s.has_sheen)
                    {
                        for (int c = 0; c < 3; ++c) m.sheenColor[c] = std::clamp(s.sheen.sheen_color_factor[c], 0.0f, 1.0f); m.sheenRoughness = std::clamp(s.sheen.sheen_roughness_factor, 0.0f, 1.0f);
                        m.sheenTexture = Pack({PackChannel{&s.sheen.sheen_color_texture, 0, true}, PackChannel{&s.sheen.sheen_color_texture, 1, true}, PackChannel{&s.sheen.sheen_color_texture, 2, true}, PackChannel{&s.sheen.sheen_roughness_texture, 3}});
                    }
                    if (s.has_anisotropy)
                    {
                        m.anisotropyStrength = std::clamp(s.anisotropy.anisotropy_strength, 0.0f, 1.0f); m.anisotropyRotation = std::isfinite(s.anisotropy.anisotropy_rotation) ? std::fmod(s.anisotropy.anisotropy_rotation, 6.2831853f) : 0.f;
                        if (s.anisotropy.anisotropy_texture.texture) m.anisotropyTexture = Pack({PackChannel{&s.anisotropy.anisotropy_texture, 0}, PackChannel{&s.anisotropy.anisotropy_texture, 1}, PackChannel{&s.anisotropy.anisotropy_texture, 2}, PackChannel{nullptr, 0, false, 1}});
                    }
                    // Emission: factor x KHR_materials_emissive_strength, optional sRGB texture.
                    for (int c = 0; c < 3; ++c) { Require(std::isfinite(s.emissive_factor[c]) && s.emissive_factor[c] >= 0 && s.emissive_factor[c] <= 1, "Emissive factor must be 0..1."); m.emissive[c] = s.emissive_factor[c]; }
                    if (s.has_emissive_strength) { Require(std::isfinite(s.emissive_strength.emissive_strength) && s.emissive_strength.emissive_strength >= 0 && s.emissive_strength.emissive_strength <= 1000, "Emissive strength must be 0..1000."); m.emissiveStrength = s.emissive_strength.emissive_strength; }
                    m.emissiveTexture = Texture(s.emissive_texture, -1);
                    if (!m.emissiveTexture.empty() && m.emissive == std::array<float,3>{0,0,0}) result.warnings.push_back("Emissive texture has a zero emissive factor and will not glow.");
                    // Occlusion uses the red channel (glTF); strength 0..1.
                    m.occlusionTexture = Texture(s.occlusion_texture, 0);
                    if (s.occlusion_texture.texture) m.occlusionStrength = std::clamp(s.occlusion_texture.scale, 0.0f, 1.0f);
                    if (s.has_pbr_metallic_roughness)
                    {
                        const auto& p = s.pbr_metallic_roughness;
                        std::copy_n(p.base_color_factor, 4, m.baseColor.begin());
                        m.roughness = p.roughness_factor; m.metallic = p.metallic_factor;
                        m.albedoTexture = Texture(p.base_color_texture, -1);
                        m.roughnessTexture = Texture(p.metallic_roughness_texture, 1);
                        m.metallicTexture = Texture(p.metallic_roughness_texture, 2);
                    }
                    m.normalTexture = Texture(s.normal_texture, -1);
                    if (s.has_pbr_specular_glossiness)
                    {
                        // KHR_materials_pbrSpecularGlossiness -> metallic-roughness (Khronos conversion on the
                        // factors): metallic from diffuse / specular brightness, base colour blended between the
                        // dielectric and metal readings, roughness = 1 - glossiness (map from the gloss alpha).
                        const auto& g = s.pbr_specular_glossiness;
                        const float dielectric = .04f;
                        auto brightness = [](const float* c) { return std::sqrt(.299f * c[0] * c[0] + .587f * c[1] * c[1] + .114f * c[2] * c[2]); };
                        const float specularStrength = std::max({g.specular_factor[0], g.specular_factor[1], g.specular_factor[2]}), oneMinus = 1 - specularStrength;
                        const float diffuseBrightness = brightness(g.diffuse_factor), specularBrightness = brightness(g.specular_factor);
                        float metallic = 0;
                        if (specularBrightness >= dielectric)
                        {
                            const float a = dielectric, b = diffuseBrightness * oneMinus / (1 - a) + specularBrightness - 2 * a, c = a - specularBrightness;
                            metallic = std::clamp((-b + std::sqrt(std::max(b * b - 4 * a * c, 0.0f))) / (2 * a), 0.0f, 1.0f);
                        }
                        for (int k = 0; k < 3; ++k)
                        {
                            const float fromDiffuse = g.diffuse_factor[k] * oneMinus / (1 - dielectric) / std::max(1 - metallic, 1e-4f);
                            const float fromSpecular = (g.specular_factor[k] - dielectric * (1 - metallic)) / std::max(metallic, 1e-4f);
                            m.baseColor[k] = std::clamp(fromDiffuse + (fromSpecular - fromDiffuse) * metallic * metallic, 0.0f, 1.0f);
                        }
                        m.baseColor[3] = g.diffuse_factor[3];
                        m.metallic = metallic;
                        m.albedoTexture = Texture(g.diffuse_texture, -1);
                        m.metallicTexture.clear();
                        if (g.specular_glossiness_texture.texture) { m.roughness = 1; m.roughnessTexture = Texture(g.specular_glossiness_texture, 3, g.glossiness_factor); }
                        else { m.roughness = std::clamp(1 - g.glossiness_factor, 0.0f, 1.0f); m.roughnessTexture.clear(); }
                        result.warnings.push_back(g.specular_glossiness_texture.texture
                            ? "Spec-gloss material converted to metallic-roughness; the specular colour map is approximated by its factor."
                            : "Spec-gloss material converted to metallic-roughness.");
                    }
                    if (s.normal_texture.texture) m.normalStrength = s.normal_texture.scale;
                    m.alphaMasked = s.alpha_mode == cgltf_alpha_mode_mask; m.alphaBlend = s.alpha_mode == cgltf_alpha_mode_blend;
                    m.alphaCutoff = s.alpha_mode == cgltf_alpha_mode_blend ? 0.5f : s.alpha_cutoff; m.doubleSided = s.double_sided != 0;
                    if (!m.alphaMasked && !m.alphaBlend) m.baseColor[3] = 1;
                    // Relief for opaque surfaces only (alpha-tested foliage and decals would shift their cut-outs).
                    if (heightMaps && s.normal_texture.texture && !m.alphaMasked && !m.alphaBlend) m.heightTexture = HeightTexture(s.normal_texture, s.normal_texture.scale, m.heightScale);
                }
                Require(asset.materials.size() < 65536, "Too many materials.");
                const auto index = static_cast<std::uint32_t>(asset.materials.size());
                asset.materials.push_back(std::move(m)); materials.emplace(source, index);
                return index;
            }
            // KHR_texture_transform: E999 materials have no UV transform, so the material's transform is applied to the UVs
            // (uv' = offset + R(rotation) * (scale * uv), glTF order). Textures of one material normally share one
            // mapping; when they differ the base colour's transform wins and a warning is written.
            std::set<const cgltf_material*> mixedUvWarned;
            const cgltf_texture_transform* UvTransform(const cgltf_material* source)
            {
                if (!source) return nullptr;
                const auto& s = *source;
                const cgltf_texture_view* views[] = {&s.pbr_metallic_roughness.base_color_texture, &s.pbr_specular_glossiness.diffuse_texture,
                    &s.pbr_metallic_roughness.metallic_roughness_texture, &s.normal_texture, &s.occlusion_texture, &s.emissive_texture,
                    &s.pbr_specular_glossiness.specular_glossiness_texture};
                const cgltf_texture_transform* chosen = nullptr; bool any = false, mixed = false;
                const auto same = [](const cgltf_texture_transform& a, const cgltf_texture_transform& b) {
                    return a.offset[0] == b.offset[0] && a.offset[1] == b.offset[1] && a.rotation == b.rotation && a.scale[0] == b.scale[0] && a.scale[1] == b.scale[1]; };
                static const cgltf_texture_transform identity{{0, 0}, 0, {1, 1}, 0, 0};
                for (const auto* view : views)
                {
                    if (!view->texture) continue;
                    const auto& t = view->has_transform ? view->transform : identity;
                    if (!any) { chosen = &t; any = true; }
                    else if (!same(*chosen, t)) mixed = true;
                }
                if (mixed && mixedUvWarned.insert(source).second)
                    result.warnings.push_back("Material '" + std::string(s.name ? s.name : "") + "' uses different texture transforms per map; the base colour transform is used for all.");
                return chosen && !same(*chosen, identity) ? chosen : nullptr;
            }
            void Primitive(const cgltf_primitive& p, FXMMATRIX world, const std::string& name,const cgltf_skin* skin=nullptr,const cgltf_node* attachment=nullptr)
            {
                Require(p.type == cgltf_primitive_type_triangles && !p.has_draco_mesh_compression && p.targets_count <= MaxMorphTargets,
                    "Only uncompressed TRIANGLES and up to twelve morph targets per part are supported.");
                Require(p.extensions_count == 0, "Primitive extensions are unsupported.");
                // Material variants (CAD configurations / appearances): the default material is used.
                if (p.mappings_count) result.warnings.push_back("Material variants were ignored; each part uses its default material.");
                std::size_t count = 0;
                for (cgltf_size i = 0; i < p.attributes_count; ++i)
                {
                    const auto& a = p.attributes[i];
                    Require((a.type!=cgltf_attribute_type_joints&&a.type!=cgltf_attribute_type_weights)||a.index==0,"Only four joint influences are supported.");
                    if (a.type == cgltf_attribute_type_position && a.index == 0) count = a.data->count;
                }
                Require(count > 0 && count <= 4000000, "Missing positions or vertex count exceeds 4000000.");
                auto positions = Attribute(p, cgltf_attribute_type_position, cgltf_type_vec3, count, true);
                auto normals = Attribute(p, cgltf_attribute_type_normal, cgltf_type_vec3, count);
                auto uvs = Attribute(p, cgltf_attribute_type_texcoord, cgltf_type_vec2, count);
                auto colors = Attribute(p, cgltf_attribute_type_color, cgltf_type_vec4, count);
                auto tangents = Attribute(p, cgltf_attribute_type_tangent, cgltf_type_vec4, count);
                auto joints=Attribute(p,cgltf_attribute_type_joints,cgltf_type_vec4,count);auto weights=Attribute(p,cgltf_attribute_type_weights,cgltf_type_vec4,count);Require(!skin||(!joints.empty()&&!weights.empty()),"Skin needs JOINTS_0 / WEIGHTS_0.");AssetMesh mesh; mesh.name = name;
                const auto indexCount = p.indices ? p.indices->count : count;
                Require(indexCount && indexCount <= 24000000 && indexCount % 3 == 0, "Invalid triangle index count.");
                mesh.indices.resize(indexCount);
                if (p.indices)
                {
                    Require(p.indices->type == cgltf_type_scalar && !p.indices->is_sparse
                        && (p.indices->component_type == cgltf_component_type_r_8u || p.indices->component_type == cgltf_component_type_r_16u
                            || p.indices->component_type == cgltf_component_type_r_32u), "Unsupported index accessor.");
                    Require(cgltf_accessor_unpack_indices(p.indices, mesh.indices.data(), 4, indexCount) == indexCount, "Cannot read indices.");
                }
                else std::iota(mesh.indices.begin(), mesh.indices.end(), 0u);
                for (auto index : mesh.indices) Require(index < count, "Index exceeds vertex count.");
                const auto material = Material(p.material);
                const auto& m = asset.materials[material];
                Require(!uvs.empty() || (m.albedoTexture.empty() && m.normalTexture.empty() && m.roughnessTexture.empty() && m.metallicTexture.empty() && m.emissiveTexture.empty() && m.occlusionTexture.empty()),
                    "Textured primitive is missing TEXCOORD_0.");
                mesh.vertices.resize(count);
                for (std::size_t i = 0; i < count; ++i)
                {
                    auto& v = mesh.vertices[i];if(skin){float total=0;for(unsigned j=0;j<4;++j){auto index=joints[i*4+j];Require(index>=0&&index<skin->joints_count&&std::floor(index)==index,"Invalid skin joint.");v.joints[j]=boneIndices.at(skin->joints[unsigned(index)]);v.weights[j]=weights[i*4+j];Require(v.weights[j]>=0,"Negative skin weight.");total+=v.weights[j];}Require(total>0,"Zero skin weights.");for(auto& weight:v.weights)weight/=total;}
                    std::copy_n(positions.data() + i*3, 3, v.position.begin());
                    if (!normals.empty()) std::copy_n(normals.data() + i*3, 3, v.normal.begin());
                    if (!uvs.empty()) std::copy_n(uvs.data() + i*2, 2, v.uv.begin());
                    if (!colors.empty()) std::copy_n(colors.data() + i*4, 4, v.color.begin());
                    if (!tangents.empty()) std::copy_n(tangents.data() + i*4, 4, v.tangent.begin());
                }
                if (const auto* uvTransform = uvs.empty() ? nullptr : UvTransform(p.material))
                {
                    const float c = std::cos(uvTransform->rotation), s = std::sin(uvTransform->rotation);
                    for (auto& v : mesh.vertices)
                    {
                        const float u = v.uv[0] * uvTransform->scale[0], w = v.uv[1] * uvTransform->scale[1];
                        v.uv = {c * u + s * w + uvTransform->offset[0], -s * u + c * w + uvTransform->offset[1]};
                    }
                    // Supplied tangents follow the untransformed UVs (rotation or mirroring changes them): regenerate.
                    if (!tangents.empty()) { tangents.clear(); for (auto& v : mesh.vertices) v.tangent = {0, 0, 0, 0}; }
                }
                if (normals.empty())
                {
                    Require(indexCount <= 4000000, "Flat normal generation exceeds vertex limit.");
                    std::vector<AssetVertex> flat;
                    flat.reserve(indexCount);
                    for (std::size_t i = 0; i < indexCount; i += 3)
                    {
                        auto a = mesh.vertices[mesh.indices[i]], b = mesh.vertices[mesh.indices[i+1]], c = mesh.vertices[mesh.indices[i+2]];
                        const auto n = Store(NormalizeOr(XMVector3Cross(Vec(b.position) - Vec(a.position), Vec(c.position) - Vec(a.position)), XMVectorSet(0,1,0,0)));
                        a.normal = b.normal = c.normal = n;
                        flat.push_back(a); flat.push_back(b); flat.push_back(c);
                    }
                    mesh.vertices = std::move(flat);
                    std::iota(mesh.indices.begin(), mesh.indices.end(), 0u);
                }
                // UV tangents (C-10): glTF TANGENT, else MikkTSpace for textured meshes without morph targets
                // (morph deltas are indexed by the original vertices). Others store w = 0 = no tangent.
                bool uvTangents = !tangents.empty();
                if (!uvTangents && !uvs.empty() && !p.targets_count) uvTangents = GenerateTangents(mesh.vertices, mesh.indices);
                const auto transform = (skin?XMMatrixIdentity():world) * XMMatrixScaling(1,1,-1);
                const float determinant = XMVectorGetX(XMMatrixDeterminant(transform));
                Require(std::isfinite(determinant) && std::abs(determinant) > 1e-12f, "Singular or invalid node transform.");
                const auto normalMatrix = XMMatrixTranspose(XMMatrixInverse(nullptr, transform));
                for (auto& v : mesh.vertices)
                {
                    v.position = Store(XMVector3TransformCoord(Vec(v.position), transform));
                    const auto normal = NormalizeOr(XMVector3TransformNormal(Vec(v.normal), normalMatrix), XMVectorSet(0,1,0,0));
                    v.normal = Store(normal);
                    XMVECTOR tangent;
                    if (uvTangents && v.tangent[3] != 0)
                    {
                        tangent = XMVector3TransformNormal(XMVectorSet(v.tangent[0],v.tangent[1],v.tangent[2],0), transform);
                        const auto axis = std::abs(XMVectorGetY(normal)) < .99f ? XMVectorSet(0,1,0,0) : XMVectorSet(1,0,0,0);
                        tangent = NormalizeOr(tangent - normal * XMVector3Dot(tangent, normal), XMVector3Normalize(XMVector3Cross(axis, normal)));
                        v.tangent[3] *= determinant < 0 ? -1.0f : 1.0f;
                    }
                    else
                    {
                        const auto axis = std::abs(v.normal[1]) < .99f ? XMVectorSet(0,1,0,0) : XMVectorSet(1,0,0,0);
                        tangent = Normalize(XMVector3Cross(axis, normal));
                        v.tangent[3] = 0;
                    }
                    const auto t = Store(tangent);
                    std::copy(t.begin(), t.end(), v.tangent.begin());
                }
                if(!skin&&!asset.bones.empty()){for(auto& v:mesh.vertices){v.joints={boneIndices.at(attachment),0,0,0};v.weights={1,0,0,0};}}
                if (determinant < 0)
                    for (std::size_t i = 0; i < indexCount; i += 3) std::swap(mesh.indices[i+1], mesh.indices[i+2]);
                if(p.targets_count){Require(!normals.empty(),"Morph mesh needs exported normals.");mesh.morphNode=boneIndices.at(attachment);for(cgltf_size m=0;m<p.targets_count;++m){cgltf_primitive target{};target.attributes=p.targets[m].attributes;target.attributes_count=p.targets[m].attributes_count;auto deltas=Attribute(target,cgltf_attribute_type_position,cgltf_type_vec3,count);auto normalDeltas=Attribute(target,cgltf_attribute_type_normal,cgltf_type_vec3,count);AssetMorph morph;morph.name=attachment->mesh->target_names_count>m&&attachment->mesh->target_names[m]?attachment->mesh->target_names[m]:"Morph_"+std::to_string(m);if(attachment->weights_count>m)morph.weight=attachment->weights[m];else if(attachment->mesh->weights_count>m)morph.weight=attachment->mesh->weights[m];for(size_t v=0;v<count;++v){auto position=deltas.empty()?XMVectorZero():XMVectorSet(deltas[v*3],deltas[v*3+1],deltas[v*3+2],0);auto n=normalDeltas.empty()?XMVectorZero():XMVectorSet(normalDeltas[v*3],normalDeltas[v*3+1],normalDeltas[v*3+2],0);morph.positions.push_back(Store(XMVector3TransformNormal(position,transform)));morph.normals.push_back(Store(XMVector3TransformNormal(n,normalMatrix)));}mesh.morphs.push_back(std::move(morph));}}
                outputBytes += mesh.vertices.size()*64 + mesh.indices.size()*4 + name.size() + 64;
                Require(outputBytes <= 2047ull*1024*1024 && asset.meshes.size() < 65536, "Converted model exceeds E999 limits.");
                AssetObject object; object.name = name;
                object.mesh = static_cast<std::uint32_t>(asset.meshes.size()); object.material = material;
                asset.meshes.push_back(std::move(mesh)); asset.objects.push_back(std::move(object));
            }
        };
        void WriteOutput(const fs::path& output, const Importer& importer)
        {
            const auto parent = output.parent_path();
            const auto textures = parent / fs::u8path(importer.textureFolder);
            Require(!fs::exists(output) && !fs::exists(textures), "Output model or texture folder already exists; choose a new output name.");
            fs::create_directories(parent);
            std::random_device random;
            fs::path stage;
            for (int i = 0; i < 32; ++i)
            {
                stage = parent / (".e999-stage-" + std::to_string(random()));
                if (fs::create_directory(stage)) break;
                stage.clear();
            }
            Require(!stage.empty(), "Cannot create staging folder.");
            const auto stagedTextures = stage / "textures";
            std::vector<fs::path> stagedFiles;
            bool movedTextures = false;
            const auto cleanup = [&]
            {
                std::error_code ignored;
                for (const auto& path : stagedFiles) fs::remove(path, ignored);
                fs::remove(stagedTextures, ignored); fs::remove(stage, ignored);
            };
            try
            {
                const auto stagedModel = stage / "model.E999";
                stagedFiles.push_back(stagedModel);
                E999File::Save(stagedModel, importer.asset);
                if (!importer.images.empty())
                {
                    fs::create_directory(stagedTextures);
                    for (const auto& image : importer.images)
                    {
                        const auto target = stagedTextures / image.name;
                        stagedFiles.push_back(target); fs::rename(importer.spill / image.name, target);
                    }
                    e999::RenameWithRetry(stagedTextures, textures); movedTextures = true;
                }
                e999::RenameWithRetry(stagedModel, output);
                cleanup();
            }
            catch (...)
            {
                if (movedTextures)
                {
                    std::error_code ignored;
                    fs::rename(textures, stagedTextures, ignored);
                }
                cleanup(); throw;
            }
        }
    }
        // Displacement (--displace): meshes whose material has a height map are subdivided (each level splits every triangle
        // into four, attributes, skin weights and morph deltas interpolated) and every vertex moves along its normal by
        // (height - 0.5) x amount metres. Vertices at one position (UV seams) move together, so seams never crack. Normals and
        // the normal map still carry the fine detail; parallax is switched off for those materials (the relief is real now).
        void Subdivide(AssetMesh& mesh)
        {
            std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> middles;
            auto middle = [&](std::uint32_t a, std::uint32_t b)
            {
                const auto key = std::make_pair(std::min(a, b), std::max(a, b));
                if (const auto found = middles.find(key); found != middles.end()) return found->second;
                const AssetVertex& va = mesh.vertices[a]; const AssetVertex& vb = mesh.vertices[b]; AssetVertex m;
                for (int k = 0; k < 3; ++k) m.position[k] = (va.position[k] + vb.position[k]) * .5f;
                float n = 0; for (int k = 0; k < 3; ++k) { m.normal[k] = va.normal[k] + vb.normal[k]; n += m.normal[k] * m.normal[k]; }
                n = std::sqrt(n); for (int k = 0; k < 3; ++k) m.normal[k] = n > 1e-12f ? m.normal[k] / n : va.normal[k];
                float tl = 0; for (int k = 0; k < 3; ++k) { m.tangent[k] = va.tangent[k] + vb.tangent[k]; tl += m.tangent[k] * m.tangent[k]; }
                tl = std::sqrt(tl); for (int k = 0; k < 3; ++k) m.tangent[k] = tl > 1e-12f ? m.tangent[k] / tl : va.tangent[k]; m.tangent[3] = va.tangent[3];
                for (int k = 0; k < 2; ++k) m.uv[k] = (va.uv[k] + vb.uv[k]) * .5f;
                for (int k = 0; k < 4; ++k) m.color[k] = (va.color[k] + vb.color[k]) * .5f;
                // Skin: the union of both vertices' joints at half weight, strongest four kept, renormalised.
                std::map<std::uint32_t, float> weights; for (const auto* v : {&va, &vb}) for (int k = 0; k < 4; ++k) if (v->weights[k] > 0) weights[v->joints[k]] += v->weights[k] * .5f;
                std::vector<std::pair<float, std::uint32_t>> sorted; for (auto& [joint, weight] : weights) sorted.push_back({weight, joint}); std::sort(sorted.rbegin(), sorted.rend());
                float total = 0; for (size_t k = 0; k < sorted.size() && k < 4; ++k) total += sorted[k].first;
                for (size_t k = 0; k < 4; ++k) { m.joints[k] = k < sorted.size() ? sorted[k].second : 0; m.weights[k] = k < sorted.size() && total > 0 ? sorted[k].first / total : 0; }
                const auto index = std::uint32_t(mesh.vertices.size()); mesh.vertices.push_back(m);
                for (auto& morph : mesh.morphs)
                {
                    std::array<float, 3> p{}, q{}; for (int k = 0; k < 3; ++k) { p[k] = (morph.positions[a][k] + morph.positions[b][k]) * .5f; q[k] = (morph.normals[a][k] + morph.normals[b][k]) * .5f; }
                    morph.positions.push_back(p); morph.normals.push_back(q);
                }
                middles.emplace(key, index); return index;
            };
            std::vector<std::uint32_t> indices; indices.reserve(mesh.indices.size() * 4);
            for (size_t t = 0; t + 2 < mesh.indices.size(); t += 3)
            {
                const auto a = mesh.indices[t], b = mesh.indices[t + 1], c = mesh.indices[t + 2];
                const auto ab = middle(a, b), bc = middle(b, c), ca = middle(c, a);
                for (auto i : {a, ab, ca, ab, b, bc, ca, bc, c, ab, bc, ca}) indices.push_back(i);
            }
            mesh.indices = std::move(indices);
        }
        float SampleHeight(const ConverterImage& image, float u, float v)
        {
            const float fx = u * image.width - .5f, fy = v * image.height - .5f; const int x0 = int(std::floor(fx)), y0 = int(std::floor(fy)); const float ax = fx - x0, ay = fy - y0;
            auto at = [&](int x, int y) { x = (x % int(image.width) + int(image.width)) % int(image.width); y = (y % int(image.height) + int(image.height)) % int(image.height); return image.pixels[(size_t(y) * image.width + x) * 4] / 255.f; };
            return (at(x0, y0) * (1 - ax) + at(x0 + 1, y0) * ax) * (1 - ay) + (at(x0, y0 + 1) * (1 - ax) + at(x0 + 1, y0 + 1) * ax) * ay;
        }
        void Displace(ModelAsset& asset, const std::map<std::string, ConverterImage>& heights, float amount, unsigned levels, std::vector<std::string>& warnings)
        {
            std::set<std::uint32_t> done, displacedMaterials;
            for (const auto& object : asset.objects)
            {
                auto& material = asset.materials[object.material];
                const auto height = heights.find(material.heightTexture);
                if (material.heightTexture.empty() || height == heights.end() || !done.insert(object.mesh).second) continue;
                auto& mesh = asset.meshes[object.mesh];
                unsigned level = levels; while (level > 0 && (mesh.vertices.size() << (2 * level)) > 3000000) --level;
                if (level < levels) warnings.push_back("Mesh '" + mesh.name + "' was subdivided " + std::to_string(level) + " times for displacement (vertex limit).");
                for (unsigned l = 0; l < level; ++l) Subdivide(mesh);
                // One offset per position: the mean of each copy's (height - 0.5) x amount along its normal.
                std::map<std::array<long long, 3>, std::pair<std::array<float, 3>, int>> offsets;
                auto key = [](const AssetVertex& v) { return std::array<long long, 3>{std::llround(double(v.position[0]) * 1e5), std::llround(double(v.position[1]) * 1e5), std::llround(double(v.position[2]) * 1e5)}; };
                for (const auto& v : mesh.vertices)
                {
                    const float d = (SampleHeight(height->second, v.uv[0] * material.uvScale[0], v.uv[1] * material.uvScale[1]) - .5f) * amount;
                    auto& entry = offsets[key(v)]; for (int k = 0; k < 3; ++k) entry.first[k] += v.normal[k] * d; ++entry.second;
                }
                for (auto& v : mesh.vertices) { const auto& entry = offsets.at(key(v)); for (int k = 0; k < 3; ++k) v.position[k] += entry.first[k] / float(entry.second); }
                displacedMaterials.insert(object.material);
            }
            for (auto m : displacedMaterials) asset.materials[m].heightScale = 0;
            if (displacedMaterials.empty()) warnings.push_back("--displace: no material has a height map (height maps come from opaque materials' normal maps).");
        }
    ConversionResult ConvertGlb(const std::filesystem::path& input, const std::filesystem::path& outputPath, const ConversionOptions& conversion)
    {
        Require(std::isfinite(conversion.displace) && conversion.displace >= 0 && conversion.displace <= 1 && conversion.subdivide <= 4, "Displacement must be 0..1 m and subdivision 0..4 levels.");
        repairedVectors = 0;auto bytes = Read(input);
        Require(U32(bytes.data()) == 0x46546c67 && U32(bytes.data()+4) == 2 && U32(bytes.data()+8) == bytes.size(), "Invalid GLB 2.0 header/length.");
        const auto output = fs::absolute(outputPath).lexically_normal();
        auto extension = output.extension().wstring();
        std::transform(extension.begin(), extension.end(), extension.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towupper(c)); });
        Require(extension == L".E999", "Output extension must be .E999.");
        cgltf_options options{}; options.type = cgltf_file_type_glb;
        cgltf_data* raw = nullptr;
        const auto parsed = cgltf_parse(&options, bytes.data(), bytes.size(), &raw);
        Require(parsed == cgltf_result_success, "Cannot parse GLB (cgltf error " + std::to_string(parsed) + ").");
        std::unique_ptr<cgltf_data, decltype(&cgltf_free)> data(raw, cgltf_free);
        Require(data->buffers_count == 1 && !data->buffers[0].uri && data->bin, "Use a self-contained GLB with one embedded buffer.");
        Require(data->buffers[0].size <= data->bin_size, "Truncated GLB binary chunk.");
        data->buffers[0].data = const_cast<void*>(data->bin);
        // Several skins are one skeleton when every joint they share has the same inverse bind matrix (VRoid / VRM split
        // body, face and hair into three skins over the same bones). Different bind poses for one joint are two rigs.
        if(data->skins_count>1){std::map<const cgltf_node*,std::array<float,16>> binds;for(cgltf_size s=0;s<data->skins_count;++s){const auto& skin=data->skins[s];for(cgltf_size j=0;j<skin.joints_count;++j){std::array<float,16> m{};if(skin.inverse_bind_matrices)Require(cgltf_accessor_read_float(skin.inverse_bind_matrices,j,m.data(),16),"Cannot read inverse bind matrix.");else m={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
          auto [found,added]=binds.emplace(skin.joints[j],m);if(!added)for(int k=0;k<16;++k)Require(std::abs(found->second[k]-m[k])<=1e-4f*std::max(1.f,std::abs(m[k])),"Import one skeleton per GLB (skins disagree on a joint's bind pose).");}}}
        Require(data->nodes_count <= 65536 && data->accessors_count <= 1000000, "GLB scene is too large.");
        for (cgltf_size i = 0; i < data->extensions_required_count; ++i)
        {
            Require(std::strcmp(data->extensions_required[i], "KHR_draco_mesh_compression") != 0,
                "Draco-compressed GLB. Export again with Draco compression off (SOLIDWORKS: Tools > Options > System Options > Export > Extended Reality; Blender: glTF export > Compression).");
            Require(std::strcmp(data->extensions_required[i], "KHR_materials_ior") == 0 || std::strcmp(data->extensions_required[i], "KHR_texture_transform") == 0,
                std::string("Unsupported required extension: ") + data->extensions_required[i]);
        }
        for (cgltf_size i = 0; i < data->buffer_views_count; ++i)
            Require(!data->buffer_views[i].has_meshopt_compression, "Meshopt compression is unsupported.");
        Require(cgltf_validate(data.get()) == cgltf_result_success, "GLB structure/accessor validation failed.");
        Importer importer;
        // Levels exported with node animation (no skin, no morphs) and more than 128 nodes import as
        // static geometry: their animation is dropped with a warning.
        bool morphs=false;for(cgltf_size i=0;i<data->meshes_count;++i)for(cgltf_size j=0;j<data->meshes[i].primitives_count;++j)morphs=morphs||data->meshes[i].primitives[j].targets_count>0;
        const bool staticLevel=!data->skins_count&&!morphs&&data->animations_count&&data->nodes_count>128;struct RestoreAnimations{cgltf_data* data;cgltf_size count;~RestoreAnimations(){data->animations_count=count;}} restore{data.get(),data->animations_count};/* cgltf_free needs the real count */
        if(staticLevel){importer.result.warnings.push_back("Node animation ignored: imported as static level geometry.");data->animations_count=0;}
        bool animated=data->skins_count||data->animations_count;for(cgltf_size i=0;i<data->meshes_count;++i)for(cgltf_size j=0;j<data->meshes[i].primitives_count;++j)animated=animated||data->meshes[i].primitives[j].targets_count>0;if(animated){Require(data->nodes_count<=256,"Skeleton asset supports at most 256 nodes including helpers.");std::set<const cgltf_node*> visiting;std::function<void(const cgltf_node*)> bone=[&](const cgltf_node* node){if(importer.boneIndices.count(node))return;Require(visiting.insert(node).second,"Cyclic rig hierarchy.");if(node->parent)bone(node->parent);AssetBone b;b.name=node->name?node->name:"Bone";b.parent=node->parent?int(importer.boneIndices.at(node->parent)):-1;float values[16];cgltf_node_transform_local(node,values);XMFLOAT4X4 source;std::memcpy(&source,values,64);auto h=XMMatrixScaling(1,1,-1);XMVECTOR scale,rotation,position;Require(XMMatrixDecompose(&scale,&rotation,&position,h*XMLoadFloat4x4(&source)*h),"Bone matrix cannot be decomposed.");b.position=Store(position);b.scale=Store(scale);XMFLOAT4 q;XMStoreFloat4(&q,rotation);b.rotation={q.x,q.y,q.z,q.w};float worldValues[16];cgltf_node_transform_world(node,worldValues);XMFLOAT4X4 world,identity;std::memcpy(&world,worldValues,64);XMStoreFloat4x4(&identity,XMMatrixInverse(nullptr,h*XMLoadFloat4x4(&world)*h));identity._14=identity._24=identity._34=0;identity._44=1;/* affine; float noise from the inverse */std::memcpy(b.inverseBind.data(),&identity,64);importer.boneIndices[node]=unsigned(importer.asset.bones.size());importer.asset.bones.push_back(b);visiting.erase(node);};for(cgltf_size i=0;i<data->nodes_count;++i)bone(&data->nodes[i]);for(cgltf_size s=0;s<data->skins_count;++s){auto& skin=data->skins[s];for(cgltf_size j=0;j<skin.joints_count;++j){float values[16];if(skin.inverse_bind_matrices){Require(cgltf_accessor_read_float(skin.inverse_bind_matrices,j,values,16),"Cannot read inverse bind matrix.");}else {XMFLOAT4X4 identity;XMStoreFloat4x4(&identity,XMMatrixIdentity());std::memcpy(values,&identity,64);}XMFLOAT4X4 source,target;std::memcpy(&source,values,64);auto h=XMMatrixScaling(1,1,-1);XMStoreFloat4x4(&target,h*XMLoadFloat4x4(&source)*h);/* exporters (Blender) leave ~1e-7 noise in the affine column; the format requires it exact */for(float* v:{&target._14,&target._24,&target._34}){Require(std::abs(*v)<1e-4f,"Inverse bind matrix is not affine.");*v=0;}Require(std::abs(target._44-1)<1e-4f,"Inverse bind matrix is not affine.");target._44=1;std::memcpy(importer.asset.bones[importer.boneIndices.at(skin.joints[j])].inverseBind.data(),&target,64);}}
        for(cgltf_size i=0;i<data->animations_count;++i){const auto& source=data->animations[i];AssetClip clip;clip.name=source.name?source.name:"Clip_"+std::to_string(i);for(cgltf_size j=0;j<source.channels_count;++j){const auto& channel=source.channels[j];const auto& sampler=*channel.sampler;Require(sampler.interpolation!=cgltf_interpolation_type_cubic_spline,"Export LINEAR or STEP animation (bake cubic curves).");AssetTrack track;track.bone=importer.boneIndices.at(channel.target_node);track.channel=channel.target_path==cgltf_animation_path_type_translation?0:channel.target_path==cgltf_animation_path_type_rotation?1:channel.target_path==cgltf_animation_path_type_scale?2:3;track.step=sampler.interpolation==cgltf_interpolation_type_step;Require(track.channel!=3||(channel.target_node->mesh&&channel.target_node->mesh->primitives_count),"Morph animation requires a mesh node.");unsigned components=track.channel==3?unsigned(channel.target_node->mesh->primitives[0].targets_count):1;Require(components>0&&components<=MaxMorphTargets&&sampler.input->count*components==sampler.output->count&&sampler.input->count<=10000,"Invalid animation sampler.");for(cgltf_size k=0;k<sampler.input->count;++k){AssetKey key;Require(cgltf_accessor_read_float(sampler.input,k,&key.time,1),"Cannot decode key time.");if(track.channel==3){for(unsigned m=0;m<components;++m)Require(cgltf_accessor_read_float(sampler.output,k*components+m,&key.value[m],1),"Cannot decode morph weight.");}else Require(cgltf_accessor_read_float(sampler.output,k,key.value.data(),track.channel==1?4:3),"Cannot decode animation key.");if(track.channel==0)key.value[2]*=-1;else if(track.channel==1){key.value[0]*=-1;key.value[1]*=-1;}clip.duration=std::max(clip.duration,key.time);track.keys.push_back(key);}clip.tracks.push_back(std::move(track));}clip.duration=std::max(clip.duration,1.f/60);importer.asset.clips.push_back(std::move(clip));}}
        else Require(data->animations_count==0,"Animation-only GLB requires an embedded skin/model.");
        importer.textureFolder = output.stem().u8string() + "_textures";
        { char* value = nullptr; size_t length = 0; if (_dupenv_s(&value, &length, "E999_CONVERT_HEIGHT") == 0 && value) { importer.heightMaps = value[0] != '0'; std::free(value); } } // =0: no parallax height maps
        {std::random_device random;fs::create_directories(output.parent_path());for(int i=0;i<32&&importer.spill.empty();++i){auto candidate=output.parent_path()/(".e999-spill-"+std::to_string(random()));if(fs::create_directory(candidate))importer.spill=candidate;}Require(!importer.spill.empty(),"Cannot create texture spill folder.");}
        struct Spill{fs::path path;~Spill(){std::error_code ignored;fs::remove_all(path,ignored);}} spill{importer.spill};
        std::set<const cgltf_node*> seen; std::size_t zeroScaleObjects = 0, lineParts = 0;
        std::function<void(const cgltf_node*, const XMMATRIX&, unsigned)> visit;
        visit = [&](const cgltf_node* node, const XMMATRIX& parent, unsigned depth)
        {
            XMMATRIX world;
            // Errors name the object (the Blender object / glTF node) so the user knows what to fix.
            try {
            Require(depth < 256 && seen.insert(node).second, "Cyclic, repeated or excessively deep scene node.");
            Require(!node->has_mesh_gpu_instancing && node->extensions_count == 0, "Unsupported node extension.");
            float values[16]; cgltf_node_transform_local(node, values);
            for (float value : values) Require(std::isfinite(value), "Invalid transform value.");
            Require(values[3] == 0 && values[7] == 0 && values[11] == 0 && values[15] == 1, "Node matrix must be affine.");
            XMFLOAT4X4 local; std::memcpy(&local, values, sizeof(local));
            world = XMLoadFloat4x4(&local) * parent;
            if (node->camera || node->light) importer.result.warnings.push_back("Camera/light omitted; only model geometry is converted.");
            // Zero scale hides an object in animated scenes (Zero-Day Measure Seven): it has no visible geometry, so it is
            // skipped with a warning instead of failing the whole level.
            const bool hidden = node->mesh && !node->skin && std::abs(XMVectorGetX(XMMatrixDeterminant(world))) <= 1e-12f;
            if (hidden) ++zeroScaleObjects;
            if (node->mesh && !hidden)
                for (cgltf_size i = 0; i < node->mesh->primitives_count; ++i)
                    // CAD exports (SOLIDWORKS extended reality) can add edge lines and points: only triangles are geometry.
                    if (node->mesh->primitives[i].type != cgltf_primitive_type_triangles) ++lineParts;
                    else importer.Primitive(node->mesh->primitives[i], world,
                        std::string(node->name ? node->name : "Object") + "_" + std::to_string(i),node->skin,node);
            } catch (const std::exception& error) {
                const std::string message = error.what();
                if (message.rfind("Object '", 0) == 0) throw;
                throw std::runtime_error("Object '" + std::string(node->name && *node->name ? node->name : "(unnamed node)") + "'" + (node->mesh && node->mesh->name && *node->mesh->name ? " (mesh '" + std::string(node->mesh->name) + "')" : std::string()) + ": " + message);
            }
            for (cgltf_size i = 0; i < node->children_count; ++i) visit(node->children[i], world, depth+1);
        };
        const auto* scene = data->scene ? data->scene : (data->scenes_count ? &data->scenes[0] : nullptr);
        if (scene)
            for (cgltf_size i = 0; i < scene->nodes_count; ++i) visit(scene->nodes[i], XMMatrixIdentity(), 0);
        else
            for (cgltf_size i = 0; i < data->nodes_count; ++i)
                if (!data->nodes[i].parent) visit(&data->nodes[i], XMMatrixIdentity(), 0);
        Require(!importer.asset.objects.empty(), "Selected scene contains no mesh objects.");
        if (conversion.displace > 0) Displace(importer.asset, importer.heightImages, conversion.displace, conversion.subdivide, importer.result.warnings);
        E999File::Validate(importer.asset);
        WriteOutput(output, importer);
        importer.result.meshes = importer.asset.meshes.size();
        importer.result.materials = importer.asset.materials.size();
        importer.result.objects = importer.asset.objects.size();
        auto& warnings = importer.result.warnings;
        if (lineParts) warnings.push_back(std::to_string(lineParts) + " line / point / strip parts (CAD edges) were skipped; only triangles are imported.");
        if (zeroScaleObjects) warnings.push_back(std::to_string(zeroScaleObjects) + " zero-scale (hidden) objects were skipped.");
        if (repairedVectors) warnings.push_back(std::to_string(repairedVectors) + " degenerate normals / tangents were replaced.");
        std::sort(warnings.begin(), warnings.end()); warnings.erase(std::unique(warnings.begin(), warnings.end()), warnings.end());
        return importer.result;
    }
}

