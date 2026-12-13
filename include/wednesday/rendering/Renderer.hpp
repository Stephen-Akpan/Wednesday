#pragma once

#include "wednesday/core/input/InputBus.hpp"
#include "wednesday/rendering/Camera.hpp"
#include "wednesday/rendering/RenderSceneData.hpp"
#include "wednesday/rendering/RenderWorld.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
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
        std::string window_title = "Wednesday";
        bool vsync = true;
        std::optional<WindowResizeProbe> resize_probe;
        std::optional<std::size_t> benchmark_warmup_frames;
        std::vector<DirectionalLight> directional_lights{DirectionalLight{}};
        std::optional<std::filesystem::path> shadow_capture_directory;
        std::optional<std::filesystem::path> environment_map_path;
    };

    struct InteractiveSceneOptions
    {
        RendererBackend backend = RendererBackend::D3D12;
        std::uint32_t width = 1280;
        std::uint32_t height = 720;
        std::optional<std::size_t> frame_limit;
        std::function<bool(float)> frame_update;
        std::optional<Camera> camera;
        bool free_look_camera = false;
        bool vsync = true;
        std::string window_title = "Wednesday Application";
        std::vector<DirectionalLight> directional_lights{DirectionalLight{}};
        std::function<RenderFrameSnapshot()> frame_snapshot;
        std::optional<std::filesystem::path> shadow_capture_directory;
        std::optional<std::filesystem::path> environment_map_path;
    };

    struct RendererBenchmark
    {
        std::size_t frames_measured = 0;
        std::size_t batch_count = 0;
        std::size_t indexed_draws = 0;
        std::size_t shadow_indexed_draws = 0;
        std::size_t instances_submitted = 0;
        std::uint64_t scene_preparation_microseconds = 0;
        std::uint64_t cpu_submission_microseconds = 0;
        std::uint64_t geometry_upload_bytes = 0;
        std::uint64_t texture_upload_bytes = 0;
        std::uint64_t instance_upload_bytes = 0;
    };

    struct RendererResult
    {
        RendererStatus status = RendererStatus::Failed;
        std::size_t frames_rendered = 0;
        std::size_t indexed_draws = 0;
        std::size_t transparent_indexed_draws = 0;
        std::size_t shadow_indexed_draws = 0;
        std::size_t instances_submitted = 0;
        bool resize_observed = false;
        std::string diagnostic;
        std::vector<std::string> warnings;
        std::optional<RendererBenchmark> benchmark;
    };

    RendererResult run_clear_frames(const ClearFrameOptions& p_options);
    RendererResult run_scene_frames(const assets::CpuStaticScene& p_scene,
                                    const ClearFrameOptions& p_options);
    RendererResult run_interactive_scene(const assets::CpuStaticScene& p_scene,
                                         InputBus& p_input_bus,
                                         const InteractiveSceneOptions& p_options);
    RendererResult run_interactive_scene(assets::CpuStaticScene& p_scene,
                                         InputBus& p_input_bus,
                                         const InteractiveSceneOptions& p_options);
    RendererResult run_interactive_scene(
        const RenderFrameSnapshot& p_snapshot,
        InputBus& p_input_bus,
        const InteractiveSceneOptions& p_options);
} // namespace Wesd::rendering
