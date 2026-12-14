#pragma once

#include "wednesday/assets/AssetPipeline.hpp"
#include "wednesday/rendering/RenderWorld.hpp"

#include <optional>
#include <string>

namespace Wesd::rendering
{
    struct RenderFrameSceneResult
    {
        std::optional<assets::CpuStaticScene> scene;
        std::string diagnostic;

        bool succeeded() const noexcept { return scene.has_value(); }
    };

    struct RenderFrameUpdateResult
    {
        bool updated = false;
        bool changed = false;
        std::string diagnostic;

        bool succeeded() const noexcept { return updated; }
    };

    RenderFrameSceneResult compose_static_scene(
        const RenderFrameSnapshot& p_snapshot);
    RenderFrameUpdateResult update_static_scene_transforms(
        const RenderFrameSnapshot& p_snapshot,
        assets::CpuStaticScene& r_scene);
} // namespace Wesd::rendering
