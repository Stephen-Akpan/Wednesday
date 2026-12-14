#include "RendererTestRunner.hpp"

#include "wednesday/assets/AssetPipeline.hpp"
#include "wednesday/rendering/RenderWorld.hpp"

#include <chrono>
#include <memory>
#include <utility>

namespace Wesd::rendering
{
    RendererTestResult RendererTestRunner::run_clear_frames(
        const ClearFrameOptions& p_options)
    {
        return run_frames(p_options, {});
    }

    RendererTestResult RendererTestRunner::run_scene_frames(
        std::shared_ptr<const assets::CpuStaticScene> p_scene,
        const ClearFrameOptions& p_options)
    {
        if (!p_scene)
        {
            RendererTestResult result;
            result.diagnostic = "The scene render request has no scene resource.";
            return result;
        }
        return run_frames(p_options, std::move(p_scene));
    }

    RendererTestResult RendererTestRunner::run_frames(
        const ClearFrameOptions& p_options,
        std::shared_ptr<const assets::CpuStaticScene> p_scene)
    {
        RendererTestResult result;
        if (p_options.frame_count == 0)
        {
            result.diagnostic = "The requested frame count must be positive.";
            return result;
        }

        RenderFrameBuilder builder;
        if (p_scene)
            builder.add_static_mesh({p_scene, {}});
        for (const DirectionalLight& light : p_options.directional_lights)
            builder.add_directional_light(light);
        const RenderFrameSnapshot snapshot = std::move(builder).finish();

        InteractiveSceneOptions manager_options;
        manager_options.backend = p_options.backend;
        manager_options.width = p_options.width;
        manager_options.height = p_options.height;
        manager_options.frame_limit = p_options.frame_count;
        manager_options.vsync = p_options.vsync;
        manager_options.window_title = p_options.window_title;
        manager_options.directional_lights = p_options.directional_lights;
        manager_options.shadow_capture_directory =
            p_options.shadow_capture_directory;
        manager_options.environment_map_path = p_options.environment_map_path;

        InputBus input_bus;
        RenderingManager manager;
        if (p_options.benchmark_warmup_frames)
            manager.enable_test_metrics();
        const RendererResult initialization =
            manager.initialize(snapshot, input_bus, manager_options);
        static_cast<RendererResult&>(result) = initialization;
        if (initialization.status != RendererStatus::Succeeded)
        {
            (void)manager.shutdown();
            return result;
        }

        const bool benchmark_enabled =
            p_options.benchmark_warmup_frames.has_value();
        RendererBenchmark benchmark;
        if (benchmark_enabled)
        {
            benchmark.batch_count = manager.test_batch_count();
            benchmark.geometry_upload_bytes =
                manager.test_geometry_upload_bytes();
            benchmark.texture_upload_bytes =
                manager.test_texture_upload_bytes();
        }

        std::size_t completed_frames = 0;
        std::size_t previous_indexed_draws = 0;
        std::size_t previous_shadow_draws = 0;
        std::size_t previous_instances = 0;
        bool resize_requested = false;
        const std::size_t warmup_frames =
            p_options.benchmark_warmup_frames.value_or(0);

        while (completed_frames < p_options.frame_count &&
               !manager.test_window_should_close())
        {
            if (p_options.resize_probe && !resize_requested &&
                completed_frames >= p_options.resize_probe->after_frame)
            {
                if (!manager.test_set_window_size(
                        p_options.resize_probe->width,
                        p_options.resize_probe->height))
                {
                    result.status = RendererStatus::Failed;
                    result.diagnostic = "Failed to request the renderer window resize.";
                    break;
                }
                resize_requested = true;
            }

            const RendererFrameBeginResult frame_begin =
                manager.begin_frame();
            if (frame_begin.status != RendererStatus::Succeeded)
            {
                result.status = frame_begin.status;
                result.diagnostic = frame_begin.diagnostic;
                break;
            }
            if (!frame_begin.should_render)
            {
                manager.test_wait_events(0.01);
                continue;
            }

            const RendererResult frame_result = manager.render_frame(snapshot);
            if (frame_result.status != RendererStatus::Succeeded)
            {
                static_cast<RendererResult&>(result) = frame_result;
                break;
            }

            ++completed_frames;
            static_cast<RendererResult&>(result) = frame_result;
            if (resize_requested && p_options.resize_probe)
            {
                std::uint32_t width = 0;
                std::uint32_t height = 0;
                result.resize_observed =
                    manager.test_swap_chain_size(width, height) &&
                    width == p_options.resize_probe->width &&
                    height == p_options.resize_probe->height;
            }

            const bool frame_is_measured =
                benchmark_enabled && completed_frames > warmup_frames;
            if (frame_is_measured)
            {
                ++benchmark.frames_measured;
                benchmark.indexed_draws +=
                    frame_result.indexed_draws - previous_indexed_draws;
                benchmark.shadow_indexed_draws +=
                    frame_result.shadow_indexed_draws - previous_shadow_draws;
                benchmark.instances_submitted +=
                    frame_result.instances_submitted - previous_instances;
                benchmark.cpu_submission_microseconds +=
                    manager.test_cpu_submission_microseconds();
                benchmark.instance_upload_bytes +=
                    manager.test_instance_upload_bytes();
            }
            previous_indexed_draws = frame_result.indexed_draws;
            previous_shadow_draws = frame_result.shadow_indexed_draws;
            previous_instances = frame_result.instances_submitted;
        }

        if (benchmark_enabled)
        {
            benchmark.scene_preparation_microseconds =
                manager.test_scene_preparation_microseconds();
            result.benchmark = benchmark;
            if (benchmark.frames_measured == 0 &&
                result.status == RendererStatus::Succeeded)
            {
                result.status = RendererStatus::Failed;
                result.diagnostic =
                    "The window closed before any benchmark frames were measured.";
            }
        }
        if (completed_frames == 0 && result.status == RendererStatus::Succeeded)
        {
            result.status = RendererStatus::Failed;
            result.diagnostic = "The window closed before the first frame rendered.";
        }

        const RendererResult shutdown = manager.shutdown();
        if (result.status == RendererStatus::Succeeded &&
            shutdown.status != RendererStatus::Succeeded)
            static_cast<RendererResult&>(result) = shutdown;
        return result;
    }
} // namespace Wesd::rendering
