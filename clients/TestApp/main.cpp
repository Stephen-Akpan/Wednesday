#include "wednesday/assets/AssetPipeline.hpp"
#include "wednesday/assets/GltfStaticSceneImporter.hpp"
#include "wednesday/application/Project.hpp"
#include "wednesday/core/EngineContext.hpp"
#include "wednesday/math/Scalar.hpp"
#include "wednesday/rendering/Renderer.hpp"

#include <array>
#include <charconv>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <utility>

namespace
{
    constexpr int usage_error = 2;
    struct AppOptions
    {
        Wesd::rendering::InteractiveSceneOptions renderer;
        std::optional<std::size_t> frame_limit;
        std::filesystem::path scene_path;
        std::filesystem::path shadow_capture_directory;
        bool shadow_test_scene = false;
    };

    void append_quad(Wesd::assets::CpuMesh& r_mesh,
                     const std::array<Wesd::math::Vector3, 4>& p_positions,
                     Wesd::math::Vector3 p_normal)
    {
        const auto first_vertex = static_cast<std::uint32_t>(r_mesh.vertices.size());
        constexpr std::array<Wesd::math::Vector2, 4> tex_coords{
            Wesd::math::Vector2{0.0f, 0.0f}, Wesd::math::Vector2{0.0f, 1.0f},
            Wesd::math::Vector2{1.0f, 1.0f}, Wesd::math::Vector2{1.0f, 0.0f}};
        for (std::size_t index = 0; index < p_positions.size(); ++index)
            r_mesh.vertices.push_back({p_positions[index], p_normal, tex_coords[index]});
        r_mesh.indices.insert(r_mesh.indices.end(),
                              {first_vertex, first_vertex + 1, first_vertex + 2,
                               first_vertex, first_vertex + 2, first_vertex + 3});
    }

    Wesd::assets::CpuStaticScene make_shadow_test_scene()
    {
        using Wesd::assets::CpuMaterial;
        using Wesd::assets::CpuMesh;
        using Wesd::math::Vector3;

        Wesd::assets::CpuStaticScene scene;
        CpuMesh floor;
        floor.name = "shadow-test-floor";
        floor.material_index = 0;
        append_quad(floor,
                    {Vector3{-6.0f, 0.0f, -6.0f}, Vector3{-6.0f, 0.0f, 6.0f},
                     Vector3{6.0f, 0.0f, 6.0f}, Vector3{6.0f, 0.0f, -6.0f}},
                    {0.0f, 1.0f, 0.0f});
        scene.meshes.push_back(std::move(floor));

        CpuMesh cube;
        cube.name = "shadow-test-cube";
        cube.material_index = 1;
        append_quad(cube,
                    {Vector3{1.0f, -1.0f, -1.0f}, Vector3{1.0f, 1.0f, -1.0f},
                     Vector3{1.0f, 1.0f, 1.0f}, Vector3{1.0f, -1.0f, 1.0f}},
                    {1.0f, 0.0f, 0.0f});
        append_quad(cube,
                    {Vector3{-1.0f, -1.0f, 1.0f}, Vector3{-1.0f, 1.0f, 1.0f},
                     Vector3{-1.0f, 1.0f, -1.0f}, Vector3{-1.0f, -1.0f, -1.0f}},
                    {-1.0f, 0.0f, 0.0f});
        append_quad(cube,
                    {Vector3{-1.0f, 1.0f, -1.0f}, Vector3{-1.0f, 1.0f, 1.0f},
                     Vector3{1.0f, 1.0f, 1.0f}, Vector3{1.0f, 1.0f, -1.0f}},
                    {0.0f, 1.0f, 0.0f});
        append_quad(cube,
                    {Vector3{-1.0f, -1.0f, 1.0f}, Vector3{-1.0f, -1.0f, -1.0f},
                     Vector3{1.0f, -1.0f, -1.0f}, Vector3{1.0f, -1.0f, 1.0f}},
                    {0.0f, -1.0f, 0.0f});
        append_quad(cube,
                    {Vector3{-1.0f, -1.0f, 1.0f}, Vector3{1.0f, -1.0f, 1.0f},
                     Vector3{1.0f, 1.0f, 1.0f}, Vector3{-1.0f, 1.0f, 1.0f}},
                    {0.0f, 0.0f, 1.0f});
        append_quad(cube,
                    {Vector3{1.0f, -1.0f, -1.0f}, Vector3{-1.0f, -1.0f, -1.0f},
                     Vector3{-1.0f, 1.0f, -1.0f}, Vector3{1.0f, 1.0f, -1.0f}},
                    {0.0f, 0.0f, -1.0f});
        scene.meshes.push_back(std::move(cube));

        CpuMaterial floor_material;
        floor_material.name = "shadow-test-floor-material";
        floor_material.base_color = {0.72f, 0.72f, 0.72f, 1.0f};
        floor_material.metallic = 0.0f;
        floor_material.roughness = 0.9f;
        scene.materials.push_back(floor_material);

        CpuMaterial cube_material;
        cube_material.name = "shadow-test-cube-material";
        cube_material.base_color = {0.8f, 0.22f, 0.08f, 1.0f};
        cube_material.metallic = 0.0f;
        cube_material.roughness = 0.65f;
        scene.materials.push_back(cube_material);

        Wesd::assets::CpuSceneNode floor_node;
        floor_node.name = "shadow-test-floor";
        floor_node.meshes = {0};
        scene.nodes.push_back(floor_node);
        scene.root_nodes.push_back(0);

        Wesd::assets::CpuSceneNode cube_node;
        cube_node.name = "shadow-test-cube";
        cube_node.local_transform.origin = {0.0f, 1.0f, 0.0f};
        cube_node.meshes = {1};
        scene.nodes.push_back(cube_node);
        scene.root_nodes.push_back(1);
        return scene;
    }

