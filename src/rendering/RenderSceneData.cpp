#include "wednesday/rendering/RenderSceneData.hpp"

#include "wednesday/assets/AssetPipeline.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <map>
#include <utility>

namespace Wesd::rendering
{
    namespace
    {
        bool valid_color(const std::array<float, 4>& p_color)
        {
            return std::all_of(
                p_color.begin(), p_color.end(), [](float p_value)
                { return std::isfinite(p_value) && p_value >= 0.0f && p_value <= 1.0f; });
        }

        bool valid_factor(float p_factor)
        {
            return std::isfinite(p_factor) && p_factor >= 0.0f && p_factor <= 1.0f;
        }

        bool valid_filter(assets::CpuTextureFilter p_filter)
        {
            return p_filter == assets::CpuTextureFilter::Nearest ||
                   p_filter == assets::CpuTextureFilter::Linear;
        }

        bool valid_address_mode(assets::CpuTextureAddressMode p_mode)
        {
            return p_mode == assets::CpuTextureAddressMode::Repeat ||
                   p_mode == assets::CpuTextureAddressMode::MirroredRepeat ||
                   p_mode == assets::CpuTextureAddressMode::ClampToEdge;
        }

        bool valid_image(const assets::CpuImage& p_image)
        {
            if (p_image.width == 0 || p_image.height == 0 || p_image.channels == 0 ||
                p_image.channels > 4)
                return false;
            const std::uint64_t pixel_count =
                static_cast<std::uint64_t>(p_image.width) * p_image.height;
            if (pixel_count > std::numeric_limits<std::uint64_t>::max() / p_image.channels)
                return false;
            const std::uint64_t byte_count = pixel_count * p_image.channels;
            return byte_count <= std::numeric_limits<std::size_t>::max() &&
                   p_image.pixels.size() == static_cast<std::size_t>(byte_count);
        }

        bool finite_tex_coord(const math::Vector2& p_tex_coord)
        {
            return std::isfinite(p_tex_coord.x) && std::isfinite(p_tex_coord.y);
        }

        struct MeshInstance
        {
            std::size_t node_index;
            math::Transform3D transform;
        };

        struct PrimitiveBatchGroup
        {
            std::optional<std::size_t> material_index;
            std::vector<std::size_t> node_indices;
            std::vector<std::size_t> mesh_indices;
        };
    } // namespace

