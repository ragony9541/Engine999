#pragma once

#include <DirectXMath.h>

namespace e999
{
    class Camera
    {
    public:
        static constexpr float NearPlane = 0.1f;
        static constexpr float FarPlane = 300.0f; // raster (parked); RT uses RT_FAR_PLANE through GetViewProjection(aspect, far)
        Camera();
        void SetFov(float degrees);float GetFov()const{return m_Fov;}
        void LookDirection(const DirectX::XMFLOAT3&,const DirectX::XMFLOAT3&,const DirectX::XMFLOAT3&);DirectX::XMFLOAT3 GetUp()const;
        void LookAt(const DirectX::XMFLOAT3& position, const DirectX::XMFLOAT3& target);
        const DirectX::XMFLOAT3& GetPosition() const { return m_Position; }
        DirectX::XMFLOAT3 GetForward() const;
        void Move(float forward, float right, float up, float distance);
        void Rotate(float deltaX, float deltaY);
        DirectX::XMFLOAT4X4 GetViewProjection(float aspectRatio) const;
        DirectX::XMFLOAT4X4 GetViewProjection(float aspectRatio, float farPlane) const;
        // Factors of GetViewProjection (row vectors, left-handed, depth 0 near .. 1 far).
        DirectX::XMFLOAT4X4 GetView() const;
        DirectX::XMFLOAT4X4 GetProjection(float aspectRatio) const;

    private:
        DirectX::XMFLOAT3 m_Position{ 2.0f, 1.5f, -3.0f };
        float m_Fov=45,m_Roll=0;float m_Yaw;
        float m_Pitch;
    };
}