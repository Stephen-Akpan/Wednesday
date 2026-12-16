#pragma once

#include "wednesday/rendering/RenderWorld.hpp"
#include "wednesday/scene/World.hpp"

#include <memory>
#include <filesystem>
#include <string>

namespace Wesd::assets
{
    struct CpuStaticScene;
}

namespace Wesd::scene
{
    class StaticMeshNode final : public Node, public rendering::RenderContributor
    {
    public:
        StaticMeshNode(
            std::string p_name,
            std::shared_ptr<const assets::CpuStaticScene> p_scene);
        StaticMeshNode(
            std::string p_name,
            std::filesystem::path p_asset_path,
            std::shared_ptr<const assets::CpuStaticScene> p_scene);

        const std::filesystem::path& asset_path() const;
        void contribute(
            const math::Transform3D& p_world_transform,
            rendering::RenderFrameBuilder& r_builder) const override;

    private:
        std::filesystem::path m_asset_path;
        std::shared_ptr<const assets::CpuStaticScene> m_scene;
    };

    class CameraNode final : public Node, public rendering::RenderContributor
    {
    public:
        explicit CameraNode(std::string p_name);

        void set_perspective(
            float p_vertical_fov_radians,
            float p_near_clip,
            float p_far_clip);
        float vertical_fov_radians() const;
        float near_clip() const;
        float far_clip() const;
        rendering::Camera camera_for_transform(
            const math::Transform3D& p_world_transform) const;

        void contribute(
            const math::Transform3D& p_world_transform,
            rendering::RenderFrameBuilder& r_builder) const override;

    private:
        rendering::Camera m_camera_settings;
    };

    class DirectionalLightNode final : public Node, public rendering::RenderContributor
    {
    public:
        explicit DirectionalLightNode(std::string p_name);
        DirectionalLightNode(
            std::string p_name,
            math::Vector3 p_direction,
            math::Vector3 p_color,
            float p_intensity,
            bool p_casts_shadows = false);

        void set_direction(math::Vector3 p_direction);
        void set_color(math::Vector3 p_color);
        void set_intensity(float p_intensity);
        void set_casts_shadows(bool p_casts_shadows);

        math::Vector3 direction() const;
        math::Vector3 color() const;
        float intensity() const;
        bool casts_shadows() const;

        void contribute(
            const math::Transform3D& p_world_transform,
            rendering::RenderFrameBuilder& r_builder) const override;

    private:
        math::Vector3 m_direction{ 0.0f, -1.0f, 0.0f };
        math::Vector3 m_color{ 1.0f, 1.0f, 1.0f };
        float m_intensity = 1.0f;
        bool m_casts_shadows = false;
    };
} // namespace Wesd::scene
