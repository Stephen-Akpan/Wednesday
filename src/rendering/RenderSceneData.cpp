#include "wednesday/rendering/RenderSceneData.hpp"

#include "wednesday/assets/AssetPipeline.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <utility>

namespace Wesd::rendering
{
    namespace
    {
        struct WorldVertex
        {
            math::Vector3 position;
            std::array<float, 4> color;
        };

        bool valid_color(const std::array<float, 4>& p_color)
        {
            return std::all_of(
                p_color.begin(), p_color.end(), [](float p_value)
                { return std::isfinite(p_value) && p_value >= 0.0f && p_value <= 1.0f; });
        }
    } // namespace

    RenderScenePreparation prepare_static_scene(const assets::CpuStaticScene& p_scene,
                                                float p_aspect_ratio)
    {
        RenderScenePreparation result;
        if (!std::isfinite(p_aspect_ratio) || p_aspect_ratio <= 0.0f)
        {
            result.diagnostic = "Camera aspect ratio must be finite and positive.";
            return result;
        }

        std::vector<math::Transform3D> global_transforms(p_scene.nodes.size());
        std::vector<std::uint8_t> transform_states(p_scene.nodes.size(), 0);
        std::function<bool(std::size_t)> resolve_transform = [&](std::size_t p_node_index)
        {
            if (p_node_index >= p_scene.nodes.size())
            {
                result.diagnostic = "Scene node references an invalid parent index.";
                return false;
            }

            if (transform_states[p_node_index] == 2)
                return true;
            if (transform_states[p_node_index] == 1)
            {
                result.diagnostic = "Scene node hierarchy contains a cycle.";
                return false;
            }

            transform_states[p_node_index] = 1;
            const assets::CpuSceneNode& node = p_scene.nodes[p_node_index];
            if (!node.local_transform.is_finite())
            {
                result.diagnostic = "Scene contains a non-finite node transform.";
                return false;
            }

            if (node.parent_index == assets::CpuSceneNode::no_parent)
            {
                global_transforms[p_node_index] = node.local_transform;
            }
            else
            {
                if (!resolve_transform(node.parent_index))
                    return false;
                global_transforms[p_node_index] =
                    global_transforms[node.parent_index] * node.local_transform;
            }

            if (!global_transforms[p_node_index].is_finite())
            {
                result.diagnostic = "Composed scene transform is non-finite.";
                return false;
            }
            transform_states[p_node_index] = 2;
            return true;
        };

        for (std::size_t node_index = 0; node_index < p_scene.nodes.size(); ++node_index)
        {
            if (!resolve_transform(node_index))
                return result;
        }

        std::vector<WorldVertex> world_vertices;
        RenderSceneData draw_data;
        bool has_instance = false;
        const auto append_mesh = [&](std::size_t p_mesh_index, const math::Transform3D& p_transform)
        {
            if (p_mesh_index >= p_scene.meshes.size())
            {
                result.diagnostic = "Scene node references an invalid mesh index.";
                return false;
            }

            const assets::CpuMesh& mesh = p_scene.meshes[p_mesh_index];
            if (mesh.indices.empty() || mesh.vertices.empty())
                return true;
            if (mesh.indices.size() % 3 != 0)
            {
                result.diagnostic = "Static triangle mesh index count is not divisible by three.";
                return false;
            }
            const std::size_t max_draw_count = std::numeric_limits<std::uint32_t>::max();
            if (mesh.vertices.size() > max_draw_count ||
                world_vertices.size() > max_draw_count - mesh.vertices.size() ||
                mesh.indices.size() > max_draw_count ||
                draw_data.indices.size() > max_draw_count - mesh.indices.size())
            {
                result.diagnostic =
                    "Prepared scene exceeds the 32-bit vertex or index count limit.";
                return false;
            }

            std::array<float, 4> color{1.0f, 1.0f, 1.0f, 1.0f};
            if (mesh.material_index)
            {
                if (*mesh.material_index >= p_scene.materials.size())
                {
                    result.diagnostic = "Mesh references an invalid material index.";
                    return false;
                }
                const assets::CpuMaterial& material = p_scene.materials[*mesh.material_index];
                color = material.base_color;
                if (!valid_color(color))
                {
                    result.diagnostic =
                        "Material base-color factor must contain finite values in [0, 1].";
                    return false;
                }

                if (material.base_color_image || material.metallic != 1.0f ||
                    material.roughness != 1.0f ||
                    material.alpha_mode != assets::CpuMaterial::AlphaMode::Opaque)
                {
                    const std::string warning =
                        "Rendering uses unlit baseColorFactor; base-color textures, "
                        "metallic-roughness lighting, and alpha modes are not implemented.";
                    if (std::find(draw_data.warnings.begin(), draw_data.warnings.end(), warning) ==
                        draw_data.warnings.end())
                    {
                        draw_data.warnings.push_back(warning);
                    }
                }
            }

            const std::size_t base_vertex = world_vertices.size();
            for (const assets::CpuVertex& vertex : mesh.vertices)
            {
                if (!vertex.position.is_finite())
                {
                    result.diagnostic = "Mesh contains a non-finite vertex position.";
                    return false;
                }
                const math::Vector3 world_position = p_transform.xform(vertex.position);
                if (!world_position.is_finite())
                {
                    result.diagnostic = "Transformed vertex position is non-finite.";
                    return false;
                }
                world_vertices.push_back({world_position, color});
            }

            for (std::uint32_t index : mesh.indices)
            {
                if (index >= mesh.vertices.size())
                {
                    result.diagnostic = "Mesh index references a vertex outside its mesh.";
                    return false;
                }
                const std::size_t combined_index = base_vertex + index;
                if (combined_index >
                    static_cast<std::size_t>(std::numeric_limits<std::uint32_t>::max()))
                {
                    result.diagnostic = "Prepared scene exceeds the 32-bit index limit.";
                    return false;
                }
                draw_data.indices.push_back(static_cast<std::uint32_t>(combined_index));
            }
            has_instance = true;
            return true;
        };

        if (!p_scene.nodes.empty())
        {
            for (std::size_t node_index = 0; node_index < p_scene.nodes.size(); ++node_index)
            {
                const assets::CpuSceneNode& node = p_scene.nodes[node_index];
                for (std::size_t mesh_index : node.meshes)
                {
                    if (!append_mesh(mesh_index, global_transforms[node_index]))
                        return result;
                }
            }
        }
        else
        {
            for (std::size_t mesh_index = 0; mesh_index < p_scene.meshes.size(); ++mesh_index)
            {
                if (!append_mesh(mesh_index, math::Transform3D{}))
                    return result;
            }
        }

        if (!has_instance || world_vertices.empty() || draw_data.indices.empty())
        {
            result.diagnostic = "Scene contains no indexed triangle geometry to render.";
            return result;
        }

        const math::Vector3 backward = math::Vector3(1.0f, 1.0f, 1.0f).normalized();
        const math::Vector3 right = math::Vector3(0.0f, 1.0f, 0.0f).cross(backward).normalized();
        const math::Vector3 up = backward.cross(right).normalized();
        float min_x = std::numeric_limits<float>::max();
        float max_x = std::numeric_limits<float>::lowest();
        float min_y = std::numeric_limits<float>::max();
        float max_y = std::numeric_limits<float>::lowest();
        float min_z = std::numeric_limits<float>::max();
        float max_z = std::numeric_limits<float>::lowest();
        for (const WorldVertex& vertex : world_vertices)
        {
            const math::Vector3& position = vertex.position;
            const float camera_x = position.dot(right);
            const float camera_y = position.dot(up);
            const float camera_z = position.dot(backward);
            if (!std::isfinite(camera_x) || !std::isfinite(camera_y) || !std::isfinite(camera_z))
            {
                result.diagnostic = "Scene camera projection overflowed for a transformed vertex.";
                return result;
            }
            min_x = std::min(min_x, camera_x);
            max_x = std::max(max_x, camera_x);
            min_y = std::min(min_y, camera_y);
            max_y = std::max(max_y, camera_y);
            min_z = std::min(min_z, camera_z);
            max_z = std::max(max_z, camera_z);
        }

        const float center_x = min_x * 0.5f + max_x * 0.5f;
        const float center_y = min_y * 0.5f + max_y * 0.5f;
        const float center_z = min_z * 0.5f + max_z * 0.5f;
        const float half_height = std::max(std::max(max_y * 0.5f - min_y * 0.5f,
                                                    (max_x * 0.5f - min_x * 0.5f) / p_aspect_ratio),
                                           math::epsilon) *
                                  1.1f;
        const float half_depth = std::max(max_z * 0.5f - min_z * 0.5f, math::epsilon) * 1.1f;
        if (!std::isfinite(center_x) || !std::isfinite(center_y) || !std::isfinite(center_z) ||
            !std::isfinite(half_height) || !std::isfinite(half_depth))
        {
            result.diagnostic = "Scene camera bounds exceed the finite projection range.";
            return result;
        }

        draw_data.vertices.reserve(world_vertices.size());
        for (const WorldVertex& vertex : world_vertices)
        {
            const math::Vector3& position = vertex.position;
            const float camera_x = position.dot(right);
            const float camera_y = position.dot(up);
            const float camera_z = position.dot(backward);
            const std::array<float, 3> clip_position{
                (camera_x - center_x) / (half_height * p_aspect_ratio),
                (camera_y - center_y) / half_height,
                0.5f - (camera_z - center_z) / (2.0f * half_depth)};
            if (!std::all_of(clip_position.begin(), clip_position.end(),
                             [](float p_value) { return std::isfinite(p_value); }))
            {
                result.diagnostic = "Scene camera produced a non-finite clip-space position.";
                return result;
            }
            draw_data.vertices.push_back({clip_position, vertex.color});
        }

        result.data = std::move(draw_data);
        return result;
    }

