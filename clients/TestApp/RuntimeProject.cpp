#include "RuntimeProject.hpp"

#include "wednesday/assets/AssetPipeline.hpp"
#include "wednesday/assets/GltfStaticSceneImporter.hpp"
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
        explicit RuntimeProject(Wesd::ProjectConfig p_config)
            : Project(std::move(p_config))
        {
        }

        void initialise() override
        {
            Project::initialise();
            refresh_camera();
        }

        bool process(float p_delta) override
        {
            if (m_camera_handle.is_valid() &&
                !scene_host().active_world().is_valid(m_camera_handle))
            {
                refresh_camera();
            }

            const bool capture_cursor = m_camera && input().is_focused() &&
                input().is_mouse_button_down(Wesd::MouseButton::Right);
            if (capture_cursor != m_cursor_captured)
            {
                request_cursor_capture(capture_cursor);
                m_cursor_captured = capture_cursor;
            }
            if (m_camera)
            {
                if (m_camera_controller.update(*m_camera, input(), p_delta))
                {
                    if (auto* node = dynamic_cast<Wesd::scene::CameraNode*>(
                            scene_host().active_world().try_get(m_camera_handle)))
                    {
                        node->set_local_transform({
                            {m_camera->right(), m_camera->up(), -m_camera->forward()},
                            m_camera->position()
                        });
                    }
                }
            }
            return Project::process(p_delta);
        }

        void finalise() override
        {
            Project::finalise();
        }

    private:
        void refresh_camera()
        {
            m_camera.reset();
            m_camera_handle = {};
            Wesd::scene::World& world = scene_host().active_world();
            world.visit_parent_first(
                [this, &world](
                    Wesd::scene::NodeHandle p_handle,
                    Wesd::scene::Node& p_node)
                {
                    if (m_camera)
                        return;
                    auto* camera_node =
                        dynamic_cast<Wesd::scene::CameraNode*>(&p_node);
                    if (!camera_node)
                        return;
                    m_camera = camera_node->camera_for_transform(
                        world.global_transform(p_handle));
                    m_camera_handle = p_handle;
                });
        }

        std::optional<Wesd::rendering::Camera> m_camera;
        Wesd::rendering::FreeLookCameraController m_camera_controller;
        Wesd::scene::NodeHandle m_camera_handle;
        bool m_cursor_captured = false;
    };
}

std::unique_ptr<Wesd::Project> create_project(Wesd::ProjectContext& p_context)
{
    if (p_context.project == nullptr)
        throw std::invalid_argument("Wednesday Runtime requires a project manifest");

    auto project = std::make_unique<RuntimeProject>(
        p_context.project_config);
    project->set_static_scene_loader(
        [&engine = p_context.engine](
            const std::filesystem::path& p_asset_path)
        {
            return load_static_scene(engine, p_asset_path);
        });
    return project;
}
