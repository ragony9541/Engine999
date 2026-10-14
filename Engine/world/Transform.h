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
        DirectX::XMFLOAT4X4 GetMatrix() const;
    };
}
