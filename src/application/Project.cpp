#include "wednesday/application/Project.hpp"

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
        m_initialised = true;
    }

    bool Project::process(float p_delta)
    {
        if (!m_initialised)
            throw std::logic_error("project must be initialised before processing");
        if (!std::isfinite(p_delta) || p_delta < 0.0f)
            throw std::invalid_argument("project process delta must be finite and non-negative");
        return m_running;
    }

    void Project::finalise()
    {
        if (!m_initialised)
            return;
        m_initialised = false;
    }

    const ProjectConfig& Project::configuration() const noexcept
    {
        return m_config;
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
