#pragma once

#include "wednesday/platform/NativeWindowHandle.hpp"
#include "wednesday/rendering/RenderWorld.hpp"
#include "wednesday/scene/SceneHost.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace Wesd
{
    struct ProjectConfig;

    struct ApplicationServiceResult
    {
        bool succeeded = false;
        int exit_code = 1;
        std::string diagnostic;
    };

    class RenderSession
    {
    public:
        virtual ~RenderSession() = default;

        virtual ApplicationServiceResult initialize(
            const rendering::RenderFrameSnapshot& p_snapshot,
            const platform::NativeWindowHandle& p_window,
            std::uint32_t p_width,
            std::uint32_t p_height,
            scene::SceneEpoch p_scene_epoch) = 0;
        virtual ApplicationServiceResult render_frame(
            const rendering::RenderFrameSnapshot& p_snapshot,
            std::uint32_t p_width,
            std::uint32_t p_height,
            scene::SceneEpoch p_scene_epoch) = 0;
        virtual ApplicationServiceResult shutdown() = 0;
    };

    using RenderSessionFactory = std::function<std::unique_ptr<RenderSession>(
        const ProjectConfig&, std::string&)>;
} // namespace Wesd
