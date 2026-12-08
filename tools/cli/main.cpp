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
#include <charconv>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <iostream>
#include <memory>
#include <stdexcept>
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
            << "  wednesday test [--suite all|core|math|memory|assets|importer|world|serialization|scheduler] [--workers N|auto]\n"
            << "  wednesday import <asset.gltf|asset.glb> [--workers N|auto]\n"
            << "  wednesday render --backend d3d12|vulkan [--frames N]\n"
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
            Wesd::Logger logger(std::cerr);
            Wesd::WorkerPool workers(worker_count, 8, logger);
            auto importer =
                std::make_shared<Wesd::assets::GltfStaticSceneImporter>();
            Wesd::assets::AssetPipeline pipeline(workers, importer, 1);
            const std::filesystem::path source_path(argv[2]);
            auto handle = pipeline.request_static_scene(source_path);

            const auto deadline = std::chrono::steady_clock::now() +
                std::chrono::minutes(10);
            for (;;)
            {
                pipeline.pump_completions();
                const Wesd::assets::AssetState state = handle.state();
                if (state == Wesd::assets::AssetState::Ready ||
                    state == Wesd::assets::AssetState::Failed ||
                    state == Wesd::assets::AssetState::Cancelled)
                {
                    break;
                }
                if (std::chrono::steady_clock::now() >= deadline)
                {
                    handle.cancel();
                    pipeline.shutdown();
                    workers.shutdown();
                    std::cerr << "Import failed: timed out waiting for asset workers.\n";
                    return 1;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }

            const auto state = handle.state();
            if (state != Wesd::assets::AssetState::Ready)
            {
                const auto error = handle.error();
                pipeline.shutdown();
                workers.shutdown();
                if (error)
                {
                    std::cerr << "Import failed [" << static_cast<int>(error->code)
                        << "] " << error->source_path.string()
                        << " (" << error->stage << "): "
                        << error->message << '\n';
                }
                else
                {
                    std::cerr << "Import failed without an error diagnostic.\n";
                }
                return 1;
            }

            const auto scene = handle.get();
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
                << "Importer: " << importer->identifier() << '\n'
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

            pipeline.shutdown();
            workers.shutdown();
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
        bool backend_seen = false;
        bool frames_seen = false;
        for (int index = 2; index < argc; ++index)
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
            else
            {
                std::cerr << "Invalid render option; use --backend d3d12|vulkan "
                    << "and an optional positive --frames count.\n";
                return usage_error;
            }
        }

        if (!backend_seen)
        {
            std::cerr << "Render requires an explicit --backend d3d12|vulkan.\n";
            return usage_error;
        }

        const Wesd::rendering::RendererResult result =
            Wesd::rendering::run_clear_frames(options);
        if (!result.succeeded)
        {
            std::cerr << "Render failed [" << backend_name(options.backend)
                << "]: " << result.diagnostic << '\n';
            return 1;
        }
        std::cout << "Backend: " << backend_name(options.backend) << '\n'
            << "Frames rendered: " << result.frames_rendered << '\n';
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
