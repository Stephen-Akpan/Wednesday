#pragma once

#include <cstddef>
#include <cstdint>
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

    struct ClearFrameOptions
    {
        RendererBackend backend = RendererBackend::D3D12;
        std::size_t frame_count = 1;
        std::uint32_t width = 1280;
        std::uint32_t height = 720;
    };

    struct RendererResult
    {
        bool succeeded = false;
        std::size_t frames_rendered = 0;
        std::string diagnostic;
        std::vector<std::string> warnings;
    };

    RendererResult run_clear_frames(const ClearFrameOptions& p_options);
    RendererResult run_scene_frames(
        const assets::CpuStaticScene& p_scene,
        const ClearFrameOptions& p_options);
}
