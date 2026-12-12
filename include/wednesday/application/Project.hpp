#pragma once

#include <cstdint>
#include <string>

namespace Wesd
{
    struct ProjectConfig
    {
        std::string title = "Wednesday Application";
        std::uint32_t window_width = 1280;
        std::uint32_t window_height = 720;
    };

    class Project
    {
    public:
        explicit Project(ProjectConfig p_config);
        virtual ~Project() = default;

        Project(const Project&) = delete;
        Project& operator=(const Project&) = delete;

        virtual void initialise();
        virtual bool process(float p_delta);
        virtual void finalise();

        const ProjectConfig& configuration() const noexcept;
        bool is_running() const noexcept;
        bool is_initialised() const noexcept;
        void request_quit() noexcept;

    private:
        ProjectConfig m_config;
        bool m_initialised = false;
        bool m_running = true;
    };
} // namespace Wesd
