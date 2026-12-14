#include "RuntimeProject.hpp"

#include "wednesday/assets/AssetPipeline.hpp"
#include "wednesday/assets/GltfStaticSceneImporter.hpp"
#include "wednesday/rendering/RenderingManager.hpp"
#include "wednesday/rendering/FreeLookCameraController.hpp"
#include "wednesday/scene/RenderNodes.hpp"

#include <chrono>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>

namespace
{
    std::shared_ptr<const Wesd::assets::CpuStaticScene> load_static_scene(
        Wesd::EngineContext& p_engine,
        const std::filesystem::path& p_asset_path)
    {
        auto importer =
            std::make_shared<Wesd::assets::GltfStaticSceneImporter>();
        Wesd::assets::AssetPipeline pipeline(
            p_engine.workers(), std::move(importer), 1);
        auto handle = pipeline.request_static_scene(p_asset_path);
        const auto deadline =
            std::chrono::steady_clock::now() + std::chrono::minutes(10);

        for (;;)
        {
            pipeline.pump_completions();
            const Wesd::assets::AssetState state = handle.state();
            if (state == Wesd::assets::AssetState::Ready)
            {
                std::shared_ptr<const Wesd::assets::CpuStaticScene> scene =
                    handle.get();
                if (!scene)
                    throw std::runtime_error(
                        "asset pipeline reported Ready without publishing a scene");
                pipeline.shutdown();
                return scene;
            }
            if (state == Wesd::assets::AssetState::Failed ||
                state == Wesd::assets::AssetState::Cancelled)
            {
                const std::optional<Wesd::assets::AssetError> error =
                    handle.error();
                pipeline.shutdown();
                if (!error)
                    throw std::runtime_error(
                        "asset import failed without an error diagnostic");
                throw std::runtime_error(
                    "asset import failed (" + error->stage + "): " +
                    error->message);
            }
            if (std::chrono::steady_clock::now() >= deadline)
            {
                handle.cancel();
                pipeline.shutdown();
                throw std::runtime_error(
                    "timed out waiting for static scene asset import");
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }

    class RuntimeProject final : public Wesd::Project
    {
    public:
        RuntimeProject(
            Wesd::ProjectContext& p_context,
            Wesd::ProjectConfig p_config,
            Wesd::rendering::InteractiveSceneOptions p_renderer_options)
            : Project(std::move(p_config)),
              m_engine(p_context.engine),
              m_renderer_options(std::move(p_renderer_options))
        {
        }

        void initialise() override
        {
            Project::initialise();
            const auto snapshot = Wesd::rendering::extract_render_frame(
                scene_host().active_world());
            m_camera = snapshot.active_camera();
            if (!m_camera)
                m_camera = m_renderer_options.camera;
            int width = 0;
            int height = 0;
            display().framebuffer_size(width, height);
            if (width <= 0 || height <= 0)
            {
                width = static_cast<int>(configuration().window_width);
                height = static_cast<int>(configuration().window_height);
            }
            const auto result = m_rendering_manager.initialize(
                snapshot, display().native_window_handle(),
                static_cast<std::uint32_t>(width),
                static_cast<std::uint32_t>(height), m_renderer_options);
            if (result.status != Wesd::rendering::RendererStatus::Succeeded)
                throw RuntimeProjectError(
                    result.status ==
                            Wesd::rendering::RendererStatus::EnvironmentUnavailable
                        ? 77
                        : 1,
                    result.diagnostic);
        }

        bool begin_frame(float p_delta) override
        {
            if (m_camera)
            {
                const bool capture_cursor =
                    m_engine.input().is_focused() &&
                    m_engine.input().is_mouse_button_down(Wesd::MouseButton::Right);
                if (capture_cursor != m_cursor_captured)
                {
                    display().set_cursor_captured(capture_cursor);
                    m_cursor_captured = capture_cursor;
                }
                m_camera_controller.update(*m_camera, m_engine.input(), p_delta);
            }
            return Project::begin_frame(p_delta);
        }

        bool end_frame(float p_delta) override
        {
            const auto extracted_snapshot = Wesd::rendering::extract_render_frame(
                scene_host().active_world());
            Wesd::rendering::RenderFrameBuilder builder;
            for (const auto& mesh : extracted_snapshot.static_meshes())
                builder.add_static_mesh(mesh);
            if (m_camera)
                builder.set_active_camera(*m_camera);
            else if (extracted_snapshot.active_camera())
                builder.set_active_camera(*extracted_snapshot.active_camera());
            for (const auto& light : extracted_snapshot.directional_lights())
                builder.add_directional_light(light);
            builder.set_view(extracted_snapshot.view());
            const auto snapshot = std::move(builder).finish();
            int width = 0;
            int height = 0;
            display().framebuffer_size(width, height);
            const auto result = m_rendering_manager.render_frame(
                snapshot,
                width > 0 ? static_cast<std::uint32_t>(width) : 0,
                height > 0 ? static_cast<std::uint32_t>(height) : 0);
            if (result.status != Wesd::rendering::RendererStatus::Succeeded)
            {
                const int exit_code =
                    result.status ==
                            Wesd::rendering::RendererStatus::EnvironmentUnavailable
                        ? 77
                        : 1;
                throw RuntimeProjectError(exit_code, result.diagnostic);
            }
            m_frames_rendered = result.frames_rendered;
            return Project::end_frame(p_delta);
        }

        void finalise() override
        {
            const auto result = m_rendering_manager.shutdown();
            if (result.status == Wesd::rendering::RendererStatus::Succeeded)
            {
                std::cout << "Frames rendered: " << result.frames_rendered
                          << "; Draws: " << result.indexed_draws
                          << "; Shadow draws: " << result.shadow_indexed_draws
                          << '\n';
            }
            Project::finalise();
        }

        bool requires_display() const noexcept override
        {
            return true;
        }

    private:
        Wesd::EngineContext& m_engine;
        Wesd::rendering::InteractiveSceneOptions m_renderer_options;
        Wesd::rendering::RenderingManager m_rendering_manager;
        std::optional<Wesd::rendering::Camera> m_camera;
        Wesd::rendering::FreeLookCameraController m_camera_controller;
        bool m_cursor_captured = false;
        std::size_t m_frames_rendered = 0;
    };
}

RuntimeProjectError::RuntimeProjectError(
    int p_exit_code,
    std::string p_message)
    : std::runtime_error(std::move(p_message)),
      m_exit_code(p_exit_code)
{
}

int RuntimeProjectError::exit_code() const noexcept
{
    return m_exit_code;
}

std::unique_ptr<Wesd::Project> create_project(Wesd::ProjectContext& p_context)
{
    if (p_context.project == nullptr)
        throw std::invalid_argument("Wednesday Runtime requires a project manifest");

    Wesd::rendering::InteractiveSceneOptions renderer_options;
    if (p_context.project->renderer_backend)
    {
        if (*p_context.project->renderer_backend == "vulkan")
            renderer_options.backend = Wesd::rendering::RendererBackend::Vulkan;
        else if (*p_context.project->renderer_backend == "d3d12")
            renderer_options.backend = Wesd::rendering::RendererBackend::D3D12;
        else
            throw std::invalid_argument("project selected an unsupported renderer backend");
    }
    if (p_context.project->renderer_vsync)
        renderer_options.vsync = *p_context.project->renderer_vsync;

    auto project = std::make_unique<RuntimeProject>(
        p_context, p_context.project_config, std::move(renderer_options));
    project->set_static_scene_loader(
        [&engine = p_context.engine](
            const std::filesystem::path& p_asset_path)
        {
            return load_static_scene(engine, p_asset_path);
        });
    return project;
}
