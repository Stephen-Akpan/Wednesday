#include "TestAssertions.hpp"
#include "TestRunner.hpp"

#include "wednesday/assets/AssetPipeline.hpp"
#include "wednesday/rendering/RenderSceneData.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace Wesd::tests
{
    namespace
    {
        assets::CpuStaticScene make_triangle_scene()
        {
            assets::CpuStaticScene scene;
            assets::CpuMesh mesh;
            mesh.vertices = {{{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}},
                             {{1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}},
                             {{0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f}}};
            mesh.indices = {0, 1, 2};
            mesh.material_index = 0;
            scene.meshes.push_back(mesh);
            scene.materials.push_back({"test-material", {0.8f, 0.5f, 0.25f, 1.0f}});
            return scene;
        }

        void prepares_transformed_mesh_instances_with_bounds_fit(const TestOptions&)
        {
            assets::CpuStaticScene scene = make_triangle_scene();
            assets::CpuSceneNode left;
            left.local_transform.origin = {-3.0f, 0.0f, 0.0f};
            left.meshes = {0};
            assets::CpuSceneNode right;
            right.local_transform.origin = {3.0f, 0.0f, 0.0f};
            right.meshes = {0};
            scene.nodes = {left, right};

            const rendering::RenderScenePreparation prepared =
                rendering::prepare_static_scene(scene, 16.0f / 9.0f);
            require(prepared.succeeded(), prepared.diagnostic);
            const rendering::RenderSceneData& data = *prepared.data;
            require(data.vertices.size() == 3 && data.indices.size() == 3 &&
                        data.batches.size() == 1 && data.instances.size() == 2,
                    "shared mesh instances were not represented as one instanced batch");
            require(rendering::validate_render_scene_data(data).succeeded(),
                    "prepared render data failed its GPU submission validation");
            require(data.batches[0].material_index == 0 &&
                        data.batches[0].instance_count == 2,
                    "instanced batch did not retain its material or instance count");
            require(data.vertices[1].tex_coord == std::array<float, 2>{1.0f, 0.0f},
                    "mesh UVs were not preserved for material texture sampling");
            require(data.instances[0].clip_transform_x[3] <
                        data.instances[1].clip_transform_x[3],
                    "node transforms did not affect per-instance transforms");

            for (const rendering::RenderInstance& instance : data.instances)
            {
                for (const rendering::RenderVertex& vertex : data.vertices)
                {
                    const float x = vertex.position[0] * instance.clip_transform_x[0] +
                                    vertex.position[1] * instance.clip_transform_x[1] +
                                    vertex.position[2] * instance.clip_transform_x[2] +
                                    instance.clip_transform_x[3];
                    const float y = vertex.position[0] * instance.clip_transform_y[0] +
                                    vertex.position[1] * instance.clip_transform_y[1] +
                                    vertex.position[2] * instance.clip_transform_y[2] +
                                    instance.clip_transform_y[3];
                    const float z = vertex.position[0] * instance.clip_transform_z[0] +
                                    vertex.position[1] * instance.clip_transform_z[1] +
                                    vertex.position[2] * instance.clip_transform_z[2] +
                                    instance.clip_transform_z[3];
                    require(std::abs(x) <= 1.0f && std::abs(y) <= 1.0f && z >= 0.0f &&
                                z <= 1.0f,
                            "bounds-fit camera produced an instance outside the clip volume (" +
                                std::to_string(x) + ", " + std::to_string(y) + ", " +
                                std::to_string(z) + ")");
                    const float shadow_x =
                        vertex.position[0] * instance.shadow_transform_x[0] +
                        vertex.position[1] * instance.shadow_transform_x[1] +
                        vertex.position[2] * instance.shadow_transform_x[2] +
                        instance.shadow_transform_x[3];
                    const float shadow_y =
                        vertex.position[0] * instance.shadow_transform_y[0] +
                        vertex.position[1] * instance.shadow_transform_y[1] +
                        vertex.position[2] * instance.shadow_transform_y[2] +
                        instance.shadow_transform_y[3];
                    const float shadow_z =
                        vertex.position[0] * instance.shadow_transform_z[0] +
                        vertex.position[1] * instance.shadow_transform_z[1] +
                        vertex.position[2] * instance.shadow_transform_z[2] +
                        instance.shadow_transform_z[3];
                    require(std::abs(shadow_x) <= 1.0f && std::abs(shadow_y) <= 1.0f &&
                                shadow_z >= 0.0f && shadow_z <= 1.0f,
                            "directional shadow projection did not fit the scene bounds");
                }
            }
        }

        void prepares_normals_lighting_and_rejects_singular_transforms(const TestOptions&)
        {
            assets::CpuStaticScene scene = make_triangle_scene();
            const float diagonal = 0.7071067812f;
            for (assets::CpuVertex& vertex : scene.meshes[0].vertices)
                vertex.normal = {diagonal, diagonal, 0.0f};
            assets::CpuSceneNode node;
            node.local_transform.basis = math::Basis::from_scale({2.0f, 1.0f, 1.0f});
            node.meshes = {0};
            scene.nodes = {node};

            const auto prepared = rendering::prepare_static_scene(scene, 1.0f);
            require(prepared.succeeded(), prepared.diagnostic);
            require(prepared.data->vertices[0].normal ==
                        std::array<float, 3>{diagonal, diagonal, 0.0f},
                    "vertex normals were not preserved in prepared geometry");
            const auto& instance = prepared.data->instances[0];
            const float transformed_x =
                diagonal * instance.normal_transform_x[0] +
                diagonal * instance.normal_transform_x[1];
            const float transformed_y =
                diagonal * instance.normal_transform_y[0] +
                diagonal * instance.normal_transform_y[1];
            const float transformed_length = std::sqrt(
                transformed_x * transformed_x + transformed_y * transformed_y);
            require(std::abs(transformed_x / transformed_length - 0.4472136f) < 0.0001f &&
                        std::abs(transformed_y / transformed_length - 0.8944272f) < 0.0001f,
                    "non-uniform scale did not use an inverse-transpose normal transform");
            require(rendering::validate_render_scene_data(*prepared.data).succeeded(),
                    "lit render data failed validation");

            rendering::SceneLighting invalid_lighting;
            invalid_lighting.directional_lights[0].direction = {0.0f, 0.0f, 0.0f};
            require(!rendering::validate_scene_lighting(invalid_lighting).succeeded(),
                    "zero direction-to-light was accepted");
            invalid_lighting = {};
            invalid_lighting.directional_lights.resize(
                rendering::max_directional_lights + 1);
            require(!rendering::validate_scene_lighting(invalid_lighting).succeeded(),
                    "lighting above the configured directional-light limit was accepted");
            invalid_lighting = {};
            invalid_lighting.shadow_light_index = rendering::max_directional_lights;
            require(!rendering::validate_scene_lighting(invalid_lighting).succeeded(),
                    "an out-of-range shadow light index was accepted");
            require(!rendering::prepare_static_scene(scene, 1.0f, {}, invalid_lighting)
                         .succeeded(),
                    "scene preparation accepted invalid lighting");
            rendering::SceneLighting ambient_only;
            ambient_only.directional_lights.clear();
            ambient_only.shadow_light_index.reset();
            require(rendering::validate_scene_lighting(ambient_only).succeeded(),
                    "an ambient-only scene was rejected");

            scene.nodes[0].local_transform.basis = math::Basis::from_scale({0.0f, 1.0f, 1.0f});
            const auto singular = rendering::prepare_static_scene(scene, 1.0f);
            require(!singular.succeeded() &&
                        singular.diagnostic.find("singular") != std::string::npos,
                    "singular lit instance transform was accepted");
        }

        void batches_primitives_with_matching_material_and_nodes(const TestOptions&)
        {
            assets::CpuStaticScene scene = make_triangle_scene();
            assets::CpuMesh second_mesh = scene.meshes.front();
            second_mesh.name = "second-primitive";
            second_mesh.vertices[0].position.x = 2.0f;
            second_mesh.vertices[1].position.x = 3.0f;
            second_mesh.vertices[0].tex_coord = {0.25f, 0.75f};
            scene.meshes.push_back(second_mesh);

            assets::CpuSceneNode first;
            first.meshes = {0, 1};
            scene.nodes = {first};

            auto prepared = rendering::prepare_static_scene(scene, 1.0f);
            require(prepared.succeeded(), prepared.diagnostic);
            const auto& data = *prepared.data;
            require(data.batches.size() == 1 && data.batches[0].index_count == 6 &&
                        data.batches[0].vertex_count == 6 &&
                        data.batches[0].instance_count == 1,
                    "compatible primitives from one node were not combined into one draw");
            require(data.indices == std::vector<std::uint32_t>({0, 1, 2, 3, 4, 5}),
                    "combined primitive indices were not rebased to their batch vertices");
            require(data.vertices[3].position[0] == 2.0f &&
                        data.vertices[3].tex_coord == std::array<float, 2>{0.25f, 0.75f} &&
                        data.batches[0].material_index == 0,
                    "combined geometry did not preserve its vertex data or material");
            require(rendering::validate_render_scene_data(data).succeeded(),
                    "combined material batch failed GPU submission validation");

            assets::CpuSceneNode second = first;
            second.local_transform.origin.x = 4.0f;
            scene.nodes.push_back(second);
            prepared = rendering::prepare_static_scene(scene, 1.0f);
            require(prepared.succeeded(), prepared.diagnostic);
            require(prepared.data->batches.size() == 1 &&
                        prepared.data->batches[0].instance_count == 2 &&
                        prepared.data->instances.size() == 2,
                    "compatible primitives did not retain repeated node instancing");

            scene.materials.push_back({"other-material", {1.0f, 1.0f, 1.0f, 1.0f}});
            scene.meshes[1].material_index = 1;
            prepared = rendering::prepare_static_scene(scene, 1.0f);
            require(prepared.succeeded(), prepared.diagnostic);
            require(prepared.data->batches.size() == 2,
                    "primitives with different material indices were merged");

            scene.meshes[1].material_index = 0;
            scene.nodes = {first, second};
            scene.nodes[0].meshes = {0};
            scene.nodes[1].meshes = {1};
            prepared = rendering::prepare_static_scene(scene, 1.0f);
            require(prepared.succeeded(), prepared.diagnostic);
            require(prepared.data->batches.size() == 2,
                    "primitives with different node-instance sequences were merged");
        }

        void rejects_invalid_mesh_indices_and_hierarchy(const TestOptions&)
        {
            assets::CpuStaticScene bad_index_scene = make_triangle_scene();
            bad_index_scene.meshes[0].indices[1] = 3;
            auto bad_indices = rendering::prepare_static_scene(bad_index_scene, 1.0f);
            require(!bad_indices.succeeded() &&
                        bad_indices.diagnostic.find("index") != std::string::npos,
                    "out-of-range mesh indices were not rejected explicitly");

            assets::CpuStaticScene cyclic_scene = make_triangle_scene();
            assets::CpuSceneNode first;
            first.parent_index = 1;
            assets::CpuSceneNode second;
            second.parent_index = 0;
            cyclic_scene.nodes = {first, second};
            cyclic_scene.nodes[0].meshes = {0};
            auto cycle = rendering::prepare_static_scene(cyclic_scene, 1.0f);
            require(!cycle.succeeded() && cycle.diagnostic.find("cycle") != std::string::npos,
                    "cyclic node hierarchy was not rejected explicitly");
        }

        void rejects_missing_geometry_and_invalid_camera(const TestOptions&)
        {
            const assets::CpuStaticScene empty_scene;
            auto empty = rendering::prepare_static_scene(empty_scene, 1.0f);
            require(!empty.succeeded(), "empty scene produced a success-shaped draw result");

            assets::CpuStaticScene scene = make_triangle_scene();
            auto invalid_camera =
                rendering::prepare_static_scene(scene, std::numeric_limits<float>::infinity());
            require(!invalid_camera.succeeded(), "non-finite camera aspect ratio was accepted");

            scene.meshes[0].vertices[0].position = {std::numeric_limits<float>::max(),
                                                    std::numeric_limits<float>::max(),
                                                    std::numeric_limits<float>::max()};
            auto overflowing_projection = rendering::prepare_static_scene(scene, 1.0f);
            require(!overflowing_projection.succeeded(),
                    "non-finite camera projection was accepted");

            scene = make_triangle_scene();
            scene.materials[0].base_color_image = 1;
            auto missing_image = rendering::prepare_static_scene(scene, 1.0f);
            require(!missing_image.succeeded() &&
                        missing_image.diagnostic.find("image index") != std::string::npos,
                    "material reference to a missing texture image was accepted");

            scene = make_triangle_scene();
            scene.materials[0].metallic_roughness_image = 1;
            auto missing_metallic_roughness =
                rendering::prepare_static_scene(scene, 1.0f);
            require(!missing_metallic_roughness.succeeded() &&
                        missing_metallic_roughness.diagnostic.find(
                            "metallic-roughness image index") != std::string::npos,
                    "material reference to a missing metallic-roughness image was accepted");

            scene = make_triangle_scene();
            scene.materials[0].metallic_roughness_sampler.min_filter =
                static_cast<assets::CpuTextureFilter>(99);
            auto invalid_sampler = rendering::prepare_static_scene(scene, 1.0f);
            require(!invalid_sampler.succeeded() &&
                        invalid_sampler.diagnostic.find("sampler") != std::string::npos,
                    "invalid metallic-roughness sampler was accepted");
        }

        void validates_render_scene_submission_data(const TestOptions&)
        {
            rendering::RenderSceneData data;
            auto empty = rendering::validate_render_scene_data(data);
            require(!empty.succeeded() &&
                        empty.diagnostic.find("indexed geometry") != std::string::npos,
                    "empty render payload was accepted");

            data.vertices = {{{-1.0f, -1.0f, 0.5f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}},
                             {{1.0f, -1.0f, 0.5f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}},
                             {{0.0f, 1.0f, 0.5f}, {0.0f, 0.0f, 1.0f}, {0.5f, 1.0f}}};
            data.view_direction = {0.0f, 0.0f, 1.0f};
            data.indices = {0, 1, 2};
            data.instances = {{{1.0f, 0.0f, 0.0f, 0.0f},
                               {0.0f, 1.0f, 0.0f, 0.0f},
                               {0.0f, 0.0f, 1.0f, 0.0f}}};
            data.batches = {{0, 3, 0, 3, 0, 1, std::nullopt}};
            require(rendering::validate_render_scene_data(data).succeeded(),
                    "valid triangle render payload was rejected");

            data.indices = {0, 1};
            auto incomplete_triangle = rendering::validate_render_scene_data(data);
            require(!incomplete_triangle.succeeded() &&
                        incomplete_triangle.diagnostic.find("complete triangles") !=
                            std::string::npos,
                    "incomplete triangle index data was accepted");

            data.indices = {0, 1, 3};
            auto missing_vertex = rendering::validate_render_scene_data(data);
            require(!missing_vertex.succeeded() &&
                        missing_vertex.diagnostic.find("missing vertex") != std::string::npos,
                    "out-of-range render index was accepted");

            data.indices = {0, 1, 2};
            data.vertices[1].tex_coord[0] = std::numeric_limits<float>::quiet_NaN();
            auto non_finite_tex_coord = rendering::validate_render_scene_data(data);
            require(!non_finite_tex_coord.succeeded() &&
                        non_finite_tex_coord.diagnostic.find("non-finite") != std::string::npos,
                    "non-finite texture coordinate was accepted");

            data.vertices[1].tex_coord[0] = 0.0f;
            data.batches[0].first_instance = 1;
            auto invalid_batch = rendering::validate_render_scene_data(data);
            require(!invalid_batch.succeeded() &&
                        invalid_batch.diagnostic.find("batch range") != std::string::npos,
                    "out-of-range instance batch was accepted");
        }

        void prepares_scene_for_changed_and_rejects_invalid_views(const TestOptions&)
        {
            const assets::CpuStaticScene scene = make_triangle_scene();
            const auto default_view = rendering::prepare_static_scene(scene, 1.0f);
            require(default_view.succeeded(), default_view.diagnostic);

            rendering::RenderView orbit_view;
            orbit_view.yaw_radians += 0.5f;
            const auto rotated_view = rendering::prepare_static_scene(scene, 1.0f, orbit_view);
            require(rotated_view.succeeded(), rotated_view.diagnostic);
            require(default_view.data->instances[0].clip_transform_x !=
                        rotated_view.data->instances[0].clip_transform_x,
                    "changing the view yaw did not change prepared instance transforms");

            rendering::RenderView invalid_view;
            invalid_view.pitch_radians = std::numeric_limits<float>::quiet_NaN();
            const auto invalid = rendering::prepare_static_scene(scene, 1.0f, invalid_view);
            require(!invalid.succeeded() &&
                        invalid.diagnostic.find("Camera view") != std::string::npos,
                    "non-finite camera view was accepted");
        }

        void prepares_alpha_mask_materials_and_rejects_invalid_cutoffs(const TestOptions&)
        {
            assets::CpuStaticScene scene = make_triangle_scene();
            scene.materials[0].alpha_mode = assets::CpuMaterial::AlphaMode::Mask;
            scene.materials[0].alpha_cutoff = 0.25f;
            const auto prepared = rendering::prepare_static_scene(scene, 1.0f);
            require(prepared.succeeded(), prepared.diagnostic);
            require(prepared.data->batches[0].material_index == 0 &&
                        std::none_of(prepared.data->warnings.begin(), prepared.data->warnings.end(),
                                     [](const std::string& warning)
                                     { return warning.find("alpha") != std::string::npos; }),
                    "alpha-mask material was reported as unsupported");

            scene.materials[0].alpha_cutoff = 1.5f;
            const auto invalid = rendering::prepare_static_scene(scene, 1.0f);
            require(!invalid.succeeded() &&
                        invalid.diagnostic.find("alpha cutoff") != std::string::npos,
                    "invalid alpha-mask cutoff was accepted");
        }
    } // namespace

    void register_render_scene_data_tests(std::vector<TestCase>& r_tests)
    {
        r_tests.push_back({"render-data", "transformed-mesh-instances",
                           prepares_transformed_mesh_instances_with_bounds_fit});
        r_tests.push_back({"render-data", "lighting-normals-and-shadow-bounds",
                           prepares_normals_lighting_and_rejects_singular_transforms});
        r_tests.push_back({"render-data", "material-compatible-primitive-batching",
                           batches_primitives_with_matching_material_and_nodes});
        r_tests.push_back({"render-data", "invalid-indices-and-hierarchy",
                           rejects_invalid_mesh_indices_and_hierarchy});
        r_tests.push_back({"render-data", "empty-geometry-and-invalid-camera",
                           rejects_missing_geometry_and_invalid_camera});
        r_tests.push_back(
            {"render-data", "submission-data-validation", validates_render_scene_submission_data});
        r_tests.push_back({"render-data", "interactive-view-data",
                           prepares_scene_for_changed_and_rejects_invalid_views});
        r_tests.push_back({"render-data", "alpha-mask-material",
                           prepares_alpha_mask_materials_and_rejects_invalid_cutoffs});
    }
} // namespace Wesd::tests
