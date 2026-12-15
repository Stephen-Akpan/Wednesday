#include "wednesday/rendering/RenderFrameAdapter.hpp"

#include <limits>
#include <string>
#include <unordered_map>
#include <utility>

namespace Wesd::rendering
{
    namespace
    {
        struct SceneAssetOffsets
        {
            std::size_t mesh = 0;
            std::size_t material = 0;
            std::size_t image = 0;
        };

        using SceneAssetOffsetMap =
            std::unordered_map<const assets::CpuStaticScene*, SceneAssetOffsets>;

        bool same_transform(
            const math::Transform3D& p_left,
            const math::Transform3D& p_right)
        {
            return p_left.basis.x_axis == p_right.basis.x_axis &&
                p_left.basis.y_axis == p_right.basis.y_axis &&
                p_left.basis.z_axis == p_right.basis.z_axis &&
                p_left.origin == p_right.origin;
        }

        bool offset_index(std::size_t& r_index, std::size_t p_offset)
        {
            if (r_index > std::numeric_limits<std::size_t>::max() - p_offset)
                return false;
            r_index += p_offset;
            return true;
        }

        bool append_unique_asset(
            assets::CpuStaticScene& r_destination,
            const assets::CpuStaticScene& p_source,
            SceneAssetOffsets& r_offsets,
            std::string& r_diagnostic)
        {
            if (p_source.source_bytes >
                std::numeric_limits<std::uint64_t>::max() -
                    r_destination.source_bytes)
            {
                r_diagnostic =
                    "Combined render scene source size overflows its supported range.";
                return false;
            }

            r_offsets.mesh = r_destination.meshes.size();
            r_offsets.material = r_destination.materials.size();
            r_offsets.image = r_destination.images.size();
            r_destination.source_bytes += p_source.source_bytes;
            r_destination.warnings.insert(
                r_destination.warnings.end(),
                p_source.warnings.begin(),
                p_source.warnings.end());
            r_destination.images.insert(
                r_destination.images.end(),
                p_source.images.begin(),
                p_source.images.end());

            for (assets::CpuMaterial material : p_source.materials)
            {
                for (std::optional<std::size_t>* image_index : {
                         &material.base_color_image,
                         &material.metallic_roughness_image,
                         &material.normal_image
                     })
                {
                    if (*image_index &&
                        (**image_index >= p_source.images.size() ||
                         !offset_index(**image_index, r_offsets.image)))
                    {
                        r_diagnostic =
                            "Static scene material references an invalid image.";
                        return false;
                    }
                }
                r_destination.materials.push_back(std::move(material));
            }

            for (assets::CpuMesh mesh : p_source.meshes)
            {
                if (mesh.material_index &&
                    (*mesh.material_index >= p_source.materials.size() ||
                     !offset_index(*mesh.material_index, r_offsets.material)))
                {
                    r_diagnostic =
                        "Static scene mesh references an invalid material.";
                    return false;
                }
                r_destination.meshes.push_back(std::move(mesh));
            }
            return true;
        }

