#include "wednesday/rendering/RenderingManager.hpp"
#include "wednesday/rendering/RenderSceneData.hpp"
#include "wednesday/rendering/RenderFrameAdapter.hpp"

#include "wednesday/assets/AssetPipeline.hpp"
#include "GraphicsDevice.hpp"
#include "FrameCoordinator.hpp"
#include "GpuTimestampProfiler.hpp"
#include "SceneRenderer.hpp"

#include <algorithm>
#include <chrono>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

namespace Wesd::rendering
{
    namespace
    {
        bool same_view(const RenderView& p_left, const RenderView& p_right)
        {
            return p_left.yaw_radians == p_right.yaw_radians &&
                p_left.pitch_radians == p_right.pitch_radians &&
                p_left.orthographic_scale == p_right.orthographic_scale;
        }

        bool same_camera(
            const std::optional<Camera>& p_left,
            const std::optional<Camera>& p_right)
        {
            if (p_left.has_value() != p_right.has_value())
                return false;
            if (!p_left)
                return true;
            return p_left->position() == p_right->position() &&
                p_left->yaw_radians() == p_right->yaw_radians() &&
                p_left->pitch_radians() == p_right->pitch_radians() &&
                p_left->vertical_fov_radians() ==
                    p_right->vertical_fov_radians() &&
                p_left->near_clip() == p_right->near_clip() &&
                p_left->far_clip() == p_right->far_clip();
        }

        bool same_optional_vector(
            const std::optional<math::Vector3>& p_left,
            const std::optional<math::Vector3>& p_right)
        {
            return p_left.has_value() == p_right.has_value() &&
                (!p_left || *p_left == *p_right);
        }
    } // namespace

    class RenderingManager::Impl final
    {
    public:
        void enable_test_metrics() { m_test_metrics_enabled = true; }

        bool test_swap_chain_size(
            std::uint32_t& r_width, std::uint32_t& r_height) const
        {
            return m_graphics_device &&
                m_graphics_device->swap_chain_size(r_width, r_height);
        }

        std::size_t test_batch_count() const
        {
            return m_scene_renderer ? m_scene_renderer->batch_count() : 0;
        }
        std::uint64_t test_instance_upload_bytes() const
        {
            return m_scene_renderer
                ? m_scene_renderer->instance_upload_bytes()
                : 0;
        }
        std::uint64_t test_cpu_render_work_microseconds() const
        {
            return m_test_cpu_render_work_microseconds;
        }
        std::uint64_t test_scene_preparation_microseconds() const
        {
            return m_test_scene_preparation_microseconds;
        }
        std::uint64_t test_cpu_submission_microseconds() const
        {
            return m_test_cpu_submission_microseconds;
        }
        std::uint64_t test_geometry_upload_bytes() const
        {
            return m_test_geometry_upload_bytes;
        }
        std::uint64_t test_texture_upload_bytes() const
        {
            return m_test_texture_upload_bytes;
        }
        const CpuPassTimings& test_cpu_pass_timings() const
        {
            return m_test_cpu_pass_timings;
        }
        std::vector<GpuTimingSample> test_take_gpu_timing_samples()
        {
            std::vector<GpuTimingSample> samples;
            samples.swap(m_test_gpu_completed_samples);
            return samples;
        }
        GpuTimingAvailability test_gpu_timing_availability() const
        {
            return m_test_gpu_availability;
        }
        const std::string& test_gpu_timing_diagnostic() const
        {
            return m_test_gpu_diagnostic;
        }
        std::size_t test_gpu_pending_samples() const
        {
            return m_test_gpu_pending_samples;
        }
        std::size_t test_gpu_dropped_frames() const
        {
            return m_test_gpu_dropped_frames;
        }
        std::size_t test_gpu_invalid_samples() const
        {
            return m_test_gpu_invalid_samples;
        }

