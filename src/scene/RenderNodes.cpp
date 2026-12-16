#include "wednesday/scene/RenderNodes.hpp"

#include "wednesday/math/Scalar.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace Wesd::scene
{
    namespace
    {
        void validate_direction(math::Vector3 p_direction)
        {
            const float length_squared = p_direction.length_squared();
            if (!p_direction.is_finite() || !std::isfinite(length_squared) ||
                length_squared <= math::epsilon * math::epsilon)
            {
                throw std::invalid_argument(
                    "directional light direction must be finite and non-zero");
            }
        }
    }

    StaticMeshNode::StaticMeshNode(
        std::string p_name,
        std::shared_ptr<const assets::CpuStaticScene> p_scene)
        : StaticMeshNode(
              std::move(p_name), std::filesystem::path{}, std::move(p_scene))
    {
    }

    StaticMeshNode::StaticMeshNode(
        std::string p_name,
        std::filesystem::path p_asset_path,
        std::shared_ptr<const assets::CpuStaticScene> p_scene)
        : Node(std::move(p_name)),
          m_asset_path(std::move(p_asset_path)),
          m_scene(std::move(p_scene))
    {
        if (!m_scene)
            throw std::invalid_argument("static mesh node requires a scene resource");
        if (m_asset_path.is_absolute() || m_asset_path.has_root_path())
            throw std::invalid_argument(
                "static mesh asset path must be relative to the project asset root");
        for (const auto& component : m_asset_path)
        {
            if (component == "..")
                throw std::invalid_argument(
                    "static mesh asset path cannot escape the project asset root");
        }
    }

    const std::filesystem::path& StaticMeshNode::asset_path() const
    {
        verify_owner_thread();
        return m_asset_path;
    }

    void StaticMeshNode::contribute(
        const math::Transform3D& p_world_transform,
        rendering::RenderFrameBuilder& r_builder) const
    {
        verify_owner_thread();
        r_builder.add_static_mesh({ m_scene, p_world_transform });
    }

    CameraNode::CameraNode(std::string p_name)
        : Node(std::move(p_name))
    {
    }

    void CameraNode::set_perspective(
        float p_vertical_fov_radians,
        float p_near_clip,
        float p_far_clip)
    {
        verify_owner_thread();
        m_camera_settings.set_perspective(
            p_vertical_fov_radians, p_near_clip, p_far_clip);
    }

    float CameraNode::vertical_fov_radians() const
    {
        verify_owner_thread();
        return m_camera_settings.vertical_fov_radians();
    }

    float CameraNode::near_clip() const
    {
        verify_owner_thread();
        return m_camera_settings.near_clip();
    }

    float CameraNode::far_clip() const
    {
        verify_owner_thread();
        return m_camera_settings.far_clip();
    }

    rendering::Camera CameraNode::camera_for_transform(
        const math::Transform3D& p_world_transform) const
    {
        verify_owner_thread();
        const math::Vector3 forward =
            p_world_transform.basis.xform({ 0.0f, 0.0f, -1.0f }).normalized();
        if (!forward.is_finite() ||
            forward.length_squared() <= math::epsilon * math::epsilon)
        {
            throw std::invalid_argument(
                "camera node has a degenerate world forward direction");
        }

        rendering::Camera camera;
        camera.set_perspective(
            m_camera_settings.vertical_fov_radians(),
            m_camera_settings.near_clip(),
            m_camera_settings.far_clip());
        camera.set_position(p_world_transform.origin);
        camera.set_rotation(
            std::atan2(-forward.x, -forward.z),
            std::asin(std::clamp(-forward.y, -1.0f, 1.0f)));
        return camera;
    }

    void CameraNode::contribute(
        const math::Transform3D& p_world_transform,
        rendering::RenderFrameBuilder& r_builder) const
    {
        verify_owner_thread();
        r_builder.set_active_camera(camera_for_transform(p_world_transform));
    }

    DirectionalLightNode::DirectionalLightNode(std::string p_name)
        : Node(std::move(p_name))
    {
    }

    DirectionalLightNode::DirectionalLightNode(
        std::string p_name,
        math::Vector3 p_direction,
        math::Vector3 p_color,
        float p_intensity,
        bool p_casts_shadows)
        : Node(std::move(p_name))
    {
        set_direction(p_direction);
        set_color(p_color);
        set_intensity(p_intensity);
        set_casts_shadows(p_casts_shadows);
    }

    void DirectionalLightNode::set_direction(math::Vector3 p_direction)
    {
        verify_owner_thread();
        validate_direction(p_direction);
        m_direction = p_direction.normalized();
    }

    void DirectionalLightNode::set_color(math::Vector3 p_color)
    {
        verify_owner_thread();
        if (!p_color.is_finite() ||
            p_color.x < 0.0f || p_color.y < 0.0f || p_color.z < 0.0f)
        {
            throw std::invalid_argument(
                "directional light color must be finite and non-negative");
        }
        m_color = p_color;
    }

    void DirectionalLightNode::set_intensity(float p_intensity)
    {
        verify_owner_thread();
        if (!std::isfinite(p_intensity) || p_intensity < 0.0f)
            throw std::invalid_argument(
                "directional light intensity must be finite and non-negative");
        m_intensity = p_intensity;
    }

    void DirectionalLightNode::set_casts_shadows(bool p_casts_shadows)
    {
        verify_owner_thread();
        m_casts_shadows = p_casts_shadows;
    }

    math::Vector3 DirectionalLightNode::direction() const
    {
        verify_owner_thread();
        return m_direction;
    }

    math::Vector3 DirectionalLightNode::color() const
    {
        verify_owner_thread();
        return m_color;
    }

    float DirectionalLightNode::intensity() const
    {
        verify_owner_thread();
        return m_intensity;
    }

    bool DirectionalLightNode::casts_shadows() const
    {
        verify_owner_thread();
        return m_casts_shadows;
    }

    void DirectionalLightNode::contribute(
        const math::Transform3D& p_world_transform,
        rendering::RenderFrameBuilder& r_builder) const
    {
        verify_owner_thread();
        const math::Vector3 direction =
            p_world_transform.basis.xform(m_direction).normalized();
        r_builder.add_directional_light({
            direction,
            m_color,
            m_intensity,
            m_casts_shadows
        });
    }
} // namespace Wesd::scene