    std::optional<Wesd::assets::AssetError> import_scene(
        Wesd::EngineContext& p_engine,
        const std::filesystem::path& p_scene_path,
        Wesd::assets::CpuStaticScene& r_scene);

    class TestProject final : public Wesd::Project
    {
    public:
        TestProject(Wesd::EngineContext& p_engine, Wesd::ProjectConfig p_config,
                    std::filesystem::path p_scene_path,
                    std::optional<std::size_t> p_frame_limit, bool p_shadow_test_scene)
            : Wesd::Project(std::move(p_config)),
              m_engine(p_engine),
              m_scene_path(std::move(p_scene_path)),
              m_frame_limit(p_frame_limit),
              m_shadow_test_scene(p_shadow_test_scene)
        {
        }

        void initialise() override
        {
            Wesd::Project::initialise();
            if (m_shadow_test_scene)
            {
                m_scene = make_shadow_test_scene();
                return;
            }
            const std::optional<Wesd::assets::AssetError> import_error =
                import_scene(m_engine, m_scene_path, m_scene);
            if (import_error)
            {
                throw std::runtime_error(
                    "Scene import failed [" +
                    std::to_string(static_cast<int>(import_error->code)) +
                    "] " + import_error->source_path.string() + " (" + import_error->stage +
                    "): " + import_error->message);
            }
        }

        bool process(float p_delta) override
        {
            if (!Wesd::Project::process(p_delta))
                return false;

            ++m_frames_processed;
            if (m_frame_limit && m_frames_processed >= *m_frame_limit)
                request_quit();
            return is_running();
        }

        Wesd::assets::CpuStaticScene& scene() noexcept
        {
            return m_scene;
        }

    private:
        Wesd::EngineContext& m_engine;
        std::filesystem::path m_scene_path;
        std::optional<std::size_t> m_frame_limit;
        bool m_shadow_test_scene;
        Wesd::assets::CpuStaticScene m_scene;
        std::size_t m_frames_processed = 0;
    };