        RendererResult initialize(
            const RenderFrameSnapshot& p_initial_snapshot,
            const platform::NativeWindowHandle& p_window,
            std::uint32_t p_width,
            std::uint32_t p_height,
            const InteractiveSceneOptions& p_options)
        {
            if (m_active)
            {
                RendererResult result;
                result.diagnostic = "RenderingManager is already initialized.";
                return result;
            }
            if (m_graphics_device || m_scene_renderer)
                (void)shutdown();

            m_result = {};
            m_test_scene_preparation_microseconds = 0;
            m_test_cpu_submission_microseconds = 0;
            m_test_cpu_render_work_microseconds = 0;
            m_test_geometry_upload_bytes = 0;
            m_test_texture_upload_bytes = 0;
            m_test_cpu_pass_timings = {};
            m_test_gpu_completed_samples.clear();
            m_test_gpu_availability = GpuTimingAvailability::NotRequested;
            m_test_gpu_diagnostic.clear();
            m_test_gpu_pending_samples = 0;
            m_test_gpu_dropped_frames = 0;
            m_test_gpu_invalid_samples = 0;
            m_gpu_profiler.reset();
            m_options = p_options;
            if (p_width == 0 || p_height == 0 ||
                p_width > static_cast<std::uint32_t>(INT_MAX) ||
                p_height > static_cast<std::uint32_t>(INT_MAX))
            {
                m_result.diagnostic =
                    "Render dimensions must be positive and fit the graphics API.";
                return m_result;
            }
            if (p_options.backend != RendererBackend::D3D12 &&
                p_options.backend != RendererBackend::Vulkan)
            {
                m_result.diagnostic = "Unsupported renderer backend.";
                return m_result;
            }
            if (p_options.camera && !p_options.camera->is_valid())
            {
                m_result.diagnostic = "Camera perspective parameters are invalid.";
                return m_result;
            }
            RenderFrameSceneResult composed = compose_static_scene(p_initial_snapshot);
            if (!composed.succeeded())
            {
                m_result.diagnostic = composed.diagnostic;
                return m_result;
            }
            m_scene = std::move(*composed.scene);
            m_has_scene = !p_initial_snapshot.static_meshes().empty();
            m_initial_snapshot = p_initial_snapshot;
            m_camera = p_initial_snapshot.active_camera();
            m_view = p_initial_snapshot.view();
            if (!m_camera)
                m_camera = p_options.camera;
            if (m_camera && !m_camera->is_valid())
            {
                m_result.diagnostic = "Camera perspective parameters are invalid.";
                return m_result;
            }
            m_directional_lights = p_initial_snapshot.directional_lights();
            update_shadow_direction();
            if (p_options.shadow_capture_directory &&
                (!m_has_scene || !m_shadow_direction))
            {
                m_result.diagnostic =
                    "Shadow capture requires a scene and a shadow-casting directional light.";
                return m_result;
            }
            if (p_options.environment_map_path && !m_has_scene)
            {
                m_result.diagnostic = "An environment map requires a scene to render.";
                return m_result;
            }

            const RenderSceneValidation light_validation =
                validate_directional_lights(m_directional_lights);
            if (!light_validation.succeeded())
            {
                m_result.diagnostic = light_validation.diagnostic;
                return m_result;
            }

#if !defined(_WIN32) && !defined(__linux__)
            m_result.status = RendererStatus::EnvironmentUnavailable;
            m_result.diagnostic =
                "The GLFW native-window adapter is not supported on this platform.";
            return m_result;
#else
            m_graphics_device = std::make_unique<GraphicsDevice>();
            if (!m_graphics_device->initialize(
                    p_options.backend, p_window, p_width,
                    p_height, m_result.diagnostic))
            {
                m_result.status = RendererStatus::EnvironmentUnavailable;
                return m_result;
            }
            if (m_test_metrics_enabled)
            {
                m_gpu_profiler.initialize(m_graphics_device->device());
                m_test_gpu_availability = m_gpu_profiler.availability();
                m_test_gpu_diagnostic = m_gpu_profiler.diagnostic();
            }
            m_scene_renderer = std::make_unique<SceneRenderer>();
            if (!m_scene_renderer->initialize(
                    *m_graphics_device, m_result.diagnostic))
                return m_result;
            m_frame_coordinator = std::make_unique<FrameCoordinator>();

            if (!m_graphics_device->resize(p_width, p_height, m_result.diagnostic))
                return m_result;

            m_prepared_width = p_width;
            m_prepared_height = p_height;
            if (m_has_scene)
            {
                const float aspect_ratio =
                    static_cast<float>(p_width) / static_cast<float>(p_height);
                const auto preparation_start = m_test_metrics_enabled
                    ? std::chrono::steady_clock::now()
                    : std::chrono::steady_clock::time_point{};
                SceneRendererStats scene_stats;
                if (!m_scene_renderer->initialize_scene(
                        *m_graphics_device, m_scene, aspect_ratio, m_view,
                        m_camera ? &*m_camera : nullptr, m_shadow_direction,
                        p_options.environment_map_path, scene_stats,
                        m_result.diagnostic))
                    return m_result;
                if (m_test_metrics_enabled)
                    m_test_scene_preparation_microseconds +=
                        static_cast<std::uint64_t>(
                            std::chrono::duration_cast<std::chrono::microseconds>(
                                std::chrono::steady_clock::now() - preparation_start).count());
                m_test_texture_upload_bytes = scene_stats.texture_upload_bytes;
                m_test_geometry_upload_bytes = scene_stats.geometry_upload_bytes;
                m_result.warnings = std::move(scene_stats.warnings);
            }
            m_scene_data_dirty = false;
            m_prepared_view = m_view;
            m_prepared_camera = m_camera;
            m_prepared_shadow_direction = m_shadow_direction;
            m_active = true;
            m_result.status = RendererStatus::Succeeded;
            return m_result;
#endif
        }

