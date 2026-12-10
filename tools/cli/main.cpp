#include "TestRunner.hpp"

#include "wednesday/assets/GltfStaticSceneImporter.hpp"
#include "wednesday/core/Logger.hpp"
#include "wednesday/core/WorkerPool.hpp"
#include "wednesday/serialization/ProjectSerializer.hpp"
#include "wednesday/serialization/SceneSerializer.hpp"

#if defined(WEDNESDAY_WITH_RENDERER)
#    include "wednesday/rendering/Renderer.hpp"
#endif

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>

#ifndef WEDNESDAY_VERSION
#define WEDNESDAY_VERSION "0.1.0"
#endif

namespace
{
    constexpr int usage_error = 2;
    constexpr int no_tests_error = 3;
    constexpr std::size_t max_auto_workers = 32;

    void print_usage(std::ostream& p_output)
    {
        p_output
            << "Wednesday " << WEDNESDAY_VERSION << "\n"
            << "Usage:\n"
            << "  wednesday --help\n"
            << "  wednesday --version\n"
            << "  wednesday test [--suite all|core|input|math|memory|assets|importer|render-data|world|serialization|scheduler] [--workers N|auto]\n"
            << "  wednesday import <asset.gltf|asset.glb> [--workers N|auto]\n"
            << "  wednesday render [asset.gltf|asset.glb] --backend d3d12|vulkan "
            << "[--frames N] [--workers N|auto] [--resize-after N --resize-to WIDTHxHEIGHT] "
            << "[--benchmark [--warmup-frames N]] [--directional-lights 1..4] "
            << "[--readback]\n"
            << "  wednesday validate <project.wproj.json|scene.wscene.json>\n"
            << "  wednesday inspect <project.wproj.json|scene.wscene.json>\n";
    }

    std::size_t automatic_worker_count()
    {
        const unsigned int available = std::thread::hardware_concurrency();
        const std::size_t count = available > 1 ? available - 1 : 1;
        return std::min(count, max_auto_workers);
    }

    bool parse_worker_count(std::string_view p_value, std::size_t& r_count)
    {
        if (p_value == "auto")
        {
            r_count = automatic_worker_count();
            return true;
        }

        std::size_t parsed = 0;
        const char* begin = p_value.data();
        const char* end = begin + p_value.size();
        const auto result = std::from_chars(begin, end, parsed);
        if (result.ec != std::errc{} || result.ptr != end || parsed == 0)
        {
            return false;
        }
        r_count = parsed;
        return true;
    }

    bool parse_positive_count(std::string_view p_value, std::size_t& r_count)
    {
        std::size_t parsed = 0;
        const char* begin = p_value.data();
        const char* end = begin + p_value.size();
        const auto result = std::from_chars(begin, end, parsed);
        if (result.ec != std::errc{} || result.ptr != end || parsed == 0)
            return false;
        r_count = parsed;
        return true;
    }

    bool parse_nonnegative_count(std::string_view p_value, std::size_t& r_count)
    {
        std::size_t parsed = 0;
        const char* begin = p_value.data();
        const char* end = begin + p_value.size();
        const auto result = std::from_chars(begin, end, parsed);
        if (result.ec != std::errc{} || result.ptr != end)
            return false;
        r_count = parsed;
        return true;
    }

    bool parse_window_dimensions(
        std::string_view p_value,
        std::uint32_t& r_width,
        std::uint32_t& r_height)
    {
        const std::size_t separator = p_value.find('x');
        if (separator == std::string_view::npos)
            return false;

        std::size_t width = 0;
        std::size_t height = 0;
        if (!parse_positive_count(p_value.substr(0, separator), width) ||
            !parse_positive_count(p_value.substr(separator + 1), height) ||
            width > static_cast<std::size_t>(INT_MAX) ||
            height > static_cast<std::size_t>(INT_MAX))
        {
            return false;
        }

        r_width = static_cast<std::uint32_t>(width);
        r_height = static_cast<std::uint32_t>(height);
        return true;
    }

