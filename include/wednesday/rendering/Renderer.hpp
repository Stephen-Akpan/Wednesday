#pragma once

#include "wednesday/core/input/InputBus.hpp"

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
    enum class RendererBackend
    {
        D3D12,
        Vulkan
    };

    enum class RendererStatus
    {
        Failed,
        EnvironmentUnavailable,
        Succeeded
    };

    struct WindowResizeProbe
    {
        std::size_t after_frame = 0;
        std::uint32_t width = 0;
        std::uint32_t height = 0;
    };

    struct ClearFrameOptions
    {
        RendererBackend backend = RendererBackend::D3D12;
        std::size_t frame_count = 1;
        std::uint32_t width = 1280;
        std::uint32_t height = 720;
        std::optional<WindowResizeProbe> resize_probe;
    };

    struct InteractiveSceneOptions
    {
        RendererBackend backend = RendererBackend::D3D12;
        std::uint32_t width = 1280;
        std::uint32_t height = 720;
        std::optional<std::size_t> frame_limit;
    };

    struct RendererResult
    {
        RendererStatus status = RendererStatus::Failed;
        std::size_t frames_rendered = 0;
        std::size_t indexed_draws = 0;
        std::size_t instances_submitted = 0;
        bool resize_observed = false;
        std::string diagnostic;
        std::vector<std::string> warnings;
    };

    RendererResult run_clear_frames(const ClearFrameOptions& p_options);
    RendererResult run_scene_frames(const assets::CpuStaticScene& p_scene,
                                    const ClearFrameOptions& p_options);
    RendererResult run_interactive_scene(const assets::CpuStaticScene& p_scene,
                                         InputBus& p_input_bus,
                                         const InteractiveSceneOptions& p_options);
} // namespace Wesd::rendering
