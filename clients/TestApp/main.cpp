#include "wednesday/assets/AssetPipeline.hpp"
#include "wednesday/assets/GltfStaticSceneImporter.hpp"
#include "wednesday/application/Project.hpp"
#include "wednesday/core/EngineContext.hpp"
#include "wednesday/math/Basis.hpp"
#include "wednesday/math/Quaternion.hpp"
#include "wednesday/rendering/Renderer.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <iterator>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <utility>

namespace
{
    constexpr int usage_error = 2;
    constexpr float radians_per_second = 0.75f;
    constexpr float full_turn = 6.2831853072f;

    struct AppOptions
    {
        Wesd::rendering::InteractiveSceneOptions renderer;
        std::optional<std::size_t> frame_limit;
        std::filesystem::path scene_path;
    };

    std::optional<Wesd::assets::AssetError> import_scene(
        Wesd::EngineContext& p_engine,
        const std::filesystem::path& p_scene_path,
        Wesd::assets::CpuStaticScene& r_scene);

    class TestProject final : public Wesd::Project
    {
    public:
        TestProject(Wesd::EngineContext& p_engine, Wesd::ProjectConfig p_config,
                    std::filesystem::path p_scene_path,
                    std::optional<std::size_t> p_frame_limit)
            : Wesd::Project(std::move(p_config)),
              m_engine(p_engine),
              m_scene_path(std::move(p_scene_path)),
              m_frame_limit(p_frame_limit)
        {
        }

        void initialise() override
        {
            Wesd::Project::initialise();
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

            const auto named_root = std::find_if(
                m_scene.nodes.begin(), m_scene.nodes.end(),
                [](const Wesd::assets::CpuSceneNode& p_node)
                { return p_node.name == "RootNode"; });
            if (named_root != m_scene.nodes.end())
                m_root_index = static_cast<std::size_t>(
                    std::distance(m_scene.nodes.begin(), named_root));
            else if (!m_scene.root_nodes.empty())
                m_root_index = m_scene.root_nodes.front();
            else
                throw std::runtime_error("Imported scene does not contain a root node.");
            m_initial_transform = m_scene.nodes[m_root_index].local_transform;
        }

        bool process(float p_delta) override
        {
            if (!Wesd::Project::process(p_delta))
                return false;

            ++m_frames_processed;
            m_rotation_radians =
                std::remainder(m_rotation_radians + p_delta * radians_per_second, full_turn);
            const Wesd::math::Quaternion rotation =
                Wesd::math::Quaternion::from_axis_angle({0.0f, 1.0f, 0.0f},
                                                        m_rotation_radians);
            m_scene.nodes[m_root_index].local_transform =
                Wesd::math::Transform3D{Wesd::math::Basis::from_quaternion(rotation) *
                                            m_initial_transform.basis,
                                        m_initial_transform.origin};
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
        Wesd::assets::CpuStaticScene m_scene;
        std::size_t m_root_index = 0;
        std::size_t m_frames_processed = 0;
        Wesd::math::Transform3D m_initial_transform;
        float m_rotation_radians = 0.0f;
    };

    bool parse_options(int argc, char** argv, AppOptions& r_options)
    {
        bool backend_seen = false;
        bool frames_seen = false;
        bool scene_seen = false;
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
            else
            {
                std::cerr << "Invalid or repeated TestApp option.\n";
                return false;
            }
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
        std::cerr << "Usage: TestApp [--scene path] [--backend d3d12|vulkan] [--frames N]\n"
                  << "The scene rotates under directional lights. Arrow keys orbit, -/= zoom, "
                     "Escape closes.\n";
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
        const std::filesystem::path scene_path = options.scene_path.empty()
            ? std::filesystem::path(WEDNESDAY_SOURCE_DIR) /
                  "tests" / "fixtures" / "katana.glb"
            : options.scene_path;
        TestProject project(engine, { "TestApp", options.renderer.width,
                                      options.renderer.height }, scene_path,
                           options.frame_limit);
        project.initialise();
        options.renderer.directional_lights = {
            {{-0.45f, -1.0f, -0.3f}, {1.0f, 0.86f, 0.68f}, 2.0f},
            {{0.65f, -0.25f, 0.7f}, {0.35f, 0.52f, 1.0f}, 1.4f}
        };
        options.renderer.frame_update =
            [&project](float p_delta)
        {
            return project.process(p_delta);
        };

        const Wesd::rendering::RendererResult result =
            Wesd::rendering::run_interactive_scene(project.scene(), engine.input(),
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

        std::cout << "Frames rendered: " << result.frames_rendered << '\n';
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