    int run_test_command(int argc, char** argv)
    {
        std::string_view suite = "all";
        std::size_t worker_count = automatic_worker_count();
        bool suite_seen = false;
        bool worker_count_seen = false;

        for (int index = 2; index < argc; ++index)
        {
            const std::string_view argument(argv[index]);
            if (argument == "--suite")
            {
                if (suite_seen || index + 1 >= argc)
                {
                    std::cerr << "Invalid or repeated --suite option.\n";
                    return usage_error;
                }
                suite = argv[++index];
                suite_seen = true;
            }
            else if (argument == "--workers")
            {
                if (worker_count_seen || index + 1 >= argc ||
                    !parse_worker_count(argv[index + 1], worker_count))
                {
                    std::cerr << "Invalid or repeated --workers option; use a positive number or 'auto'.\n";
                    return usage_error;
                }
                ++index;
                worker_count_seen = true;
            }
            else
            {
                std::cerr << "Unknown test option: " << argument << '\n';
                return usage_error;
            }
        }

        const auto tests = Wesd::tests::make_test_cases();
        const int result = Wesd::tests::run_tests(
            tests, suite, { worker_count }, std::cout);
        if (result == no_tests_error)
            return no_tests_error;
        return result;
    }

    struct ImportedStaticScene
    {
        std::shared_ptr<const Wesd::assets::CpuStaticScene> scene;
        std::string importer_id;
        std::optional<Wesd::assets::AssetError> error;
    };

