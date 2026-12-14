#include "wednesday/rendering/RenderFrameAdapter.hpp"

#include <limits>
#include <string>
#include <utility>

namespace Wesd::rendering
{
    namespace
    {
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

        bool add_scene(
            assets::CpuStaticScene& r_destination,
            const StaticMeshInstance& p_instance,
            std::string& r_diagnostic)
        {
            if (!p_instance.scene)
            {
                r_diagnostic = "Render snapshot contains a missing static scene resource.";
                return false;
            }
            if (!p_instance.world_transform.is_finite())
            {
                r_diagnostic = "Render snapshot contains a non-finite mesh transform.";
                return false;
            }

            const assets::CpuStaticScene& source = *p_instance.scene;
            const std::size_t node_offset = r_destination.nodes.size();
            const std::size_t mesh_offset = r_destination.meshes.size();
            const std::size_t material_offset = r_destination.materials.size();
            const std::size_t image_offset = r_destination.images.size();

            if (source.source_bytes >
                std::numeric_limits<std::uint64_t>::max() - r_destination.source_bytes)
            {
                r_diagnostic = "Combined render scene source size overflows its supported range.";
                return false;
            }
            r_destination.source_bytes += source.source_bytes;
            r_destination.warnings.insert(
                r_destination.warnings.end(),
                source.warnings.begin(),
                source.warnings.end());
            r_destination.images.insert(
                r_destination.images.end(),
                source.images.begin(),
                source.images.end());

            for (assets::CpuMaterial material : source.materials)
            {
                for (std::optional<std::size_t>* image_index : {
                         &material.base_color_image,
                         &material.metallic_roughness_image,
                         &material.normal_image
                     })
                {
                    if (*image_index)
                    {
                        if (**image_index >= source.images.size() ||
                            !offset_index(**image_index, image_offset))
                        {
                            r_diagnostic =
                                "Static scene material references an invalid image.";
                            return false;
                        }
                    }
                }
                r_destination.materials.push_back(std::move(material));
            }

            for (assets::CpuMesh mesh : source.meshes)
            {
                if (mesh.material_index)
                {
                    if (*mesh.material_index >= source.materials.size() ||
                        !offset_index(*mesh.material_index, material_offset))
                    {
                        r_diagnostic =
                            "Static scene mesh references an invalid material.";
                        return false;
                    }
                }
                r_destination.meshes.push_back(std::move(mesh));
            }

            if (source.nodes.empty())
            {
                if (!source.root_nodes.empty())
                {
                    r_diagnostic =
                        "Static scene without nodes cannot contain root-node indices.";
                    return false;
                }
                for (std::size_t mesh_index = 0;
                     mesh_index < source.meshes.size();
                     ++mesh_index)
                {
                    assets::CpuSceneNode node;
                    node.name = "render-mesh-" + std::to_string(mesh_index);
                    node.local_transform = p_instance.world_transform;
                    std::size_t adjusted_mesh_index = mesh_index;
                    if (!offset_index(adjusted_mesh_index, mesh_offset))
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

            for (assets::CpuSceneNode node : source.nodes)
            {
                if (node.parent_index != assets::CpuSceneNode::no_parent)
                {
                    if (node.parent_index >= source.nodes.size() ||
                        !offset_index(node.parent_index, node_offset))
                    {
                        r_diagnostic =
                            "Static scene node references an invalid parent.";
                        return false;
                    }
                }
                else
                {
                    node.local_transform =
                        p_instance.world_transform * node.local_transform;
                    if (!node.local_transform.is_finite())
                    {
                        r_diagnostic =
                            "Composed render-scene node transform is non-finite.";
                        return false;
                    }
                }

                for (std::size_t& child_index : node.children)
                {
                    if (child_index >= source.nodes.size() ||
                        !offset_index(child_index, node_offset))
                    {
                        r_diagnostic =
                            "Static scene node references an invalid child.";
                        return false;
                    }
                }
                for (std::size_t& mesh_index : node.meshes)
                {
                    if (mesh_index >= source.meshes.size() ||
                        !offset_index(mesh_index, mesh_offset))
                    {
                        r_diagnostic =
                            "Static scene node references an invalid mesh.";
                        return false;
                    }
                }
                r_destination.nodes.push_back(std::move(node));
            }

            for (std::size_t root_index : source.root_nodes)
            {
                if (root_index >= source.nodes.size() ||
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
    }

    RenderFrameSceneResult compose_static_scene(
        const RenderFrameSnapshot& p_snapshot)
    {
        RenderFrameSceneResult result;
        assets::CpuStaticScene scene;
        for (const StaticMeshInstance& instance : p_snapshot.static_meshes())
        {
            if (!add_scene(scene, instance, result.diagnostic))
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
        std::size_t node_offset = 0;
        std::size_t mesh_offset = 0;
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
            const std::size_t expected_node_count =
                source.nodes.empty() ? source.meshes.size() : source.nodes.size();
            if (node_offset > r_scene.nodes.size() ||
                expected_node_count > r_scene.nodes.size() - node_offset ||
                mesh_offset > r_scene.meshes.size() ||
                source.meshes.size() > r_scene.meshes.size() - mesh_offset)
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
                    if (root_offset >= r_scene.root_nodes.size() ||
                        r_scene.root_nodes[root_offset] != node_offset + mesh_index)
                    {
                        result.diagnostic =
                            "Render snapshot changed the composed root-node layout.";
                        return result;
                    }
                    math::Transform3D& destination =
                        r_scene.nodes[node_offset + mesh_index].local_transform;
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
            mesh_offset += source.meshes.size();
        }

        if (node_offset != r_scene.nodes.size() ||
            mesh_offset != r_scene.meshes.size() ||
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