    namespace
    {
    RenderScenePreparation prepare_static_scene_impl(
        const assets::CpuStaticScene& p_scene, float p_aspect_ratio,
        const RenderView& p_view, const Camera* p_camera,
        std::optional<math::Vector3> p_shadow_direction)
    {
        RenderScenePreparation result;
        if (!std::isfinite(p_aspect_ratio) || p_aspect_ratio <= 0.0f)
        {
            result.diagnostic = "Camera aspect ratio must be finite and positive.";
            return result;
        }
        if (p_camera != nullptr && !p_camera->is_valid())
        {
            result.diagnostic = "Camera perspective parameters are invalid.";
            return result;
        }
        math::Vector3 shadow_backward;
        math::Vector3 shadow_right;
        math::Vector3 shadow_up;
        if (p_shadow_direction)
        {
            if (!p_shadow_direction->is_finite() ||
                p_shadow_direction->length_squared() <= math::epsilon * math::epsilon)
            {
                result.diagnostic =
                    "Directional shadow light direction must be finite and non-zero.";
                return result;
            }
            shadow_backward = -p_shadow_direction->normalized();
            math::Vector3 reference_up{0.0f, 1.0f, 0.0f};
            if (std::abs(shadow_backward.dot(reference_up)) > 0.99f)
                reference_up = {0.0f, 0.0f, 1.0f};
            shadow_right = reference_up.cross(shadow_backward).normalized();
            shadow_up = shadow_backward.cross(shadow_right).normalized();
        }
        constexpr float max_pitch = 1.5533430343f;
        if (p_camera == nullptr &&
            (!std::isfinite(p_view.yaw_radians) || !std::isfinite(p_view.pitch_radians) ||
             !std::isfinite(p_view.orthographic_scale) ||
             std::abs(p_view.pitch_radians) >= max_pitch || p_view.orthographic_scale <= 0.0f))
        {
            result.diagnostic =
                "Camera view must have finite yaw, a supported pitch, and positive scale.";
            return result;
        }

        std::vector<math::Transform3D> global_transforms(p_scene.nodes.size());
        std::vector<std::uint8_t> transform_states(p_scene.nodes.size(), 0);
        RenderSceneData draw_data;
        draw_data.warnings = p_scene.warnings;
        std::vector<std::vector<math::Vector3>> mesh_normals(p_scene.meshes.size());
        std::vector<bool> mesh_normals_ready(p_scene.meshes.size(), false);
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

        std::vector<std::vector<MeshInstance>> mesh_instances(p_scene.meshes.size());
        const auto append_instance = [&](std::size_t p_mesh_index,
                                         const math::Transform3D& p_transform,
                                         std::size_t p_node_index)
        {
            if (p_mesh_index >= p_scene.meshes.size())
            {
                result.diagnostic = "Scene node references an invalid mesh index.";
                return false;
            }
            const assets::CpuMesh& mesh = p_scene.meshes[p_mesh_index];
            if (mesh.vertices.empty() || mesh.indices.empty())
                return true;
            if (mesh.indices.size() % 3 != 0)
            {
                result.diagnostic = "Static triangle mesh index count is not divisible by three.";
                return false;
            }
            if (std::any_of(mesh.indices.begin(), mesh.indices.end(),
                            [&](std::uint32_t p_index)
                            { return p_index >= mesh.vertices.size(); }))
            {
                result.diagnostic = "Mesh index references a vertex outside its mesh.";
                return false;
            }
            if (!mesh_normals_ready[p_mesh_index])
            {
                std::vector<math::Vector3>& normals = mesh_normals[p_mesh_index];
                normals.assign(mesh.vertices.size(), {});
                std::vector<bool> has_imported_normal(mesh.vertices.size(), false);
                for (std::size_t vertex_index = 0; vertex_index < mesh.vertices.size();
                     ++vertex_index)
                {
                    if (!mesh.vertices[vertex_index].normal.is_finite())
                    {
                        result.diagnostic = "Mesh contains a non-finite vertex normal.";
                        return false;
                    }
                    const math::Vector3& imported_normal = mesh.vertices[vertex_index].normal;
                    if (imported_normal.length_squared() > math::epsilon * math::epsilon)
                    {
                        normals[vertex_index] = imported_normal.normalized();
                        has_imported_normal[vertex_index] = true;
                    }
                }
                for (std::size_t index = 0; index < mesh.indices.size(); index += 3)
                {
                    const std::uint32_t a = mesh.indices[index];
                    const std::uint32_t b = mesh.indices[index + 1];
                    const std::uint32_t c = mesh.indices[index + 2];
                    const math::Vector3 face_normal =
                        (mesh.vertices[b].position - mesh.vertices[a].position)
                            .cross(mesh.vertices[c].position - mesh.vertices[a].position);
                    if (!face_normal.is_finite())
                    {
                        result.diagnostic = "Generated mesh normal is non-finite.";
                        return false;
                    }
                    if (!has_imported_normal[a])
                        normals[a] += face_normal;
                    if (!has_imported_normal[b])
                        normals[b] += face_normal;
                    if (!has_imported_normal[c])
                        normals[c] += face_normal;
                }
                for (math::Vector3& normal : normals)
                {
                    if (normal.length_squared() <= math::epsilon * math::epsilon)
                        normal = {0.0f, 0.0f, 1.0f};
                    else
                        normal = normal.normalized();
                }
                mesh_normals_ready[p_mesh_index] = true;
            }

            mesh_instances[p_mesh_index].push_back({p_node_index, p_transform});
            return true;
        };

        if (!p_scene.nodes.empty())
        {
            for (std::size_t node_index = 0; node_index < p_scene.nodes.size(); ++node_index)
            {
                const assets::CpuSceneNode& node = p_scene.nodes[node_index];
                for (std::size_t mesh_index : node.meshes)
                {
                    if (!append_instance(mesh_index, global_transforms[node_index], node_index))
                        return result;
                }
            }
        }
        else
        {
            for (std::size_t mesh_index = 0; mesh_index < p_scene.meshes.size(); ++mesh_index)
            {
                if (!append_instance(mesh_index, math::Transform3D{},
                                     assets::CpuSceneNode::no_parent))
                    return result;
            }
        }

        const float cos_pitch = std::cos(p_view.pitch_radians);
        const math::Vector3 default_backward{cos_pitch * std::sin(p_view.yaw_radians),
                                             std::sin(p_view.pitch_radians),
                                             cos_pitch * std::cos(p_view.yaw_radians)};
        const math::Vector3 backward =
            p_camera == nullptr ? default_backward : -p_camera->forward();
        const math::Vector3 right = p_camera == nullptr
            ? math::Vector3(0.0f, 1.0f, 0.0f).cross(backward).normalized()
            : p_camera->right();
        const math::Vector3 up = p_camera == nullptr
            ? backward.cross(right).normalized()
            : p_camera->up();
        float min_x = std::numeric_limits<float>::max();
        float max_x = std::numeric_limits<float>::lowest();
        float min_y = std::numeric_limits<float>::max();
        float max_y = std::numeric_limits<float>::lowest();
        float min_z = std::numeric_limits<float>::max();
        float max_z = std::numeric_limits<float>::lowest();
        float shadow_min_x = std::numeric_limits<float>::max();
        float shadow_max_x = std::numeric_limits<float>::lowest();
        float shadow_min_y = std::numeric_limits<float>::max();
        float shadow_max_y = std::numeric_limits<float>::lowest();
        float shadow_min_z = std::numeric_limits<float>::max();
        float shadow_max_z = std::numeric_limits<float>::lowest();
        bool has_geometry = false;
        for (std::size_t mesh_index = 0; mesh_index < p_scene.meshes.size(); ++mesh_index)
        {
            const assets::CpuMesh& mesh = p_scene.meshes[mesh_index];
            const auto& transforms = mesh_instances[mesh_index];
            if (transforms.empty())
                continue;

            if (mesh.vertices.size() > std::numeric_limits<std::uint32_t>::max() ||
                mesh.indices.size() > std::numeric_limits<std::uint32_t>::max() ||
                transforms.size() > std::numeric_limits<std::uint32_t>::max())
            {
                result.diagnostic =
                    "Prepared scene exceeds the 32-bit vertex, index, or instance limit.";
                return result;
            }

            if (mesh.material_index && *mesh.material_index >= p_scene.materials.size())
            {
                result.diagnostic = "Mesh references an invalid material index.";
                return result;
            }
            if (mesh.material_index)
            {
                const assets::CpuMaterial& material = p_scene.materials[*mesh.material_index];
                if (!valid_color(material.base_color) ||
                    !valid_factor(material.alpha_cutoff) ||
                    !valid_factor(material.metallic) || !valid_factor(material.roughness) ||
                    !std::isfinite(material.normal_scale))
                {
                    result.diagnostic =
                        "Material factors must be finite and base color, metallic, roughness, "
                        "and alpha cutoff must be in [0, 1].";
                    return result;
                }
                if (!valid_filter(material.base_color_sampler.min_filter) ||
                    !valid_filter(material.base_color_sampler.mag_filter) ||
                    !valid_address_mode(material.base_color_sampler.wrap_s) ||
                    !valid_address_mode(material.base_color_sampler.wrap_t) ||
                    !valid_filter(material.metallic_roughness_sampler.min_filter) ||
                    !valid_filter(material.metallic_roughness_sampler.mag_filter) ||
                    !valid_address_mode(material.metallic_roughness_sampler.wrap_s) ||
                    !valid_address_mode(material.metallic_roughness_sampler.wrap_t) ||
                    !valid_filter(material.normal_sampler.min_filter) ||
                    !valid_filter(material.normal_sampler.mag_filter) ||
                    !valid_address_mode(material.normal_sampler.wrap_s) ||
                    !valid_address_mode(material.normal_sampler.wrap_t))
                {
                    result.diagnostic = "Material texture sampler contains an invalid mode.";
                    return result;
                }
                if (material.base_color_image)
                {
                    if (*material.base_color_image >= p_scene.images.size())
                    {
                        result.diagnostic = "Material image index is outside the image array.";
                        return result;
                    }
                    if (!valid_image(p_scene.images[*material.base_color_image]))
                    {
                        result.diagnostic = "Material base-color image data is invalid.";
                        return result;
                    }
                }
                if (material.metallic_roughness_image)
                {
                    if (*material.metallic_roughness_image >= p_scene.images.size())
                    {
                        result.diagnostic =
                            "Material metallic-roughness image index is outside the image array.";
                        return result;
                    }
                    const assets::CpuImage& image =
                        p_scene.images[*material.metallic_roughness_image];
                    if (!valid_image(image) || image.channels < 3)
                    {
                        result.diagnostic =
                            "Material metallic-roughness image must have valid RGB data.";
                        return result;
                    }
                }
                if (material.normal_image)
                {
                    if (*material.normal_image >= p_scene.images.size())
                    {
                        result.diagnostic =
                            "Material normal image index is outside the image array.";
                        return result;
                    }
                    const assets::CpuImage& image = p_scene.images[*material.normal_image];
                    if (!valid_image(image) || image.channels < 3)
                    {
                        result.diagnostic =
                            "Material normal image must have valid RGB data.";
                        return result;
                    }
                }
            }

            for (const MeshInstance& instance : transforms)
            {
                for (const assets::CpuVertex& vertex : mesh.vertices)
                {
                    if (!vertex.position.is_finite() || !finite_tex_coord(vertex.tex_coord))
                    {
                        result.diagnostic =
                            "Mesh contains a non-finite position or texture coordinate.";
                        return result;
                    }
                    const math::Vector3 world_position = instance.transform.xform(vertex.position);
                    if (!world_position.is_finite())
                    {
                        result.diagnostic = "Transformed vertex position is non-finite.";
                        return result;
                    }
                    const math::Vector3 relative_position = p_camera == nullptr
                        ? world_position
                        : world_position - p_camera->position();
                    const float camera_x = relative_position.dot(right);
                    const float camera_y = relative_position.dot(up);
                    const float camera_z = relative_position.dot(backward);
                    if (!std::isfinite(camera_x) || !std::isfinite(camera_y) ||
                        !std::isfinite(camera_z))
                    {
                        result.diagnostic =
                            "Scene camera projection overflowed for a transformed vertex.";
                        return result;
                    }
                    if (p_camera == nullptr)
                    {
                        min_x = std::min(min_x, camera_x);
                        max_x = std::max(max_x, camera_x);
                        min_y = std::min(min_y, camera_y);
                        max_y = std::max(max_y, camera_y);
                        min_z = std::min(min_z, camera_z);
                        max_z = std::max(max_z, camera_z);
                    }
                    if (p_shadow_direction)
                    {
                        const float light_x = world_position.dot(shadow_right);
                        const float light_y = world_position.dot(shadow_up);
                        const float light_z = world_position.dot(shadow_backward);
                        if (!std::isfinite(light_x) || !std::isfinite(light_y) ||
                            !std::isfinite(light_z))
                        {
                            result.diagnostic =
                                "Directional shadow projection overflowed for a transformed "
                                "vertex.";
                            return result;
                        }
                        shadow_min_x = std::min(shadow_min_x, light_x);
                        shadow_max_x = std::max(shadow_max_x, light_x);
                        shadow_min_y = std::min(shadow_min_y, light_y);
                        shadow_max_y = std::max(shadow_max_y, light_y);
                        shadow_min_z = std::min(shadow_min_z, light_z);
                        shadow_max_z = std::max(shadow_max_z, light_z);
                    }
                }
            }
            has_geometry = true;
        }

        if (!has_geometry)
        {
            result.diagnostic = "Scene contains no indexed triangle geometry to render.";
            return result;
        }

        float center_x = 0.0f;
        float center_y = 0.0f;
        float center_z = 0.0f;
        float half_height = 0.0f;
        float half_depth = 0.0f;
        const auto append_shadow_cascade =
            [&](float p_min_x, float p_max_x, float p_min_y, float p_max_y,
                float p_split_near, float p_split_far, float p_blend_start)
        {
            RenderShadowCascade cascade;
            float cascade_half_height = std::max(
                std::max(p_max_x * 0.5f - p_min_x * 0.5f,
                         p_max_y * 0.5f - p_min_y * 0.5f),
                math::epsilon);
            if (p_camera != nullptr)
                cascade_half_height *= 1.05f;
            else
                cascade_half_height *= 1.1f;
            const float center_x = p_min_x * 0.5f + p_max_x * 0.5f;
            const float center_y = p_min_y * 0.5f + p_max_y * 0.5f;
            const float texel_world_size =
                2.0f * cascade_half_height /
                static_cast<float>(directional_shadow_map_resolution);
            const float snapped_center_x =
                std::floor(center_x / texel_world_size + 0.5f) * texel_world_size;
            const float snapped_center_y =
                std::floor(center_y / texel_world_size + 0.5f) * texel_world_size;
            const float center_z = shadow_min_z * 0.5f + shadow_max_z * 0.5f;
            const float half_depth =
                std::max(shadow_max_z * 0.5f - shadow_min_z * 0.5f, math::epsilon) * 1.1f;
            const float inverse_half_height = 1.0f / cascade_half_height;
            const float inverse_depth = 1.0f / (2.0f * half_depth);
            cascade.transform_x = {
                shadow_right.x * inverse_half_height,
                shadow_right.y * inverse_half_height,
                shadow_right.z * inverse_half_height,
                -snapped_center_x * inverse_half_height};
            cascade.transform_y = {
                shadow_up.x * inverse_half_height,
                shadow_up.y * inverse_half_height,
                shadow_up.z * inverse_half_height,
                -snapped_center_y * inverse_half_height};
            cascade.transform_z = {
                -shadow_backward.x * inverse_depth,
                -shadow_backward.y * inverse_depth,
                -shadow_backward.z * inverse_depth,
                0.5f + center_z * inverse_depth};
            cascade.transform_w = {0.0f, 0.0f, 0.0f, 1.0f};
            cascade.split_near = p_split_near;
            cascade.split_far = p_split_far;
            cascade.blend_start = p_blend_start;
            draw_data.shadow_cascades.push_back(cascade);
        };
        if (p_camera == nullptr)
        {
            center_x = min_x * 0.5f + max_x * 0.5f;
            center_y = min_y * 0.5f + max_y * 0.5f;
            center_z = min_z * 0.5f + max_z * 0.5f;
            half_height = std::max(std::max(max_y * 0.5f - min_y * 0.5f,
                                            (max_x * 0.5f - min_x * 0.5f) /
                                                p_aspect_ratio),
                                   math::epsilon) *
                          1.1f * p_view.orthographic_scale;
            half_depth = std::max(max_z * 0.5f - min_z * 0.5f, math::epsilon) * 1.1f;
            if (!std::isfinite(center_x) || !std::isfinite(center_y) ||
                !std::isfinite(center_z) || !std::isfinite(half_height) ||
                !std::isfinite(half_depth))
            {
                result.diagnostic = "Scene camera bounds exceed the finite projection range.";
                return result;
            }
        }
        if (p_shadow_direction)
        {
            if (p_camera != nullptr)
            {
                const float split_far =
                    std::min(p_camera->far_clip(), directional_shadow_distance);
                if (split_far <= p_camera->near_clip())
                {
                    result.diagnostic =
                        "Camera far clip must exceed the near clip for directional shadows.";
                    return result;
                }
                float split_near = p_camera->near_clip();
                float frustum_near = split_near;
                for (std::size_t cascade_index = 0;
                     cascade_index < directional_shadow_cascade_count;
                     ++cascade_index)
                {
                    const float fraction =
                        static_cast<float>(cascade_index + 1) /
                        static_cast<float>(directional_shadow_cascade_count);
                    const float logarithmic_split =
                        p_camera->near_clip() *
                        std::pow(split_far / p_camera->near_clip(), fraction);
                    const float uniform_split =
                        p_camera->near_clip() + (split_far - p_camera->near_clip()) * fraction;
                    const float cascade_far =
                        0.6f * logarithmic_split + 0.4f * uniform_split;
                    float cascade_min_x = std::numeric_limits<float>::max();
                    float cascade_max_x = std::numeric_limits<float>::lowest();
                    float cascade_min_y = std::numeric_limits<float>::max();
                    float cascade_max_y = std::numeric_limits<float>::lowest();
                    const float tangent =
                        std::tan(p_camera->vertical_fov_radians() * 0.5f);
                    for (float distance : {frustum_near, cascade_far})
                    {
                        const math::Vector3 center =
                            p_camera->position() + p_camera->forward() * distance;
                        const float frustum_half_height = distance * tangent;
                        const float frustum_half_width =
                            frustum_half_height * p_aspect_ratio;
                        for (float vertical_sign : {-1.0f, 1.0f})
                        {
                            for (float horizontal_sign : {-1.0f, 1.0f})
                            {
                                const math::Vector3 corner =
                                    center + p_camera->right() *
                                                 (horizontal_sign * frustum_half_width) +
                                    p_camera->up() *
                                        (vertical_sign * frustum_half_height);
                                const float light_x = corner.dot(shadow_right);
                                const float light_y = corner.dot(shadow_up);
                                cascade_min_x = std::min(cascade_min_x, light_x);
                                cascade_max_x = std::max(cascade_max_x, light_x);
                                cascade_min_y = std::min(cascade_min_y, light_y);
                                cascade_max_y = std::max(cascade_max_y, light_y);
                            }
                        }
                    }
                    const float blend_start =
                        cascade_far - (cascade_far - split_near) * 0.1f;
                    append_shadow_cascade(
                        cascade_min_x, cascade_max_x, cascade_min_y, cascade_max_y,
                        split_near, cascade_far, blend_start);
                    split_near = cascade_far;
                    frustum_near = blend_start;
                }
            }
            else
            {
                append_shadow_cascade(shadow_min_x, shadow_max_x,
                                      shadow_min_y, shadow_max_y,
                                      0.0f, directional_shadow_distance, 0.0f);
            }
        }

        const auto project_world = [&](const math::Vector3& p_position)
        {
            if (p_camera != nullptr)
            {
                const math::Vector3 relative_position = p_position - p_camera->position();
                const float camera_x = relative_position.dot(right);
                const float camera_y = relative_position.dot(up);
                const float camera_depth = relative_position.dot(p_camera->forward());
                const float tan_half_fov =
                    std::tan(p_camera->vertical_fov_radians() * 0.5f);
                const float depth_range = p_camera->far_clip() - p_camera->near_clip();
                return std::array<float, 4>{
                    camera_x / (tan_half_fov * p_aspect_ratio),
                    camera_y / tan_half_fov,
                    camera_depth * p_camera->far_clip() / depth_range -
                        p_camera->near_clip() * p_camera->far_clip() / depth_range,
                    camera_depth};
            }
            const float camera_x = p_position.dot(right);
            const float camera_y = p_position.dot(up);
            const float camera_z = p_position.dot(backward);
            return std::array<float, 4>{
                (camera_x - center_x) / (half_height * p_aspect_ratio),
                (camera_y - center_y) / half_height,
                0.5f - (camera_z - center_z) / (2.0f * half_depth),
                1.0f};
        };
        std::vector<PrimitiveBatchGroup> batch_groups;
        std::map<std::pair<std::optional<std::size_t>, std::vector<std::size_t>>, std::size_t>
            group_indices;
        for (std::size_t mesh_index = 0; mesh_index < p_scene.meshes.size(); ++mesh_index)
        {
            const assets::CpuMesh& mesh = p_scene.meshes[mesh_index];
            const auto& transforms = mesh_instances[mesh_index];
            if (transforms.empty() || mesh.vertices.empty() || mesh.indices.empty())
                continue;

            std::vector<std::size_t> node_indices;
            node_indices.reserve(transforms.size());
            for (const MeshInstance& instance : transforms)
                node_indices.push_back(instance.node_index);
            auto [group, inserted] =
                group_indices.emplace(std::make_pair(mesh.material_index, node_indices),
                                      batch_groups.size());
            if (inserted)
                batch_groups.push_back({mesh.material_index, std::move(node_indices), {}});
            batch_groups[group->second].mesh_indices.push_back(mesh_index);
        }

        for (const PrimitiveBatchGroup& group : batch_groups)
        {
            std::size_t vertex_count = 0;
            std::size_t index_count = 0;
            for (std::size_t mesh_index : group.mesh_indices)
            {
                const assets::CpuMesh& mesh = p_scene.meshes[mesh_index];
                if (mesh.vertices.size() >
                        std::numeric_limits<std::uint32_t>::max() - vertex_count ||
                    mesh.indices.size() >
                        std::numeric_limits<std::uint32_t>::max() - index_count)
                {
                    result.diagnostic =
                        "Prepared material batch exceeds the 32-bit vertex or index limit.";
                    return result;
                }
                vertex_count += mesh.vertices.size();
                index_count += mesh.indices.size();
            }

            const auto& transforms = mesh_instances[group.mesh_indices.front()];
            if (draw_data.vertices.size() >
                    std::numeric_limits<std::uint32_t>::max() - vertex_count ||
                draw_data.indices.size() >
                    std::numeric_limits<std::uint32_t>::max() - index_count ||
                transforms.size() > std::numeric_limits<std::uint32_t>::max() ||
                draw_data.instances.size() >
                    std::numeric_limits<std::uint32_t>::max() - transforms.size())
            {
                result.diagnostic =
                    "Prepared scene exceeds the 32-bit vertex, index, or instance limit.";
                return result;
            }

            RenderBatch batch;
            batch.first_index = static_cast<std::uint32_t>(draw_data.indices.size());
            batch.base_vertex = static_cast<std::uint32_t>(draw_data.vertices.size());
            batch.vertex_count = static_cast<std::uint32_t>(vertex_count);
            batch.first_instance = static_cast<std::uint32_t>(draw_data.instances.size());
            batch.instance_count = static_cast<std::uint32_t>(transforms.size());
            batch.material_index = group.material_index;

            math::Vector3 group_min{
                std::numeric_limits<float>::max(),
                std::numeric_limits<float>::max(),
                std::numeric_limits<float>::max()};
            math::Vector3 group_max{
                std::numeric_limits<float>::lowest(),
                std::numeric_limits<float>::lowest(),
                std::numeric_limits<float>::lowest()};
            std::size_t relative_vertex_base = 0;
            for (std::size_t mesh_index : group.mesh_indices)
            {
                const assets::CpuMesh& mesh = p_scene.meshes[mesh_index];
                for (std::size_t vertex_index = 0; vertex_index < mesh.vertices.size();
                     ++vertex_index)
                {
                    const assets::CpuVertex& vertex = mesh.vertices[vertex_index];
                    const math::Vector3& normal = mesh_normals[mesh_index][vertex_index];
                    group_min.x = std::min(group_min.x, vertex.position.x);
                    group_min.y = std::min(group_min.y, vertex.position.y);
                    group_min.z = std::min(group_min.z, vertex.position.z);
                    group_max.x = std::max(group_max.x, vertex.position.x);
                    group_max.y = std::max(group_max.y, vertex.position.y);
                    group_max.z = std::max(group_max.z, vertex.position.z);
                    draw_data.vertices.push_back(
                        {{vertex.position.x, vertex.position.y, vertex.position.z},
                         {vertex.tex_coord.x, vertex.tex_coord.y},
                         {normal.x, normal.y, normal.z}});
                }
                for (std::uint32_t index : mesh.indices)
                    draw_data.indices.push_back(
                        static_cast<std::uint32_t>(relative_vertex_base + index));
                relative_vertex_base += mesh.vertices.size();
            }
            batch.index_count = static_cast<std::uint32_t>(index_count);
            const std::uint32_t batch_index =
                static_cast<std::uint32_t>(draw_data.batches.size());
            const math::Vector3 local_center =
                group_min * 0.5f + group_max * 0.5f;
            const bool is_transparent =
                group.material_index &&
                p_scene.materials[*group.material_index].alpha_mode ==
                    assets::CpuMaterial::AlphaMode::Blend;

            for (const MeshInstance& mesh_instance : transforms)
            {
                const math::Transform3D& transform = mesh_instance.transform;
                const auto clip_origin = project_world(transform.xform({0.0f, 0.0f, 0.0f}));
                const auto clip_x = project_world(transform.xform({1.0f, 0.0f, 0.0f}));
                const auto clip_y = project_world(transform.xform({0.0f, 1.0f, 0.0f}));
                const auto clip_z = project_world(transform.xform({0.0f, 0.0f, 1.0f}));
                RenderInstance instance;
                instance.clip_transform_x[0] = clip_x[0] - clip_origin[0];
                instance.clip_transform_x[1] = clip_y[0] - clip_origin[0];
                instance.clip_transform_x[2] = clip_z[0] - clip_origin[0];
                instance.clip_transform_y[0] = clip_x[1] - clip_origin[1];
                instance.clip_transform_y[1] = clip_y[1] - clip_origin[1];
                instance.clip_transform_y[2] = clip_z[1] - clip_origin[1];
                instance.clip_transform_z[0] = clip_x[2] - clip_origin[2];
                instance.clip_transform_z[1] = clip_y[2] - clip_origin[2];
                instance.clip_transform_z[2] = clip_z[2] - clip_origin[2];
                instance.clip_transform_w[0] = clip_x[3] - clip_origin[3];
                instance.clip_transform_w[1] = clip_y[3] - clip_origin[3];
                instance.clip_transform_w[2] = clip_z[3] - clip_origin[3];
                instance.clip_transform_x[3] = clip_origin[0];
                instance.clip_transform_y[3] = clip_origin[1];
                instance.clip_transform_z[3] = clip_origin[2];
                instance.clip_transform_w[3] = clip_origin[3];
                instance.world_transform_x = {
                    transform.basis.x_axis.x, transform.basis.y_axis.x,
                    transform.basis.z_axis.x, transform.origin.x};
                instance.world_transform_y = {
                    transform.basis.x_axis.y, transform.basis.y_axis.y,
                    transform.basis.z_axis.y, transform.origin.y};
                instance.world_transform_z = {
                    transform.basis.x_axis.z, transform.basis.y_axis.z,
                    transform.basis.z_axis.z, transform.origin.z};
                math::Basis normal_basis;
                try
                {
                    normal_basis = transform.basis.inverse().transposed();
                }
                catch (const std::domain_error&)
                {
                    result.diagnostic =
                        "Scene contains a singular transform that cannot transform normals.";
                    return result;
                }
                instance.normal_transform_x = {normal_basis.x_axis.x, normal_basis.y_axis.x,
                                               normal_basis.z_axis.x};
                instance.normal_transform_y = {normal_basis.x_axis.y, normal_basis.y_axis.y,
                                               normal_basis.z_axis.y};
                instance.normal_transform_z = {normal_basis.x_axis.z, normal_basis.y_axis.z,
                                               normal_basis.z_axis.z};
                const std::uint32_t instance_index =
                    static_cast<std::uint32_t>(draw_data.instances.size());
                draw_data.instances.push_back(instance);
                if (is_transparent)
                {
                    const math::Vector3 world_center = transform.xform(local_center);
                    const math::Vector3 view_forward =
                        p_camera == nullptr ? -backward : p_camera->forward();
                    const float view_depth =
                        p_camera == nullptr
                            ? world_center.dot(view_forward)
                            : (world_center - p_camera->position()).dot(view_forward);
                    if (!std::isfinite(view_depth))
                    {
                        result.diagnostic =
                            "Transparent draw sorting produced a non-finite view depth.";
                        return result;
                    }
                    draw_data.transparent_draws.push_back(
                        {batch_index, instance_index, view_depth});
                }
            }
            draw_data.batches.push_back(batch);
        }

        std::stable_sort(
            draw_data.transparent_draws.begin(), draw_data.transparent_draws.end(),
            [](const TransparentRenderDraw& p_left, const TransparentRenderDraw& p_right)
            { return p_left.view_depth > p_right.view_depth; });

        const RenderSceneValidation validation = validate_render_scene_data(draw_data);
        if (!validation.succeeded())
        {
            result.diagnostic = validation.diagnostic;
            return result;
        }
        result.data = std::move(draw_data);
        return result;
    }
    } // namespace