    bool parse_options(int argc, char** argv, AppOptions& r_options)
    {
        bool backend_seen = false;
        bool frames_seen = false;
        bool scene_seen = false;
        bool shadow_test_seen = false;
        bool shadow_capture_seen = false;
        for (int index = 1; index < argc; ++index)
        {
            const std::string_view argument(argv[index]);
            if (argument == "--backend" && !backend_seen && index + 1 < argc)
            {
                const std::string_view backend(argv[++index]);
                if (backend == "d3d12")
                    r_options.renderer.backend = Wesd::rendering::RendererBackend::D3D12;
                else if (backend == "vulkan")
                    r_options.renderer.backend = Wesd::rendering::RendererBackend::Vulkan;
                else
                {
                    std::cerr << "Unsupported backend; choose d3d12 or vulkan.\n";
                    return false;
                }
                backend_seen = true;
            }
            else if (argument == "--frames" && !frames_seen && index + 1 < argc)
            {
                std::size_t frame_limit = 0;
                const char* const begin = argv[++index];
                const char* const end = begin + std::char_traits<char>::length(begin);
                const auto conversion = std::from_chars(begin, end, frame_limit);
                if (conversion.ec != std::errc{} || conversion.ptr != end || frame_limit == 0)
                {
                    std::cerr << "Frame limit must be a positive number.\n";
                    return false;
                }
                r_options.frame_limit = frame_limit;
                frames_seen = true;
            }
            else if (argument == "--scene" && !scene_seen && index + 1 < argc)
            {
                r_options.scene_path = argv[++index];
                if (r_options.scene_path.empty())
                {
                    std::cerr << "Scene path must not be empty.\n";
                    return false;
                }
                scene_seen = true;
            }
            else if (argument == "--shadow-test" && !shadow_test_seen)
            {
                r_options.shadow_test_scene = true;
                shadow_test_seen = true;
            }
            else if (argument == "--capture-shadow" && !shadow_capture_seen &&
                     index + 1 < argc)
            {
                r_options.shadow_capture_directory = argv[++index];
                if (r_options.shadow_capture_directory.empty())
                {
                    std::cerr << "Shadow capture directory must not be empty.\n";
                    return false;
                }
                shadow_capture_seen = true;
            }
            else
            {
                std::cerr << "Invalid or repeated TestApp option.\n";
                return false;
            }
        }
        if (scene_seen && r_options.shadow_test_scene)
        {
            std::cerr << "--scene and --shadow-test cannot be used together.\n";
            return false;
        }
        return true;
    }

