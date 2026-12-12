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
            mesh.vertices = {{{0.0f, 0.0f, 0.0f}, {}, {0.0f, 0.0f}},
                             {{1.0f, 0.0f, 0.0f}, {}, {1.0f, 0.0f}},
                             {{0.0f, 1.0f, 0.0f}, {}, {0.0f, 1.0f}}};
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
            require(data.vertices[0].normal == std::array<float, 3>{0.0f, 0.0f, 1.0f},
                    "missing vertex normals were not generated from triangle geometry");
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
                }
            }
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
        }

        void validates_render_scene_submission_data(const TestOptions&)
        {
            rendering::RenderSceneData data;
            auto empty = rendering::validate_render_scene_data(data);
            require(!empty.succeeded() &&
                        empty.diagnostic.find("indexed geometry") != std::string::npos,
                    "empty render payload was accepted");

            data.vertices = {{{-1.0f, -1.0f, 0.5f}, {0.0f, 0.0f}},
                             {{1.0f, -1.0f, 0.5f}, {1.0f, 0.0f}},
                             {{0.0f, 1.0f, 0.5f}, {0.5f, 1.0f}}};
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

        void prepares_perspective_camera_clip_transforms(const TestOptions&)
        {
            const assets::CpuStaticScene scene = make_triangle_scene();
            const rendering::Camera camera(
                {0.0f, 0.0f, 2.0f}, 0.0f, 0.0f, math::pi * 0.5f, 0.1f, 10.0f);
            const auto prepared = rendering::prepare_static_scene(scene, 1.0f, camera);
            require(prepared.succeeded(), prepared.diagnostic);
            require(rendering::validate_render_scene_data(*prepared.data).succeeded(),
                    "perspective camera produced invalid render data");

            const rendering::RenderInstance& instance = prepared.data->instances.front();
            const rendering::RenderVertex& vertex = prepared.data->vertices[1];
            const float clip_x = vertex.position[0] * instance.clip_transform_x[0] +
                                 vertex.position[1] * instance.clip_transform_x[1] +
                                 vertex.position[2] * instance.clip_transform_x[2] +
                                 instance.clip_transform_x[3];
            const float clip_w = vertex.position[0] * instance.clip_transform_w[0] +
                                 vertex.position[1] * instance.clip_transform_w[1] +
                                 vertex.position[2] * instance.clip_transform_w[2] +
                                 instance.clip_transform_w[3];
            require(std::abs(clip_x / clip_w - 0.5f) < 0.001f,
                    "perspective camera did not divide clip position by depth");
            require(clip_w > camera.near_clip() && clip_w < camera.far_clip(),
                    "perspective camera did not preserve positive view-space depth");
        }

        void prepares_blended_draws_back_to_front_and_validates_cutoffs(const TestOptions&)
        {
            assets::CpuStaticScene scene = make_triangle_scene();
            scene.materials[0].alpha_mode = assets::CpuMaterial::AlphaMode::Blend;
            assets::CpuSceneNode far_node;
            far_node.local_transform.origin.z = -5.0f;
            far_node.meshes = {0};
            assets::CpuSceneNode near_node;
            near_node.local_transform.origin.z = -2.0f;
            near_node.meshes = {0};
            scene.nodes = {near_node, far_node};
            const rendering::Camera camera(
                {}, 0.0f, 0.0f, math::pi * 0.5f, 0.1f, 10.0f);
            const auto prepared_blended =
                rendering::prepare_static_scene(scene, 1.0f, camera);
            require(prepared_blended.succeeded(), prepared_blended.diagnostic);
            require(prepared_blended.data->batches.size() == 1 &&
                        prepared_blended.data->transparent_draws.size() == 2 &&
                        std::abs(prepared_blended.data->transparent_draws[0].view_depth - 5.0f) <
                            1.0e-5f &&
                        std::abs(prepared_blended.data->transparent_draws[1].view_depth - 2.0f) <
                            1.0e-5f,
                    "blended instances were not submitted back-to-front");
            require(rendering::validate_render_scene_data(*prepared_blended.data).succeeded(),
                    "valid transparent draw ordering failed render-data validation");

            scene.materials[0].alpha_mode = assets::CpuMaterial::AlphaMode::Opaque;
            const auto prepared_opaque =
                rendering::prepare_static_scene(scene, 1.0f, camera);
            require(prepared_opaque.succeeded(), prepared_opaque.diagnostic);
            require(prepared_opaque.data->transparent_draws.empty() &&
                        prepared_opaque.data->batches[0].instance_count == 2,
                    "opaque instances were moved into the transparent draw list");

            scene.materials[0].alpha_mode = assets::CpuMaterial::AlphaMode::Mask;
            scene.materials[0].alpha_cutoff = 0.25f;
            const auto prepared = rendering::prepare_static_scene(scene, 1.0f, camera);
            require(prepared.succeeded(), prepared.diagnostic);
            require(prepared.data->batches[0].material_index == 0 &&
                        prepared.data->transparent_draws.empty() &&
                        std::none_of(prepared.data->warnings.begin(), prepared.data->warnings.end(),
                                     [](const std::string& warning)
                                     { return warning.find("alpha") != std::string::npos; }),
                    "alpha-mask material was moved into the transparent draw list");

            scene.materials[0].alpha_cutoff = 1.5f;
            const auto invalid = rendering::prepare_static_scene(scene, 1.0f, camera);
            require(!invalid.succeeded() &&
                        invalid.diagnostic.find("alpha cutoff") != std::string::npos,
                    "invalid alpha-mask cutoff was accepted");
        }

        void validates_directional_light_inputs(const TestOptions&)
        {
            const auto valid = rendering::validate_directional_lights(
                {rendering::DirectionalLight{}});
            require(valid.succeeded(), valid.diagnostic);

            std::vector<rendering::DirectionalLight> too_many(
                rendering::max_directional_lights + 1);
            require(!rendering::validate_directional_lights(too_many).succeeded(),
                    "directional light limit was not enforced");

            rendering::DirectionalLight invalid_direction;
            invalid_direction.direction = {};
            require(!rendering::validate_directional_lights({invalid_direction}).succeeded(),
                    "zero directional-light direction was accepted");

            rendering::DirectionalLight invalid_intensity;
            invalid_intensity.intensity = -1.0f;
            require(!rendering::validate_directional_lights({invalid_intensity}).succeeded(),
                    "negative directional-light intensity was accepted");

            rendering::DirectionalLight first_caster;
            first_caster.casts_shadows = true;
            rendering::DirectionalLight second_caster = first_caster;
            require(!rendering::validate_directional_lights(
                         {first_caster, second_caster})
                         .succeeded(),
                    "multiple directional shadow casters were accepted");
        }

        void prepares_directional_shadow_transforms(const TestOptions&)
        {
            assets::CpuStaticScene scene = make_triangle_scene();
            assets::CpuSceneNode translated_node;
            translated_node.local_transform.origin = {4.0f, -3.0f, 2.0f};
            translated_node.meshes = {0};
            scene.nodes.push_back(translated_node);
            const auto prepared = rendering::prepare_static_scene(
                scene, 1.0f, rendering::RenderView{},
                std::optional<math::Vector3>{{0.0f, -1.0f, 0.0f}});
            require(prepared.succeeded(), prepared.diagnostic);
            require(rendering::validate_render_scene_data(*prepared.data).succeeded(),
                    "directional light produced invalid shadow transforms");
            require(prepared.data->shadow_cascades.size() == 1,
                    "orthographic view did not retain its fitted single shadow map");

            const rendering::RenderInstance& instance = prepared.data->instances.front();
            const rendering::RenderShadowCascade& cascade =
                prepared.data->shadow_cascades.front();
            for (const rendering::RenderVertex& vertex : prepared.data->vertices)
            {
                const std::array<float, 4> local_position{
                    vertex.position[0], vertex.position[1], vertex.position[2], 1.0f};
                const auto transform_local =
                    [&](const std::array<float, 4>& p_transform)
                {
                    return local_position[0] * p_transform[0] +
                           local_position[1] * p_transform[1] +
                           local_position[2] * p_transform[2] +
                           local_position[3] * p_transform[3];
                };
                const std::array<float, 4> world_position{
                    transform_local(instance.world_transform_x),
                    transform_local(instance.world_transform_y),
                    transform_local(instance.world_transform_z),
                    transform_local(instance.world_transform_w)};
                const auto project = [&](const std::array<float, 4>& p_transform)
                {
                    return world_position[0] * p_transform[0] +
                           world_position[1] * p_transform[1] +
                           world_position[2] * p_transform[2] +
                           world_position[3] * p_transform[3];
                };
                const float x = project(cascade.transform_x);
                const float y = project(cascade.transform_y);
                const float z = project(cascade.transform_z);
                const float w = project(cascade.transform_w);
                require(std::abs(x) <= 1.0f && std::abs(y) <= 1.0f &&
                            z >= 0.0f && z <= 1.0f && w == 1.0f,
                        "vertical directional light produced an invalid shadow clip point");
            }

            const auto invalid = rendering::prepare_static_scene(
                scene, 1.0f, rendering::RenderView{},
                std::optional<math::Vector3>{{0.0f, 0.0f, 0.0f}});
            require(!invalid.succeeded() &&
                        invalid.diagnostic.find("non-zero") != std::string::npos,
                    "zero directional shadow direction was accepted");
        }

        void stabilizes_camera_centered_shadow_projection(const TestOptions&)
        {
            const assets::CpuStaticScene scene = make_triangle_scene();
            const math::Vector3 shadow_direction{0.0f, -1.0f, 0.0f};
            rendering::Camera camera({}, 0.0f, 0.0f);
            const auto first = rendering::prepare_static_scene(
                scene, 1.0f, camera, shadow_direction);
            require(first.succeeded(), first.diagnostic);
            require(first.data->shadow_cascades.size() ==
                        rendering::directional_shadow_cascade_count,
                    "perspective view did not prepare the configured shadow cascades");
            const float first_center_x =
                first.data->shadow_cascades.front().transform_x[3];
            require(std::abs(first_center_x) < 1.0e-6f,
                    "centered camera produced an off-center shadow projection");
            const float half_height = std::abs(
                1.0f / first.data->shadow_cascades.front().transform_x[0]);
            const float texel_world_size =
                2.0f * half_height /
                static_cast<float>(rendering::directional_shadow_map_resolution);
            camera.set_position({-texel_world_size * 0.49f, 0.0f, 0.0f});
            const auto sub_texel = rendering::prepare_static_scene(
                scene, 1.0f, camera, shadow_direction);
            require(sub_texel.succeeded(), sub_texel.diagnostic);
            require(std::abs(
                        sub_texel.data->shadow_cascades.front().transform_x[3] -
                        first_center_x) < 1.0e-6f,
                    "sub-texel camera motion shifted the stabilized shadow projection");

            camera.set_position({-texel_world_size * 0.51f, 0.0f, 0.0f});
            const auto second = rendering::prepare_static_scene(
                scene, 1.0f, camera, shadow_direction);
            require(second.succeeded(), second.diagnostic);
            const float second_center_x =
                second.data->shadow_cascades.front().transform_x[3];
            require(std::abs(second_center_x + 2.0f /
                                                   static_cast<float>(
                                                       rendering::directional_shadow_map_resolution)) <
                        1.0e-6f,
                    "shadow projection did not move by one texel after crossing a snap boundary");
            require(half_height > 0.0f &&
                        first.data->shadow_cascades[0].split_far <
                            first.data->shadow_cascades[1].split_far &&
                        first.data->shadow_cascades[1].split_far <
                            first.data->shadow_cascades[2].split_far,
                    "cascade coverage or practical split ordering is invalid");

            for (std::size_t cascade_index = 0;
                 cascade_index < first.data->shadow_cascades.size(); ++cascade_index)
            {
                const rendering::RenderShadowCascade& cascade =
                    first.data->shadow_cascades[cascade_index];
                const float frustum_near =
                    cascade_index == 0
                        ? camera.near_clip()
                        : first.data->shadow_cascades[cascade_index - 1].blend_start;
                for (float distance : {frustum_near, cascade.split_far})
                {
                    const math::Vector3 center =
                        camera.position() + camera.forward() * distance;
                    const float frustum_half_height =
                        distance * std::tan(camera.vertical_fov_radians() * 0.5f);
                    for (float vertical_sign : {-1.0f, 1.0f})
                    {
                        for (float horizontal_sign : {-1.0f, 1.0f})
                        {
                            const math::Vector3 corner =
                                center + camera.right() *
                                             (horizontal_sign * frustum_half_height) +
                                camera.up() * (vertical_sign * frustum_half_height);
                            const auto project =
                                [&](const std::array<float, 4>& p_transform)
                            {
                                return corner.x * p_transform[0] +
                                       corner.y * p_transform[1] +
                                       corner.z * p_transform[2] + p_transform[3];
                            };
                            require(std::abs(project(cascade.transform_x)) <= 1.001f &&
                                        std::abs(project(cascade.transform_y)) <= 1.001f,
                                    "cascade bounds do not cover the overlapping camera frustum");
                        }
                    }
                }
            }
        }

        void validates_metallic_roughness_material_inputs(const TestOptions&)
        {
            assets::CpuStaticScene scene = make_triangle_scene();
            scene.materials[0].metallic = 1.1f;
            auto invalid_factor = rendering::prepare_static_scene(scene, 1.0f);
            require(!invalid_factor.succeeded() &&
                        invalid_factor.diagnostic.find("metallic") != std::string::npos,
                    "out-of-range metallic factor was accepted");

            scene.materials[0].metallic = 1.0f;
            scene.materials[0].metallic_roughness_image = 0;
            assets::CpuImage grayscale;
            grayscale.width = 1;
            grayscale.height = 1;
            grayscale.channels = 1;
            grayscale.pixels = {255};
            scene.images.push_back(grayscale);
            auto invalid_texture = rendering::prepare_static_scene(scene, 1.0f);
            require(!invalid_texture.succeeded() &&
                        invalid_texture.diagnostic.find("RGB") != std::string::npos,
                    "single-channel metallic-roughness texture was accepted");
        }
    } // namespace

    void register_render_scene_data_tests(std::vector<TestCase>& r_tests)
    {
        r_tests.push_back({"render-data", "transformed-mesh-instances",
                           prepares_transformed_mesh_instances_with_bounds_fit});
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
        r_tests.push_back({"render-data", "perspective-camera",
                           prepares_perspective_camera_clip_transforms});
        r_tests.push_back({"render-data", "alpha-blended-draw-ordering",
                           prepares_blended_draws_back_to_front_and_validates_cutoffs});
        r_tests.push_back({"render-data", "directional-light-validation",
                           validates_directional_light_inputs});
        r_tests.push_back({"render-data", "directional-shadow-transforms",
                           prepares_directional_shadow_transforms});
        r_tests.push_back({"render-data", "camera-stabilized-shadow-projection",
                           stabilizes_camera_centered_shadow_projection});
        r_tests.push_back({"render-data", "metallic-roughness-validation",
                           validates_metallic_roughness_material_inputs});
    }
} // namespace Wesd::tests