        bool append_instance_nodes(
            assets::CpuStaticScene& r_destination,
            const assets::CpuStaticScene& p_source,
            const SceneAssetOffsets& p_asset_offsets,
            const math::Transform3D& p_world_transform,
            std::string& r_diagnostic)
        {
            const std::size_t node_offset = r_destination.nodes.size();
            if (p_source.nodes.empty())
            {
                if (!p_source.root_nodes.empty())
                {
                    r_diagnostic =
                        "Static scene without nodes cannot contain root-node indices.";
                    return false;
                }
                for (std::size_t mesh_index = 0;
                     mesh_index < p_source.meshes.size();
                     ++mesh_index)
                {
                    assets::CpuSceneNode node;
                    node.name = "render-mesh-" + std::to_string(mesh_index);
                    node.local_transform = p_world_transform;
                    std::size_t adjusted_mesh_index = mesh_index;
                    if (!offset_index(adjusted_mesh_index, p_asset_offsets.mesh))
                    {
                        r_diagnostic =
                            "Combined render scene mesh index overflows its supported range.";
                        return false;
                    }
                    node.meshes.push_back(adjusted_mesh_index);
                    r_destination.root_nodes.push_back(r_destination.nodes.size());
                    r_destination.nodes.push_back(std::move(node));
                }
                return true;
            }

            for (assets::CpuSceneNode node : p_source.nodes)
            {
                if (node.parent_index != assets::CpuSceneNode::no_parent)
                {
                    if (node.parent_index >= p_source.nodes.size() ||
                        !offset_index(node.parent_index, node_offset))
                    {
                        r_diagnostic =
                            "Static scene node references an invalid parent.";
                        return false;
                    }
                }
                else
                {
                    node.local_transform = p_world_transform * node.local_transform;
                    if (!node.local_transform.is_finite())
                    {
                        r_diagnostic =
                            "Composed render-scene node transform is non-finite.";
                        return false;
                    }
                }

                for (std::size_t& child_index : node.children)
                {
                    if (child_index >= p_source.nodes.size() ||
                        !offset_index(child_index, node_offset))
                    {
                        r_diagnostic =
                            "Static scene node references an invalid child.";
                        return false;
                    }
                }
                for (std::size_t& mesh_index : node.meshes)
                {
                    if (mesh_index >= p_source.meshes.size() ||
                        !offset_index(mesh_index, p_asset_offsets.mesh))
                    {
                        r_diagnostic =
                            "Static scene node references an invalid mesh.";
                        return false;
                    }
                }
                r_destination.nodes.push_back(std::move(node));
            }

            for (std::size_t root_index : p_source.root_nodes)
            {
                if (root_index >= p_source.nodes.size() ||
                    !offset_index(root_index, node_offset))
                {
                    r_diagnostic =
                        "Static scene contains an invalid root-node index.";
                    return false;
                }
                r_destination.root_nodes.push_back(root_index);
            }
            return true;
        }

        bool get_asset_offsets(
            const assets::CpuStaticScene& p_source,
            SceneAssetOffsetMap& r_offsets,
            std::size_t& r_mesh_count,
            SceneAssetOffsets& r_asset_offsets)
        {
            const auto existing = r_offsets.find(&p_source);
            if (existing != r_offsets.end())
            {
                r_asset_offsets = existing->second;
                return true;
            }

            if (r_mesh_count >
                std::numeric_limits<std::size_t>::max() - p_source.meshes.size())
                return false;
            r_asset_offsets.mesh = r_mesh_count;
            r_mesh_count += p_source.meshes.size();
            r_offsets.emplace(&p_source, r_asset_offsets);
            return true;
        }
    } // namespace

    RenderFrameSceneResult compose_static_scene(
        const RenderFrameSnapshot& p_snapshot)
    {
        RenderFrameSceneResult result;
        assets::CpuStaticScene scene;
        SceneAssetOffsetMap asset_offsets;
        for (const StaticMeshInstance& instance : p_snapshot.static_meshes())
        {
            if (!instance.scene)
            {
                result.diagnostic =
                    "Render snapshot contains a missing static scene resource.";
                return result;
            }
            if (!instance.world_transform.is_finite())
            {
                result.diagnostic =
                    "Render snapshot contains a non-finite mesh transform.";
                return result;
            }

            const assets::CpuStaticScene& source = *instance.scene;
            auto asset = asset_offsets.find(&source);
            if (asset == asset_offsets.end())
            {
                SceneAssetOffsets offsets;
                if (!append_unique_asset(scene, source, offsets, result.diagnostic))
                    return result;
                asset = asset_offsets.emplace(&source, offsets).first;
            }
            if (!append_instance_nodes(
                    scene, source, asset->second, instance.world_transform,
                    result.diagnostic))
                return result;
        }
        result.scene = std::move(scene);
        return result;
    }

