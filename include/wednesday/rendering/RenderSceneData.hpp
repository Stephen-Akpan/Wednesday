#pragma once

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
    struct RenderView
    {
        float yaw_radians = 0.7853981634f;
        float pitch_radians = 0.6154797087f;
        float orthographic_scale = 1.0f;
    };

    inline constexpr std::size_t max_directional_lights = 4;

    struct DirectionalLight
    {
        std::array<float, 3> direction{0.35f, 0.8f, 0.48f};
        std::array<float, 3> color{1.0f, 1.0f, 1.0f};
        float intensity = 2.0f;
    };

    struct SceneLighting
    {
        std::array<float, 3> ambient_color{0.05f, 0.05f, 0.05f};
        std::vector<DirectionalLight> directional_lights{DirectionalLight{}};
        std::optional<std::size_t> shadow_light_index{0};
    };

    struct RenderVertex
    {
        std::array<float, 3> position{};
        std::array<float, 3> normal{};
        std::array<float, 2> tex_coord{};
    };

    struct RenderInstance
    {
        std::array<float, 4> clip_transform_x{};
        std::array<float, 4> clip_transform_y{};
        std::array<float, 4> clip_transform_z{};
        std::array<float, 4> normal_transform_x{};
        std::array<float, 4> normal_transform_y{};
        std::array<float, 4> normal_transform_z{};
        std::array<float, 4> shadow_transform_x{};
        std::array<float, 4> shadow_transform_y{};
        std::array<float, 4> shadow_transform_z{};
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

    struct RenderSceneData
    {
        std::vector<RenderVertex> vertices;
        std::vector<std::uint32_t> indices;
        std::vector<RenderInstance> instances;
        std::vector<RenderBatch> batches;
        std::vector<std::string> warnings;
        SceneLighting lighting;
        std::array<float, 3> view_direction{};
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
                                                const SceneLighting& p_lighting = {});
    RenderSceneValidation validate_scene_lighting(const SceneLighting& p_lighting);
    RenderSceneValidation validate_render_scene_data(const RenderSceneData& p_data);
} // namespace Wesd::rendering
