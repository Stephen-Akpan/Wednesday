#pragma once

#include <array>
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

    struct RenderVertex
    {
        std::array<float, 3> position{};
        std::array<float, 2> tex_coord{};
    };

    struct RenderInstance
    {
        std::array<float, 4> clip_transform_x{};
        std::array<float, 4> clip_transform_y{};
        std::array<float, 4> clip_transform_z{};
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
                                                const RenderView& p_view = {});
    RenderSceneValidation validate_render_scene_data(const RenderSceneData& p_data);
} // namespace Wesd::rendering
