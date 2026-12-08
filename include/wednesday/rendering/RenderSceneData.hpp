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
    struct RenderVertex
    {
        std::array<float, 3> clip_position{};
        std::array<float, 4> color{};
    };

    struct RenderSceneData
    {
        std::vector<RenderVertex> vertices;
        std::vector<std::uint32_t> indices;
        std::vector<std::string> warnings;
    };

    struct RenderSceneValidation
    {
        bool valid = false;
        std::string diagnostic;

        bool succeeded() const noexcept
        {
            return valid;
        }
    };

    struct RenderScenePreparation
    {
        std::optional<RenderSceneData> data;
        std::string diagnostic;

        bool succeeded() const noexcept
        {
            return data.has_value();
        }
    };

    RenderScenePreparation prepare_static_scene(
        const assets::CpuStaticScene& p_scene,
        float p_aspect_ratio);
    RenderSceneValidation validate_render_scene_data(const RenderSceneData& p_data);
}
