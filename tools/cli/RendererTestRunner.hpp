#pragma once

#include "wednesday/rendering/RenderingManager.hpp"
#include "wednesday/rendering/PerformanceMetrics.hpp"

#include <array>
#include <memory>
#include <optional>

namespace Wesd::rendering
{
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

    struct RendererBenchmark
    {
        std::size_t frames_measured = 0;
        std::size_t batch_count = 0;
        std::size_t indexed_draws = 0;
        std::size_t shadow_indexed_draws = 0;
        std::size_t instances_submitted = 0;
        std::size_t directional_lights = 0;
        std::size_t shadow_casting_lights = 0;
        std::uint64_t scene_preparation_microseconds = 0;
        std::uint64_t cpu_submission_microseconds = 0;
        FrameTimingSummary cpu_render_work;
        std::array<FrameTimingSummary, render_timing_scope_count> cpu_pass_timings;
        std::array<FrameTimingSummary, render_timing_scope_count> gpu_timings;
        GpuTimingAvailability gpu_timing_availability =
            GpuTimingAvailability::NotRequested;
        std::string gpu_timing_diagnostic;
        std::size_t gpu_pending_samples = 0;
        std::size_t gpu_dropped_frames = 0;
        std::size_t gpu_invalid_samples = 0;
        std::uint64_t geometry_upload_bytes = 0;
        std::uint64_t texture_upload_bytes = 0;
        std::uint64_t instance_upload_bytes = 0;
    };

    struct RendererTestResult : RendererResult
    {
        bool resize_observed = false;
        std::optional<RendererBenchmark> benchmark;
    };

    class RendererTestRunner final
    {
    public:
        RendererTestResult run_clear_frames(const ClearFrameOptions& p_options);
        RendererTestResult run_scene_frames(
            std::shared_ptr<const assets::CpuStaticScene> p_scene,
            const ClearFrameOptions& p_options);

    private:
        RendererTestResult run_frames(
            const ClearFrameOptions& p_options,
            std::shared_ptr<const assets::CpuStaticScene> p_scene);
    };
} // namespace Wesd::rendering
