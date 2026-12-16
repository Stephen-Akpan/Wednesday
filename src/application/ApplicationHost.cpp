#include "wednesday/application/ApplicationHost.hpp"

#include "wednesday/core/input/KeyCodes.hpp"
#include "wednesday/rendering/RenderFrameAdapter.hpp"
#include "wednesday/serialization/ProjectSerializer.hpp"

#include <chrono>
#include <cmath>
#include <exception>
#include <stdexcept>
#include <utility>

namespace Wesd
{
    namespace
    {
        [[noreturn]] void throw_render_session_error(
            const ApplicationServiceResult& p_result,
            const char* p_operation)
        {
            std::string diagnostic = p_result.diagnostic;
            if (diagnostic.empty())
                diagnostic = std::string(p_operation) +
                    " failed without a diagnostic";
            const int exit_code =
                p_result.exit_code == 0 ? 1 : p_result.exit_code;
            throw ApplicationHostError(exit_code, std::move(diagnostic));
        }
    } // namespace

    ApplicationHost::ApplicationHost(
        ApplicationHostOptions p_options,
        std::ostream& p_log_output)
        : m_options(std::move(p_options)),
          m_engine(m_options.engine, p_log_output)
    {
        if (!std::isfinite(m_options.physics_fixed_step) ||
            m_options.physics_fixed_step <= 0.0f)
        {
            throw std::invalid_argument(
                "application physics fixed step must be finite and positive");
        }
        if (m_options.max_physics_steps == 0)
            throw std::invalid_argument(
                "application maximum physics steps must be positive");
    }

    ApplicationHostError::ApplicationHostError(
        int p_exit_code,
        std::string p_message)
        : std::runtime_error(std::move(p_message)),
          m_exit_code(p_exit_code)
    {
    }

    int ApplicationHostError::exit_code() const noexcept
    {
        return m_exit_code;
    }

    ApplicationHost::~ApplicationHost()
    {
        m_engine.shutdown();
    }

    int ApplicationHost::run(const ProjectFactory& p_factory)
    {
        return run_impl(p_factory, nullptr, nullptr, nullptr, nullptr);
    }

    int ApplicationHost::run(
        const std::filesystem::path& p_project_path,
        const ProjectFactory& p_factory)
    {
        serialization::ProjectManifest project;
        std::filesystem::path scene_path;
        std::filesystem::path asset_root;
        try
        {
            project = serialization::load_project_file(p_project_path);
            scene_path =
                serialization::resolve_project_scene_path(p_project_path, project);
            asset_root =
                serialization::resolve_project_asset_root(p_project_path, project);
        }
        catch (...)
        {
            m_engine.shutdown();
            throw;
        }
        return run_impl(
            p_factory, &project, &p_project_path, &scene_path, &asset_root);
    }

