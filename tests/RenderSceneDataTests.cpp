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
            mesh.vertices = {{{0.0f, 0.0f, 0.0f}, {}, {}},
                             {{1.0f, 0.0f, 0.0f}, {}, {}},
                             {{0.0f, 1.0f, 0.0f}, {}, {}}};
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
            require(data.vertices.size() == 6 && data.indices.size() == 6,
                    "shared mesh instances were not flattened into indexed geometry");
            require(rendering::validate_render_scene_data(data).succeeded(),
                    "prepared render data failed its GPU submission validation");

            float first_center_x = 0.0f;
            float second_center_x = 0.0f;
            for (std::size_t index = 0; index < 3; ++index)
                first_center_x += data.vertices[index].clip_position[0] / 3.0f;
            for (std::size_t index = 3; index < 6; ++index)
                second_center_x += data.vertices[index].clip_position[0] / 3.0f;
            require(first_center_x < second_center_x,
                    "node transforms did not affect the rendered mesh positions");
            require(data.vertices.front().color == std::array<float, 4>{0.8f, 0.5f, 0.25f, 1.0f},
                    "material base-color factor was not propagated to vertices");

            for (const rendering::RenderVertex& vertex : data.vertices)
            {
                require(std::abs(vertex.clip_position[0]) <= 1.0f &&
                            std::abs(vertex.clip_position[1]) <= 1.0f &&
                            vertex.clip_position[2] >= 0.0f && vertex.clip_position[2] <= 1.0f,
                        "bounds-fit camera produced a clip-space position outside the view");
            }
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
        }

        void validates_render_scene_submission_data(const TestOptions&)
        {
            rendering::RenderSceneData data;
            auto empty = rendering::validate_render_scene_data(data);
            require(!empty.succeeded() &&
                        empty.diagnostic.find("indexed geometry") != std::string::npos,
                    "empty render payload was accepted");

            data.vertices = {{{{-1.0f, -1.0f, 0.5f}}, {{1.0f, 0.0f, 0.0f, 1.0f}}},
                             {{{1.0f, -1.0f, 0.5f}}, {{0.0f, 1.0f, 0.0f, 1.0f}}},
                             {{{0.0f, 1.0f, 0.5f}}, {{0.0f, 0.0f, 1.0f, 1.0f}}}};
            data.indices = {0, 1, 2};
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
            data.vertices[1].clip_position[0] = std::numeric_limits<float>::quiet_NaN();
            auto non_finite_position = rendering::validate_render_scene_data(data);
            require(!non_finite_position.succeeded() &&
                        non_finite_position.diagnostic.find("non-finite") != std::string::npos,
                    "non-finite render position was accepted");

            data.vertices[1].clip_position[0] = 0.0f;
            data.vertices[1].color[2] = 1.5f;
            auto invalid_color = rendering::validate_render_scene_data(data);
            require(!invalid_color.succeeded() &&
                        invalid_color.diagnostic.find("color") != std::string::npos,
                    "out-of-range render color was accepted");
        }
    } // namespace

    void register_render_scene_data_tests(std::vector<TestCase>& r_tests)
    {
        r_tests.push_back({"render-data", "transformed-mesh-instances",
                           prepares_transformed_mesh_instances_with_bounds_fit});
        r_tests.push_back({"render-data", "invalid-indices-and-hierarchy",
                           rejects_invalid_mesh_indices_and_hierarchy});
        r_tests.push_back({"render-data", "empty-geometry-and-invalid-camera",
                           rejects_missing_geometry_and_invalid_camera});
        r_tests.push_back(
            {"render-data", "submission-data-validation", validates_render_scene_submission_data});
    }
} // namespace Wesd::tests
