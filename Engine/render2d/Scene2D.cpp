#include "Scene2D.h"
#include "Engine/authoring/Hierarchy.h"
#include "Engine/authoring/ProjectDocument.h"
#include "Engine/renderer/resources/ImageData.h"
#include "Engine/renderer/resources/Texture.h"
#include <algorithm>
#include <cmath>
#include <tuple>

namespace e999
{
    namespace
    {
        void Tint(const AuthoringObject& node, float (&color)[4])
        {
            for (int i = 0; i < 3; ++i) color[i] = SrgbToLinear(node.color[i]);
            color[3] = std::clamp(node.spriteAlpha, 0.f, 1.f);
        }
        // Half a texel inwards for linear filtering so neighbouring frames / tiles do not bleed in.
        void Inset(float (&uv)[4], const Texture* texture, bool point)
        {
            if (point || !texture) return;
            const float du = .5f / float(std::max<std::uint64_t>(texture->Width(), 1)), dv = .5f / float(std::max<std::uint64_t>(texture->Height(), 1));
            uv[0] += uv[0] < uv[2] ? du : -du; uv[2] -= uv[0] < uv[2] ? du : -du;
            uv[1] += uv[1] < uv[3] ? dv : -dv; uv[3] -= uv[1] < uv[3] ? dv : -dv;
        }
        bool Overlaps(const std::array<float, 4>& view, float cx, float cy, float radius)
        {
            return cx + radius >= view[0] && cx - radius <= view[2] && cy + radius >= view[1] && cy - radius <= view[3];
        }
        // 9-slice: the frame (uv u0 v0 u1 v1, unflipped) cut by the node's pixel borders into up to nine quads. Corners keep
        // border / sliceUnits world units (shrunk together when the quad is smaller), edges and centre stretch. A flip
        // mirrors the placement and the uv of every piece.
        void Slice(const AuthoringObject& node, const Sprite2D& base, const float (&frame)[4], unsigned columns, unsigned rows,
            float sx, float sy, std::vector<Sprite2D>& out)
        {
            const float frameW = float(base.texture->Width()) / float(columns), frameH = float(base.texture->Height()) / float(rows);
            const float l = std::min(node.slice[0], frameW), r = std::min(node.slice[1], frameW - l);
            const float t = std::min(node.slice[2], frameH), b = std::min(node.slice[3], frameH - t);
            const float unit = std::max(node.sliceUnits, .01f);
            float wl = l / unit, wr = r / unit, wt = t / unit, wb = b / unit;
            if (wl + wr > sx) { const float k = sx / (wl + wr); wl *= k; wr *= k; }
            if (wt + wb > sy) { const float k = sy / (wt + wb); wt *= k; wb *= k; }
            const float px[4]{0, l, frameW - r, frameW}, py[4]{0, t, frameH - b, frameH}; // texture pixels (y from the top)
            const float width[3]{wl, sx - wl - wr, wr}, height[3]{wt, sy - wt - wb, wb};    // world, texture order
            const float du = (frame[2] - frame[0]) / frameW, dv = (frame[3] - frame[1]) / frameH;
            const float c = base.instance.rotation[0], s = base.instance.rotation[1];
            const float ox = base.instance.position[0] - (c * node.pivot[0] * sx - s * node.pivot[1] * sy);
            const float oy = base.instance.position[1] - (s * node.pivot[0] * sx + c * node.pivot[1] * sy); // quad bottom left
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j)
                {
                    if (width[j] <= 0 || height[i] <= 0 || px[j + 1] <= px[j] || py[i + 1] <= py[i]) continue;
                    const int placedColumn = node.flipX ? 2 - j : j, placedRow = node.flipY ? 2 - i : i;
                    float x0 = 0, top = 0;
                    for (int k = 0; k < placedColumn; ++k) x0 += width[node.flipX ? 2 - k : k];
                    for (int k = 0; k < placedRow; ++k) top += height[node.flipY ? 2 - k : k];
                    const float y0 = sy - top - height[i];
                    Sprite2D piece = base;
                    auto& instance = piece.instance;
                    instance.position[0] = ox + c * x0 - s * y0;
                    instance.position[1] = oy + s * x0 + c * y0;
                    instance.size[0] = width[j]; instance.size[1] = height[i];
                    instance.pivot[0] = 0; instance.pivot[1] = 0;
                    instance.uv[0] = frame[0] + px[j] * du; instance.uv[2] = frame[0] + px[j + 1] * du;
                    instance.uv[1] = frame[1] + py[i] * dv; instance.uv[3] = frame[1] + py[i + 1] * dv;
                    if (node.flipX) std::swap(instance.uv[0], instance.uv[2]);
                    if (node.flipY) std::swap(instance.uv[1], instance.uv[3]);
                    out.push_back(piece);
                }
        }
    }

    unsigned Scene2DBuilder::Frame(const AuthoringObject& node, float time, float start)
    {
        const unsigned frames = std::max(1u, node.spriteColumns) * std::max(1u, node.spriteRows);
        unsigned frame = node.spriteFrame;
        if (node.animFps > 0 && node.animCount > 0)
        {
            const double elapsed = std::max(0.0, double(time) - double(start));
            const auto step = std::uint64_t(elapsed * node.animFps);
            const std::uint64_t offset = node.animLoop ? step % node.animCount : std::min<std::uint64_t>(step, node.animCount - 1);
            frame = node.animFirst + unsigned(offset);
        }
        return frame % frames;
    }

    bool Scene2DBuilder::SceneCamera(const AuthoringSession& session, std::uint64_t id, Camera2D& camera)
    {
        const AuthoringObject* chosen = nullptr;
        for (auto& node : session.objects)
            if (node.primitive == 6 && node.enabled && (id ? node.id == id : node.primaryCamera)) { chosen = &node; break; }
        if (!chosen) return false;
        DirectX::XMFLOAT4X4 world;
        DirectX::XMStoreFloat4x4(&world, hierarchy::World(session.objects, chosen->id));
        camera.x = world._41;
        camera.y = world._42;
        camera.rotation = std::atan2(world._12, world._11);
        camera.halfHeight = std::max(chosen->orthoSize, .01f);
        return true;
    }

    const Texture* Scene2DBuilder::Image(const GraphicsDevice& device, GraphicsContext& context, const std::filesystem::path& root, const std::string& reference, bool linear)
    {
        if (!ProjectDocument::AssetPath(reference)) { if (m_Error.empty()) m_Error = "Invalid image reference: " + reference; return nullptr; }
        const auto path = root / std::filesystem::u8path(reference);
        std::error_code error;
        const auto time = std::filesystem::last_write_time(path, error);
        auto& cached = m_Images[linear ? reference + "\n" : reference];
        if (error) { if (m_Error.empty()) m_Error = "Missing image: " + reference; cached = {}; return nullptr; }
        if (cached.texture && cached.time == time) return cached.texture.get();
        try
        {
            const auto image = ImageData::Load(path);
            cached.texture = std::make_shared<Texture>(device, context, image.width, image.height, image.pixels, linear ? TextureColorSpace::Linear : TextureColorSpace::SRGB);
            cached.time = time;
        }
        catch (const std::exception& failure)
        {
            if (m_Error.empty()) m_Error = "Cannot load image " + reference + ": " + failure.what();
            cached = {};
            cached.time = time;
        }
        return cached.texture.get();
    }

    std::shared_ptr<const TilemapData> Scene2DBuilder::Map(const std::filesystem::path& root, const std::string& reference)
    {
        if (!ProjectDocument::AssetPath(reference)) { if (m_Error.empty()) m_Error = "Invalid tilemap reference: " + reference; return nullptr; }
        const auto path = root / std::filesystem::u8path(reference);
        std::error_code error;
        const auto time = std::filesystem::last_write_time(path, error);
        auto& cached = m_Maps[reference];
        if (error) { if (m_Error.empty()) m_Error = "Missing tilemap: " + reference; cached = {}; return nullptr; }
        if (cached.map && cached.time == time) return cached.map;
        try { cached.map = std::make_shared<TilemapData>(TilemapData::Load(path)); }
        catch (const std::exception& failure) { if (m_Error.empty()) m_Error = "Cannot load tilemap " + reference + ": " + failure.what(); cached.map.reset(); }
        cached.time = time;
        return cached.map;
    }

    bool Scene2DBuilder::ImageSize(const GraphicsDevice& device, GraphicsContext& context, const std::filesystem::path& root, const std::string& reference, unsigned& width, unsigned& height)
    {
        const auto* texture = Image(device, context, root, reference);
        if (!texture) return false;
        width = unsigned(texture->Width());
        height = unsigned(texture->Height());
        return true;
    }

    void Scene2DBuilder::Build(const GraphicsDevice& device, GraphicsContext& context, const AuthoringSession& session,
        const std::array<float, 4>& view, float time, std::vector<Sprite2D>& out, Sprite2DFrame* lighting, std::vector<Sprite2D>* occluders)
    {
        m_Stats = {};
        m_Error.clear();
        m_Hits.clear();
        hierarchy::WorldTable worlds(session.objects);
        std::size_t sequence = 0;
        const float cameraX = .5f * (view[0] + view[2]), cameraY = .5f * (view[1] + view[3]);
        // Lights (point = primitive 4, spot = 5) on the sprite plane. The scene is lit when it has an enabled light;
        // the lights that can reach the view are kept (nearest first) and the occlusion map covers the view grown by
        // their reach, so a caster just outside the screen still throws its shadow in.
        std::array<float, 4> shadowView = view;
        bool casters = false;
        if (lighting)
        {
            lighting->lit = false;
            lighting->lights.clear();
            lighting->shadowSize[0] = lighting->shadowSize[1] = 0;
            for (int i = 0; i < 3; ++i) lighting->ambient[i] = SrgbToLinear(session.ambient2D[i]);
            std::vector<std::pair<float, Light2D>> found;
            float reach = 0;
            for (auto& node : session.objects)
            {
                if ((node.primitive != 4 && node.primitive != 5) || !node.enabled) continue;
                if (auto hint = session.runtimeHints.find(node.id); hint != session.runtimeHints.end() && hint->second.hidden) continue;
                lighting->lit = true;
                DirectX::XMFLOAT4X4 world;
                DirectX::XMStoreFloat4x4(&world, worlds.World(node.id));
                Light2D light;
                light.position[0] = world._41;
                light.position[1] = world._42;
                light.range = std::max(node.lightRange, .01f);
                if (!Overlaps(view, light.position[0], light.position[1], light.range)) continue;
                light.shadow = node.castsShadow ? 1.f : 0.f;
                for (int i = 0; i < 3; ++i) light.color[i] = SrgbToLinear(node.color[i]) * std::max(node.lightIntensity, 0.f);
                if (node.primitive == 5)
                {
                    const float length = std::hypot(world._11, world._12);
                    light.spot = 1;
                    light.direction[0] = length > 0 ? world._11 / length : 1;
                    light.direction[1] = length > 0 ? world._12 / length : 0;
                    const float outer = std::clamp(node.outerAngle, 1.f, 179.f), inner = std::clamp(node.innerAngle, 0.f, outer);
                    light.cosOuter = std::cos(outer * .5f * 3.14159265f / 180);
                    light.cosInner = std::cos(inner * .5f * 3.14159265f / 180);
                    if (light.cosInner <= light.cosOuter) light.cosInner = light.cosOuter + 1e-4f;
                }
                found.push_back({std::hypot(light.position[0] - cameraX, light.position[1] - cameraY), light});
            }
            std::stable_sort(found.begin(), found.end(), [](auto& a, auto& b) { return a.first < b.first; });
            if (found.size() > Sprite2DFrame::MaxLights) found.resize(Sprite2DFrame::MaxLights);
            for (auto& [distance, light] : found)
            {
                lighting->lights.push_back(light);
                if (light.shadow > 0) reach = std::max(reach, light.range);
            }
            m_Stats.lights = unsigned(lighting->lights.size());
            if (occluders && reach > 0)
            {
                const float w = view[2] - view[0], h = view[3] - view[1];
                reach = std::min(reach, std::max(w, h));
                shadowView = {view[0] - reach, view[1] - reach, view[2] + reach, view[3] + reach};
                const float sw = shadowView[2] - shadowView[0], sh = shadowView[3] - shadowView[1];
                const float density = std::min({16.f, 2048.f / sw, 2048.f / sh}); // texels per world unit
                lighting->shadowSize[0] = std::max(1u, unsigned(std::ceil(sw * density)));
                lighting->shadowSize[1] = std::max(1u, unsigned(std::ceil(sh * density)));
                std::copy(shadowView.begin(), shadowView.end(), lighting->shadowRect);
                using namespace DirectX;
                const auto projection = XMMatrixOrthographicOffCenterLH(shadowView[0], shadowView[2], shadowView[1], shadowView[3], -1, 1);
                XMStoreFloat4x4(&lighting->shadowViewProjection, projection);
                casters = true;
            }
        }
        if (occluders) occluders->clear();
        for (auto& node : session.objects)
        {
            if ((node.primitive != 9 && node.primitive != 10) || !node.enabled) continue;
            if (auto hint = session.runtimeHints.find(node.id); hint != session.runtimeHints.end() && hint->second.hidden) continue;
            DirectX::XMFLOAT4X4 world;
            DirectX::XMStoreFloat4x4(&world, worlds.World(node.id));
            // Parallax: a node with factor f is drawn shifted by camera * (1 - f), so it moves f times as far as the camera.
            world._41 += cameraX * (1 - node.parallax[0]);
            world._42 += cameraY * (1 - node.parallax[1]);
            const float ax[2]{world._11, world._12}, ay[2]{world._21, world._22};
            const float sx = std::hypot(ax[0], ax[1]), sy = std::hypot(ay[0], ay[1]);
            if (sx <= 0 || sy <= 0) continue;
            const float angle = std::atan2(ax[1], ax[0]);
            if (node.primitive == 9)
            {
                Sprite2D sprite;
                sprite.layer = node.sortLayer;
                sprite.order = node.sortOrder;
                sprite.pointSampling = node.pixelArt;
                auto& instance = sprite.instance;
                instance.position[0] = world._41; instance.position[1] = world._42;
                instance.size[0] = sx; instance.size[1] = sy;
                instance.pivot[0] = node.pivot[0]; instance.pivot[1] = node.pivot[1];
                instance.rotation[0] = std::cos(angle); instance.rotation[1] = std::sin(angle);
                Tint(node, instance.color);
                const float ox = (.5f - node.pivot[0]) * sx, oy = (.5f - node.pivot[1]) * sy;
                const float cx = world._41 + ox * instance.rotation[0] - oy * instance.rotation[1];
                const float cy = world._42 + ox * instance.rotation[1] + oy * instance.rotation[0];
                Hit hit{node.id, node.sortLayer, node.sortOrder, sequence++, {cx, cy}, {instance.rotation[0] * sx * .5f, instance.rotation[1] * sx * .5f}, {-instance.rotation[1] * sy * .5f, instance.rotation[0] * sy * .5f}};
                m_Hits.push_back(hit);
                const bool seen = Overlaps(view, cx, cy, .5f * std::hypot(sx, sy));
                const bool casts = casters && node.shadow2D && Overlaps(shadowView, cx, cy, .5f * std::hypot(sx, sy));
                if (!seen && !casts) { ++m_Stats.culled; continue; }
                if (!node.albedo.empty())
                {
                    sprite.texture = Image(device, context, session.assetRoot, node.albedo);
                    if (!sprite.texture) { instance.color[0] = 1; instance.color[1] = 0; instance.color[2] = 1; }
                }
                sprite.lit = node.lit2D;
                if (lighting && lighting->lit && node.lit2D && !node.normal.empty()) sprite.normal = Image(device, context, session.assetRoot, node.normal, true);
                std::vector<Sprite2D>& target = seen ? out : *occluders;
                const std::size_t firstPiece = target.size();
                const unsigned columns = std::max(1u, node.spriteColumns), rows = std::max(1u, node.spriteRows);
                const float start = [&] { auto found = session.spriteStarts.find(node.id); return found == session.spriteStarts.end() ? 0.f : found->second; }();
                const unsigned frame = Frame(node, time, start);
                const unsigned column = frame % columns, row = frame / columns;
                float uv[4]{float(column) / columns, float(row) / rows, float(column + 1) / columns, float(row + 1) / rows};
                if (node.Sliced() && sprite.texture)
                    Slice(node, sprite, uv, columns, rows, sx, sy, target);
                else
                {
                    Inset(uv, sprite.texture, sprite.pointSampling);
                    if (node.flipX) std::swap(uv[0], uv[2]);
                    if (node.flipY) std::swap(uv[1], uv[3]);
                    std::copy(uv, uv + 4, instance.uv);
                    target.push_back(sprite);
                }
                if (seen) ++m_Stats.sprites;
                if (casts)
                {
                    if (seen) occluders->insert(occluders->end(), out.begin() + std::ptrdiff_t(firstPiece), out.end());
                    m_Stats.occluders += unsigned(target.size() - firstPiece);
                }
                continue;
            }
            // Tilemap: tile (c, r) covers origin + ax * [c, c+1] - ay * [r, r+1].
            if (node.tilemap.empty()) continue;
            const auto map = Map(session.assetRoot, node.tilemap);
            const float origin[2]{world._41, world._42};
            if (!map)
            {
                Sprite2D missing;
                missing.layer = node.sortLayer; missing.order = node.sortOrder;
                missing.instance.position[0] = origin[0]; missing.instance.position[1] = origin[1];
                missing.instance.size[0] = sx; missing.instance.size[1] = sy;
                missing.instance.pivot[0] = 0; missing.instance.pivot[1] = 1;
                missing.instance.rotation[0] = std::cos(angle); missing.instance.rotation[1] = std::sin(angle);
                missing.instance.color[0] = 1; missing.instance.color[1] = 0; missing.instance.color[2] = 1;
                out.push_back(missing);
                continue;
            }
            const float width = float(map->columns), height = float(map->rows);
            Hit hit{node.id, node.sortLayer, node.sortOrder, sequence++,
                {origin[0] + ax[0] * width * .5f - ay[0] * height * .5f, origin[1] + ax[1] * width * .5f - ay[1] * height * .5f},
                {ax[0] * width * .5f, ax[1] * width * .5f}, {ay[0] * height * .5f, ay[1] * height * .5f}};
            m_Hits.push_back(hit);
            const Texture* tileset = map->tileset.empty() ? nullptr : Image(device, context, session.assetRoot, map->tileset);
            const unsigned setColumns = tileset ? std::max(1u, unsigned(tileset->Width()) / map->tileWidth) : 1;
            const unsigned setRows = tileset ? std::max(1u, unsigned(tileset->Height()) / map->tileHeight) : 1;
            const float tileU = tileset ? float(map->tileWidth) / float(tileset->Width()) : 1, tileV = tileset ? float(map->tileHeight) / float(tileset->Height()) : 1;
            // Visible tile range: view corners in tile coordinates (inverse of [ax, -ay]).
            const float det = ax[0] * -ay[1] - (-ay[0]) * ax[1];
            if (std::abs(det) < 1e-12f) continue;
            float c0 = 1e30f, c1 = -1e30f, r0 = 1e30f, r1 = -1e30f;
            const auto range = [&](const std::array<float, 4>& rect, int (&cells)[4])
            {
                float c0 = 1e30f, c1 = -1e30f, r0 = 1e30f, r1 = -1e30f;
                for (int corner = 0; corner < 4; ++corner)
                {
                    const float px = (corner & 1 ? rect[2] : rect[0]) - origin[0], py = (corner & 2 ? rect[3] : rect[1]) - origin[1];
                    const float c = (px * -ay[1] - (-ay[0]) * py) / det, r = (ax[0] * py - ax[1] * px) / det;
                    c0 = std::min(c0, c); c1 = std::max(c1, c); r0 = std::min(r0, r); r1 = std::max(r1, r);
                }
                cells[0] = std::max(0, int(std::floor(c0))); cells[1] = std::min(int(map->columns) - 1, int(std::floor(c1)));
                cells[2] = std::max(0, int(std::floor(r0))); cells[3] = std::min(int(map->rows) - 1, int(std::floor(r1)));
            };
            int drawn[4], cast[4];
            range(view, drawn);
            const bool casts = casters && node.shadow2D;
            if (casts) range(shadowView, cast);
            else std::copy(drawn, drawn + 4, cast);
            const int firstColumn = std::min(drawn[0], cast[0]), lastColumn = std::max(drawn[1], cast[1]);
            const int firstRow = std::min(drawn[2], cast[2]), lastRow = std::max(drawn[3], cast[3]);
            const auto edits = session.tileEdits.find(node.id);
            Sprite2D tile;
            tile.layer = node.sortLayer;
            tile.order = node.sortOrder;
            tile.pointSampling = node.pixelArt;
            tile.texture = tileset;
            tile.lit = node.lit2D;
            tile.instance.size[0] = sx; tile.instance.size[1] = sy;
            tile.instance.pivot[0] = 0; tile.instance.pivot[1] = 1;
            tile.instance.rotation[0] = std::cos(angle); tile.instance.rotation[1] = std::sin(angle);
            Tint(node, tile.instance.color);
            for (int r = firstRow; r <= lastRow; ++r)
                for (int c = firstColumn; c <= lastColumn; ++c)
                {
                    int index = map->At(unsigned(c), unsigned(r));
                    if (edits != session.tileEdits.end())
                        if (auto edit = edits->second.find(std::uint32_t(r) * map->columns + std::uint32_t(c)); edit != edits->second.end()) index = edit->second;
                    if (index < 0 || unsigned(index) >= setColumns * setRows) continue;
                    const bool seen = c >= drawn[0] && c <= drawn[1] && r >= drawn[2] && r <= drawn[3];
                    const bool blocks = casts && c >= cast[0] && c <= cast[1] && r >= cast[2] && r <= cast[3] &&
                        (map->solid.count(index) != 0 || map->oneWay.count(index) != 0);
                    if (!seen && !blocks) continue;
                    if (out.size() >= Sprite2DFrame::MaxSprites) break;
                    tile.instance.position[0] = origin[0] + ax[0] * c - ay[0] * r;
                    tile.instance.position[1] = origin[1] + ax[1] * c - ay[1] * r;
                    const unsigned u = unsigned(index) % setColumns, v = unsigned(index) / setColumns;
                    float uv[4]{u * tileU, v * tileV, (u + 1) * tileU, (v + 1) * tileV};
                    Inset(uv, tileset, tile.pointSampling);
                    std::copy(uv, uv + 4, tile.instance.uv);
                    if (seen) { out.push_back(tile); ++m_Stats.tiles; }
                    if (blocks && occluders->size() < Sprite2DFrame::MaxSprites) { occluders->push_back(tile); ++m_Stats.occluders; }
                }
        }
    }

    std::uint64_t Scene2DBuilder::Pick(float x, float y) const
    {
        const Hit* best = nullptr;
        for (auto& hit : m_Hits)
        {
            const float dx = x - hit.center[0], dy = y - hit.center[1];
            const float lx2 = hit.axisX[0] * hit.axisX[0] + hit.axisX[1] * hit.axisX[1], ly2 = hit.axisY[0] * hit.axisY[0] + hit.axisY[1] * hit.axisY[1];
            if (lx2 <= 0 || ly2 <= 0) continue;
            const float u = (dx * hit.axisX[0] + dy * hit.axisX[1]) / lx2, v = (dx * hit.axisY[0] + dy * hit.axisY[1]) / ly2;
            if (std::abs(u) > 1 || std::abs(v) > 1) continue;
            if (!best || std::tie(hit.layer, hit.order, hit.sequence) > std::tie(best->layer, best->order, best->sequence)) best = &hit;
        }
        return best ? best->id : 0;
    }
}
