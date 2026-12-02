#include "Camera.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace e999
{
    Camera::Camera()
        : m_Yaw(std::atan2(-2.0f, 3.0f)),
          m_Pitch(std::atan2(-1.5f, std::sqrt(13.0f)))
    {
    }

    void Camera::SetFov(float degrees){if(!std::isfinite(degrees)||degrees<10||degrees>120)throw std::invalid_argument("Camera FOV must be 10..120 degrees.");m_Fov=degrees;}
    void Camera::LookAt(const DirectX::XMFLOAT3& position, const DirectX::XMFLOAT3& target)
    {
        const float x=target.x-position.x,y=target.y-position.y,z=target.z-position.z;
        if (!std::isfinite(x+y+z) || x*x+y*y+z*z < 0.000001f)
            throw std::invalid_argument("Invalid camera look target.");
        m_Position=position;m_Roll=0;
        m_Yaw=std::atan2(x,z);
        m_Pitch=std::clamp(std::atan2(y,std::sqrt(x*x+z*z)),-DirectX::XM_PIDIV2+0.01f,DirectX::XM_PIDIV2-0.01f);
    }

    void Camera::LookDirection(const DirectX::XMFLOAT3& position,const DirectX::XMFLOAT3& forward,const DirectX::XMFLOAT3& up){using namespace DirectX;LookAt(position,{position.x+forward.x,position.y+forward.y,position.z+forward.z});auto facing=GetForward();auto f=XMLoadFloat3(&facing);auto right=XMVector3Normalize(XMVector3Cross(XMVectorSet(0,1,0,0),f));auto baseline=XMVector3Cross(f,right);auto requested=XMLoadFloat3(&up);m_Roll=std::atan2(XMVectorGetX(XMVector3Dot(requested,right)),XMVectorGetX(XMVector3Dot(requested,baseline)));}
    DirectX::XMFLOAT3 Camera::GetUp()const{using namespace DirectX;auto forward=GetForward();auto f=XMLoadFloat3(&forward);auto right=XMVector3Normalize(XMVector3Cross(XMVectorSet(0,1,0,0),f));XMFLOAT3 up;XMStoreFloat3(&up,XMVector3Cross(f,right)*std::cos(m_Roll)+right*std::sin(m_Roll));return up;}
    DirectX::XMFLOAT3 Camera::GetForward() const
    {
        return {std::sin(m_Yaw) * std::cos(m_Pitch), std::sin(m_Pitch), std::cos(m_Yaw) * std::cos(m_Pitch)};
    }

    void Camera::Rotate(float deltaX, float deltaY)
    {
        m_Yaw = std::remainder(m_Yaw + deltaX * 0.003f, DirectX::XM_2PI);
        m_Pitch = std::clamp(m_Pitch - deltaY * 0.003f,
            -DirectX::XM_PIDIV2 + 0.01f, DirectX::XM_PIDIV2 - 0.01f);
    }

    void Camera::Move(float forward, float right, float up, float distance)
    {
        using namespace DirectX;
        const auto facing = XMVectorSet(std::sin(m_Yaw) * std::cos(m_Pitch),
            std::sin(m_Pitch), std::cos(m_Yaw) * std::cos(m_Pitch), 0.0f);
        const auto sideways = XMVectorSet(std::cos(m_Yaw), 0.0f, -std::sin(m_Yaw), 0.0f);
        const auto movement = facing * forward + sideways * right + XMVectorSet(0.0f, up, 0.0f, 0.0f);
        if (XMVectorGetX(XMVector3LengthSq(movement)) > 0.000001f)
            XMStoreFloat3(&m_Position, XMLoadFloat3(&m_Position) + XMVector3Normalize(movement) * distance);
    }

    DirectX::XMFLOAT4X4 Camera::GetViewProjection(float aspectRatio) const { return GetViewProjection(aspectRatio, FarPlane); }
    DirectX::XMFLOAT4X4 Camera::GetViewProjection(float aspectRatio, float farPlane) const
    {
        using namespace DirectX;
        if (!(aspectRatio > 0.0f))
            throw std::invalid_argument("Invalid camera aspect ratio.");
        const auto facing = XMVectorSet(std::sin(m_Yaw) * std::cos(m_Pitch),
            std::sin(m_Pitch), std::cos(m_Yaw) * std::cos(m_Pitch), 0.0f);
        const auto up=GetUp();const auto view = XMMatrixLookToLH(XMLoadFloat3(&m_Position), facing, XMLoadFloat3(&up));
        const auto projection = XMMatrixPerspectiveFovLH(XMConvertToRadians(m_Fov), aspectRatio, NearPlane, farPlane);
        XMFLOAT4X4 result;
        XMStoreFloat4x4(&result, view * projection);
        return result;
    }

    DirectX::XMFLOAT4X4 Camera::GetView() const
    {
        using namespace DirectX;
        const auto facing = XMVectorSet(std::sin(m_Yaw) * std::cos(m_Pitch),
            std::sin(m_Pitch), std::cos(m_Yaw) * std::cos(m_Pitch), 0.0f);
        const auto up=GetUp();XMFLOAT4X4 result;
        XMStoreFloat4x4(&result, XMMatrixLookToLH(XMLoadFloat3(&m_Position), facing, XMLoadFloat3(&up)));
        return result;
    }

    DirectX::XMFLOAT4X4 Camera::GetProjection(float aspectRatio) const
    {
        using namespace DirectX;
        if (!(aspectRatio > 0.0f))
            throw std::invalid_argument("Invalid camera aspect ratio.");
        XMFLOAT4X4 result;
        XMStoreFloat4x4(&result, XMMatrixPerspectiveFovLH(XMConvertToRadians(m_Fov), aspectRatio, NearPlane, FarPlane));
        return result;
    }
}