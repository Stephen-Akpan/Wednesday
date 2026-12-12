#include "wednesday/application/ApplicationHost.hpp"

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
        if (!p_factory)
        {
            m_engine.shutdown();
            throw std::invalid_argument("application host requires a project factory");
        }

        ProjectContext context{m_engine};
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

                if (!project->process(delta))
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
