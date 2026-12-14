#pragma once

#include "wednesday/application/DisplayManager.hpp"
#include "wednesday/scene/SceneHost.hpp"
#include "wednesday/serialization/SceneSerializer.hpp"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>

namespace Wesd
{
    struct ProjectConfig
    {
        std::string title = "Wednesday Application";
        std::uint32_t window_width = 1280;
        std::uint32_t window_height = 720;
        std::filesystem::path project_path;
        std::filesystem::path scene_path;
        std::filesystem::path asset_root;
    };

    class Project
    {
    public:
        explicit Project(ProjectConfig p_config);
        virtual ~Project() = default;

        Project(const Project&) = delete;
        Project& operator=(const Project&) = delete;

        virtual void initialise();
        virtual bool begin_frame(float p_delta);
        virtual bool process(float p_delta);
        virtual bool end_frame(float p_delta);
        virtual void finalise();
        virtual bool requires_display() const noexcept;

        const ProjectConfig& configuration() const noexcept;
        DisplayManager& display();
        void set_static_scene_loader(
            serialization::StaticSceneAssetLoader p_loader);
        void set_initial_world(std::unique_ptr<scene::World> p_world);
        scene::SceneHost& scene_host();
        const scene::SceneHost& scene_host() const;
        void request_scene_change(const std::filesystem::path& p_scene_path);
        bool is_running() const noexcept;
        bool is_initialised() const noexcept;
        void request_quit() noexcept;

    private:
        friend class ApplicationHost;

        bool run_frame(float p_delta);
        void set_display(DisplayManager* p_display) noexcept;

        ProjectConfig m_config;
        serialization::StaticSceneAssetLoader m_static_scene_loader;
        std::unique_ptr<scene::World> m_initial_world;
        std::unique_ptr<scene::SceneHost> m_scene_host;
        DisplayManager* m_display = nullptr;
        bool m_initialised = false;
        bool m_running = true;
    };
} // namespace Wesd