    ImportedStaticScene import_static_scene(
        const std::filesystem::path& p_path,
        std::size_t p_worker_count)
    {
        Wesd::Logger logger(std::cerr);
        Wesd::WorkerPool workers(p_worker_count, 8, logger);
        auto importer =
            std::make_shared<Wesd::assets::GltfStaticSceneImporter>();
        Wesd::assets::AssetPipeline pipeline(workers, importer, 1);
        auto handle = pipeline.request_static_scene(p_path);
        ImportedStaticScene imported;
        imported.importer_id = importer->identifier();

        const auto deadline = std::chrono::steady_clock::now() +
            std::chrono::minutes(10);
        for (;;)
        {
            pipeline.pump_completions();
            const Wesd::assets::AssetState state = handle.state();
            if (state == Wesd::assets::AssetState::Ready)
            {
                imported.scene = handle.get();
                break;
            }
            if (state == Wesd::assets::AssetState::Failed ||
                state == Wesd::assets::AssetState::Cancelled)
            {
                imported.error = handle.error();
                break;
            }
            if (std::chrono::steady_clock::now() >= deadline)
            {
                handle.cancel();
                imported.error = Wesd::assets::AssetError{
                    Wesd::assets::AssetErrorCode::ImportFailed,
                    p_path,
                    "worker",
                    "timed out waiting for asset workers"
                };
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }

        pipeline.shutdown();
        workers.shutdown();
        return imported;
    }

    void print_import_error(
        std::string_view p_operation,
        const std::optional<Wesd::assets::AssetError>& p_error)
    {
        if (p_error)
        {
            std::cerr << p_operation << " [" << static_cast<int>(p_error->code)
                << "] " << p_error->source_path.string()
                << " (" << p_error->stage << "): "
                << p_error->message << '\n';
        }
        else
        {
            std::cerr << p_operation << " without an error diagnostic.\n";
        }
    }

    int run_import_command(int argc, char** argv)
    {
        if (argc < 3)
        {
            std::cerr << "Expected one .gltf or .glb asset path.\n";
            return usage_error;
        }

        std::size_t worker_count = automatic_worker_count();
        bool worker_count_seen = false;
        for (int index = 3; index < argc; ++index)
        {
            const std::string_view argument(argv[index]);
            if (argument != "--workers" || worker_count_seen ||
                index + 1 >= argc ||
                !parse_worker_count(argv[index + 1], worker_count))
            {
                std::cerr << "Invalid import option; use --workers with a positive number or 'auto'.\n";
                return usage_error;
            }
            ++index;
            worker_count_seen = true;
        }

        try
        {
            const std::filesystem::path source_path(argv[2]);
            ImportedStaticScene imported =
                import_static_scene(source_path, worker_count);
            if (!imported.scene)
            {
                print_import_error("Import failed", imported.error);
                return 1;
            }

            const auto& scene = imported.scene;
            std::size_t vertex_count = 0;
            std::size_t index_count = 0;
            std::size_t decoded_image_bytes = 0;
            for (const auto& mesh : scene->meshes)
            {
                vertex_count += mesh.vertices.size();
                index_count += mesh.indices.size();
            }
            for (const auto& image : scene->images)
                decoded_image_bytes += image.pixels.size();

            std::cout << "Asset: " << source_path.string() << '\n'
                << "Importer: " << imported.importer_id << '\n'
                << "Source bytes: " << scene->source_bytes << '\n'
                << "Nodes: " << scene->nodes.size() << '\n'
                << "Meshes: " << scene->meshes.size() << '\n'
                << "Vertices: " << vertex_count << '\n'
                << "Triangles: " << index_count / 3 << '\n'
                << "Materials: " << scene->materials.size() << '\n'
                << "Images: " << scene->images.size() << '\n'
                << "Decoded image bytes: " << decoded_image_bytes << '\n'
                << "Warnings: " << scene->warnings.size() << '\n';
            for (const std::string& warning : scene->warnings)
                std::cout << "Warning: " << warning << '\n';

            return 0;
        }
        catch (const std::exception& exception)
        {
            std::cerr << "Import failed: " << exception.what() << '\n';
            return 1;
        }
    }

#if defined(WEDNESDAY_WITH_RENDERER)
    const char* backend_name(Wesd::rendering::RendererBackend p_backend)
    {
        return p_backend == Wesd::rendering::RendererBackend::D3D12
            ? "D3D12"
            : "Vulkan";
    }

    void set_directional_light_count(Wesd::rendering::SceneLighting& r_lighting,
                                     std::size_t p_count)
    {
        using Wesd::rendering::DirectionalLight;
        const std::array<DirectionalLight, Wesd::rendering::max_directional_lights> templates{{
            {{0.35f, 0.8f, 0.48f}, {1.0f, 1.0f, 1.0f}, 2.0f},
            {{-0.45f, 0.82f, 0.28f}, {0.85f, 0.92f, 1.0f}, 2.0f},
            {{0.72f, 0.54f, -0.43f}, {1.0f, 0.82f, 0.68f}, 2.0f},
            {{-0.18f, -0.61f, 0.77f}, {0.72f, 1.0f, 0.78f}, 2.0f},
        }};
        r_lighting.directional_lights.assign(templates.begin(),
                                              templates.begin() + p_count);
        const float intensity_scale = 1.0f / static_cast<float>(p_count);
        for (DirectionalLight& light : r_lighting.directional_lights)
            light.intensity *= intensity_scale;
        r_lighting.shadow_light_index = 0;
    }
#endif

    int run_render_command(int argc, char** argv)
    {
#if !defined(WEDNESDAY_WITH_RENDERER)
        (void)argc;
        (void)argv;
        std::cerr << "Rendering is not built; configure with "
            << "-DWEDNESDAY_BUILD_RENDERER=ON.\n";
        return 1;
#else
        Wesd::rendering::ClearFrameOptions options;
        std::filesystem::path asset_path;
        int option_start = 2;
        if (argc > 2 && std::string_view(argv[2]).substr(0, 2) != "--")
        {
            asset_path = argv[2];
            option_start = 3;
        }

        std::size_t worker_count = automatic_worker_count();
        bool backend_seen = false;
        bool frames_seen = false;
        bool workers_seen = false;
        bool resize_after_seen = false;
        bool resize_to_seen = false;
        bool benchmark_seen = false;
        bool benchmark_warmup_seen = false;
        bool directional_lights_seen = false;
        bool readback_seen = false;
        std::size_t directional_light_count = 1;
        std::size_t resize_after_frame = 0;
        std::size_t benchmark_warmup_frames = 10;
        std::uint32_t resize_width = 0;
        std::uint32_t resize_height = 0;
        for (int index = option_start; index < argc; ++index)
        {
            const std::string_view argument(argv[index]);
            if (argument == "--backend" && !backend_seen && index + 1 < argc)
            {
                const std::string_view backend(argv[++index]);
                if (backend == "d3d12")
                    options.backend = Wesd::rendering::RendererBackend::D3D12;
                else if (backend == "vulkan")
                    options.backend = Wesd::rendering::RendererBackend::Vulkan;
                else
                {
                    std::cerr << "Unsupported backend '" << backend
                        << "'; choose d3d12 or vulkan.\n";
                    return usage_error;
                }
                backend_seen = true;
            }
            else if (argument == "--frames" && !frames_seen &&
                index + 1 < argc &&
                parse_positive_count(argv[index + 1], options.frame_count))
            {
                ++index;
                frames_seen = true;
            }
            else if (argument == "--workers" && !workers_seen &&
                index + 1 < argc &&
                parse_worker_count(argv[index + 1], worker_count))
            {
                ++index;
                workers_seen = true;
            }
            else if (argument == "--resize-after" && !resize_after_seen &&
                index + 1 < argc &&
                parse_positive_count(argv[index + 1], resize_after_frame))
            {
                ++index;
                resize_after_seen = true;
            }
            else if (argument == "--resize-to" && !resize_to_seen &&
                index + 1 < argc &&
                parse_window_dimensions(
                    argv[index + 1], resize_width, resize_height))
            {
                ++index;
                resize_to_seen = true;
            }
            else if (argument == "--benchmark" && !benchmark_seen)
            {
                benchmark_seen = true;
            }
            else if (argument == "--directional-lights" && !directional_lights_seen &&
                     index + 1 < argc)
            {
                if (!parse_positive_count(argv[index + 1], directional_light_count) ||
                    directional_light_count > Wesd::rendering::max_directional_lights)
                {
                    std::cerr << "--directional-lights must be in the range 1.."
                        << Wesd::rendering::max_directional_lights << ".\n";
                    return usage_error;
                }
                ++index;
                directional_lights_seen = true;
            }
            else if (argument == "--readback" && !readback_seen)
            {
                options.capture_final_frame = true;
                readback_seen = true;
            }
            else if (argument == "--warmup-frames" && !benchmark_warmup_seen &&
                index + 1 < argc &&
                parse_nonnegative_count(argv[index + 1], benchmark_warmup_frames))
            {
                ++index;
                benchmark_warmup_seen = true;
            }
            else
            {
                std::cerr << "Invalid render option; use --backend d3d12|vulkan "
                    << "with optional --frames N, --workers N|auto, and the paired "
                    << "--resize-after N --resize-to WIDTHxHEIGHT options; benchmarking "
                    << "uses --benchmark and optionally --warmup-frames N; "
                    << "--directional-lights selects 1.."
                    << Wesd::rendering::max_directional_lights
                    << " deterministic directional lights; --readback captures the final "
                    << "RGBA8 sRGB frame for inspection.\n";
                return usage_error;
            }
        }

        if (directional_lights_seen)
            set_directional_light_count(options.lighting, directional_light_count);

        if (!backend_seen)
        {
            std::cerr << "Render requires an explicit --backend d3d12|vulkan.\n";
            return usage_error;
        }

        if (resize_after_seen != resize_to_seen)
        {
            std::cerr << "Resize probes require both --resize-after and --resize-to.\n";
            return usage_error;
        }
        if (resize_after_seen)
        {
            if (resize_after_frame >= options.frame_count)
            {
                std::cerr << "--resize-after must be less than the requested --frames count.\n";
                return usage_error;
            }
            options.resize_probe = Wesd::rendering::WindowResizeProbe{
                resize_after_frame,
                resize_width,
                resize_height
            };
        }
        if (benchmark_warmup_seen && !benchmark_seen)
        {
            std::cerr << "--warmup-frames requires --benchmark.\n";
            return usage_error;
        }
        if (benchmark_seen)
        {
            if (asset_path.empty() || !frames_seen)
            {
                std::cerr << "Benchmarking requires a scene asset and an explicit --frames count.\n";
                return usage_error;
            }
            if (benchmark_warmup_frames >= options.frame_count)
            {
                std::cerr << "--warmup-frames must be less than the requested --frames count.\n";
                return usage_error;
            }
            if (resize_after_seen)
            {
                std::cerr << "Benchmarking cannot be combined with a resize probe.\n";
                return usage_error;
            }
            options.benchmark_warmup_frames = benchmark_warmup_frames;
        }

        std::optional<ImportedStaticScene> imported;
        if (!asset_path.empty())
        {
            try
            {
                imported = import_static_scene(asset_path, worker_count);
            }
            catch (const std::exception& exception)
            {
                std::cerr << "Render import failed: " << exception.what() << '\n';
                return 1;
            }
            if (!imported->scene)
            {
                print_import_error("Render import failed", imported->error);
                return 1;
            }
        }

        const Wesd::rendering::RendererResult result = imported
            ? Wesd::rendering::run_scene_frames(*imported->scene, options)
            : Wesd::rendering::run_clear_frames(options);
        if (result.status != Wesd::rendering::RendererStatus::Succeeded)
        {
            const bool unavailable =
                result.status == Wesd::rendering::RendererStatus::EnvironmentUnavailable;
            std::cerr << (unavailable ? "Render unavailable [" : "Render failed [")
                << backend_name(options.backend)
                << "]: " << result.diagnostic << '\n';
            return unavailable ? 77 : 1;
        }
        std::cout << "Backend: " << backend_name(options.backend) << '\n'
            << "Frames rendered: " << result.frames_rendered << '\n'
            << "Indexed draws: " << result.indexed_draws << '\n'
            << "Shadow draws: " << result.shadow_draws << '\n'
            << "Instances submitted: " << result.instances_submitted << '\n';
        if (result.benchmark)
        {
            const double average_submission_microseconds =
                static_cast<double>(result.benchmark->cpu_submission_microseconds) /
                static_cast<double>(result.benchmark->frames_measured);
            const double average_gpu_render_microseconds =
                static_cast<double>(result.benchmark->gpu_render_microseconds) /
                static_cast<double>(result.benchmark->frames_measured);
            std::cout << "Benchmark frames: " << result.benchmark->frames_measured << '\n'
                << "Directional lights: "
                << result.benchmark->directional_light_count << '\n'
                << "Benchmark batches: " << result.benchmark->batch_count << '\n'
                << "Benchmark indexed draws: " << result.benchmark->indexed_draws << '\n'
                << "Benchmark shadow draws: " << result.benchmark->shadow_draws << '\n'
                << "Benchmark instances submitted: "
                << result.benchmark->instances_submitted << '\n'
                << "Scene preparation: "
                << result.benchmark->scene_preparation_microseconds << " us\n"
                << std::fixed << std::setprecision(3)
                << "CPU submission: " << result.benchmark->cpu_submission_microseconds
                << " us total, " << average_submission_microseconds
                << " us/frame average (excludes Present)\n"
                << "GPU render: " << result.benchmark->gpu_render_microseconds
                << " us total, " << average_gpu_render_microseconds
                << " us/frame average (shadow and main passes; excludes Present)\n"
                << "Geometry upload payload: "
                << result.benchmark->geometry_upload_bytes << " bytes\n"
                << "Texture upload payload: "
                << result.benchmark->texture_upload_bytes << " bytes\n"
                << "Instance upload payload: "
                << result.benchmark->instance_upload_bytes << " bytes\n";
        }
        if (options.resize_probe)
            std::cout << "Resize observed: " << (result.resize_observed ? "yes" : "no") << '\n';
        if (result.captured_frame)
        {
            const Wesd::rendering::RendererFrameCapture& capture = *result.captured_frame;
            const std::size_t pixel_count =
                static_cast<std::size_t>(capture.width) * capture.height;
            const std::array<std::uint8_t, 4> background{
                capture.rgba8_srgb[0], capture.rgba8_srgb[1],
                capture.rgba8_srgb[2], capture.rgba8_srgb[3]};
            std::size_t pixels_different_from_corner = 0;
            for (std::size_t pixel = 0; pixel < pixel_count; ++pixel)
            {
                const std::size_t offset = pixel * 4;
                const int red_delta = std::abs(
                    static_cast<int>(capture.rgba8_srgb[offset]) - background[0]);
                const int green_delta = std::abs(
                    static_cast<int>(capture.rgba8_srgb[offset + 1]) - background[1]);
                const int blue_delta = std::abs(
                    static_cast<int>(capture.rgba8_srgb[offset + 2]) - background[2]);
                if (std::max({red_delta, green_delta, blue_delta}) > 2)
                    ++pixels_different_from_corner;
            }
            std::cout << "Readback: " << capture.width << 'x' << capture.height
                << " RGBA8 sRGB; pixels differing from top-left: "
                << pixels_different_from_corner << '\n';
        }
        if (imported)
            std::cout << "Asset: " << asset_path.string() << '\n';
        for (const std::string& warning : result.warnings)
            std::cout << "Warning: " << warning << '\n';
        return 0;
#endif
    }

    bool has_suffix(const std::string& p_value, std::string_view p_suffix)
    {
        return p_value.size() >= p_suffix.size() &&
            p_value.compare(p_value.size() - p_suffix.size(), p_suffix.size(), p_suffix) == 0;
    }

    std::unique_ptr<Wesd::scene::World> load_target_scene(
        const std::filesystem::path& p_path,
        bool& r_is_project,
        std::filesystem::path& r_scene_path)
    {
        const std::string filename = p_path.filename().string();
        if (has_suffix(filename, ".wproj.json"))
        {
            r_is_project = true;
            const Wesd::serialization::ProjectManifest project =
                Wesd::serialization::load_project_file(p_path);
            r_scene_path = Wesd::serialization::resolve_project_scene_path(
                p_path, project);
            return Wesd::serialization::load_scene_file(r_scene_path);
        }
        if (has_suffix(filename, ".wscene.json"))
        {
            r_is_project = false;
            r_scene_path = p_path;
            return Wesd::serialization::load_scene_file(p_path);
        }
        throw std::invalid_argument(
            "expected a .wproj.json project or .wscene.json scene file");
    }

    int run_document_command(int argc, char** argv, bool p_inspect)
    {
        if (argc != 3)
        {
            std::cerr << "Expected exactly one project or scene path.\n";
            return usage_error;
        }

        try
        {
            const std::filesystem::path path(argv[2]);
            bool is_project = false;
            std::filesystem::path scene_path;
            std::unique_ptr<Wesd::scene::World> world =
                load_target_scene(path, is_project, scene_path);
            if (p_inspect)
            {
                std::size_t node_count = 0;
                world->visit_parent_first(
                    [&node_count](Wesd::scene::NodeHandle, Wesd::scene::Node&)
                    {
                        ++node_count;
                    });
                if (is_project)
                    std::cout << "Project: " << path.string() << '\n';
                std::cout << "Scene: " << scene_path.string() << '\n'
                    << "Nodes: " << node_count << '\n';
            }
            else if (is_project)
            {
                std::cout << "Valid project and scene: " << path.string() << '\n';
            }
            else
            {
                std::cout << "Valid scene: " << path.string() << '\n';
            }
            return 0;
        }
        catch (const std::exception& exception)
        {
            std::cerr << "Validation failed: " << exception.what() << '\n';
            return 1;
        }
    }
}

int main(int argc, char** argv)
{
    if (argc == 1 || std::string_view(argv[1]) == "--help" ||
        std::string_view(argv[1]) == "-h")
    {
        print_usage(std::cout);
        return 0;
    }

    if (std::string_view(argv[1]) == "--version")
    {
        std::cout << "Wednesday " << WEDNESDAY_VERSION << '\n';
        return 0;
    }

    if (std::string_view(argv[1]) == "test")
        return run_test_command(argc, argv);
    if (std::string_view(argv[1]) == "import")
        return run_import_command(argc, argv);
    if (std::string_view(argv[1]) == "render")
        return run_render_command(argc, argv);
    if (std::string_view(argv[1]) == "validate")
        return run_document_command(argc, argv, false);
    if (std::string_view(argv[1]) == "inspect")
        return run_document_command(argc, argv, true);

    std::cerr << "Unknown command: " << argv[1] << "\n\n";
    print_usage(std::cerr);
    return usage_error;
}