        RendererResult render_frame(
            const RenderFrameSnapshot& p_snapshot,
            std::uint32_t p_framebuffer_width,
            std::uint32_t p_framebuffer_height)
        {
            if (!m_active)
            {
                m_result.status = RendererStatus::Failed;
                m_result.diagnostic =
                    "RenderingManager must be initialized before rendering a frame.";
                return m_result;
            }
            if (p_framebuffer_width == 0 || p_framebuffer_height == 0)
                return m_result;
            if (p_framebuffer_width > static_cast<std::uint32_t>(INT_MAX) ||
                p_framebuffer_height > static_cast<std::uint32_t>(INT_MAX))
                return fail_frame(
                    "Framebuffer dimensions exceed the supported graphics API limits.");

            m_test_cpu_render_work_microseconds = 0;
            m_test_cpu_pass_timings = {};
            const auto render_work_start = m_test_metrics_enabled
                ? std::chrono::steady_clock::now()
                : std::chrono::steady_clock::time_point{};
            const auto& initial_meshes = m_initial_snapshot->static_meshes();
            const auto& current_meshes = p_snapshot.static_meshes();
            if (initial_meshes.size() != current_meshes.size())
                return fail_frame(
                    "Render snapshot changed the static scene resource layout.");
            for (std::size_t index = 0; index < initial_meshes.size(); ++index)
            {
                if (initial_meshes[index].scene != current_meshes[index].scene)
                    return fail_frame(
                        "Render snapshot changed a static scene resource during the renderer run.");
            }

            const RenderFrameUpdateResult update =
                update_static_scene_transforms(p_snapshot, m_scene);
            if (!update.succeeded())
                return fail_frame(update.diagnostic);
            m_camera = p_snapshot.active_camera();
            if (!m_camera)
                m_camera = m_options.camera;
            m_view = p_snapshot.view();
            m_directional_lights = p_snapshot.directional_lights();
            update_shadow_direction();
            m_scene_data_dirty = update.changed ||
                !same_camera(m_prepared_camera, m_camera) ||
                (!m_camera && !same_view(m_prepared_view, m_view)) ||
                !same_optional_vector(
                    m_prepared_shadow_direction, m_shadow_direction);
            if (m_options.shadow_capture_directory && !m_shadow_direction)
                return fail_frame(
                    "Shadow capture requires a scene and a shadow-casting directional light.");

            if (m_prepared_width != p_framebuffer_width ||
                m_prepared_height != p_framebuffer_height)
                m_frame_coordinator->on_resize();
            if (!m_graphics_device->resize(
                    p_framebuffer_width,
                    p_framebuffer_height, m_result.diagnostic))
                return fail_frame(m_result.diagnostic);

            if (m_has_scene && (m_scene_data_dirty ||
                m_prepared_width != p_framebuffer_width ||
                m_prepared_height != p_framebuffer_height))
            {
                const float aspect_ratio =
                    static_cast<float>(p_framebuffer_width) /
                    static_cast<float>(p_framebuffer_height);
                const auto preparation_start = m_test_metrics_enabled
                    ? std::chrono::steady_clock::now()
                    : std::chrono::steady_clock::time_point{};
                SceneRendererStats scene_stats;
                if (!m_scene_renderer->update_scene(
                        m_scene, aspect_ratio, m_view,
                        m_camera ? &*m_camera : nullptr, m_shadow_direction,
                        scene_stats, m_result.diagnostic))
                    return fail_frame(m_result.diagnostic);
                if (m_test_metrics_enabled)
                    m_test_scene_preparation_microseconds +=
                        static_cast<std::uint64_t>(
                            std::chrono::duration_cast<std::chrono::microseconds>(
                                std::chrono::steady_clock::now() - preparation_start).count());
                m_result.warnings = std::move(scene_stats.warnings);
                m_prepared_width = p_framebuffer_width;
                m_prepared_height = p_framebuffer_height;
                m_prepared_view = m_view;
                m_prepared_camera = m_camera;
                m_prepared_shadow_direction = m_shadow_direction;
                m_scene_data_dirty = false;
            }

            const auto submission_start = m_test_metrics_enabled
                ? std::chrono::steady_clock::now()
                : std::chrono::steady_clock::time_point{};
            SceneDrawCounts frame_counts;
            const GpuFrameToken gpu_frame_token = m_test_metrics_enabled
                ? m_gpu_profiler.begin_frame(
                      m_graphics_device->context(),
                      static_cast<std::uint64_t>(m_result.frames_rendered + 1))
                : GpuFrameToken{};
            if (!m_scene_renderer->render_frame(
                    *m_graphics_device, *m_frame_coordinator, m_scene,
                    m_has_scene, m_directional_lights, m_view,
                    m_camera ? &*m_camera : nullptr,
                    m_shadow_direction.has_value(), m_test_metrics_enabled,
                    m_test_metrics_enabled ? &m_gpu_profiler : nullptr,
                    gpu_frame_token, frame_counts,
                    m_result.diagnostic))
            {
                if (m_test_metrics_enabled)
                {
                    m_gpu_profiler.finish_frame(
                        m_graphics_device->context(), gpu_frame_token);
                    m_test_cpu_pass_timings = frame_counts.pass_timings;
                    collect_gpu_samples();
                }
                return fail_frame(m_result.diagnostic);
            }
            if (m_test_metrics_enabled)
            {
                m_gpu_profiler.finish_frame(
                    m_graphics_device->context(), gpu_frame_token);
                m_test_cpu_pass_timings = frame_counts.pass_timings;
            }
            if (m_test_metrics_enabled)
                m_test_cpu_submission_microseconds =
                    static_cast<std::uint64_t>(
                        std::chrono::duration_cast<std::chrono::microseconds>(
                            std::chrono::steady_clock::now() - submission_start).count());

            m_result.indexed_draws += frame_counts.indexed_draws;
            m_result.transparent_indexed_draws +=
                frame_counts.transparent_indexed_draws;
            m_result.shadow_indexed_draws += frame_counts.shadow_indexed_draws;
            m_result.instances_submitted += frame_counts.instances_submitted;
            if (m_test_metrics_enabled)
                m_test_cpu_render_work_microseconds =
                    static_cast<std::uint64_t>(
                        std::chrono::duration_cast<std::chrono::microseconds>(
                            std::chrono::steady_clock::now() -
                            render_work_start).count());
            if (m_options.shadow_capture_directory &&
                !m_shadow_capture_completed)
            {
                if (!m_scene_renderer->capture_frame(
                        *m_graphics_device,
                        *m_frame_coordinator,
                        *m_options.shadow_capture_directory,
                        m_result.diagnostic))
                    return fail_frame(m_result.diagnostic);
                m_shadow_capture_completed = true;
            }
            if (!m_graphics_device->present(m_options.vsync, m_result.diagnostic))
            {
                if (m_test_metrics_enabled)
                    collect_gpu_samples();
                return fail_frame(m_result.diagnostic);
            }
            if (m_test_metrics_enabled)
                collect_gpu_samples();
            ++m_result.frames_rendered;
            m_result.status = RendererStatus::Succeeded;
            return m_result;
        }

