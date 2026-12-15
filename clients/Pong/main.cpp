#include "PongSimulation.hpp"

#include "wednesday/application/ApplicationHost.hpp"
#include "wednesday/application/Project.hpp"
#include "wednesday/assets/AssetPipeline.hpp"
#include "wednesday/core/EngineContext.hpp"
#include "wednesday/core/input/KeyCodes.hpp"
#include "wednesday/math/Basis.hpp"
#include "wednesday/platform/GlfwDisplayManager.hpp"
#include "wednesday/rendering/RenderingManager.hpp"
#include "wednesday/scene/RenderNodes.hpp"
#include "wednesday/scene/World.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace
{
    constexpr float fixed_step = 1.0f / 120.0f;

    std::shared_ptr<const Wesd::assets::CpuStaticScene> make_unit_quad()
    {
        Wesd::assets::CpuStaticScene scene;
        Wesd::assets::CpuMesh mesh;
        mesh.name = "pong-unit-quad";
        mesh.material_index = 0;
        constexpr std::array<Wesd::math::Vector2, 4> tex_coords{
            Wesd::math::Vector2{0.0f, 0.0f},
            Wesd::math::Vector2{0.0f, 1.0f},
            Wesd::math::Vector2{1.0f, 1.0f},
            Wesd::math::Vector2{1.0f, 0.0f}};
        constexpr std::array<Wesd::math::Vector3, 4> positions{
            Wesd::math::Vector3{-0.5f, -0.5f, 0.0f},
            Wesd::math::Vector3{-0.5f, 0.5f, 0.0f},
            Wesd::math::Vector3{0.5f, 0.5f, 0.0f},
            Wesd::math::Vector3{0.5f, -0.5f, 0.0f}};
        for (std::size_t index = 0; index < positions.size(); ++index)
            mesh.vertices.push_back({positions[index], {0.0f, 0.0f, 1.0f}, tex_coords[index]});
        mesh.indices = {0, 1, 2, 0, 2, 3};
        mesh.bounds_min = {-0.5f, -0.5f, 0.0f};
        mesh.bounds_max = {0.5f, 0.5f, 0.0f};
        scene.meshes.push_back(std::move(mesh));

        Wesd::assets::CpuMaterial material;
        material.name = "pong-white";
        material.base_color = {0.92f, 0.92f, 0.92f, 1.0f};
        material.metallic = 0.0f;
        material.roughness = 0.8f;
        scene.materials.push_back(std::move(material));

        Wesd::assets::CpuSceneNode node;
        node.name = "pong-unit-quad";
        node.meshes = {0};
        scene.nodes.push_back(std::move(node));
        scene.root_nodes = {0};
        return std::make_shared<const Wesd::assets::CpuStaticScene>(std::move(scene));
    }

    Wesd::math::Transform3D mesh_transform(
        float p_x,
        float p_y,
        float p_scale_x,
        float p_scale_y)
    {
        return {
            Wesd::math::Basis::from_scale({p_scale_x, p_scale_y, 1.0f}),
            {p_x, p_y, 0.0f}};
    }

    class PongProject final : public Wesd::Project
    {
    public:
        PongProject(
            Wesd::EngineContext& p_engine,
            Wesd::ProjectConfig p_config,
            Wesd::rendering::InteractiveSceneOptions p_renderer_options)
            : Project(std::move(p_config)),
              m_engine(p_engine),
              m_renderer_options(std::move(p_renderer_options))
        {
            m_simulation.reset_match();
            auto world = std::make_unique<Wesd::scene::World>();
            const Wesd::scene::NodeHandle root = world->root();
            const auto quad = make_unit_quad();

            m_left_paddle = world->add_child(
                root,
                std::make_unique<Wesd::scene::StaticMeshNode>("Left Paddle", quad),
                10);
            m_right_paddle = world->add_child(
                root,
                std::make_unique<Wesd::scene::StaticMeshNode>("Right Paddle", quad),
                11);
            m_ball = world->add_child(
                root,
                std::make_unique<Wesd::scene::StaticMeshNode>("Ball", quad),
                12);
            m_divider = world->add_child(
                root,
                std::make_unique<Wesd::scene::StaticMeshNode>("Center Divider", quad),
                13);

            auto camera = std::make_unique<Wesd::scene::CameraNode>("Pong Camera");
            camera->set_perspective(60.0f * 3.14159265358979323846f / 180.0f,
                                    0.1f, 100.0f);
            camera->set_local_position({0.0f, 0.0f, 12.0f});
            m_camera = world->add_child(root, std::move(camera), 20);

            world->add_child(
                root,
                std::make_unique<Wesd::scene::DirectionalLightNode>(
                    "Pong Light",
                    Wesd::math::Vector3{0.0f, 0.0f, -1.0f},
                    Wesd::math::Vector3{1.0f, 1.0f, 1.0f},
                    1.0f,
                    false),
                21);

            set_initial_world(std::move(world));
        }

        void initialise() override
        {
            Project::initialise();
            update_node_transforms();
            const auto snapshot =
                Wesd::rendering::extract_render_frame(scene_host().active_world());
            int width = 0;
            int height = 0;
            display().framebuffer_size(width, height);
            if (width <= 0 || height <= 0)
            {
                width = static_cast<int>(configuration().window_width);
                height = static_cast<int>(configuration().window_height);
            }
            const auto result = m_rendering_manager.initialize(
                snapshot,
                display().native_window_handle(),
                static_cast<std::uint32_t>(width),
                static_cast<std::uint32_t>(height),
                m_renderer_options);
            if (result.status != Wesd::rendering::RendererStatus::Succeeded)
                throw std::runtime_error(
                    "Pong renderer initialization failed: " + result.diagnostic);
        }

        bool process(float p_delta) override
        {
            Wesd::InputBus& input = m_engine.input();
            const float left_direction =
                (input.is_key_down(Wesd::KeyCode::W) ? 1.0f : 0.0f) +
                (input.is_key_down(Wesd::KeyCode::S) ? -1.0f : 0.0f);
            const float right_direction =
                (input.is_key_down(Wesd::KeyCode::Up) ? 1.0f : 0.0f) +
                (input.is_key_down(Wesd::KeyCode::Down) ? -1.0f : 0.0f);

            if (input.was_key_pressed(Wesd::KeyCode::Space))
            {
                if (!m_simulation.ball_in_play)
                    m_simulation.serve();
            }
            if (input.was_key_pressed(Wesd::KeyCode::R))
                m_simulation.reset_match();

            m_accumulator += std::clamp(p_delta, 0.0f, 0.25f);
            while (m_accumulator >= fixed_step)
            {
                const int old_left = m_simulation.left_score;
                const int old_right = m_simulation.right_score;
                m_simulation.step(fixed_step, left_direction, right_direction);
                m_accumulator -= fixed_step;
                if (m_simulation.left_score != old_left ||
                    m_simulation.right_score != old_right)
                {
                    std::cout << "Score " << m_simulation.left_score
                              << " - " << m_simulation.right_score << '\n';
                    if (m_simulation.match_over)
                    {
                        std::cout << (m_simulation.left_score >= Wesd::PongSimulation::winning_score
                                          ? "Left player wins!"
                                          : "Right player wins!")
                                  << "\nPress R to reset.\n";
                    }
                    else
                    {
                        std::cout << "Press Space to serve.\n";
                    }
                }
            }

            update_node_transforms();
            return Project::process(p_delta);
        }

        bool end_frame(float p_delta) override
        {
            const auto snapshot =
                Wesd::rendering::extract_render_frame(scene_host().active_world());
            int width = 0;
            int height = 0;
            display().framebuffer_size(width, height);
            const auto result = m_rendering_manager.render_frame(
                snapshot,
                width > 0 ? static_cast<std::uint32_t>(width) : 0,
                height > 0 ? static_cast<std::uint32_t>(height) : 0);
            if (result.status != Wesd::rendering::RendererStatus::Succeeded)
                throw std::runtime_error("Pong render failed: " + result.diagnostic);
            m_frames_rendered = result.frames_rendered;
            return Project::end_frame(p_delta);
        }

        void finalise() override
        {
            const auto result = m_rendering_manager.shutdown();
            if (result.status == Wesd::rendering::RendererStatus::Succeeded)
            {
                std::cout << "Frames rendered: " << result.frames_rendered
                          << "; Draws: " << result.indexed_draws << '\n';
            }
            else
            {
                std::cerr << "Pong renderer shutdown failed: "
                          << result.diagnostic << '\n';
            }
            Project::finalise();
        }

        bool requires_display() const noexcept override
        {
            return true;
        }

    private:
        void update_node_transforms()
        {
            Wesd::scene::World& world = scene_host().active_world();
            if (auto* node = world.try_get(m_left_paddle))
                node->set_local_transform(mesh_transform(
                    -7.0f, m_simulation.left_paddle_y,
                    0.30f, 2.0f));
            if (auto* node = world.try_get(m_right_paddle))
                node->set_local_transform(mesh_transform(
                    7.0f, m_simulation.right_paddle_y,
                    0.30f, 2.0f));
            if (auto* node = world.try_get(m_ball))
                node->set_local_transform(mesh_transform(
                    m_simulation.ball_x, m_simulation.ball_y,
                    0.44f, 0.44f));
            if (auto* node = world.try_get(m_divider))
                node->set_local_transform(mesh_transform(
                    0.0f, 0.0f, 0.08f, 8.5f));
        }

        Wesd::EngineContext& m_engine;
        Wesd::rendering::InteractiveSceneOptions m_renderer_options;
        Wesd::rendering::RenderingManager m_rendering_manager;
        Wesd::PongSimulation m_simulation;
        Wesd::scene::NodeHandle m_left_paddle;
        Wesd::scene::NodeHandle m_right_paddle;
        Wesd::scene::NodeHandle m_ball;
        Wesd::scene::NodeHandle m_divider;
        Wesd::scene::NodeHandle m_camera;
        float m_accumulator = 0.0f;
        std::size_t m_frames_rendered = 0;
    };

    void print_usage()
    {
        std::cout << "Usage: Pong [--backend d3d12|vulkan] [--frames N]\n";
    }
}

