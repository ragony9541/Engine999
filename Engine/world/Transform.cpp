#include "Transform.h"
#include <cmath>
#include <stdexcept>

namespace e999
{
    DirectX::XMFLOAT4X4 Transform::GetMatrix() const
    {
        using namespace DirectX;
        if(hasWorldOverride)return worldOverride;
        if (!std::isfinite(scale.x) || !std::isfinite(scale.y) || !std::isfinite(scale.z)
            || scale.x <= 0 || scale.y <= 0 || scale.z <= 0)
            throw std::invalid_argument("Transform scale must be finite and positive.");
        XMFLOAT4X4 result;
        XMStoreFloat4x4(&result, XMMatrixScaling(scale.x, scale.y, scale.z)
            * XMMatrixRotationRollPitchYaw(rotation.x, rotation.y, rotation.z)
            * XMMatrixTranslation(position.x, position.y, position.z));
        return result;
    }
}
