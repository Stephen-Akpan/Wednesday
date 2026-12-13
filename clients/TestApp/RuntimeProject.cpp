#include "RuntimeProject.hpp"

#include "wednesday/assets/AssetPipeline.hpp"
#include "wednesday/assets/GltfStaticSceneImporter.hpp"
#include "wednesday/rendering/Renderer.hpp"
#include "wednesday/scene/RenderNodes.hpp"

#include <chrono>
#include <iostream>
#include <memory>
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
            Wesd::rendering::InteractiveSceneOptions p_renderer_options,
            std::size_t p_frame_limit)
            : Project(std::move(p_config)),
              m_engine(p_context.engine),
              m_renderer_options(std::move(p_renderer_options))
        {
            if (p_frame_limit != 0)
                m_renderer_options.frame_limit = p_frame_limit;
            m_renderer_options.frame_update = [this](float p_delta)
            {
                if (!Project::process(p_delta))
                    return false;
                scene_host().process(p_delta);
                return is_running();
            };
            m_renderer_options.frame_snapshot = [this]()
            {
                return Wesd::rendering::extract_render_frame(
                    scene_host().active_world());
            };
        }

        void initialise() override
        {
            Project::initialise();
            (void)Wesd::rendering::extract_render_frame(
                scene_host().active_world());
        }

        bool process(float) override
        {
            if (m_renderer_started)
                return false;
            m_renderer_started = true;
            const Wesd::rendering::RendererResult result =
                Wesd::rendering::run_interactive_scene(
                    Wesd::rendering::extract_render_frame(
                        scene_host().active_world()),
                    m_engine.input(),
                    m_renderer_options);
            if (result.status != Wesd::rendering::RendererStatus::Succeeded)
            {
                const int exit_code =
                    result.status ==
                            Wesd::rendering::RendererStatus::EnvironmentUnavailable
                        ? 77
                        : 1;
                throw RuntimeProjectError(exit_code, result.diagnostic);
            }
            std::cout << "Frames rendered: " << result.frames_rendered
                      << "; Draws: " << result.indexed_draws
                      << "; Shadow draws: " << result.shadow_indexed_draws
                      << '\n';
            request_quit();
            return false;
        }

    private:
        Wesd::EngineContext& m_engine;
        Wesd::rendering::InteractiveSceneOptions m_renderer_options;
        bool m_renderer_started = false;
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
    renderer_options.width = p_context.project_config.window_width;
    renderer_options.height = p_context.project_config.window_height;
    renderer_options.window_title = p_context.project_config.title;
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
        p_context, p_context.project_config, std::move(renderer_options),
        p_context.frame_limit);
    project->set_static_scene_loader(
        [&engine = p_context.engine](
            const std::filesystem::path& p_asset_path)
        {
            return load_static_scene(engine, p_asset_path);
        });
    return project;
}