    RenderFrameUpdateResult update_static_scene_transforms(
        const RenderFrameSnapshot& p_snapshot,
        assets::CpuStaticScene& r_scene)
    {
        RenderFrameUpdateResult result;
        SceneAssetOffsetMap asset_offsets;
        std::size_t unique_mesh_count = 0;
        std::size_t node_offset = 0;
        std::size_t root_offset = 0;

        for (const StaticMeshInstance& instance : p_snapshot.static_meshes())
        {
            if (!instance.scene || !instance.world_transform.is_finite())
            {
                result.diagnostic =
                    "Render snapshot contains an invalid static mesh contribution.";
                return result;
            }

            const assets::CpuStaticScene& source = *instance.scene;
            SceneAssetOffsets offsets;
            if (!get_asset_offsets(
                    source, asset_offsets, unique_mesh_count, offsets))
            {
                result.diagnostic =
                    "Render snapshot combined mesh count exceeds its supported range.";
                return result;
            }
            const std::size_t expected_node_count =
                source.nodes.empty() ? source.meshes.size() : source.nodes.size();
            if (node_offset > r_scene.nodes.size() ||
                expected_node_count > r_scene.nodes.size() - node_offset ||
                offsets.mesh > r_scene.meshes.size() ||
                source.meshes.size() > r_scene.meshes.size() - offsets.mesh)
            {
                result.diagnostic =
                    "Render snapshot changed the composed scene resource layout.";
                return result;
            }

            if (source.nodes.empty())
            {
                if (!source.root_nodes.empty())
                {
                    result.diagnostic =
                        "Static scene without nodes cannot contain root-node indices.";
                    return result;
                }
                for (std::size_t mesh_index = 0;
                     mesh_index < source.meshes.size();
                     ++mesh_index)
                {
                    const std::size_t combined_node = node_offset + mesh_index;
                    const std::size_t combined_mesh = offsets.mesh + mesh_index;
                    if (root_offset >= r_scene.root_nodes.size() ||
                        r_scene.root_nodes[root_offset] != combined_node ||
                        r_scene.nodes[combined_node].meshes !=
                            std::vector<std::size_t>{combined_mesh})
                    {
                        result.diagnostic =
                            "Render snapshot changed the composed root-node layout.";
                        return result;
                    }
                    math::Transform3D& destination =
                        r_scene.nodes[combined_node].local_transform;
                    if (!same_transform(destination, instance.world_transform))
                    {
                        destination = instance.world_transform;
                        result.changed = true;
                    }
                    ++root_offset;
                }
            }
            else
            {
                for (std::size_t source_root : source.root_nodes)
                {
                    if (source_root >= source.nodes.size() ||
                        root_offset >= r_scene.root_nodes.size() ||
                        r_scene.root_nodes[root_offset] != node_offset + source_root)
                    {
                        result.diagnostic =
                            "Render snapshot changed the composed root-node layout.";
                        return result;
                    }
                    const math::Transform3D transform =
                        instance.world_transform *
                        source.nodes[source_root].local_transform;
                    if (!transform.is_finite())
                    {
                        result.diagnostic =
                            "Updated render-scene transform is non-finite.";
                        return result;
                    }
                    math::Transform3D& destination =
                        r_scene.nodes[node_offset + source_root].local_transform;
                    if (!same_transform(destination, transform))
                    {
                        destination = transform;
                        result.changed = true;
                    }
                    ++root_offset;
                }
            }

            node_offset += expected_node_count;
        }

        if (node_offset != r_scene.nodes.size() ||
            unique_mesh_count != r_scene.meshes.size() ||
            root_offset != r_scene.root_nodes.size())
        {
            result.diagnostic =
                "Render snapshot changed the composed scene resource layout.";
            return result;
        }

        result.updated = true;
        return result;
    }
} // namespace Wesd::rendering