int main(int argc, char** argv)
{
    Wesd::rendering::RendererBackend backend =
        Wesd::rendering::RendererBackend::D3D12;
    std::size_t frame_limit = 0;
    for (int index = 1; index < argc; ++index)
    {
        const std::string_view argument(argv[index]);
        if (argument == "--help")
        {
            print_usage();
            return 0;
        }
        if (argument == "--backend" && index + 1 < argc)
        {
            const std::string_view value(argv[++index]);
            if (value == "d3d12")
                backend = Wesd::rendering::RendererBackend::D3D12;
            else if (value == "vulkan")
                backend = Wesd::rendering::RendererBackend::Vulkan;
            else
            {
                std::cerr << "Invalid renderer backend.\n";
                print_usage();
                return 2;
            }
            continue;
        }
        if (argument == "--frames" && index + 1 < argc)
        {
            const char* begin = argv[++index];
            const char* end = begin + std::char_traits<char>::length(begin);
            const auto conversion = std::from_chars(begin, end, frame_limit);
            if (conversion.ec != std::errc{} || conversion.ptr != end ||
                frame_limit == 0)
            {
                std::cerr << "Frame limit must be a positive integer.\n";
                return 2;
            }
            continue;
        }
        std::cerr << "Invalid or repeated Pong option.\n";
        print_usage();
        return 2;
    }

    try
    {
        Wesd::ApplicationHost host(
            {{1, 8}, frame_limit,
             Wesd::platform::create_glfw_display_manager},
            std::cerr);
        return host.run(
            [&backend](Wesd::ProjectContext& p_context)
            {
                Wesd::rendering::InteractiveSceneOptions renderer;
                renderer.backend = backend;
                renderer.vsync = true;

                Wesd::ProjectConfig config;
                config.title = "Wednesday Pong";
                config.window_width = 1280;
                config.window_height = 720;
                return std::make_unique<PongProject>(
                    p_context.engine, std::move(config), std::move(renderer));
            });
    }
    catch (const std::exception& exception)
    {
        std::cerr << "Pong failed: " << exception.what() << '\n';
        return 1;
    }
}
