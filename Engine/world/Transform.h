#pragma once

#include <DirectXMath.h>

namespace e999
{
    struct Transform
    {
        DirectX::XMFLOAT3 position{ 0, 0, 0 };
        DirectX::XMFLOAT3 rotation{ 0, 0, 0 };
        DirectX::XMFLOAT3 scale{ 1, 1, 1 };
        bool hasWorldOverride=false;
        DirectX::XMFLOAT4X4 worldOverride{};
        // Cached: renderers call this for every object every frame (65536-object scenes).
        // Not synchronized; call from one thread at a time per Transform.
        DirectX::XMFLOAT4X4 GetMatrix() const;
    private:
        mutable bool m_CacheValid = false;
        mutable DirectX::XMFLOAT3 m_CachedPosition{}, m_CachedRotation{}, m_CachedScale{};
        mutable DirectX::XMFLOAT4X4 m_CachedMatrix{};
    };
}
