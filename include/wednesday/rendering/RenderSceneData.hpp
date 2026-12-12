#pragma once

#include "wednesday/rendering/Camera.hpp"
#include "wednesday/math/Vector3.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace Wesd::assets
{
    struct CpuStaticScene;
}

namespace Wesd::rendering
{
    inline constexpr std::size_t max_directional_lights = 4;
    inline constexpr std::size_t max_shadow_casting_directional_lights = 1;
    inline constexpr std::size_t directional_shadow_cascade_count = 3;
    inline constexpr std::uint32_t directional_shadow_map_resolution = 2048;
    inline constexpr float directional_shadow_distance = 200.0f;

    struct DirectionalLight
    {
        math::Vector3 direction{-0.4f, -1.0f, -0.25f};
        math::Vector3 color{1.0f, 1.0f, 1.0f};
        float intensity = 1.0f;
        bool casts_shadows = false;
    };

    struct RenderView
    {
        float yaw_radians = 0.7853981634f;
        float pitch_radians = 0.6154797087f;
        float orthographic_scale = 1.0f;
    };

    struct RenderVertex
    {
        std::array<float, 3> position{};
        std::array<float, 2> tex_coord{};
        std::array<float, 3> normal{0.0f, 0.0f, 1.0f};
    };

    struct RenderInstance
    {
        std::array<float, 4> clip_transform_x{};
        std::array<float, 4> clip_transform_y{};
        std::array<float, 4> clip_transform_z{};
        std::array<float, 4> clip_transform_w{0.0f, 0.0f, 0.0f, 1.0f};
        std::array<float, 3> normal_transform_x{1.0f, 0.0f, 0.0f};
        std::array<float, 3> normal_transform_y{0.0f, 1.0f, 0.0f};
        std::array<float, 3> normal_transform_z{0.0f, 0.0f, 1.0f};
        std::array<float, 4> world_transform_x{1.0f, 0.0f, 0.0f, 0.0f};
        std::array<float, 4> world_transform_y{0.0f, 1.0f, 0.0f, 0.0f};
        std::array<float, 4> world_transform_z{0.0f, 0.0f, 1.0f, 0.0f};
        std::array<float, 4> world_transform_w{0.0f, 0.0f, 0.0f, 1.0f};
    };

    struct RenderBatch
    {
        std::uint32_t first_index = 0;
        std::uint32_t index_count = 0;
        std::uint32_t base_vertex = 0;
        std::uint32_t vertex_count = 0;
        std::uint32_t first_instance = 0;
        std::uint32_t instance_count = 0;
        std::optional<std::size_t> material_index;
    };

    struct RenderShadowCascade
    {
        std::array<float, 4> transform_x{};
        std::array<float, 4> transform_y{};
        std::array<float, 4> transform_z{};
        std::array<float, 4> transform_w{0.0f, 0.0f, 0.0f, 1.0f};
        float split_near = 0.0f;
        float split_far = 0.0f;
        float blend_start = 0.0f;
    };

    struct TransparentRenderDraw
    {
        std::uint32_t batch_index = 0;
        std::uint32_t instance_index = 0;
        float view_depth = 0.0f;
    };

    struct RenderSceneData
    {
        std::vector<RenderVertex> vertices;
        std::vector<std::uint32_t> indices;
        std::vector<RenderInstance> instances;
        std::vector<RenderBatch> batches;
        std::vector<RenderShadowCascade> shadow_cascades;
        std::vector<TransparentRenderDraw> transparent_draws;
        std::vector<std::string> warnings;
    };

    struct RenderSceneValidation
    {
        bool valid = false;
        std::string diagnostic;

        bool succeeded() const noexcept { return valid; }
    };

    struct RenderScenePreparation
    {
        std::optional<RenderSceneData> data;
        std::string diagnostic;

        bool succeeded() const noexcept { return data.has_value(); }
    };

    RenderScenePreparation prepare_static_scene(const assets::CpuStaticScene& p_scene,
                                                float p_aspect_ratio,
                                                const RenderView& p_view = {},
                                                std::optional<math::Vector3> p_shadow_direction =
                                                    std::nullopt);
    RenderScenePreparation prepare_static_scene(const assets::CpuStaticScene& p_scene,
                                                float p_aspect_ratio,
                                                const Camera& p_camera,
                                                std::optional<math::Vector3> p_shadow_direction =
                                                    std::nullopt);
    RenderSceneValidation validate_render_scene_data(const RenderSceneData& p_data);
    RenderSceneValidation validate_directional_lights(
        const std::vector<DirectionalLight>& p_lights);
} // namespace Wesd::rendering
