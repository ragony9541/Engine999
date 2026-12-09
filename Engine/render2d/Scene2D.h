#pragma once
// 2D pipeline (V4): turns the sprite (primitive 9) and tilemap (primitive 10) nodes of a 2D scene into the sprite list
// of one frame. Images load straight from their source file (no BC7 cooking, so pixel art keeps exact colours) and
// reload when the file changes; tilemaps load from .e999tilemap files and take runtime tile edits (tilemap.set).
// Only what overlaps the view rectangle is emitted (tilemaps emit only the visible tiles).
#include "Sprite2D.h"
#include "Tilemap.h"
#include "Engine/authoring/AuthoringSession.h"
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace e999
{
    class GraphicsDevice;
    class GraphicsContext;

    class Scene2DBuilder
    {
    public:
        struct Stats { unsigned sprites = 0, tiles = 0, culled = 0, lights = 0, occluders = 0; };
        // view: world rectangle x0 y0 x1 y1. time: seconds on the effects clock (sprite animation).
        // lighting / occluders (optional): fills the frame's lighting (ambient, lights near the view, occlusion-map rect)
        // and the shadow casters over that rect.
        void Build(const GraphicsDevice& device, GraphicsContext& context, const AuthoringSession& session,
            const std::array<float, 4>& view, float time, std::vector<Sprite2D>& out,
            Sprite2DFrame* lighting = nullptr, std::vector<Sprite2D>* occluders = nullptr);
        // Topmost node drawn by the last Build under a world point (editor click selection); 0 = none.
        std::uint64_t Pick(float x, float y) const;
        const Stats& LastStats() const { return m_Stats; }
        // First asset problem of the last Build (missing image or tilemap); such nodes draw as magenta quads.
        const std::string& LastError() const { return m_Error; }
        // Image size in pixels of a project image reference (loads it); false when it cannot be read.
        bool ImageSize(const GraphicsDevice& device, GraphicsContext& context, const std::filesystem::path& root, const std::string& reference, unsigned& width, unsigned& height);
        // The camera of a 2D scene: the enabled camera node `id` (0 = the primary one); false when there is none.
        static bool SceneCamera(const AuthoringSession& session, std::uint64_t id, Camera2D& camera);
        // The frame a sprite node shows at time (spriteFrame, or its animation).
        static unsigned Frame(const AuthoringObject& node, float time, float start);

    private:
        struct CachedImage { std::filesystem::file_time_type time{}; std::shared_ptr<Texture> texture; };
        struct CachedMap { std::filesystem::file_time_type time{}; std::shared_ptr<const TilemapData> map; };
        // A drawn node for picking: its quad (centre, half axes) and draw order.
        struct Hit { std::uint64_t id = 0; int layer = 0, order = 0; std::size_t sequence = 0; float center[2]{}, axisX[2]{}, axisY[2]{}; };
        // linear: data images (normal maps) skip the sRGB decode and are cached apart from colour use of the same file.
        const Texture* Image(const GraphicsDevice&, GraphicsContext&, const std::filesystem::path& root, const std::string& reference, bool linear = false);
        std::shared_ptr<const TilemapData> Map(const std::filesystem::path& root, const std::string& reference);
        std::map<std::string, CachedImage> m_Images;
        std::map<std::string, CachedMap> m_Maps;
        std::vector<Hit> m_Hits;
        Stats m_Stats;
        std::string m_Error;
    };
}