        RendererResult shutdown()
        {
            if (m_graphics_device)
                m_graphics_device->flush();
            if (m_test_metrics_enabled)
            {
                collect_gpu_samples();
                m_test_gpu_availability = m_gpu_profiler.availability();
                m_test_gpu_diagnostic = m_gpu_profiler.diagnostic();
                m_test_gpu_pending_samples =
                    m_gpu_profiler.pending_sample_count();
                m_test_gpu_dropped_frames =
                    m_gpu_profiler.dropped_frame_count();
                m_test_gpu_invalid_samples =
                    m_gpu_profiler.invalid_sample_count();
            }
            m_gpu_profiler.reset();
            m_scene_renderer.reset();
            m_graphics_device.reset();
            m_frame_coordinator.reset();
            m_scene = {};
            m_initial_snapshot.reset();
            m_directional_lights.clear();
            m_shadow_direction.reset();
            m_has_scene = false;
            m_prepared_width = 0;
            m_prepared_height = 0;
            m_scene_data_dirty = true;
            m_shadow_capture_completed = false;
            m_active = false;
            if (m_result.diagnostic.empty())
                m_result.status = RendererStatus::Succeeded;
            return m_result;
        }

    private:
        void collect_gpu_samples()
        {
            m_gpu_profiler.poll_ready();
            std::vector<GpuTimingSample> completed =
                m_gpu_profiler.take_completed_samples();
            m_test_gpu_completed_samples.insert(
                m_test_gpu_completed_samples.end(),
                std::make_move_iterator(completed.begin()),
                std::make_move_iterator(completed.end()));
        }

