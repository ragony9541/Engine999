#pragma once
#include <DirectXMath.h>
#include <array>
#include <cmath>
#include <cstdint>

namespace e999
{
    // Physics -> renderer surface effects (both renderers, Shaders/common/Weather.hlsli):
    // - stains: viscous particles (blood, paint, mud; particle_system stains: true) that come to rest become a stain on
    //   whatever surface they lie on; neighbouring stains merge and grow. They dry over about a minute (darker, matte).
    // - the visible water surface (physics.water visible: true): height, area, waves and the rings bodies make in it.
    // The session owns one instance; physics updates it in place, Scene shares it with the renderers (like ParticleCloud).
    struct SurfaceEffects
    {
        static constexpr unsigned MaxStains = 64, MaxRipples = 16;
        struct Stain { DirectX::XMFLOAT4 centerRadius{ 0, 0, 0, 0 }; DirectX::XMFLOAT4 colorTime{ 0, 0, 0, 0 }; }; // xyz r (m); rgb, time made (s)
        std::array<Stain, MaxStains> stains{};
        unsigned stainCount = 0, nextStain = 0;
        // Ripple rings: x, z, start time (s), strength 0..1. Start time < 0 = unused.
        std::array<DirectX::XMFLOAT4, MaxRipples> ripples{};
        unsigned nextRipple = 0;
        bool water = false;                               // a visible water surface exists
        float waterHeight = 0, waves = .5f;               // m; wave strength 0..2
        DirectX::XMFLOAT4 waterArea{ -1000, -1000, 1000, 1000 }; // x0 z0 x1 z1 (m)
        float time = 0;                                   // physics clock (s): stain drying, ripple age
        std::uint64_t revision = 0;
        SurfaceEffects() { for (auto& r : ripples) r = { 0, 0, -1000, 0 }; }
        void AddRipple(float x, float z, float strength)
        {
            ripples[nextRipple] = { x, z, time, strength };
            nextRipple = (nextRipple + 1) % MaxRipples;
            ++revision;
        }
        // Adds the area of one resting particle (film ~1.5 mm thick) at p: grows a stain it lands in, else starts one
        // (the oldest is replaced when all 64 are used).
        void AddStain(const DirectX::XMFLOAT3& p, float particleRadius, const std::array<float, 3>& color)
        {
            const float area = 4.18879f * particleRadius * particleRadius * particleRadius / .0015f;
            for (unsigned i = 0; i < stainCount; ++i)
            {
                auto& s = stains[i].centerRadius;
                const float dx = p.x - s.x, dy = p.y - s.y, dz = p.z - s.z, d2 = dx * dx + dy * dy + dz * dz;
                if (d2 > s.w * s.w * .81f) continue;
                const float grown = std::sqrt(s.w * s.w + area / 3.14159265f);
                s.w = grown < 1.5f ? grown : 1.5f;
                ++revision;
                return;
            }
            const float radius = std::sqrt(area / 3.14159265f);
            stains[nextStain] = { { p.x, p.y, p.z, radius < .02f ? .02f : radius }, { color[0], color[1], color[2], time } };
            nextStain = (nextStain + 1) % MaxStains;
            if (stainCount < MaxStains) ++stainCount;
            ++revision;
        }
        void ClearStains() { stainCount = nextStain = 0; ++revision; }
    };
}
