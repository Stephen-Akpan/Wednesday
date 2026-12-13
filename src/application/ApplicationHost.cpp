#include "wednesday/application/ApplicationHost.hpp"

#include "wednesday/serialization/ProjectSerializer.hpp"

#include <chrono>
#include <stdexcept>
#include <utility>

namespace Wesd
{
    ApplicationHost::ApplicationHost(
        ApplicationHostOptions p_options,
        std::ostream& p_log_output)
        : m_options(std::move(p_options)),
          m_engine(m_options.engine, p_log_output)
    {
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
        bool finalized = false;
        try
        {
            project = p_factory(context);
            if (!project)
                throw std::runtime_error("project factory returned a null project");

            project->initialise();
            std::size_t frame_count = 0;
            auto previous_time = std::chrono::steady_clock::now();
            while (project->is_running())
            {
                const auto current_time = std::chrono::steady_clock::now();
                const float delta =
                    std::chrono::duration<float>(current_time - previous_time).count();
                previous_time = current_time;

                if (!project->run_frame(delta))
                    break;

                ++frame_count;
                if (m_options.frame_limit != 0 &&
                    frame_count >= m_options.frame_limit)
                {
                    project->request_quit();
                }
            }
            finalized = true;
            project->finalise();
        }
        catch (...)
        {
            if (project && !finalized)
            {
                finalized = true;
                project->finalise();
            }
            m_engine.shutdown();
            throw;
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