        void update_shadow_direction()
        {
            const auto shadow_light = std::find_if(
                m_directional_lights.begin(), m_directional_lights.end(),
                [](const DirectionalLight& p_light)
                {
                    return p_light.casts_shadows;
                });
            m_shadow_direction =
                shadow_light == m_directional_lights.end()
                    ? std::nullopt
                    : std::optional<math::Vector3>(shadow_light->direction);
        }

        RendererResult fail_frame(std::string p_diagnostic)
        {
            if (m_graphics_device)
                m_graphics_device->flush();
            m_result.status = RendererStatus::Failed;
            m_result.diagnostic = std::move(p_diagnostic);
            return m_result;
        }

        InteractiveSceneOptions m_options;
        RendererResult m_result;
        std::unique_ptr<FrameCoordinator> m_frame_coordinator;
        std::unique_ptr<GraphicsDevice> m_graphics_device;
        std::unique_ptr<SceneRenderer> m_scene_renderer;
        GpuTimestampProfiler m_gpu_profiler;
        std::optional<RenderFrameSnapshot> m_initial_snapshot;
        assets::CpuStaticScene m_scene;
        std::optional<Camera> m_camera;
        std::vector<DirectionalLight> m_directional_lights;
        std::optional<math::Vector3> m_shadow_direction;
        RenderView m_view;
        RenderView m_prepared_view;
        std::optional<Camera> m_prepared_camera;
        std::optional<math::Vector3> m_prepared_shadow_direction;
        std::uint32_t m_prepared_width = 0;
        std::uint32_t m_prepared_height = 0;
        bool m_scene_data_dirty = true;
        bool m_shadow_capture_completed = false;
        bool m_has_scene = false;
        bool m_test_metrics_enabled = false;
        std::uint64_t m_test_scene_preparation_microseconds = 0;
        std::uint64_t m_test_cpu_submission_microseconds = 0;
        std::uint64_t m_test_cpu_render_work_microseconds = 0;
        std::uint64_t m_test_geometry_upload_bytes = 0;
        std::uint64_t m_test_texture_upload_bytes = 0;
        CpuPassTimings m_test_cpu_pass_timings;
        std::vector<GpuTimingSample> m_test_gpu_completed_samples;
        GpuTimingAvailability m_test_gpu_availability =
            GpuTimingAvailability::NotRequested;
        std::string m_test_gpu_diagnostic;
        std::size_t m_test_gpu_pending_samples = 0;
        std::size_t m_test_gpu_dropped_frames = 0;
        std::size_t m_test_gpu_invalid_samples = 0;
        bool m_active = false;
    };

