#pragma once

#include "wednesday/application/Project.hpp"
#include "wednesday/core/EngineContext.hpp"

#include <cstddef>
#include <functional>
#include <iosfwd>
#include <memory>

namespace Wesd
{
    struct ProjectContext
    {
        EngineContext& engine;
    };

    struct ApplicationHostOptions
    {
        EngineConfig engine;
        std::size_t frame_limit = 0;
    };

    class ApplicationHost
    {
    public:
        using ProjectFactory =
            std::function<std::unique_ptr<Project>(ProjectContext&)>;

        ApplicationHost(
            ApplicationHostOptions p_options,
            std::ostream& p_log_output);
        ~ApplicationHost();

        ApplicationHost(const ApplicationHost&) = delete;
        ApplicationHost& operator=(const ApplicationHost&) = delete;

        int run(const ProjectFactory& p_factory);

        EngineContext& engine() noexcept;
        const ApplicationHostOptions& options() const noexcept;

    private:
        ApplicationHostOptions m_options;
        EngineContext m_engine;
    };
} // namespace Wesd