    std::optional<Wesd::assets::AssetError> import_scene(
        Wesd::EngineContext& p_engine,
        const std::filesystem::path& p_scene_path,
        Wesd::assets::CpuStaticScene& r_scene)
    {
        auto importer = std::make_shared<Wesd::assets::GltfStaticSceneImporter>();
        Wesd::assets::AssetPipeline pipeline(p_engine.workers(), importer, 1);
        auto handle = pipeline.request_static_scene(p_scene_path);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(10);

        for (;;)
        {
            pipeline.pump_completions();
            const Wesd::assets::AssetState state = handle.state();
            if (state == Wesd::assets::AssetState::Ready)
            {
                const std::shared_ptr<const Wesd::assets::CpuStaticScene> scene = handle.get();
                if (!scene)
                {
                    pipeline.shutdown();
                    return Wesd::assets::AssetError{
                        Wesd::assets::AssetErrorCode::InvalidAsset, p_scene_path, "publication",
                        "asset pipeline reported Ready without publishing a scene"};
                }
                r_scene = *scene;
                pipeline.shutdown();
                return std::nullopt;
            }
            if (state == Wesd::assets::AssetState::Failed ||
                state == Wesd::assets::AssetState::Cancelled)
            {
                std::optional<Wesd::assets::AssetError> error = handle.error();
                pipeline.shutdown();
                return error;
            }
            if (std::chrono::steady_clock::now() >= deadline)
            {
                handle.cancel();
                pipeline.shutdown();
                return Wesd::assets::AssetError{
                    Wesd::assets::AssetErrorCode::ImportFailed, p_scene_path, "worker",
                    "timed out waiting for asset workers"};
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }

    void print_usage()
    {
        std::cerr << "Usage: TestApp [--scene path | --shadow-test] "
                     "[--backend d3d12|vulkan] [--frames N] "
                     "[--capture-shadow directory]\n"
                  << "Default scene: Sponza. Hold right mouse to look; WASD moves, Space/Control "
                     "move vertically, Shift moves faster, Escape closes. "
                     "--shadow-test uses a cube over a floor. "
                     "--capture-shadow saves the shadow map and rendered frame as BMP files.\n";
    }
} // namespace

int main(int argc, char** argv)
{
    if (argc == 2 && std::string_view(argv[1]) == "--help")
    {
        print_usage();
        return 0;
    }

    AppOptions options;
    if (!parse_options(argc, argv, options))
    {
        print_usage();
        return usage_error;
    }

    try
    {
        Wesd::EngineContext engine({1, 8}, std::cerr);
        const std::filesystem::path scene_path =
            options.scene_path.empty() && !options.shadow_test_scene
            ? std::filesystem::path(WEDNESDAY_SOURCE_DIR) /
                  "tests" / "fixtures" / "sponza.glb"
            : options.scene_path;
        TestProject project(engine, { "TestApp", options.renderer.width,
                                      options.renderer.height }, scene_path,
                           options.frame_limit, options.shadow_test_scene);
        project.initialise();
        if (options.shadow_test_scene)
        {
            options.renderer.directional_lights = {
                {{-0.55f, -1.0f, -0.35f}, {1.0f, 0.95f, 0.85f}, 2.5f}};
            options.renderer.camera = Wesd::rendering::Camera(
                {3.0f, 3.2f, 7.0f}, 0.4f, 0.22f,
                Wesd::math::radians(60.0f), 0.05f, 100.0f);
        }
        else
        {
            options.renderer.directional_lights = {
                {{-0.45f, -1.0f, -0.3f}, {1.0f, 0.86f, 0.68f}, 2.0f},
                {{0.65f, -0.25f, 0.7f}, {0.35f, 0.52f, 1.0f}, 1.4f}
            };
            options.renderer.camera = Wesd::rendering::Camera(
                {0.0f, 1.55f, 0.0f}, -Wesd::math::pi * 0.5f, 0.0f,
                Wesd::math::radians(70.0f), 0.05f, 100.0f);
        }
        options.renderer.directional_lights.front().casts_shadows = true;
        if (!options.shadow_capture_directory.empty())
            options.renderer.shadow_capture_directory = options.shadow_capture_directory;
        options.renderer.free_look_camera = true;
        options.renderer.frame_update =
            [&project](float p_delta)
        {
            return project.process(p_delta);
        };

        const Wesd::assets::CpuStaticScene& scene = project.scene();
        const Wesd::rendering::RendererResult result =
            Wesd::rendering::run_interactive_scene(scene, engine.input(),
                                                   options.renderer);
        project.finalise();
        engine.shutdown();
        if (result.status != Wesd::rendering::RendererStatus::Succeeded)
        {
            const bool unavailable =
                result.status == Wesd::rendering::RendererStatus::EnvironmentUnavailable;
            std::cerr << (unavailable ? "Renderer unavailable: " : "Renderer failed: ")
                      << result.diagnostic << '\n';
            return unavailable ? 77 : 1;
        }

        std::cout << "Frames rendered: " << result.frames_rendered
                  << "; Shadow indexed draws: " << result.shadow_indexed_draws << '\n';
        if (options.renderer.shadow_capture_directory)
        {
            std::cout << "Shadow debug images: "
                      << (*options.renderer.shadow_capture_directory / "shadow-map.bmp").string()
                      << " and "
                      << (*options.renderer.shadow_capture_directory / "final-render.bmp").string()
                      << '\n';
        }
        for (const std::string& warning : result.warnings)
            std::cout << "Warning: " << warning << '\n';
        return 0;
    }
    catch (const std::exception& exception)
    {
        std::cerr << "TestApp failed: " << exception.what() << '\n';
        return 1;
    }
}
