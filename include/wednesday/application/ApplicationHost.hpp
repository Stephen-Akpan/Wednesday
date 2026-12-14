#pragma once

#include "wednesday/application/Project.hpp"
#include "wednesday/core/EngineContext.hpp"
#include "wednesday/serialization/ProjectSerializer.hpp"

#include <cstddef>
#include <functional>
#include <iosfwd>
#include <memory>
#include <filesystem>
#include <optional>

namespace Wesd
{
    struct ProjectContext
    {
        EngineContext& engine;
        const serialization::ProjectManifest* project = nullptr;
        const std::filesystem::path* project_path = nullptr;
        const std::filesystem::path* scene_path = nullptr;
        const std::filesystem::path* asset_root = nullptr;
        ProjectConfig project_config;
        std::size_t frame_limit = 0;
    };

    struct ApplicationHostOptions
    {
        EngineConfig engine;
        std::size_t frame_limit = 0;
        DisplayManagerFactory display_manager_factory;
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
        int run(
            const std::filesystem::path& p_project_path,
            const ProjectFactory& p_factory);

        EngineContext& engine() noexcept;
        const ApplicationHostOptions& options() const noexcept;

    private:
        int run_impl(
            const ProjectFactory& p_factory,
            const serialization::ProjectManifest* p_project,
            const std::filesystem::path* p_project_path,
            const std::filesystem::path* p_scene_path,
            const std::filesystem::path* p_asset_root);

        ApplicationHostOptions m_options;
        EngineContext m_engine;
    };
} // namespace Wesd
