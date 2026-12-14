#include "wednesday/assets/AssetPipeline.hpp"
#include "wednesday/assets/GltfStaticSceneImporter.hpp"
#include "wednesday/core/EngineContext.hpp"
#include "wednesday/application/Project.hpp"
#include "wednesday/rendering/RenderingManager.hpp"
#include "wednesday/platform/GlfwDisplayManager.hpp"
#include "wednesday/core/input/KeyCodes.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>

namespace
{
    constexpr int usage_error = 2;

    struct ClientOptions
    {
        std::filesystem::path asset_path;
        Wesd::rendering::InteractiveSceneOptions renderer;
        std::size_t worker_count = 1;
        std::optional<std::size_t> frame_limit;
    };

    std::size_t automatic_worker_count()
    {
        const unsigned int reported_count = std::thread::hardware_concurrency();
        return std::min<std::size_t>(reported_count == 0 ? 1 : reported_count, 8);
    }

    bool parse_positive_count(std::string_view p_value, std::size_t& r_count)
    {
        std::size_t parsed = 0;
        const char* const begin = p_value.data();
        const char* const end = begin + p_value.size();
        const auto conversion = std::from_chars(begin, end, parsed);
        if (conversion.ec != std::errc{} || conversion.ptr != end || parsed == 0)
            return false;
        r_count = parsed;
        return true;
    }

    bool parse_client_options(int argc, char** argv, ClientOptions& r_options)
    {
        int option_start = 1;
        if (argc > 1 && std::string_view(argv[1]).substr(0, 2) != "--")
        {
            r_options.asset_path = argv[1];
            option_start = 2;
        }
        if (r_options.asset_path.empty())
        {
            std::cerr << "Expected a .gltf or .glb asset path.\n";
            return false;
        }

        r_options.worker_count = automatic_worker_count();
        bool backend_seen = false;
        bool workers_seen = false;
        bool frames_seen = false;
        for (int index = option_start; index < argc; ++index)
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
            else if (argument == "--workers" && !workers_seen && index + 1 < argc)
            {
                const std::string_view workers(argv[++index]);
                if (workers == "auto")
                    r_options.worker_count = automatic_worker_count();
                else if (!parse_positive_count(workers, r_options.worker_count))
                {
                    std::cerr << "Worker count must be a positive number or 'auto'.\n";
                    return false;
                }
                workers_seen = true;
            }
            else if (argument == "--frames" && !frames_seen && index + 1 < argc)
            {
                std::size_t frame_limit = 0;
                if (!parse_positive_count(argv[++index], frame_limit))
                {
                    std::cerr << "Frame limit must be a positive number.\n";
                    return false;
                }
                r_options.frame_limit = frame_limit;
                frames_seen = true;
            }
            else
            {
                std::cerr << "Invalid or repeated client option.\n";
                return false;
            }
        }

        if (!backend_seen)
        {
            std::cerr << "Specify a renderer backend with --backend d3d12|vulkan.\n";
            return false;
        }
        return true;
    }

    struct ImportedScene
    {
        std::shared_ptr<const Wesd::assets::CpuStaticScene> scene;
        std::optional<Wesd::assets::AssetError> error;
    };

    ImportedScene import_scene(Wesd::EngineContext& p_engine,
                               const std::filesystem::path& p_path)
    {
        auto importer = std::make_shared<Wesd::assets::GltfStaticSceneImporter>();
        Wesd::assets::AssetPipeline pipeline(p_engine.workers(), importer, 1);
        auto handle = pipeline.request_static_scene(p_path);
        ImportedScene result;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(10);

        for (;;)
        {
            pipeline.pump_completions();
            const Wesd::assets::AssetState state = handle.state();
            if (state == Wesd::assets::AssetState::Ready)
            {
                result.scene = handle.get();
                if (!result.scene)
                {
                    result.error = Wesd::assets::AssetError{
                        Wesd::assets::AssetErrorCode::InvalidAsset, p_path, "publication",
                        "asset pipeline reported Ready without publishing a scene"};
                }
                break;
            }
            if (state == Wesd::assets::AssetState::Failed ||
                state == Wesd::assets::AssetState::Cancelled)
            {
                result.error = handle.error();
                break;
            }
            if (std::chrono::steady_clock::now() >= deadline)
            {
                handle.cancel();
                result.error =
                    Wesd::assets::AssetError{Wesd::assets::AssetErrorCode::ImportFailed, p_path,
                                             "worker", "timed out waiting for asset workers"};
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }

        pipeline.shutdown();
        return result;
    }

    void print_usage()
    {
        std::cerr << "Usage: wednesday_renderer_sandbox <asset.gltf|asset.glb> "
                  << "--backend d3d12|vulkan [--workers N|auto] [--frames N]\n"
                  << "Without --frames, the window stays open until Escape or close.\n"
                  << "Arrow keys orbit; -/= zoom.\n";
    }
} // namespace