    RenderSceneValidation validate_render_scene_data(const RenderSceneData& p_data)
    {
        RenderSceneValidation result;
        if (p_data.vertices.empty() || p_data.indices.empty())
        {
            result.diagnostic = "Render scene data must contain indexed geometry.";
            return result;
        }
        if (p_data.indices.size() % 3 != 0)
        {
            result.diagnostic = "Render scene index count must describe complete triangles.";
            return result;
        }

        const std::size_t max_draw_count = std::numeric_limits<std::uint32_t>::max();
        if (p_data.vertices.size() > max_draw_count || p_data.indices.size() > max_draw_count)
        {
            result.diagnostic = "Render scene data exceeds the 32-bit draw count limit.";
            return result;
        }
        if (p_data.vertices.size() >
                std::numeric_limits<std::size_t>::max() / sizeof(RenderVertex) ||
            p_data.indices.size() > std::numeric_limits<std::size_t>::max() / sizeof(std::uint32_t))
        {
            result.diagnostic = "Render scene buffer size exceeds the platform size limit.";
            return result;
        }

        for (const RenderVertex& vertex : p_data.vertices)
        {
            if (!std::all_of(vertex.clip_position.begin(), vertex.clip_position.end(),
                             [](float value) { return std::isfinite(value); }))
            {
                result.diagnostic = "Render scene contains a non-finite clip-space position.";
                return result;
            }
            if (!valid_color(vertex.color))
            {
                result.diagnostic =
                    "Render scene vertex color must contain finite values in [0, 1].";
                return result;
            }
        }

        for (std::uint32_t index : p_data.indices)
        {
            if (index >= p_data.vertices.size())
            {
                result.diagnostic = "Render scene index references a missing vertex.";
                return result;
            }
        }

        result.valid = true;
        return result;
    }
} // namespace Wesd::rendering