    RenderScenePreparation prepare_static_scene(const assets::CpuStaticScene& p_scene,
                                                float p_aspect_ratio, const RenderView& p_view,
                                                std::optional<math::Vector3> p_shadow_direction)
    {
        return prepare_static_scene_impl(p_scene, p_aspect_ratio, p_view, nullptr,
                                         p_shadow_direction);
    }

    RenderScenePreparation prepare_static_scene(const assets::CpuStaticScene& p_scene,
                                                float p_aspect_ratio, const Camera& p_camera,
                                                std::optional<math::Vector3> p_shadow_direction)
    {
        return prepare_static_scene_impl(p_scene, p_aspect_ratio, {}, &p_camera,
                                         p_shadow_direction);
    }

    RenderSceneValidation validate_render_scene_data(const RenderSceneData& p_data)
    {
        RenderSceneValidation result;
        if (p_data.vertices.empty() || p_data.indices.empty() || p_data.instances.empty() ||
            p_data.batches.empty())
        {
            result.diagnostic =
                "Render scene data must contain indexed geometry, instances, and batches.";
            return result;
        }
        if (p_data.vertices.size() > std::numeric_limits<std::uint32_t>::max() ||
            p_data.indices.size() > std::numeric_limits<std::uint32_t>::max() ||
            p_data.instances.size() > std::numeric_limits<std::uint32_t>::max())
        {
            result.diagnostic = "Render scene data exceeds the 32-bit draw count limit.";
            return result;
        }
        if (p_data.indices.size() % 3 != 0)
        {
            result.diagnostic = "Render scene index count must describe complete triangles.";
            return result;
        }
        if (p_data.vertices.size() >
                std::numeric_limits<std::size_t>::max() / sizeof(RenderVertex) ||
            p_data.indices.size() >
                std::numeric_limits<std::size_t>::max() / sizeof(std::uint32_t) ||
            p_data.instances.size() >
                std::numeric_limits<std::size_t>::max() / sizeof(RenderInstance))
        {
            result.diagnostic = "Render scene buffer size exceeds the platform size limit.";
            return result;
        }

        for (const RenderVertex& vertex : p_data.vertices)
        {
            if (!std::all_of(vertex.position.begin(), vertex.position.end(),
                             [](float value) { return std::isfinite(value); }) ||
                !std::all_of(vertex.tex_coord.begin(), vertex.tex_coord.end(),
                             [](float value) { return std::isfinite(value); }) ||
                !std::all_of(vertex.normal.begin(), vertex.normal.end(),
                             [](float value) { return std::isfinite(value); }))
            {
                result.diagnostic =
                    "Render scene contains a non-finite vertex attribute.";
                return result;
            }
        }
        for (const RenderInstance& instance : p_data.instances)
        {
            if (!std::all_of(instance.clip_transform_x.begin(), instance.clip_transform_x.end(),
                             [](float value) { return std::isfinite(value); }) ||
                !std::all_of(instance.clip_transform_y.begin(), instance.clip_transform_y.end(),
                             [](float value) { return std::isfinite(value); }) ||
                !std::all_of(instance.clip_transform_z.begin(), instance.clip_transform_z.end(),
                             [](float value) { return std::isfinite(value); }) ||
                !std::all_of(instance.clip_transform_w.begin(), instance.clip_transform_w.end(),
                             [](float value) { return std::isfinite(value); }) ||
                !std::all_of(instance.normal_transform_x.begin(),
                             instance.normal_transform_x.end(),
                             [](float value) { return std::isfinite(value); }) ||
                !std::all_of(instance.normal_transform_y.begin(),
                             instance.normal_transform_y.end(),
                             [](float value) { return std::isfinite(value); }) ||
                !std::all_of(instance.normal_transform_z.begin(),
                             instance.normal_transform_z.end(),
                             [](float value) { return std::isfinite(value); }) ||
                !std::all_of(instance.world_transform_x.begin(),
                             instance.world_transform_x.end(),
                             [](float value) { return std::isfinite(value); }) ||
                !std::all_of(instance.world_transform_y.begin(),
                             instance.world_transform_y.end(),
                             [](float value) { return std::isfinite(value); }) ||
                !std::all_of(instance.world_transform_z.begin(),
                             instance.world_transform_z.end(),
                             [](float value) { return std::isfinite(value); }) ||
                !std::all_of(instance.world_transform_w.begin(),
                             instance.world_transform_w.end(),
                             [](float value) { return std::isfinite(value); }))
            {
                result.diagnostic = "Render scene contains a non-finite instance transform.";
                return result;
            }
        }

        if (p_data.shadow_cascades.size() > directional_shadow_cascade_count)
        {
            result.diagnostic = "Render scene contains too many directional shadow cascades.";
            return result;
        }
        float previous_split_far = 0.0f;
        for (const RenderShadowCascade& cascade : p_data.shadow_cascades)
        {
            if (!std::all_of(cascade.transform_x.begin(), cascade.transform_x.end(),
                             [](float value) { return std::isfinite(value); }) ||
                !std::all_of(cascade.transform_y.begin(), cascade.transform_y.end(),
                             [](float value) { return std::isfinite(value); }) ||
                !std::all_of(cascade.transform_z.begin(), cascade.transform_z.end(),
                             [](float value) { return std::isfinite(value); }) ||
                !std::all_of(cascade.transform_w.begin(), cascade.transform_w.end(),
                             [](float value) { return std::isfinite(value); }) ||
                !std::isfinite(cascade.split_near) ||
                !std::isfinite(cascade.split_far) ||
                !std::isfinite(cascade.blend_start) ||
                cascade.split_near < 0.0f ||
                cascade.split_far <= cascade.split_near ||
                cascade.blend_start < cascade.split_near ||
                cascade.blend_start > cascade.split_far ||
                cascade.split_near < previous_split_far)
            {
                result.diagnostic = "Render scene contains invalid directional shadow cascade data.";
                return result;
            }
            previous_split_far = cascade.split_far;
        }

        for (const RenderBatch& batch : p_data.batches)
        {
            if (batch.index_count == 0 || batch.index_count % 3 != 0 ||
                batch.vertex_count == 0 || batch.instance_count == 0)
            {
                result.diagnostic = "Render scene batch has an empty or incomplete draw range.";
                return result;
            }
            if (batch.first_index > p_data.indices.size() ||
                batch.index_count > p_data.indices.size() - batch.first_index ||
                batch.base_vertex > p_data.vertices.size() ||
                batch.vertex_count > p_data.vertices.size() - batch.base_vertex ||
                batch.first_instance > p_data.instances.size() ||
                batch.instance_count > p_data.instances.size() - batch.first_instance)
            {
                result.diagnostic = "Render scene batch range is outside its backing buffer.";
                return result;
            }
            const auto index_begin = p_data.indices.begin() + batch.first_index;
            const auto index_end = index_begin + batch.index_count;
            if (std::any_of(index_begin, index_end, [&](std::uint32_t index)
                            { return index >= batch.vertex_count; }))
            {
                result.diagnostic = "Render scene batch index references a missing vertex.";
                return result;
            }
        }

        float previous_transparent_depth = std::numeric_limits<float>::max();
        for (const TransparentRenderDraw& draw : p_data.transparent_draws)
        {
            if (!std::isfinite(draw.view_depth) ||
                draw.batch_index >= p_data.batches.size() ||
                draw.instance_index >= p_data.instances.size() ||
                draw.view_depth > previous_transparent_depth)
            {
                result.diagnostic =
                    "Render scene contains invalid or unsorted transparent draw data.";
                return result;
            }
            const RenderBatch& batch = p_data.batches[draw.batch_index];
            if (draw.instance_index < batch.first_instance ||
                draw.instance_index >= batch.first_instance + batch.instance_count)
            {
                result.diagnostic =
                    "Transparent draw references an instance outside its material batch.";
                return result;
            }
            previous_transparent_depth = draw.view_depth;
        }

        result.valid = true;
        return result;
    }

    RenderSceneValidation validate_directional_lights(
        const std::vector<DirectionalLight>& p_lights)
    {
        RenderSceneValidation result;
        if (p_lights.size() > max_directional_lights)
        {
            result.diagnostic = "Scene exceeds the supported directional light limit.";
            return result;
        }
        std::size_t shadow_caster_count = 0;
        for (const DirectionalLight& light : p_lights)
        {
            if (!light.direction.is_finite() ||
                light.direction.length_squared() <= math::epsilon * math::epsilon ||
                !light.color.is_finite() || light.color.x < 0.0f || light.color.y < 0.0f ||
                light.color.z < 0.0f || !std::isfinite(light.intensity) ||
                light.intensity < 0.0f)
            {
                result.diagnostic =
                    "Directional lights require a finite non-zero direction, non-negative "
                    "finite color, and non-negative finite intensity.";
                return result;
            }
            if (light.casts_shadows &&
                ++shadow_caster_count > max_shadow_casting_directional_lights)
            {
                result.diagnostic =
                    "Only one directional light may cast shadows in this renderer.";
                return result;
            }
        }
        result.valid = true;
        return result;
    }
} // namespace Wesd::rendering
