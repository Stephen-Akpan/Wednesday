#include "wednesday/assets/AssetPipeline.hpp"
#include "wednesday/assets/GltfStaticSceneImporter.hpp"
#include "wednesday/core/EngineContext.hpp"
#include "wednesday/math/Basis.hpp"
#include "wednesday/math/Transform3D.hpp"
#include "wednesday/rendering/Renderer.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace
{
    constexpr int usage_error = 2;

    struct ClientOptions
    {
        std::filesystem::path asset_path;
        bool showcase = false;
        Wesd::rendering::InteractiveSceneOptions renderer;
        std::size_t worker_count = 1;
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
        r_options.worker_count = automatic_worker_count();
        bool backend_seen = false;
        bool workers_seen = false;
        bool frames_seen = false;
        bool showcase_seen = false;
        for (int index = option_start; index < argc; ++index)
        {
            const std::string_view argument(argv[index]);
            if (argument == "--showcase" && !showcase_seen)
            {
                r_options.showcase = true;
                showcase_seen = true;
            }
            else if (argument == "--backend" && !backend_seen && index + 1 < argc)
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
                r_options.renderer.frame_limit = frame_limit;
                frames_seen = true;
            }
            else
            {
                std::cerr << "Invalid or repeated client option.\n";
                return false;
            }
        }

        if ((r_options.showcase && !r_options.asset_path.empty()) ||
            (!r_options.showcase && r_options.asset_path.empty()))
        {
            std::cerr << "Specify either an asset path or --showcase, but not both.\n";
            return false;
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

    void append_showcase_asset(Wesd::assets::CpuStaticScene& r_target,
                               const Wesd::assets::CpuStaticScene& p_source,
                               std::string_view p_label,
                               float p_model_scale,
                               const Wesd::math::Transform3D& p_root_transform)
    {
        if (!std::isfinite(p_model_scale) || p_model_scale <= 0.0f)
            throw std::invalid_argument("Showcase model scale must be positive and finite");
        const std::size_t mesh_offset = r_target.meshes.size();
        const std::size_t material_offset = r_target.materials.size();
        const std::size_t image_offset = r_target.images.size();
        const std::size_t group_index = r_target.nodes.size();

        Wesd::assets::CpuSceneNode group;
        group.name = std::string(p_label) + " group";
        group.local_transform = p_root_transform;
        r_target.nodes.push_back(std::move(group));
        const std::size_t node_offset = r_target.nodes.size();

        for (const Wesd::assets::CpuImage& image : p_source.images)
            r_target.images.push_back(image);
        for (const Wesd::assets::CpuMaterial& source_material : p_source.materials)
        {
            Wesd::assets::CpuMaterial material = source_material;
            const auto offset_image = [&](std::optional<std::size_t>& r_image_index)
            {
                if (!r_image_index)
                    return;
                if (*r_image_index >= p_source.images.size() ||
                    *r_image_index > std::numeric_limits<std::size_t>::max() - image_offset)
                {
                    throw std::runtime_error(std::string(p_label) +
                                             " has an invalid material image reference");
                }
                *r_image_index += image_offset;
            };
            offset_image(material.base_color_image);
            offset_image(material.metallic_roughness_image);
            r_target.materials.push_back(std::move(material));
        }
        for (const Wesd::assets::CpuMesh& source_mesh : p_source.meshes)
        {
            Wesd::assets::CpuMesh mesh = source_mesh;
            for (Wesd::assets::CpuVertex& vertex : mesh.vertices)
                vertex.position = vertex.position * p_model_scale;
            mesh.bounds_min = mesh.bounds_min * p_model_scale;
            mesh.bounds_max = mesh.bounds_max * p_model_scale;
            if (mesh.material_index)
            {
                if (*mesh.material_index >= p_source.materials.size() ||
                    *mesh.material_index >
                        std::numeric_limits<std::size_t>::max() - material_offset)
                {
                    throw std::runtime_error(std::string(p_label) +
                                             " has an invalid mesh material reference");
                }
                *mesh.material_index += material_offset;
            }
            r_target.meshes.push_back(std::move(mesh));
        }

        std::vector<std::size_t> roots = p_source.root_nodes;
        if (roots.empty())
        {
            for (std::size_t node_index = 0; node_index < p_source.nodes.size(); ++node_index)
            {
                if (p_source.nodes[node_index].parent_index ==
                    Wesd::assets::CpuSceneNode::no_parent)
                {
                    roots.push_back(node_index);
                }
            }
        }
        if (!p_source.nodes.empty() && roots.empty())
            throw std::runtime_error(std::string(p_label) + " has no root scene nodes");
        for (const std::size_t root_index : roots)
        {
            if (root_index >= p_source.nodes.size() ||
                p_source.nodes[root_index].parent_index !=
                    Wesd::assets::CpuSceneNode::no_parent)
            {
                throw std::runtime_error(std::string(p_label) +
                                         " has an invalid root scene node");
            }
        }

        for (std::size_t node_index = 0; node_index < p_source.nodes.size(); ++node_index)
        {
            Wesd::assets::CpuSceneNode node = p_source.nodes[node_index];
            node.local_transform.origin = node.local_transform.origin * p_model_scale;
            if (node.parent_index == Wesd::assets::CpuSceneNode::no_parent)
            {
                node.parent_index = group_index;
                r_target.nodes[group_index].children.push_back(node_offset + node_index);
            }
            else
            {
                if (node.parent_index >= p_source.nodes.size())
                    throw std::runtime_error(std::string(p_label) +
                                             " has an invalid parent node reference");
                node.parent_index += node_offset;
            }
            for (std::size_t& child_index : node.children)
            {
                if (child_index >= p_source.nodes.size())
                    throw std::runtime_error(std::string(p_label) +
                                             " has an invalid child node reference");
                child_index += node_offset;
            }
            for (std::size_t& referenced_mesh : node.meshes)
            {
                if (referenced_mesh >= p_source.meshes.size() ||
                    referenced_mesh > std::numeric_limits<std::size_t>::max() - mesh_offset)
                {
                    throw std::runtime_error(std::string(p_label) +
                                             " has an invalid node mesh reference");
                }
                referenced_mesh += mesh_offset;
            }
            r_target.nodes.push_back(std::move(node));
        }
        r_target.root_nodes.push_back(group_index);
        if (p_source.source_bytes >
            std::numeric_limits<std::uint64_t>::max() - r_target.source_bytes)
        {
            throw std::runtime_error("Showcase source byte count overflowed");
        }
        r_target.source_bytes += p_source.source_bytes;
        for (const std::string& warning : p_source.warnings)
        {
            r_target.warnings.push_back(std::string(p_label) + ": " + warning);
        }
    }

    std::shared_ptr<const Wesd::assets::CpuStaticScene> make_showcase_scene(
        const Wesd::assets::CpuStaticScene& p_bird,
        const Wesd::assets::CpuStaticScene& p_katana)
    {
        using Wesd::assets::CpuMaterial;
        using Wesd::assets::CpuMesh;
        using Wesd::assets::CpuSceneNode;
        using Wesd::math::Basis;
        using Wesd::math::Transform3D;
        auto scene = std::make_shared<Wesd::assets::CpuStaticScene>();
        append_showcase_asset(*scene, p_bird, "Bird", 1.35f,
                              Transform3D{Basis{}, {-1.4f, 0.03f, 0.0f}});
        append_showcase_asset(*scene, p_katana, "Katana", 0.015f,
                              Transform3D{Basis{}, {2.1f, -0.05f, -1.5f}});

        CpuMaterial floor_material;
        floor_material.name = "Showcase rough floor";
        floor_material.base_color = {0.17f, 0.19f, 0.22f, 1.0f};
        floor_material.metallic = 0.0f;
        floor_material.roughness = 0.9f;
        const std::size_t floor_material_index = scene->materials.size();
        scene->materials.push_back(std::move(floor_material));

        CpuMesh floor;
        floor.name = "Showcase floor";
        floor.material_index = floor_material_index;
        floor.vertices = {
            {{-4.0f, 0.0f, -4.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f}},
            {{-4.0f, 0.0f, 4.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 8.0f}},
            {{4.0f, 0.0f, 4.0f}, {0.0f, 1.0f, 0.0f}, {8.0f, 8.0f}},
            {{4.0f, 0.0f, -4.0f}, {0.0f, 1.0f, 0.0f}, {8.0f, 0.0f}},
        };
        floor.indices = {0, 1, 2, 0, 2, 3};
        const std::size_t floor_mesh_index = scene->meshes.size();
        scene->meshes.push_back(std::move(floor));
        const std::size_t floor_node_index = scene->nodes.size();
        CpuSceneNode floor_node;
        floor_node.name = "Showcase floor node";
        floor_node.meshes.push_back(floor_mesh_index);
        scene->nodes.push_back(std::move(floor_node));
        scene->root_nodes.push_back(floor_node_index);
        return scene;
    }

    ImportedScene import_showcase(Wesd::EngineContext& p_engine)
    {
        const std::filesystem::path fixture_directory =
            std::filesystem::path(WEDNESDAY_SOURCE_DIR) / "tests" / "fixtures";
        ImportedScene bird = import_scene(p_engine, fixture_directory / "bird.glb");
        if (!bird.scene)
            return bird;
        ImportedScene katana =
            import_scene(p_engine, fixture_directory / "damascus_steel_katana.glb");
        if (!katana.scene)
            return katana;
        return {make_showcase_scene(*bird.scene, *katana.scene), std::nullopt};
    }

    void print_usage()
    {
        std::cerr << "Usage: wednesday_renderer_sandbox <asset.gltf|asset.glb> "
                  << "--backend d3d12|vulkan [--workers N|auto] [--frames N]\n"
                  << "   or: wednesday_renderer_sandbox --showcase "
                  << "--backend d3d12|vulkan [--workers N|auto] [--frames N]\n"
                  << "Without --frames, the window stays open until Escape or close.\n"
                  << "Arrow keys orbit; -/= zoom. The showcase combines the bird, "
                  << "katana, and a shadow-receiving floor.\n";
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
        ImportedScene imported = options.showcase
                                     ? import_showcase(engine)
                                     : import_scene(engine, options.asset_path);
        engine.shutdown();
        if (!imported.scene)
        {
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

        const char* const backend_name =
            options.renderer.backend == Wesd::rendering::RendererBackend::D3D12
                ? "D3D12"
                : "Vulkan";
        if (options.showcase)
        {
            options.renderer.lighting.ambient_color = {0.06f, 0.06f, 0.06f};
            options.renderer.lighting.directional_lights = {
                {{-0.45f, 0.82f, 0.35f}, {1.0f, 0.94f, 0.84f}, 2.2f}};
            options.renderer.lighting.shadow_light_index = 0;
            std::cout << "Loading renderer showcase (bird, katana, and floor) on the "
                      << backend_name << " backend.\n";
        }
        else
        {
            std::cout << "Loading " << options.asset_path.string() << " on the "
                      << backend_name << " backend.\n";
        }
        if (options.renderer.frame_limit)
            std::cout << "Frame limit: " << *options.renderer.frame_limit << '\n';
        else
            std::cout << "Controls: arrow keys orbit, -/= zoom, Escape closes.\n";
        const Wesd::rendering::RendererResult result =
            Wesd::rendering::run_interactive_scene(*imported.scene, engine.input(),
                                                   options.renderer);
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
                  << "Shadow draws: " << result.shadow_draws << '\n'
                  << "Instances submitted: " << result.instances_submitted << '\n';
        if (options.showcase)
        {
            std::cout << "Showcase draw summary: indexed=" << result.indexed_draws
                      << ", shadow=" << result.shadow_draws << '\n';
        }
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
