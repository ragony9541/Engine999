// 2D platformer template, played with input: the test holds D (walk right) and presses Space whenever the player has
// been on the ground for a moment, runs the template's own scripts and physics, and must reach the goal flag
// ("Stage clear!") with some coins collected. A 2D scene must never create the raster renderer.
#include "Engine/core/Application.h"
#include "Engine/authoring/ProjectDocument.h"
#include "Engine/scripting/RubyRunner.h"
#include "Engine/render2d/Tilemap.h"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>
using namespace e999;
int wmain(int argc, wchar_t** argv)
{
    try
    {
        if (argc != 2) throw std::runtime_error("Supply the Platformer2D template project.");
        ProjectDocument project;
        project.Load(argv[1]);
        EngineControls control;
        RubyRunner ruby;
        ruby.ClearState();
        ruby.Start(project.root, project.session, &control);
        std::string log;
        const auto start = GetTickCount64();
        while (!ruby.Ready() && GetTickCount64() - start < 5000) { if (!ruby.Tick(project.session, 0, log)) throw std::runtime_error(log); Sleep(1); }
        if (!ruby.Ready()) throw std::runtime_error("Template scripts did not start.");
        std::uint64_t player = 0;
        std::array<float, 2> level{};
        TilemapData map;
        for (auto& node : project.session.objects)
        {
            if (node.name == "Player") player = node.id;
            if (node.name == "Level") { level = {node.position[0], node.position[1]}; map = TilemapData::Load(project.root / std::filesystem::u8path(node.tilemap)); }
        }
        if (!player || map.tiles.empty()) throw std::runtime_error("Template has no Player or Level.");
        std::vector<std::pair<double, float>> history;
        control.renderWidth = 640; control.renderHeight = 360; control.Changed();
        project.session.playing = true;
        double previous = 0, groundedSince = -1, furthest = -1e9;
        bool won = false, raster = false;
        std::string coins;
        ApplicationHost host;
        host.authoring = &project.session;
        host.controls = &control;
        host.update = [&](const EngineStatus& status)
        {
            const double t = status.simulationSeconds;
            raster = raster || status.rasterResourcesCreated;
            const auto grounded = project.session.grounded.find(player);
            const bool onGround = grounded != project.session.grounded.end() && grounded->second;
            groundedSince = onGround ? (groundedSince < 0 ? t : groundedSince) : -1;
            control.inputDown['D'] = t > .3;
            // Jump like a player would: when walking stalls against a wall or crate, or at the edge of a gap.
            bool jump = false;
            if (auto* node = project.Find(player); node && onGround && t - groundedSince > .05 && t > .5)
            {
                const float x = node->position[0], feet = node->position[1] - .45f;
                history.push_back({t, x});
                while (history.size() > 2 && history.front().first < t - .2) history.erase(history.begin());
                const bool stalled = history.back().first - history.front().first > .15 && history.back().second - history.front().second < .05f;
                const int ahead = int(std::floor(x + .7f - level[0])), below = int(std::floor(level[1] - (feet - .1f)));
                bool ground = false;
                for (int r = below; r <= below + 2; ++r) ground = ground || (ahead >= 0 && r >= 0 && (map.Solid(unsigned(ahead), unsigned(r)) || map.OneWay(unsigned(ahead), unsigned(r))));
                jump = (stalled || !ground) && x < 67.5f; // past the last tower: walk onto the flag
                if (jump) history.clear();
            }
            control.inputPressed[VK_SPACE] = control.inputDown[VK_SPACE] = jump;
            if (std::getenv("E999_PLAY_TRACE")) if (auto* node = project.Find(player)) std::cout << t << " x " << node->position[0] << " y " << node->position[1] << (onGround ? " ground" : " air") << (jump ? " JUMP" : "") << '\n';
            if (!ruby.Tick(project.session, std::max(0.0, t - previous), log)) throw std::runtime_error(log);
            previous = t;
            if (auto* node = project.Find(player)) furthest = std::max(furthest, double(node->position[0]));
            if (auto label = control.gameUi.find("coins"); label != control.gameUi.end()) coins = label->second.text;
            if (control.gameUi.count("win")) { won = true; control.running = false; }
            if (t > 45) control.running = false;
        };
        Application app;
        app.Run(host);
        ruby.Stop();
        if (!won) throw std::runtime_error("The player did not reach the flag in 45 s (furthest x " + std::to_string(furthest) + ", " + coins + ").");
        if (coins.empty() || coins.rfind("Coins 0 ", 0) == 0) throw std::runtime_error("No coin collected on the way (" + coins + ").");
        if (raster) throw std::runtime_error("The 2D scene created the raster renderer.");
        std::cout << "Platformer2D played to the flag: " << coins << ", no raster renderer.\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << "Platformer2DPlayTests failed: " << error.what() << '\n';
        return 1;
    }
}
