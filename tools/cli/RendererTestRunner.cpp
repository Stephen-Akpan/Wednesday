#include "RendererTestRunner.hpp"

#include "wednesday/assets/AssetPipeline.hpp"
#include "wednesday/application/Project.hpp"
#include "wednesday/core/input/KeyCodes.hpp"
#include "wednesday/core/input/InputBus.hpp"
#include "wednesday/rendering/RenderWorld.hpp"
#include "wednesday/platform/GlfwDisplayManager.hpp"

#include <algorithm>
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
        manager_options.vsync = p_options.vsync;
        manager_options.directional_lights = p_options.directional_lights;
        manager_options.shadow_capture_directory =
            p_options.shadow_capture_directory;
        manager_options.environment_map_path = p_options.environment_map_path;

        InputBus input_bus;
        ProjectConfig display_configuration;
        display_configuration.window_width = p_options.width;
        display_configuration.window_height = p_options.height;
        display_configuration.title = p_options.window_title;
        std::string display_diagnostic;
        std::unique_ptr<DisplayManager> display =
            platform::create_glfw_display_manager(
                display_configuration, input_bus, display_diagnostic);
        if (!display)
        {
            result.status = RendererStatus::EnvironmentUnavailable;
            result.diagnostic = display_diagnostic.empty()
                ? "Failed to initialize the renderer test display."
                : std::move(display_diagnostic);
            return result;
        }
        RenderingManager manager;
        if (p_options.benchmark_warmup_frames)
            manager.enable_test_metrics();
        const RendererResult initialization =
            manager.initialize(
                snapshot, display->native_window_handle(),
                p_options.width, p_options.height, manager_options);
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
            benchmark.gpu_timing_availability =
                manager.test_gpu_timing_availability();
            benchmark.gpu_timing_diagnostic =
                manager.test_gpu_timing_diagnostic();
            benchmark.directional_lights = p_options.directional_lights.size();
            benchmark.shadow_casting_lights = static_cast<std::size_t>(
                std::count_if(
                    p_options.directional_lights.begin(),
                    p_options.directional_lights.end(),
                    [](const DirectionalLight& p_light)
                    {
                        return p_light.casts_shadows;
                    }));
            benchmark.geometry_upload_bytes =
                manager.test_geometry_upload_bytes();
            benchmark.texture_upload_bytes =
                manager.test_texture_upload_bytes();
        }

        std::size_t completed_frames = 0;
        std::size_t previous_indexed_draws = 0;
        std::size_t previous_shadow_draws = 0;
        std::size_t previous_instances = 0;
        FrameTimingSamples cpu_render_work_samples;
        std::array<FrameTimingSamples, render_timing_scope_count>
            cpu_pass_timing_samples;
        std::array<FrameTimingSamples, render_timing_scope_count>
            gpu_timing_samples;
        bool resize_requested = false;
        const std::size_t warmup_frames =
            p_options.benchmark_warmup_frames.value_or(0);

        while (completed_frames < p_options.frame_count &&
               !display->should_close())
        {
            if (p_options.resize_probe && !resize_requested &&
                completed_frames >= p_options.resize_probe->after_frame)
            {
                display->set_size(
                    p_options.resize_probe->width,
                    p_options.resize_probe->height);
                resize_requested = true;
            }

            display->poll_events();
            input_bus.dispatch_pending();
            if (input_bus.is_key_down(KeyCode::Escape))
                display->request_close();
            if (display->should_close())
                break;
            int width = 0;
            int height = 0;
            display->framebuffer_size(width, height);
            if (width <= 0 || height <= 0)
            {
                display->wait_events(0.01);
                continue;
            }

            const RendererResult frame_result = manager.render_frame(
                snapshot, static_cast<std::uint32_t>(width),
                static_cast<std::uint32_t>(height));
            if (frame_result.status != RendererStatus::Succeeded)
            {
                static_cast<RendererResult&>(result) = frame_result;
                break;
            }

            ++completed_frames;
            static_cast<RendererResult&>(result) = frame_result;
            if (benchmark_enabled)
            {
                for (const GpuTimingSample& sample :
                     manager.test_take_gpu_timing_samples())
                {
                    if (sample.frame_index > warmup_frames &&
                        sample.frame_index <= p_options.frame_count)
                    {
                        gpu_timing_samples[
                            static_cast<std::size_t>(sample.scope)]
                            .add(sample.microseconds);
                    }
                }
            }
            if (resize_requested && p_options.resize_probe)
            {
                std::uint32_t swap_chain_width = 0;
                std::uint32_t swap_chain_height = 0;
                result.resize_observed =
                    manager.test_swap_chain_size(
                        swap_chain_width, swap_chain_height) &&
                    swap_chain_width == p_options.resize_probe->width &&
                    swap_chain_height == p_options.resize_probe->height;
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
                cpu_render_work_samples.add(
                    manager.test_cpu_render_work_microseconds());
                const CpuPassTimings& pass_timings =
                    manager.test_cpu_pass_timings();
                for (std::size_t scope = 0;
                     scope < render_timing_scope_count; ++scope)
                {
                    if (pass_timings.executed[scope])
                        cpu_pass_timing_samples[scope].add(
                            pass_timings.microseconds[scope]);
                }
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
            benchmark.cpu_render_work = cpu_render_work_samples.summarize();
            for (std::size_t scope = 0;
                 scope < render_timing_scope_count; ++scope)
                benchmark.cpu_pass_timings[scope] =
                    cpu_pass_timing_samples[scope].summarize();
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
        if (benchmark_enabled)
        {
            for (const GpuTimingSample& sample :
                 manager.test_take_gpu_timing_samples())
            {
                if (sample.frame_index > warmup_frames &&
                    sample.frame_index <= p_options.frame_count)
                {
                    gpu_timing_samples[
                        static_cast<std::size_t>(sample.scope)]
                        .add(sample.microseconds);
                }
            }
            for (std::size_t scope = 0;
                 scope < render_timing_scope_count; ++scope)
                benchmark.gpu_timings[scope] =
                    gpu_timing_samples[scope].summarize();
            benchmark.gpu_timing_availability =
                manager.test_gpu_timing_availability();
            benchmark.gpu_timing_diagnostic =
                manager.test_gpu_timing_diagnostic();
            benchmark.gpu_pending_samples =
                manager.test_gpu_pending_samples();
            benchmark.gpu_dropped_frames =
                manager.test_gpu_dropped_frames();
            benchmark.gpu_invalid_samples =
                manager.test_gpu_invalid_samples();
            result.benchmark = benchmark;
        }
        if (result.status == RendererStatus::Succeeded &&
            shutdown.status != RendererStatus::Succeeded)
            static_cast<RendererResult&>(result) = shutdown;
        return result;
    }
} // namespace Wesd::rendering