int main(int argc, char** argv)
{
    if (argc == 2 && std::string_view(argv[1]) == "--help")
    {
        print_usage();
        return 0;
    }

    ClientOptions options;
    if (!parse_client_options(argc, argv, options))
    {
        print_usage();
        return usage_error;
    }

    try
    {
        Wesd::EngineContext engine({options.worker_count, 8}, std::cerr);
        ImportedScene imported = import_scene(engine, options.asset_path);
        if (!imported.scene)
        {
            engine.shutdown();
            if (imported.error)
            {
                std::cerr << "Scene import failed [" << static_cast<int>(imported.error->code)
                          << "] " << imported.error->source_path.string() << " ("
                          << imported.error->stage << "): " << imported.error->message << '\n';
            }
            else
            {
                std::cerr << "Scene import failed without an error diagnostic.\n";
            }
            return 1;
        }

        std::cout << "Loading " << options.asset_path.string() << " on the "
                  << (options.renderer.backend == Wesd::rendering::RendererBackend::D3D12
                          ? "D3D12"
                          : "Vulkan")
                  << " backend.\n";
        if (options.frame_limit)
            std::cout << "Frame limit: " << *options.frame_limit << '\n';
        else
            std::cout << "Controls: arrow keys orbit, -/= zoom, Escape closes.\n";

        Wesd::rendering::RenderFrameBuilder snapshot_builder;
        snapshot_builder.add_static_mesh({imported.scene, {}});
        for (const auto& light : options.renderer.directional_lights)
            snapshot_builder.add_directional_light(light);
        const auto snapshot = std::move(snapshot_builder).finish();

        Wesd::ProjectConfig display_configuration;
        display_configuration.title = "Wednesday Renderer Sandbox";
        Wesd::DisplayManager* display = nullptr;
        std::string display_diagnostic;
        std::unique_ptr<Wesd::DisplayManager> owned_display =
            Wesd::platform::create_glfw_display_manager(
                display_configuration, engine.input(), display_diagnostic);
        display = owned_display.get();
        if (display == nullptr)
        {
            engine.shutdown();
            std::cerr << "Display unavailable: " << display_diagnostic << '\n';
            return 77;
        }

        Wesd::rendering::RenderingManager rendering_manager;
        int initial_width = 0;
        int initial_height = 0;
        display->framebuffer_size(initial_width, initial_height);
        if (initial_width <= 0 || initial_height <= 0)
        {
            initial_width = static_cast<int>(display_configuration.window_width);
            initial_height = static_cast<int>(display_configuration.window_height);
        }
        Wesd::rendering::RendererResult result = rendering_manager.initialize(
            snapshot, display->native_window_handle(),
            static_cast<std::uint32_t>(initial_width),
            static_cast<std::uint32_t>(initial_height), options.renderer);
        if (result.status != Wesd::rendering::RendererStatus::Succeeded)
        {
            result = rendering_manager.shutdown();
            engine.shutdown();
            const bool unavailable =
                result.status == Wesd::rendering::RendererStatus::EnvironmentUnavailable;
            std::cerr << (unavailable ? "Renderer unavailable: " : "Renderer failed: ")
                      << result.diagnostic << '\n';
            return unavailable ? 77 : 1;
        }

        auto previous_time = std::chrono::steady_clock::now();
        Wesd::rendering::RenderView view;
        for (;;)
        {
            const auto current_time = std::chrono::steady_clock::now();
            const float delta =
                std::chrono::duration<float>(current_time - previous_time).count();
            previous_time = current_time;
            display->poll_events();
            engine.input().dispatch_pending();
            if (engine.input().is_key_down(Wesd::KeyCode::Escape))
                display->request_close();
            if (display->should_close())
                break;
            const float yaw_direction =
                (engine.input().is_key_down(Wesd::KeyCode::Right) ? 1.0f : 0.0f) -
                (engine.input().is_key_down(Wesd::KeyCode::Left) ? 1.0f : 0.0f);
            const float pitch_direction =
                (engine.input().is_key_down(Wesd::KeyCode::Up) ? 1.0f : 0.0f) -
                (engine.input().is_key_down(Wesd::KeyCode::Down) ? 1.0f : 0.0f);
            const float zoom_direction =
                (engine.input().is_key_down(Wesd::KeyCode::Minus) ||
                         engine.input().is_key_down(Wesd::KeyCode::KeypadSubtract)
                     ? 1.0f
                     : 0.0f) -
                (engine.input().is_key_down(Wesd::KeyCode::Equal) ||
                         engine.input().is_key_down(Wesd::KeyCode::KeypadAdd)
                     ? 1.0f
                     : 0.0f);
            if (yaw_direction != 0.0f || pitch_direction != 0.0f ||
                zoom_direction != 0.0f)
            {
                constexpr float camera_speed = 1.2f;
                constexpr float max_pitch = 1.4f;
                constexpr float min_scale = 0.1f;
                constexpr float max_scale = 10.0f;
                constexpr float full_turn = 6.2831853072f;
                view.yaw_radians = std::remainder(
                    view.yaw_radians + yaw_direction * camera_speed * delta,
                    full_turn);
                view.pitch_radians = std::clamp(
                    view.pitch_radians + pitch_direction * camera_speed * delta,
                    -max_pitch, max_pitch);
                view.orthographic_scale = std::clamp(
                    view.orthographic_scale *
                        std::exp(zoom_direction * camera_speed * delta),
                    min_scale, max_scale);
            }

            Wesd::rendering::RenderFrameBuilder frame_builder;
            for (const auto& mesh : snapshot.static_meshes())
                frame_builder.add_static_mesh(mesh);
            for (const auto& light : snapshot.directional_lights())
                frame_builder.add_directional_light(light);
            frame_builder.set_view(view);
            int width = 0;
            int height = 0;
            display->framebuffer_size(width, height);
            if (width <= 0 || height <= 0)
            {
                display->wait_events(0.01);
                continue;
            }
            result = rendering_manager.render_frame(
                std::move(frame_builder).finish(),
                static_cast<std::uint32_t>(width),
                static_cast<std::uint32_t>(height));
            if (result.status != Wesd::rendering::RendererStatus::Succeeded ||
                (options.frame_limit &&
                 result.frames_rendered >= *options.frame_limit))
                break;
        }
        const auto shutdown_result = rendering_manager.shutdown();
        if (result.status == Wesd::rendering::RendererStatus::Succeeded)
            result = shutdown_result;
        engine.shutdown();
        if (result.frames_rendered == 0 &&
            result.status == Wesd::rendering::RendererStatus::Succeeded)
        {
            result.status = Wesd::rendering::RendererStatus::Failed;
            result.diagnostic = "The interactive window closed before the first frame.";
        }
        if (result.status != Wesd::rendering::RendererStatus::Succeeded)
        {
            const bool unavailable =
                result.status == Wesd::rendering::RendererStatus::EnvironmentUnavailable;
            std::cerr << (unavailable ? "Renderer unavailable: " : "Renderer failed: ")
                      << result.diagnostic << '\n';
            return unavailable ? 77 : 1;
        }

        std::cout << "Frames rendered: " << result.frames_rendered << '\n'
                  << "Indexed draws: " << result.indexed_draws << '\n'
                  << "Shadow indexed draws: " << result.shadow_indexed_draws << '\n'
                  << "Instances submitted: " << result.instances_submitted << '\n';
        for (const std::string& warning : result.warnings)
            std::cout << "Warning: " << warning << '\n';
        return 0;
    }
    catch (const std::exception& exception)
    {
        std::cerr << "Renderer sandbox failed: " << exception.what() << '\n';
        return 1;
    }
}
