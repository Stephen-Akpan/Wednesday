#pragma once

#include "wednesday/math/Transform3D.hpp"
#include "wednesday/rendering/RenderSceneData.hpp"

#include <memory>
#include <optional>
#include <vector>

namespace Wesd::assets
{
    struct CpuStaticScene;
}

namespace Wesd::scene
{
    class Node;
    class World;
}

namespace Wesd::rendering
{
    struct StaticMeshInstance
    {
        std::shared_ptr<const assets::CpuStaticScene> scene;
        math::Transform3D world_transform;
    };

    class RenderFrameSnapshot
    {
    public:
        const std::vector<StaticMeshInstance>& static_meshes() const noexcept;
        const std::optional<Camera>& active_camera() const noexcept;
        const std::vector<DirectionalLight>& directional_lights() const noexcept;
        const RenderView& view() const noexcept;

    private:
        friend class RenderFrameBuilder;

        std::vector<StaticMeshInstance> m_static_meshes;
        std::optional<Camera> m_active_camera;
        std::vector<DirectionalLight> m_directional_lights;
        RenderView m_view;
    };

    class RenderFrameBuilder
    {
    public:
        void add_static_mesh(StaticMeshInstance p_instance);
        void set_active_camera(Camera p_camera);
        void add_directional_light(DirectionalLight p_light);
        void set_view(RenderView p_view);
        RenderFrameSnapshot finish() &&;

    private:
        RenderFrameSnapshot m_snapshot;
    };

    class RenderContributor
    {
    public:
        virtual ~RenderContributor() = default;

        virtual void contribute(
            const math::Transform3D& p_world_transform,
            RenderFrameBuilder& r_builder) const = 0;
    };

    RenderFrameSnapshot extract_render_frame(scene::World& r_world);
} // namespace Wesd::rendering
