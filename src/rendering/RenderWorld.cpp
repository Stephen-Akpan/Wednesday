#include "wednesday/rendering/RenderWorld.hpp"

#include "wednesday/scene/World.hpp"

#include <stdexcept>
#include <utility>

namespace Wesd::rendering
{
    const std::vector<StaticMeshInstance>&
    RenderFrameSnapshot::static_meshes() const noexcept
    {
        return m_static_meshes;
    }

    const std::optional<Camera>&
    RenderFrameSnapshot::active_camera() const noexcept
    {
        return m_active_camera;
    }

    const std::vector<DirectionalLight>&
    RenderFrameSnapshot::directional_lights() const noexcept
    {
        return m_directional_lights;
    }

    const RenderView& RenderFrameSnapshot::view() const noexcept
    {
        return m_view;
    }

    void RenderFrameBuilder::add_static_mesh(StaticMeshInstance p_instance)
    {
        if (!p_instance.scene)
            throw std::invalid_argument(
                "render frame cannot include a missing static scene resource");
        if (!p_instance.world_transform.is_finite())
            throw std::invalid_argument(
                "render frame static mesh transform must be finite");
        m_snapshot.m_static_meshes.push_back(std::move(p_instance));
    }

    void RenderFrameBuilder::set_active_camera(Camera p_camera)
    {
        if (m_snapshot.m_active_camera)
            throw std::invalid_argument(
                "render frame contains more than one camera node");
        if (!p_camera.is_valid())
            throw std::invalid_argument(
                "render frame camera settings are invalid");
        m_snapshot.m_active_camera = std::move(p_camera);
    }

    void RenderFrameBuilder::add_directional_light(DirectionalLight p_light)
    {
        m_snapshot.m_directional_lights.push_back(std::move(p_light));
    }

    void RenderFrameBuilder::set_view(RenderView p_view)
    {
        m_snapshot.m_view = std::move(p_view);
    }

    RenderFrameSnapshot RenderFrameBuilder::finish() &&
    {
        const RenderSceneValidation light_validation =
            validate_directional_lights(m_snapshot.m_directional_lights);
        if (!light_validation.succeeded())
            throw std::invalid_argument(light_validation.diagnostic);
        return std::move(m_snapshot);
    }

    RenderFrameSnapshot extract_render_frame(scene::World& r_world)
    {
        RenderFrameBuilder builder;
        r_world.visit_parent_first(
            [&r_world, &builder](scene::NodeHandle p_handle, scene::Node& r_node)
            {
                const auto* contributor =
                    dynamic_cast<const RenderContributor*>(&r_node);
                if (contributor == nullptr)
                    return;

                const math::Transform3D world_transform =
                    r_world.global_transform(p_handle);
                if (!world_transform.is_finite())
                    throw std::invalid_argument(
                        "render contributor has a non-finite world transform");
                contributor->contribute(world_transform, builder);
            });

        return std::move(builder).finish();
    }
} // namespace Wesd::rendering
