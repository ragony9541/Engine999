#include "Scene.h"
#include <stdexcept>
#include <utility>

namespace e999
{
    std::size_t Scene::AddLight(Light light)
    {
        if (m_Lights.size() >= MaxLights) throw std::length_error("Scene supports at most 16384 local lights.");
        m_Lights.push_back(std::move(light));
        return m_Lights.size() - 1;
    }

    Light& Scene::LightAt(std::size_t index)
    {
        return m_Lights.at(index);
    }

    std::size_t Scene::Add(SceneObject object)
    {
        if (!object.mesh)
            throw std::invalid_argument("Scene object requires a mesh.");
        m_Objects.push_back(std::move(object));
        return m_Objects.size() - 1;
    }

    SceneObject& Scene::ObjectAt(std::size_t index)
    {
        return m_Objects.at(index);
    }

    std::size_t Scene::AddDecal(Decal decal)
    {
        if (m_Decals.size() >= MaxDecals) throw std::length_error("Scene supports sixteen decals.");
        m_Decals.push_back(std::move(decal));
        return m_Decals.size()-1;
    }
}


namespace e999
{
    void Scene::SetProjectedDecals(std::vector<ProjectedDecal> decals)
    {
        if (decals.size() > MaxProjectedDecals) throw std::length_error("Scene supports at most 64 projected decals.");
        m_ProjectedDecals = std::move(decals);
    }
}
