#include "TestAssertions.hpp"
#include "TestRunner.hpp"

#include "wednesday/serialization/ProjectSerializer.hpp"
#include "wednesday/serialization/SceneSerializer.hpp"
#include "wednesday/assets/AssetPipeline.hpp"
#include "wednesday/scene/RenderNodes.hpp"

#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace Wesd::tests
{
    namespace
    {
        using scene::Node;
        using scene::World;

        constexpr const char* minimal_scene = R"json(
{
  "format": "wednesday.scene",
  "version": 1,
  "root": {
    "type": "Node",
    "id": 1,
    "name": "root",
    "transform": {
      "basis": [[1, 0, 0], [0, 1, 0], [0, 0, 1]],
      "origin": [0, 0, 0]
    },
    "children": []
  }
}
)json";

        bool scene_rejected(const std::string& p_document)
        {
            try
            {
                serialization::deserialize_scene(p_document);
            }
            catch (const std::invalid_argument&)
            {
                return true;
            }
            return false;
        }

        void scene_round_trip_preserves_ids_transforms_and_order(const TestOptions&)
        {
            World world;
            const auto first = world.add_child(
                world.root(), std::make_unique<Node>("first"), 20);
            const auto second = world.add_child(
                world.root(), std::make_unique<Node>("second"), 21);
            const auto child = world.add_child(
                first, std::make_unique<Node>("child"), 22);
            world.try_get(first)->set_local_transform({
                math::Basis::from_scale({ 2.0f, 3.0f, 4.0f }),
                { 1.25f, -2.0f, 8.5f }
            });
            world.try_get(child)->set_local_position({ 3.0f, 4.0f, 5.0f });

            const std::string encoded = serialization::serialize_scene(world);
            const std::unique_ptr<World> decoded =
                serialization::deserialize_scene(encoded);
            require(serialization::serialize_scene(*decoded) == encoded,
                "scene serialization was not canonical after round trip");
            require(decoded->find_by_persistent_id(20).is_valid() &&
                decoded->find_by_persistent_id(21).is_valid() &&
                decoded->find_by_persistent_id(22).is_valid(),
                "scene round trip did not preserve persistent IDs");
            require(decoded->try_get(decoded->find_by_persistent_id(20))->children().front() ==
                decoded->find_by_persistent_id(22),
                "scene round trip did not preserve child order and parentage");
            require(decoded->try_get(decoded->find_by_persistent_id(20))->
                    local_transform().is_equal_approx(
                        world.try_get(first)->local_transform()),
                "scene round trip changed a local transform");
            require(decoded->find_by_persistent_id(22) != child,
                "scene persistence reused a runtime handle");
        }

        void typed_render_nodes_round_trip_with_asset_loader(const TestOptions&)
        {
            World world;
            const auto mesh = world.add_child(
                world.root(),
                std::make_unique<scene::StaticMeshNode>(
                    "mesh",
                    std::filesystem::path("models/triangle.gltf"),
                    std::make_shared<assets::CpuStaticScene>()),
                2);
            world.try_get(mesh)->set_local_position({ 1.0f, 2.0f, 3.0f });
            auto camera = std::make_unique<scene::CameraNode>("camera");
            camera->set_perspective(1.1f, 0.2f, 250.0f);
            world.add_child(world.root(), std::move(camera), 3);
            world.add_child(
                world.root(),
                std::make_unique<scene::DirectionalLightNode>(
                    "sun", math::Vector3{ 0.0f, -1.0f, 0.0f },
                    math::Vector3{ 0.8f, 0.9f, 1.0f }, 2.5f, true),
                4);

            const std::string encoded = serialization::serialize_scene(world);
            const auto asset = std::make_shared<assets::CpuStaticScene>();
            std::filesystem::path loaded_asset_path;
            const std::unique_ptr<World> decoded =
                serialization::deserialize_scene(
                    encoded,
                    [&asset, &loaded_asset_path](
                        const std::filesystem::path& p_asset_path)
                    {
                        loaded_asset_path = p_asset_path;
                        return asset;
                    });
            require(loaded_asset_path == std::filesystem::path("models/triangle.gltf"),
                "static mesh asset path was not passed to the loader");
            require(serialization::serialize_scene(*decoded) == encoded,
                "typed render nodes did not round trip canonically");
            const std::unique_ptr<World> generic_scene =
                serialization::deserialize_scene(minimal_scene);
            require(generic_scene->is_valid(generic_scene->root()),
                "generic schema-v1 scenes did not remain loadable");
        }

        void static_mesh_serialization_requires_safe_project_relative_assets(
            const TestOptions&)
        {
            const auto loader = [](const std::filesystem::path&)
            {
                return std::make_shared<assets::CpuStaticScene>();
            };
            const auto rejected = [&loader](const std::filesystem::path& p_asset_path)
            {
                try
                {
                    World world;
                    world.add_child(
                        world.root(),
                        std::make_unique<scene::StaticMeshNode>(
                            "mesh", p_asset_path,
                            std::make_shared<assets::CpuStaticScene>()));
                    const std::string encoded =
                        serialization::serialize_scene(world);
                    (void)serialization::deserialize_scene(encoded, loader);
                }
                catch (const std::invalid_argument&)
                {
                    return true;
                }
                return false;
            };
            require(rejected("../outside.gltf"),
                "static mesh asset path escaping the asset root was accepted");
            require(rejected(std::filesystem::absolute("outside.gltf")),
                "absolute static mesh asset path was accepted");

            World safe_world;
            safe_world.add_child(
                safe_world.root(),
                std::make_unique<scene::StaticMeshNode>(
                    "mesh",
                    std::filesystem::path("safe.gltf"),
                    std::make_shared<assets::CpuStaticScene>()));
            std::string encoded = serialization::serialize_scene(safe_world);
            const std::string safe_path = "\"asset\": \"safe.gltf\"";
            const std::size_t asset_offset = encoded.find(safe_path);
            require(asset_offset != std::string::npos,
                "serialized mesh asset field was missing");
            encoded.replace(
                asset_offset, safe_path.size(), "\"asset\": \"../outside.gltf\"");
            bool unsafe_document_rejected = false;
            try
            {
                (void)serialization::deserialize_scene(encoded, loader);
            }
            catch (const std::invalid_argument&)
            {
                unsafe_document_rejected = true;
            }
            require(unsafe_document_rejected,
                "scene decoder accepted an asset path escaping its asset root");

            World in_memory_world;
            in_memory_world.add_child(
                in_memory_world.root(),
                std::make_unique<scene::StaticMeshNode>(
                    "memory-only",
                    std::make_shared<assets::CpuStaticScene>()));
            bool missing_path_rejected = false;
            try
            {
                (void)serialization::serialize_scene(in_memory_world);
            }
            catch (const std::invalid_argument&)
            {
                missing_path_rejected = true;
            }
            require(missing_path_rejected,
                "in-memory-only static mesh was silently serialized");
        }

        void scene_decoder_rejects_invalid_schema_and_nodes(const TestOptions&)
        {
            require(scene_rejected("{"), "malformed JSON was accepted");

            std::string unsupported = minimal_scene;
            const std::string version = "\"version\": 1";
            unsupported.replace(unsupported.find(version), version.size(), "\"version\": 2");
            require(scene_rejected(unsupported), "unsupported scene version was accepted");

            std::string unknown_type = minimal_scene;
            const std::string node_type = "\"type\": \"Node\"";
            unknown_type.replace(
                unknown_type.find(node_type), node_type.size(), "\"type\": \"Mystery\"");
            require(scene_rejected(unknown_type), "unknown node type was accepted");

            std::string malformed_transform = minimal_scene;
            const std::string origin = "\"origin\": [0, 0, 0]";
            malformed_transform.replace(
                malformed_transform.find(origin), origin.size(), "\"origin\": [0, 0]");
            require(scene_rejected(malformed_transform),
                "malformed transform dimensions were accepted");

            std::string duplicate_id = minimal_scene;
            const std::string children = "\"children\": []";
            duplicate_id.replace(
                duplicate_id.find(children), children.size(),
                R"("children": [{
                  "type": "Node", "id": 1, "name": "duplicate",
                  "transform": {"basis": [[1,0,0],[0,1,0],[0,0,1]], "origin": [0,0,0]},
                  "children": []
                }])");
            require(scene_rejected(duplicate_id), "duplicate persistent node ID was accepted");

            std::string negative_id = minimal_scene;
            const std::string root_id = "\"id\": 1";
            negative_id.replace(
                negative_id.find(root_id), root_id.size(), "\"id\": -1");
            require(scene_rejected(negative_id), "negative persistent node ID was accepted");
        }

        void scene_decoder_ignores_additive_fields_for_supported_version(const TestOptions&)
        {
            std::string document = minimal_scene;
            const std::string format = "\"format\": \"wednesday.scene\"";
            document.replace(
                document.find(format), format.size(),
                "\"format\": \"wednesday.scene\", \"futureField\": true");
            const std::unique_ptr<World> decoded =
                serialization::deserialize_scene(document);
            require(decoded->is_valid(decoded->root()),
                "unknown additive scene field prevented loading");
        }

        void project_paths_are_relative_and_resolve_from_manifest(const TestOptions&)
        {
            const serialization::ProjectManifest project =
                serialization::deserialize_project(
                    R"({"format":"wednesday.project","version":2,"name":"Test Project",
                    "main_scene":"scenes/main.wscene.json",
                    "window":{"width":1920,"height":1080},
                    "asset_root":"assets",
                    "renderer":{"backend":"vulkan","vsync":false}})");
            require(project.name == "Test Project" &&
                    project.window_width == 1920 &&
                    project.window_height == 1080 &&
                    project.asset_root == std::filesystem::path("assets") &&
                    project.renderer_backend == "vulkan" &&
                    project.renderer_vsync == false,
                "project runtime settings were not decoded");
            const auto resolved = serialization::resolve_project_scene_path(
                "C:\\project\\game.wproj.json", project);
            require(resolved == std::filesystem::path(
                    "C:\\project\\scenes\\main.wscene.json"),
                "project scene path was not resolved relative to its manifest");
            require(serialization::resolve_project_asset_root(
                        "C:\\project\\game.wproj.json", project) ==
                    std::filesystem::path("C:\\project\\assets"),
                "project asset root was not resolved relative to its manifest");
            require(serialization::serialize_project(project) ==
                serialization::serialize_project(
                    serialization::deserialize_project(
                        serialization::serialize_project(project))),
                "project serialization was not canonical");

            bool absolute_rejected = false;
            try
            {
                serialization::deserialize_project(
                    R"({"format":"wednesday.project","version":1,"scene":"C:\\external\\main.wscene.json"})");
            }
            catch (const std::invalid_argument&)
            {
                absolute_rejected = true;
            }
            require(absolute_rejected, "absolute project scene path was accepted");

            const serialization::ProjectManifest legacy =
                serialization::deserialize_project(
                    R"({"format":"wednesday.project","version":1,
                    "scene":"scenes/main.wscene.json"})");
            require(legacy.name == "Wednesday Application" &&
                    legacy.window_width == 1280 &&
                    legacy.window_height == 720 &&
                    legacy.scene_path == std::filesystem::path("scenes/main.wscene.json"),
                "legacy project schema was not migrated with defaults");

            bool escaping_rejected = false;
            try
            {
                serialization::deserialize_project(
                    R"({"format":"wednesday.project","version":2,"name":"Invalid",
                    "main_scene":"../main.wscene.json",
                    "window":{"width":1280,"height":720}})");
            }
            catch (const std::invalid_argument&)
            {
                escaping_rejected = true;
            }
            require(escaping_rejected,
                "project scene path escaping the manifest directory was accepted");
        }
    }

    void register_serialization_tests(std::vector<TestCase>& r_tests)
    {
        r_tests.push_back({ "serialization", "scene-round-trip", scene_round_trip_preserves_ids_transforms_and_order });
        r_tests.push_back({ "serialization", "typed-render-nodes", typed_render_nodes_round_trip_with_asset_loader });
        r_tests.push_back({ "serialization", "static-mesh-asset-paths", static_mesh_serialization_requires_safe_project_relative_assets });
        r_tests.push_back({ "serialization", "scene-validation", scene_decoder_rejects_invalid_schema_and_nodes });
        r_tests.push_back({ "serialization", "additive-fields", scene_decoder_ignores_additive_fields_for_supported_version });
        r_tests.push_back({ "serialization", "project-paths", project_paths_are_relative_and_resolve_from_manifest });
    }
}
