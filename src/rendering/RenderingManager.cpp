#include "wednesday/rendering/RenderingManager.hpp"
#include "wednesday/rendering/RenderSceneData.hpp"
#include "wednesday/rendering/RenderFrameAdapter.hpp"

#include "wednesday/assets/AssetPipeline.hpp"
#include "GraphicsDevice.hpp"
#include "FrameCoordinator.hpp"
#include "SceneRenderer.hpp"
#include "WindowSession.hpp"

#include <algorithm>
#include <chrono>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace Wesd::rendering
{
    namespace
    {
    } // namespace

    class RenderingManager::Impl final
    {
    public:
        void enable_test_metrics() { m_test_metrics_enabled = true; }

        void set_cursor_captured(bool p_captured)
        {
            if (m_window_session)
                m_window_session->set_cursor_captured(p_captured);
        }

        bool test_set_window_size(std::uint32_t p_width, std::uint32_t p_height)
        {
            if (!m_window_session)
                return false;
            m_window_session->set_size(p_width, p_height);
            return true;
        }

        bool test_window_should_close() const
        {
            return !m_window_session || m_window_session->should_close();
        }

        void test_wait_events(double p_timeout_seconds) const
        {
            if (m_window_session)
                m_window_session->wait_events(p_timeout_seconds);
        }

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

        RendererResult initialize(
            const RenderFrameSnapshot& p_initial_snapshot,
            InputBus& p_input_bus,
            const InteractiveSceneOptions& p_options)
        {
            if (m_active)
            {
                RendererResult result;
                result.diagnostic = "RenderingManager is already initialized.";
                return result;
            }
            if (m_window_session || m_graphics_device || m_scene_renderer)
                (void)shutdown();

            m_result = {};
            m_test_scene_preparation_microseconds = 0;
            m_test_cpu_submission_microseconds = 0;
            m_test_geometry_upload_bytes = 0;
            m_test_texture_upload_bytes = 0;
            m_options = p_options;
            if (p_options.width == 0 || p_options.height == 0 ||
                p_options.width > static_cast<std::uint32_t>(INT_MAX) ||
                p_options.height > static_cast<std::uint32_t>(INT_MAX))
            {
                m_result.diagnostic =
                    "Window dimensions must be positive and fit the window API.";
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
            m_window_session = std::make_unique<WindowSession>();
            if (!m_window_session->initialize(
                    p_options.width, p_options.height, p_options.window_title,
                    p_input_bus, m_result.diagnostic))
            {
                m_result.status = RendererStatus::EnvironmentUnavailable;
                return m_result;
            }

            m_graphics_device = std::make_unique<GraphicsDevice>();
            if (!m_graphics_device->initialize(
                    p_options.backend, m_window_session->native_handle(), p_options.width,
                    p_options.height, m_result.diagnostic))
            {
                m_result.status = RendererStatus::EnvironmentUnavailable;
                return m_result;
            }
            m_scene_renderer = std::make_unique<SceneRenderer>();
            if (!m_scene_renderer->initialize(
                    *m_graphics_device, m_result.diagnostic))
                return m_result;
            m_frame_coordinator = std::make_unique<FrameCoordinator>();

            int width = 0;
            int height = 0;
            m_window_session->framebuffer_size(width, height);
            if (width <= 0 || height <= 0)
            {
                width = static_cast<int>(p_options.width);
                height = static_cast<int>(p_options.height);
            }
            if (!m_graphics_device->resize(
                    static_cast<std::uint32_t>(width),
                    static_cast<std::uint32_t>(height), m_result.diagnostic))
                return m_result;

            m_prepared_width = static_cast<std::uint32_t>(width);
            m_prepared_height = static_cast<std::uint32_t>(height);
            if (m_has_scene)
            {
                const float aspect_ratio =
                    static_cast<float>(width) / static_cast<float>(height);
                const auto preparation_start = m_test_metrics_enabled
                    ? std::chrono::steady_clock::now()
                    : std::chrono::steady_clock::time_point{};
                SceneRendererStats scene_stats;
                if (!m_scene_renderer->initialize_scene(
                        *m_graphics_device, m_scene, aspect_ratio, m_view,
                        m_camera ? &*m_camera : nullptr, m_shadow_direction,
                        m_shadow_direction.has_value(),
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
            m_active = true;
            m_result.status = RendererStatus::Succeeded;
            return m_result;
#endif
        }

        RendererFrameBeginResult begin_frame()
        {
            RendererFrameBeginResult result;
            if (!m_active)
            {
                result.diagnostic =
                    "RenderingManager must be initialized before beginning a frame.";
                return result;
            }
            if (!m_window_session->begin_frame())
            {
                result.status = RendererStatus::Succeeded;
                result.should_render = false;
                return result;
            }

            result.status = RendererStatus::Succeeded;
            result.should_render = true;
            return result;
        }

        RendererResult render_frame(const RenderFrameSnapshot& p_snapshot)
        {
            if (!m_active)
            {
                m_result.status = RendererStatus::Failed;
                m_result.diagnostic =
                    "RenderingManager must be initialized before rendering a frame.";
                return m_result;
            }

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
            m_scene_data_dirty = true;
            m_camera = p_snapshot.active_camera();
            if (!m_camera)
                m_camera = m_options.camera;
            m_view = p_snapshot.view();
            m_directional_lights = p_snapshot.directional_lights();
            update_shadow_direction();
            if (m_options.shadow_capture_directory && !m_shadow_direction)
                return fail_frame(
                    "Shadow capture requires a scene and a shadow-casting directional light.");

            int width = 0;
            int height = 0;
            m_window_session->framebuffer_size(width, height);
            if (width <= 0 || height <= 0)
                return m_result;

            if (!m_graphics_device->resize(
                    static_cast<std::uint32_t>(width),
                    static_cast<std::uint32_t>(height), m_result.diagnostic))
                return fail_frame(m_result.diagnostic);

            if (m_has_scene && (m_scene_data_dirty ||
                m_prepared_width != static_cast<std::uint32_t>(width) ||
                m_prepared_height != static_cast<std::uint32_t>(height)))
            {
                const float aspect_ratio =
                    static_cast<float>(width) / static_cast<float>(height);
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
                m_prepared_width = static_cast<std::uint32_t>(width);
                m_prepared_height = static_cast<std::uint32_t>(height);
                m_scene_data_dirty = false;
            }

            const auto submission_start = m_test_metrics_enabled
                ? std::chrono::steady_clock::now()
                : std::chrono::steady_clock::time_point{};
            SceneDrawCounts frame_counts;
            if (!m_scene_renderer->render_frame(
                    *m_graphics_device, *m_frame_coordinator, m_scene,
                    m_has_scene, m_directional_lights, m_view,
                    m_camera ? &*m_camera : nullptr,
                    m_shadow_direction.has_value(), frame_counts,
                    m_result.diagnostic))
                return fail_frame(m_result.diagnostic);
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
            if (m_options.shadow_capture_directory &&
                !m_shadow_capture_completed)
            {
                if (!m_scene_renderer->capture_frame(
                        *m_graphics_device,
                        *m_options.shadow_capture_directory,
                        m_result.diagnostic))
                    return fail_frame(m_result.diagnostic);
                m_shadow_capture_completed = true;
            }
            if (!m_graphics_device->present(m_options.vsync, m_result.diagnostic))
                return fail_frame(m_result.diagnostic);
            ++m_result.frames_rendered;
            m_result.status = RendererStatus::Succeeded;
            return m_result;
        }

        RendererResult shutdown()
        {
            if (m_graphics_device)
                m_graphics_device->flush();
            m_scene_renderer.reset();
            m_graphics_device.reset();
            m_window_session.reset();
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
        std::unique_ptr<WindowSession> m_window_session;
        std::unique_ptr<GraphicsDevice> m_graphics_device;
        std::unique_ptr<SceneRenderer> m_scene_renderer;
        std::optional<RenderFrameSnapshot> m_initial_snapshot;
        assets::CpuStaticScene m_scene;
        std::optional<Camera> m_camera;
        std::vector<DirectionalLight> m_directional_lights;
        std::optional<math::Vector3> m_shadow_direction;
        RenderView m_view;
        std::uint32_t m_prepared_width = 0;
        std::uint32_t m_prepared_height = 0;
        bool m_scene_data_dirty = true;
        bool m_shadow_capture_completed = false;
        bool m_has_scene = false;
        bool m_test_metrics_enabled = false;
        std::uint64_t m_test_scene_preparation_microseconds = 0;
        std::uint64_t m_test_cpu_submission_microseconds = 0;
        std::uint64_t m_test_geometry_upload_bytes = 0;
        std::uint64_t m_test_texture_upload_bytes = 0;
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
        InputBus& p_input_bus,
        const InteractiveSceneOptions& p_options)
    {
        return m_impl->initialize(p_initial_snapshot, p_input_bus, p_options);
    }

    RendererFrameBeginResult RenderingManager::begin_frame()
    {
        return m_impl->begin_frame();
    }

    void RenderingManager::set_cursor_captured(bool p_captured)
    {
        m_impl->set_cursor_captured(p_captured);
    }

    RendererResult RenderingManager::render_frame(
        const RenderFrameSnapshot& p_snapshot)
    {
        return m_impl->render_frame(p_snapshot);
    }

    RendererResult RenderingManager::shutdown()
    {
        return m_impl->shutdown();
    }

    void RenderingManager::enable_test_metrics()
    {
        m_impl->enable_test_metrics();
    }

    bool RenderingManager::test_set_window_size(
        std::uint32_t p_width, std::uint32_t p_height)
    {
        return m_impl->test_set_window_size(p_width, p_height);
    }

    bool RenderingManager::test_window_should_close() const
    {
        return m_impl->test_window_should_close();
    }

    void RenderingManager::test_wait_events(double p_timeout_seconds) const
    {
        m_impl->test_wait_events(p_timeout_seconds);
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

} // namespace Wesd::rendering