    RenderingManager::RenderingManager()
        : m_impl(std::make_unique<Impl>())
    {
    }

    RenderingManager::~RenderingManager()
    {
        if (m_impl)
            (void)m_impl->shutdown();
    }

    RendererResult RenderingManager::initialize(
        const RenderFrameSnapshot& p_initial_snapshot,
        const platform::NativeWindowHandle& p_window,
        std::uint32_t p_width,
        std::uint32_t p_height,
        const InteractiveSceneOptions& p_options)
    {
        return m_impl->initialize(
            p_initial_snapshot, p_window, p_width, p_height, p_options);
    }

    RendererResult RenderingManager::render_frame(
        const RenderFrameSnapshot& p_snapshot,
        std::uint32_t p_framebuffer_width,
        std::uint32_t p_framebuffer_height)
    {
        return m_impl->render_frame(
            p_snapshot, p_framebuffer_width, p_framebuffer_height);
    }

    RendererResult RenderingManager::shutdown()
    {
        return m_impl->shutdown();
    }

    void RenderingManager::enable_test_metrics()
    {
        m_impl->enable_test_metrics();
    }

    bool RenderingManager::test_swap_chain_size(
        std::uint32_t& r_width, std::uint32_t& r_height) const
    {
        return m_impl->test_swap_chain_size(r_width, r_height);
    }

    std::size_t RenderingManager::test_batch_count() const
    {
        return m_impl->test_batch_count();
    }

    std::uint64_t RenderingManager::test_instance_upload_bytes() const
    {
        return m_impl->test_instance_upload_bytes();
    }

    std::uint64_t RenderingManager::test_cpu_render_work_microseconds() const
    {
        return m_impl->test_cpu_render_work_microseconds();
    }

    std::uint64_t RenderingManager::test_scene_preparation_microseconds() const
    {
        return m_impl->test_scene_preparation_microseconds();
    }

    std::uint64_t RenderingManager::test_cpu_submission_microseconds() const
    {
        return m_impl->test_cpu_submission_microseconds();
    }

    std::uint64_t RenderingManager::test_geometry_upload_bytes() const
    {
        return m_impl->test_geometry_upload_bytes();
    }

    std::uint64_t RenderingManager::test_texture_upload_bytes() const
    {
        return m_impl->test_texture_upload_bytes();
    }

    const CpuPassTimings& RenderingManager::test_cpu_pass_timings() const
    {
        return m_impl->test_cpu_pass_timings();
    }

    std::vector<GpuTimingSample>
    RenderingManager::test_take_gpu_timing_samples()
    {
        return m_impl->test_take_gpu_timing_samples();
    }

    GpuTimingAvailability
    RenderingManager::test_gpu_timing_availability() const
    {
        return m_impl->test_gpu_timing_availability();
    }

    const std::string& RenderingManager::test_gpu_timing_diagnostic() const
    {
        return m_impl->test_gpu_timing_diagnostic();
    }

    std::size_t RenderingManager::test_gpu_pending_samples() const
    {
        return m_impl->test_gpu_pending_samples();
    }

    std::size_t RenderingManager::test_gpu_dropped_frames() const
    {
        return m_impl->test_gpu_dropped_frames();
    }

    std::size_t RenderingManager::test_gpu_invalid_samples() const
    {
        return m_impl->test_gpu_invalid_samples();
    }

} // namespace Wesd::rendering