    int ApplicationHost::run_impl(
        const ProjectFactory& p_factory,
        const serialization::ProjectManifest* p_project,
        const std::filesystem::path* p_project_path,
        const std::filesystem::path* p_scene_path,
        const std::filesystem::path* p_asset_root)
    {
        if (!p_factory)
        {
            m_engine.shutdown();
            throw std::invalid_argument("application host requires a project factory");
        }

        ProjectConfig project_config;
        if (p_project != nullptr)
        {
            project_config.title = p_project->name;
            project_config.window_width = p_project->window_width;
            project_config.window_height = p_project->window_height;
            project_config.renderer_backend = p_project->renderer_backend;
            project_config.renderer_vsync = p_project->renderer_vsync;
            project_config.rendering_enabled =
                static_cast<bool>(m_options.render_session_factory);
            project_config.display_enabled = project_config.rendering_enabled;
            if (p_project_path != nullptr)
                project_config.project_path = *p_project_path;
            if (p_scene_path != nullptr)
                project_config.scene_path = *p_scene_path;
            if (p_asset_root != nullptr)
                project_config.asset_root = *p_asset_root;
        }
        ProjectContext context{
            m_engine,
            p_project,
            p_project_path,
            p_scene_path,
            p_asset_root,
            std::move(project_config),
            m_options.frame_limit};
        std::unique_ptr<Project> project;
        std::unique_ptr<DisplayManager> display;
        std::unique_ptr<RenderSession> render_session;
        bool render_session_initialized = false;
        bool finalized = false;
        try
        {
            project = p_factory(context);
            if (!project)
                throw std::runtime_error("project factory returned a null project");

            project->set_input(&m_engine.input());
            if (project->configuration().rendering_enabled &&
                !m_options.render_session_factory)
            {
                throw std::runtime_error(
                    "project requires rendering but ApplicationHost has no render-session factory");
            }

            if (project->configuration().display_enabled ||
                project->configuration().rendering_enabled)
            {
                if (!m_options.display_manager_factory)
                    throw std::runtime_error(
                        "project requires a display but ApplicationHost has no display factory");
                std::string display_diagnostic;
                display = m_options.display_manager_factory(
                    project->configuration(), m_engine.input(),
                    display_diagnostic);
                if (!display)
                {
                    if (display_diagnostic.empty())
                        display_diagnostic =
                            "display factory failed without a diagnostic";
                    throw std::runtime_error(display_diagnostic);
                }
                project->set_display(display.get());
            }

            project->initialise();
            if (project->configuration().rendering_enabled)
            {
                std::string session_diagnostic;
                render_session = m_options.render_session_factory(
                    project->configuration(), session_diagnostic);
                if (!render_session)
                {
                    if (session_diagnostic.empty())
                        session_diagnostic =
                            "render-session factory failed without a diagnostic";
                    throw std::runtime_error(session_diagnostic);
                }

                rendering::RenderFrameSnapshot initial_snapshot;
                scene::SceneEpoch initial_epoch;
                if (project->m_scene_host)
                {
                    initial_snapshot = rendering::extract_render_frame(
                        project->m_scene_host->active_world());
                    initial_epoch = project->m_scene_host->epoch();
                }
                int width = 0;
                int height = 0;
                display->framebuffer_size(width, height);
                if (width <= 0 || height <= 0)
                {
                    width = static_cast<int>(
                        project->configuration().window_width);
                    height = static_cast<int>(
                        project->configuration().window_height);
                }
                const ApplicationServiceResult result =
                    render_session->initialize(
                        initial_snapshot,
                        display->native_window_handle(),
                        static_cast<std::uint32_t>(width),
                        static_cast<std::uint32_t>(height),
                        initial_epoch);
                if (!result.succeeded)
                    throw_render_session_error(
                        result, "render-session initialization");
                render_session_initialized = true;
            }
            const auto apply_cursor_request = [&]()
            {
                const std::optional<bool> request =
                    project->take_cursor_capture_request();
                if (request)
                {
                    if (!display)
                        throw std::logic_error(
                            "cursor capture requires an application display");
                    display->set_cursor_captured(*request);
                }
            };
            apply_cursor_request();
            std::size_t frame_count = 0;
            auto previous_time = std::chrono::steady_clock::now();
            while (project->is_running())
            {
                if (display)
                {
                    display->poll_events();
                    if (display->should_close())
                        break;
                    int framebuffer_width = 0;
                    int framebuffer_height = 0;
                    display->framebuffer_size(
                        framebuffer_width, framebuffer_height);
                    if (framebuffer_width <= 0 || framebuffer_height <= 0)
                    {
                        display->wait_events(0.01);
                        continue;
                    }
                }
                m_engine.input().dispatch_pending();
                const auto current_time = std::chrono::steady_clock::now();
                const float delta =
                    std::chrono::duration<float>(current_time - previous_time).count();
                previous_time = current_time;

                if (!project->run_frame(
                        delta,
                        m_options.physics_fixed_step,
                        m_options.max_physics_steps))
                    break;
                apply_cursor_request();

                if (render_session)
                {
                    rendering::RenderFrameSnapshot snapshot;
                    scene::SceneEpoch epoch;
                    if (project->m_scene_host)
                    {
                        snapshot = rendering::extract_render_frame(
                            project->m_scene_host->active_world());
                        epoch = project->m_scene_host->epoch();
                    }
                    int width = 0;
                    int height = 0;
                    display->framebuffer_size(width, height);
                    const ApplicationServiceResult result =
                        render_session->render_frame(
                            snapshot,
                            width > 0 ? static_cast<std::uint32_t>(width) : 0,
                            height > 0 ? static_cast<std::uint32_t>(height) : 0,
                            epoch);
                    if (!result.succeeded)
                        throw_render_session_error(
                            result, "render-session frame");
                }

                ++frame_count;
                if (m_options.frame_limit != 0 &&
                    frame_count >= m_options.frame_limit)
                {
                    project->request_quit();
                }
            }
            finalized = true;
            project->finalise();
            if (render_session_initialized)
            {
                const ApplicationServiceResult result =
                    render_session->shutdown();
                render_session_initialized = false;
                if (!result.succeeded)
                    throw_render_session_error(
                        result, "render-session shutdown");
            }
        }
        catch (...)
        {
            const std::exception_ptr primary_error = std::current_exception();
            if (project && !finalized)
            {
                finalized = true;
                try
                {
                    project->finalise();
                }
                catch (const std::exception& exception)
                {
                    m_engine.logger().write(
                        LogLevel::Error,
                        "Project cleanup failed: " +
                            std::string(exception.what()));
                }
                catch (...)
                {
                    m_engine.logger().write(
                        LogLevel::Error,
                        "Project cleanup failed with an unknown exception.");
                }
            }
            if (render_session && render_session_initialized)
            {
                try
                {
                    const ApplicationServiceResult result =
                        render_session->shutdown();
                    if (!result.succeeded)
                    {
                        const std::string diagnostic =
                            result.diagnostic.empty()
                            ? "shutdown failed without a diagnostic"
                            : result.diagnostic;
                        m_engine.logger().write(
                            LogLevel::Error,
                            "Render-session cleanup failed: " + diagnostic);
                    }
                }
                catch (const std::exception& exception)
                {
                    m_engine.logger().write(
                        LogLevel::Error,
                        "Render-session cleanup failed: " +
                            std::string(exception.what()));
                }
                catch (...)
                {
                    m_engine.logger().write(
                        LogLevel::Error,
                        "Render-session cleanup failed with an unknown exception.");
                }
                render_session_initialized = false;
            }
            m_engine.shutdown();
            std::rethrow_exception(primary_error);
        }

        m_engine.shutdown();
        return 0;
    }

    EngineContext& ApplicationHost::engine() noexcept
    {
        return m_engine;
    }

    const ApplicationHostOptions& ApplicationHost::options() const noexcept
    {
        return m_options;
    }
} // namespace Wesd
