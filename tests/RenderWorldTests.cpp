#include "TestAssertions.hpp"
#include "TestRunner.hpp"

#include "wednesday/assets/AssetPipeline.hpp"
#include "wednesday/scene/RenderNodes.hpp"
#include "wednesday/rendering/RenderFrameAdapter.hpp"
#include "wednesday/rendering/RenderWorld.hpp"

#include <cmath>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace Wesd::tests
{
    namespace
    {
        using scene::CameraNode;
        using scene::DirectionalLightNode;
        using scene::Node;
        using scene::StaticMeshNode;
        using scene::World;

        void render_snapshot_collects_nodes_and_world_transforms(const TestOptions&)
        {
            World world;
            auto parent = std::make_unique<Node>("rotated-parent");
            parent->set_local_transform({
                {
                    { 0.0f, 1.0f, 0.0f },
                    { -1.0f, 0.0f, 0.0f },
                    { 0.0f, 0.0f, 1.0f }
                },
                { 4.0f, 5.0f, 6.0f }
            });
            const scene::NodeHandle parent_handle =
                world.add_child(world.root(), std::move(parent));

            auto resource = std::make_shared<assets::CpuStaticScene>();
            auto mesh = std::make_unique<StaticMeshNode>("mesh", resource);
            mesh->set_local_position({ 0.0f, 0.0f, 2.0f });
            StaticMeshNode* mesh_node = mesh.get();
            world.add_child(parent_handle, std::move(mesh));

            auto light = std::make_unique<DirectionalLightNode>("sun");
            light->set_color({ 0.8f, 0.7f, 0.6f });
            light->set_intensity(2.0f);
            light->set_casts_shadows(true);
            world.add_child(parent_handle, std::move(light));

            auto camera = std::make_unique<CameraNode>("camera");
            camera->set_local_transform({
                {
                    { 0.0f, 0.0f, -1.0f },
                    { 0.0f, 1.0f, 0.0f },
                    { 1.0f, 0.0f, 0.0f }
                },
                { 7.0f, 8.0f, 9.0f }
            });
            camera->set_perspective(1.0f, 0.2f, 400.0f);
            world.add_child(world.root(), std::move(camera));

            const rendering::RenderFrameSnapshot snapshot =
                rendering::extract_render_frame(world);

            require(snapshot.static_meshes().size() == 1,
                "render snapshot did not collect the static mesh node");
            require(snapshot.static_meshes().front().scene == resource,
                "render snapshot did not retain the immutable mesh resource");
            require(snapshot.static_meshes().front().world_transform.origin ==
                    math::Vector3{ 4.0f, 5.0f, 8.0f },
                "render snapshot did not compose the mesh world transform");
            require(snapshot.directional_lights().size() == 1,
                "render snapshot did not collect the directional light");
            require(snapshot.directional_lights().front().direction.is_equal_approx(
                        { 1.0f, 0.0f, 0.0f }) &&
                    snapshot.directional_lights().front().color ==
                        math::Vector3{ 0.8f, 0.7f, 0.6f } &&
                    snapshot.directional_lights().front().intensity == 2.0f &&
                    snapshot.directional_lights().front().casts_shadows,
                "directional-light node settings or world direction were lost");
            require(snapshot.active_camera().has_value(),
                "render snapshot did not select the camera node");
            require(snapshot.active_camera()->position() ==
                    math::Vector3{ 7.0f, 8.0f, 9.0f } &&
                    std::abs(snapshot.active_camera()->yaw_radians() -
                        1.57079632679f) < 1.0e-5f &&
                    snapshot.active_camera()->vertical_fov_radians() == 1.0f &&
                    snapshot.active_camera()->near_clip() == 0.2f &&
                    snapshot.active_camera()->far_clip() == 400.0f,
                "camera node transform or projection settings were lost");

            mesh_node->set_local_position({ 10.0f, 0.0f, 0.0f });
            require(snapshot.static_meshes().front().world_transform.origin ==
                    math::Vector3{ 4.0f, 5.0f, 8.0f },
                "render snapshot changed after its source node was moved");
        }

        void render_snapshot_rejects_ambiguous_or_unsupported_inputs(
            const TestOptions&)
        {
            World duplicate_cameras;
            duplicate_cameras.add_child(
                duplicate_cameras.root(),
                std::make_unique<CameraNode>("camera-one"));
            duplicate_cameras.add_child(
                duplicate_cameras.root(),
                std::make_unique<CameraNode>("camera-two"));
            bool duplicate_camera_rejected = false;
            try
            {
                (void)rendering::extract_render_frame(duplicate_cameras);
            }
            catch (const std::invalid_argument&)
            {
                duplicate_camera_rejected = true;
            }
            require(duplicate_camera_rejected,
                "render snapshot accepted more than one active camera");

            World too_many_lights;
            for (std::size_t index = 0;
                 index < rendering::max_directional_lights + 1;
                 ++index)
            {
                too_many_lights.add_child(
                    too_many_lights.root(),
                    std::make_unique<DirectionalLightNode>(
                        "light-" + std::to_string(index)));
            }
            bool light_limit_rejected = false;
            try
            {
                (void)rendering::extract_render_frame(too_many_lights);
            }
            catch (const std::invalid_argument&)
            {
                light_limit_rejected = true;
            }
            require(light_limit_rejected,
                "render snapshot exceeded the supported directional-light limit");

            bool missing_mesh_rejected = false;
            try
            {
                (void)StaticMeshNode("missing", {});
            }
            catch (const std::invalid_argument&)
            {
                missing_mesh_rejected = true;
            }
            require(missing_mesh_rejected,
                "static mesh node accepted a missing scene resource");

            bool invalid_direction_rejected = false;
            try
            {
                DirectionalLightNode light("invalid");
                light.set_direction({});
            }
            catch (const std::invalid_argument&)
            {
                invalid_direction_rejected = true;
            }
            require(invalid_direction_rejected,
                "directional light accepted a zero local direction");

            bool overflowing_direction_rejected = false;
            try
            {
                DirectionalLightNode light("overflowing");
                const float maximum = std::numeric_limits<float>::max();
                light.set_direction({ maximum, maximum, maximum });
            }
            catch (const std::invalid_argument&)
            {
                overflowing_direction_rejected = true;
            }
            require(overflowing_direction_rejected,
                "directional light accepted a direction that cannot be normalized");
        }

        void render_snapshot_composes_assets_and_adjusts_indices(const TestOptions&)
        {
            const auto make_scene =
                [](std::string p_name, math::Vector3 p_node_position,
                    std::uint64_t p_source_bytes)
            {
                auto scene = std::make_shared<assets::CpuStaticScene>();
                scene->source_bytes = p_source_bytes;
                scene->images.push_back({
                    p_name + "-image", 1, 1, 4, { 255, 255, 255, 255 }
                });
                assets::CpuMaterial material;
                material.name = p_name + "-material";
                material.base_color_image = 0;
                scene->materials.push_back(material);

                assets::CpuMesh mesh;
                mesh.name = p_name + "-mesh";
                mesh.material_index = 0;
                mesh.vertices = {
                    {{0.0f, 0.0f, 0.0f}, {}, {0.0f, 0.0f}},
                    {{1.0f, 0.0f, 0.0f}, {}, {1.0f, 0.0f}},
                    {{0.0f, 1.0f, 0.0f}, {}, {0.0f, 1.0f}}
                };
                mesh.indices = {0, 1, 2};
                scene->meshes.push_back(mesh);

                assets::CpuSceneNode root;
                root.name = p_name + "-root";
                root.local_transform.origin = p_node_position;
                root.children = { 1 };
                root.meshes = { 0 };
                scene->nodes.push_back(root);
                assets::CpuSceneNode child;
                child.name = p_name + "-child";
                child.parent_index = 0;
                scene->nodes.push_back(child);
                scene->root_nodes = { 0 };
                return scene;
            };

            rendering::RenderFrameBuilder builder;
            const auto first_scene =
                make_scene("first", { 1.0f, 0.0f, 0.0f }, 10);
            builder.add_static_mesh({
                first_scene,
                math::Transform3D{ {}, { 3.0f, 0.0f, 0.0f } }
            });
            builder.add_static_mesh({
                make_scene("second", { 0.0f, 1.0f, 0.0f }, 20),
                math::Transform3D{ {}, { 0.0f, 2.0f, 0.0f } }
            });
            builder.add_static_mesh({
                first_scene,
                math::Transform3D{ {}, { 6.0f, 0.0f, 0.0f } }
            });
            const rendering::RenderFrameSnapshot snapshot =
                std::move(builder).finish();

            rendering::RenderFrameSceneResult composed =
                rendering::compose_static_scene(snapshot);
            require(composed.succeeded(), composed.diagnostic);
            require(composed.scene->source_bytes == 30 &&
                    composed.scene->images.size() == 2 &&
                    composed.scene->materials.size() == 2 &&
                    composed.scene->meshes.size() == 2 &&
                    composed.scene->nodes.size() == 6 &&
                    composed.scene->root_nodes ==
                        std::vector<std::size_t>({ 0, 2, 4 }),
                "repeated scene instances duplicated resources or lost root indices");
            require(composed.scene->materials[0].base_color_image == 0 &&
                    composed.scene->materials[1].base_color_image == 1 &&
                    composed.scene->meshes[0].material_index == 0 &&
                    composed.scene->meshes[1].material_index == 1,
                "render snapshot composition did not rebase material and image indices");
            require(composed.scene->nodes[0].local_transform.origin ==
                        math::Vector3{ 4.0f, 0.0f, 0.0f } &&
                    composed.scene->nodes[2].local_transform.origin ==
                        math::Vector3{ 0.0f, 3.0f, 0.0f } &&
                    composed.scene->nodes[4].local_transform.origin ==
                        math::Vector3{ 7.0f, 0.0f, 0.0f } &&
                    composed.scene->nodes[1].parent_index == 0 &&
                    composed.scene->nodes[3].parent_index == 2 &&
                    composed.scene->nodes[5].parent_index == 4 &&
                    composed.scene->nodes[2].children == std::vector<std::size_t>({ 3 }) &&
                    composed.scene->nodes[2].meshes == std::vector<std::size_t>({ 1 }) &&
                    composed.scene->nodes[4].meshes == std::vector<std::size_t>({ 0 }),
                "render snapshot composition lost shared mesh refs or per-instance hierarchy");

            const rendering::RenderScenePreparation prepared =
                rendering::prepare_static_scene(*composed.scene, 16.0f / 9.0f);
            require(prepared.succeeded(), prepared.diagnostic);
            require(prepared.data->vertices.size() == 6 &&
                        prepared.data->indices.size() == 6 &&
                        prepared.data->instances.size() == 3,
                "repeated asset preparation copied geometry instead of sharing it");

            const rendering::RenderFrameUpdateResult unchanged =
                rendering::update_static_scene_transforms(snapshot, *composed.scene);
            require(unchanged.succeeded() && !unchanged.changed,
                    "unchanged transforms were reported as modified");

            rendering::RenderFrameBuilder updated_builder;
            updated_builder.add_static_mesh({
                snapshot.static_meshes()[0].scene,
                math::Transform3D{ {}, { 6.0f, 0.0f, 0.0f } }
            });
            updated_builder.add_static_mesh({
                snapshot.static_meshes()[1].scene,
                math::Transform3D{ {}, { 0.0f, 7.0f, 0.0f } }
            });
            updated_builder.add_static_mesh({
                snapshot.static_meshes()[2].scene,
                math::Transform3D{ {}, { 9.0f, 0.0f, 0.0f } }
            });
            const rendering::RenderFrameUpdateResult update =
                rendering::update_static_scene_transforms(
                    std::move(updated_builder).finish(), *composed.scene);
            require(update.succeeded() && update.changed, update.diagnostic);
            require(composed.scene->nodes[0].local_transform.origin ==
                        math::Vector3{ 7.0f, 0.0f, 0.0f } &&
                    composed.scene->nodes[2].local_transform.origin ==
                        math::Vector3{ 0.0f, 8.0f, 0.0f } &&
                    composed.scene->nodes[4].local_transform.origin ==
                        math::Vector3{ 10.0f, 0.0f, 0.0f },
                "per-frame update did not refresh root transforms");
        }
    }

    void register_render_world_tests(std::vector<TestCase>& r_tests)
    {
        r_tests.push_back({ "render-world", "snapshot-contributions",
            render_snapshot_collects_nodes_and_world_transforms });
        r_tests.push_back({ "render-world", "snapshot-validation",
            render_snapshot_rejects_ambiguous_or_unsupported_inputs });
        r_tests.push_back({ "render-world", "scene-composition",
            render_snapshot_composes_assets_and_adjusts_indices });
    }
} // namespace Wesd::tests
