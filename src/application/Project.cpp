#include "wednesday/application/Project.hpp"

#include "wednesday/serialization/SceneSerializer.hpp"

#include <cmath>
#include <stdexcept>
#include <utility>

namespace Wesd
{
    Project::Project(ProjectConfig p_config)
        : m_config(std::move(p_config))
    {
        if (m_config.window_width == 0 || m_config.window_height == 0)
            throw std::invalid_argument("project window dimensions must be positive");
    }

    void Project::initialise()
    {
        if (m_initialised)
            throw std::logic_error("project is already initialised");

        if (!m_config.scene_path.empty() && m_initial_world)
            throw std::logic_error(
                "project cannot use both a configured scene and a programmatic initial world");

        std::unique_ptr<scene::World> world = std::move(m_initial_world);
        if (!world && !m_config.scene_path.empty())
            world = serialization::load_scene_file(
                m_config.scene_path,
                [this](const std::filesystem::path& p_asset_path)
                {
                    if (!m_static_scene_loader)
                        throw std::runtime_error(
                            "scene contains a static mesh but no asset loader is configured");
                    if (m_config.asset_root.empty())
                        throw std::logic_error(
                            "project asset root is required to load static mesh nodes");
                    return m_static_scene_loader(
                        std::filesystem::absolute(m_config.asset_root) / p_asset_path);
                });

        if (world)
        {
            m_scene_host = std::make_unique<scene::SceneHost>(std::move(world));
            m_initialised = true;
            try
            {
                m_scene_host->start();
            }
            catch (...)
            {
                m_scene_host.reset();
                m_initialised = false;
                throw;
            }
        }
        else
        {
            m_initialised = true;
        }
    }

    bool Project::process(float p_delta)
    {
        if (!m_initialised)
            throw std::logic_error("project must be initialised before processing");
        if (!std::isfinite(p_delta) || p_delta < 0.0f)
            throw std::invalid_argument("project process delta must be finite and non-negative");
        return m_running;
    }

    bool Project::begin_frame(float p_delta)
    {
        (void)p_delta;
        return m_running;
    }

    bool Project::end_frame(float p_delta)
    {
        (void)p_delta;
        return m_running;
    }

    bool Project::requires_display() const noexcept
    {
        return false;
    }

    bool Project::run_frame(float p_delta)
    {
        if (!std::isfinite(p_delta) || p_delta < 0.0f)
            throw std::invalid_argument("project process delta must be finite and non-negative");

        if (!begin_frame(p_delta) || !process(p_delta))
            return false;
        if (m_scene_host)
            m_scene_host->process(p_delta);
        if (!end_frame(p_delta))
            return false;
        return is_running();
    }

    void Project::finalise()
    {
        if (!m_initialised)
            return;
        if (m_scene_host)
        {
            m_scene_host->stop();
            m_scene_host.reset();
        }
        m_initialised = false;
    }

    const ProjectConfig& Project::configuration() const noexcept
    {
        return m_config;
    }

    DisplayManager& Project::display()
    {
        if (m_display == nullptr)
            throw std::logic_error("project does not have an application display");
        return *m_display;
    }

    void Project::set_display(DisplayManager* p_display) noexcept
    {
        m_display = p_display;
    }

    void Project::set_static_scene_loader(
        serialization::StaticSceneAssetLoader p_loader)
    {
        if (m_initialised)
            throw std::logic_error(
                "static scene loader must be set before project initialization");
        if (!p_loader)
            throw std::invalid_argument("static scene loader cannot be empty");
        m_static_scene_loader = std::move(p_loader);
    }

    void Project::set_initial_world(std::unique_ptr<scene::World> p_world)
    {
        if (m_initialised)
            throw std::logic_error(
                "project initial world must be set before initialization");
        if (!p_world)
            throw std::invalid_argument("project initial world cannot be null");
        if (m_initial_world)
            throw std::logic_error("project initial world is already set");
        m_initial_world = std::move(p_world);
    }

    scene::SceneHost& Project::scene_host()
    {
        if (!m_scene_host)
            throw std::logic_error("project does not have an active scene");
        return *m_scene_host;
    }

    const scene::SceneHost& Project::scene_host() const
    {
        if (!m_scene_host)
            throw std::logic_error("project does not have an active scene");
        return *m_scene_host;
    }

    void Project::request_scene_change(const std::filesystem::path& p_scene_path)
    {
        if (!m_initialised || !m_scene_host)
            throw std::logic_error(
                "scene changes require an initialized project with an active scene");
        if (p_scene_path.empty() || p_scene_path.is_absolute() ||
            p_scene_path.has_root_path())
        {
            throw std::invalid_argument(
                "scene change path must be relative to the project manifest");
        }
        for (const auto& component : p_scene_path)
        {
            if (component == "..")
                throw std::invalid_argument(
                    "scene change path cannot escape the project directory");
        }

        std::filesystem::path project_directory =
            std::filesystem::current_path();
        if (!m_config.project_path.empty())
        {
            project_directory =
                std::filesystem::absolute(m_config.project_path).parent_path();
        }
        std::unique_ptr<scene::World> world =
            serialization::load_scene_file(
                project_directory / p_scene_path,
                [this](const std::filesystem::path& p_asset_path)
                {
                    if (!m_static_scene_loader)
                        throw std::runtime_error(
                            "scene contains a static mesh but no asset loader is configured");
                    if (m_config.asset_root.empty())
                        throw std::logic_error(
                            "project asset root is required to load static mesh nodes");
                    return m_static_scene_loader(
                        std::filesystem::absolute(m_config.asset_root) / p_asset_path);
                });
        m_scene_host->request_replace(std::move(world));
    }

    bool Project::is_running() const noexcept
    {
        return m_running;
    }

    bool Project::is_initialised() const noexcept
    {
        return m_initialised;
    }

    void Project::request_quit() noexcept
    {
        m_running = false;
    }
} // namespace Wesd
