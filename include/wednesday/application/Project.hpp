#pragma once

#include "wednesday/application/DisplayManager.hpp"
#include "wednesday/core/input/InputBus.hpp"
#include "wednesday/scene/SceneHost.hpp"
#include "wednesday/serialization/SceneSerializer.hpp"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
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
        bool display_enabled = false;
        bool rendering_enabled = false;
        std::optional<std::string> renderer_backend;
        std::optional<bool> renderer_vsync;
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
        virtual bool physics_process(float p_fixed_delta);
        virtual bool end_frame(float p_delta);
        virtual void finalise();

        const ProjectConfig& configuration() const noexcept;
        InputBus& input();
        DisplayManager& display();
        void request_cursor_capture(bool p_captured) noexcept;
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

        bool run_frame(
            float p_delta,
            float p_physics_fixed_step,
            std::uint32_t p_max_physics_steps);
        void set_input(InputBus* p_input) noexcept;
        void set_display(DisplayManager* p_display) noexcept;
        std::optional<bool> take_cursor_capture_request() noexcept;

        ProjectConfig m_config;
        serialization::StaticSceneAssetLoader m_static_scene_loader;
        std::unique_ptr<scene::World> m_initial_world;
        std::unique_ptr<scene::SceneHost> m_scene_host;
        InputBus* m_input = nullptr;
        DisplayManager* m_display = nullptr;
        std::optional<bool> m_cursor_capture_request;
        double m_physics_accumulator = 0.0;
        bool m_initialised = false;
        bool m_running = true;
    };
} // namespace Wesd
