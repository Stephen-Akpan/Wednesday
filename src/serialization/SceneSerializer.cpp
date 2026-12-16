#include "wednesday/serialization/SceneSerializer.hpp"

#include "SerializationIO.hpp"
#include "wednesday/scene/PhysicsNodes.hpp"
#include "wednesday/scene/RenderNodes.hpp"

#include <nlohmann/json.hpp>

#include <cmath>
#include <limits>
#include <stdexcept>
#include <type_traits>
#include <unordered_set>
#include <utility>

namespace Wesd::serialization
{
    namespace
    {
        using Json = nlohmann::json;
        using scene::Node;
        using scene::NodeHandle;
        using scene::PersistentId;
        using scene::World;

        Json encode_vector(const math::Vector3& p_vector)
        {
            return Json::array({ p_vector.x, p_vector.y, p_vector.z });
        }

        const Json& required_field(const Json& p_object, const char* p_name);
        math::Real read_real(const Json& p_value, const std::string& p_field);
        math::Vector3 read_vector(
            const Json& p_value,
            const std::string& p_field);

        const char* encode_motion_type(physics::MotionType p_motion_type)
        {
            switch (p_motion_type)
            {
            case physics::MotionType::Static:
                return "static";
            case physics::MotionType::Kinematic:
                return "kinematic";
            case physics::MotionType::Dynamic:
                return "dynamic";
            }
            throw std::invalid_argument("cannot serialize an invalid physics motion type");
        }

        Json encode_shape(const physics::Shape& p_shape)
        {
            return std::visit([](const auto& shape) -> Json
            {
                using T = std::decay_t<decltype(shape)>;
                if constexpr (std::is_same_v<T, physics::BoxShape>)
                {
                    return {
                        { "type", "box" },
                        { "half_extents", encode_vector(shape.half_extents) }
                    };
                }
                else if constexpr (std::is_same_v<T, physics::SphereShape>)
                {
                    return {
                        { "type", "sphere" },
                        { "radius", shape.radius }
                    };
                }
                else
                {
                    return {
                        { "type", "capsule" },
                        { "half_height", shape.half_height },
                        { "radius", shape.radius }
                    };
                }
            }, p_shape);
        }

        physics::MotionType read_motion_type(const Json& p_value)
        {
            if (!p_value.is_string())
                throw std::invalid_argument("physics motion_type must be a string");
            const std::string value = p_value.get<std::string>();
            if (value == "static")
                return physics::MotionType::Static;
            if (value == "kinematic")
                return physics::MotionType::Kinematic;
            if (value == "dynamic")
                return physics::MotionType::Dynamic;
            throw std::invalid_argument("physics motion_type is not recognized");
        }

        physics::Shape read_shape(const Json& p_value)
        {
            if (!p_value.is_object())
                throw std::invalid_argument("physics shape must be an object");
            const Json& type = required_field(p_value, "type");
            if (!type.is_string())
                throw std::invalid_argument("physics shape type must be a string");
            const std::string shape_type = type.get<std::string>();
            if (shape_type == "box")
            {
                return physics::BoxShape{
                    read_vector(
                        required_field(p_value, "half_extents"),
                        "physics_body.shape.half_extents")
                };
            }
            if (shape_type == "sphere")
            {
                return physics::SphereShape{
                    read_real(
                        required_field(p_value, "radius"),
                        "physics_body.shape.radius")
                };
            }
            if (shape_type == "capsule")
            {
                return physics::CapsuleShape{
                    read_real(
                        required_field(p_value, "half_height"),
                        "physics_body.shape.half_height"),
                    read_real(
                        required_field(p_value, "radius"),
                        "physics_body.shape.radius")
                };
            }
            throw std::invalid_argument("physics shape type is not recognized");
        }

        Json encode_node(const World& p_world, NodeHandle p_handle)
        {
            const Node* node = p_world.try_get(p_handle);
            if (!node)
                throw std::logic_error("cannot serialize a stale scene node");

            const math::Transform3D transform = node->local_transform();
            Json children = Json::array();
            for (const NodeHandle child : node->children())
                children.push_back(encode_node(p_world, child));

            Json encoded{
                { "type", "Node" },
                { "id", node->persistent_id() },
                { "name", node->name() },
                { "transform", {
                    { "basis", Json::array({
                        encode_vector(transform.basis.x_axis),
                        encode_vector(transform.basis.y_axis),
                        encode_vector(transform.basis.z_axis)
                    }) },
                    { "origin", encode_vector(transform.origin) }
                } },
            };

            if (const auto* mesh = dynamic_cast<const scene::StaticMeshNode*>(node))
            {
                if (mesh->asset_path().empty())
                    throw std::invalid_argument(
                        "cannot serialize a static mesh without a project asset path");
                encoded["type"] = "StaticMeshNode";
                encoded["asset"] = mesh->asset_path().generic_string();
            }
            else if (const auto* camera =
                         dynamic_cast<const scene::CameraNode*>(node))
            {
                encoded["type"] = "CameraNode";
                encoded["camera"] = {
                    { "vertical_fov", camera->vertical_fov_radians() },
                    { "near_clip", camera->near_clip() },
                    { "far_clip", camera->far_clip() }
                };
            }
            else if (const auto* light =
                         dynamic_cast<const scene::DirectionalLightNode*>(node))
            {
                encoded["type"] = "DirectionalLightNode";
                encoded["light"] = {
                    { "direction", encode_vector(light->direction()) },
                    { "color", encode_vector(light->color()) },
                    { "intensity", light->intensity() },
                    { "casts_shadows", light->casts_shadows() }
                };
            }
            else if (const auto* body =
                         dynamic_cast<const scene::PhysicsBodyNode*>(node))
            {
                encoded["type"] = "PhysicsBodyNode";
                encoded["physics_body"] = {
                    { "motion_type", encode_motion_type(body->motion_type()) },
                    { "shape", encode_shape(body->shape()) },
                    { "mass", body->mass() }
                };
            }
            encoded["children"] = std::move(children);
            return encoded;
        }

        const Json& required_field(const Json& p_object, const char* p_name)
        {
            if (!p_object.is_object())
                throw std::invalid_argument("scene document values must be JSON objects");
            const auto field = p_object.find(p_name);
            if (field == p_object.end())
                throw std::invalid_argument(std::string("scene is missing required field '") +
                    p_name + "'");
            return *field;
        }

        std::uint64_t read_version(const Json& p_object)
        {
            const Json& version = required_field(p_object, "version");
            if (version.is_number_unsigned())
                return version.get<std::uint64_t>();
            if (!version.is_number_integer())
                throw std::invalid_argument("scene version must be an integer");
            const std::int64_t value = version.get<std::int64_t>();
            if (value < 0)
                throw std::invalid_argument("scene version must be non-negative");
            return static_cast<std::uint64_t>(value);
        }

        math::Real read_real(const Json& p_value, const std::string& p_field)
        {
            if (!p_value.is_number())
                throw std::invalid_argument(p_field + " must be a number");
            const double value = p_value.get<double>();
            if (!std::isfinite(value) ||
                value > std::numeric_limits<math::Real>::max() ||
                value < -std::numeric_limits<math::Real>::max())
            {
                throw std::invalid_argument(p_field + " must be a finite float");
            }
            return static_cast<math::Real>(value);
        }

        math::Vector3 read_vector(const Json& p_value, const std::string& p_field)
        {
            if (!p_value.is_array() || p_value.size() != 3)
                throw std::invalid_argument(p_field + " must contain exactly three numbers");
            return {
                read_real(p_value[0], p_field + "[0]"),
                read_real(p_value[1], p_field + "[1]"),
                read_real(p_value[2], p_field + "[2]")
            };
        }

        math::Transform3D read_transform(const Json& p_node)
        {
            const Json& transform = required_field(p_node, "transform");
            if (!transform.is_object())
                throw std::invalid_argument("node transform must be an object");
            const Json& basis = required_field(transform, "basis");
            if (!basis.is_array() || basis.size() != 3)
                throw std::invalid_argument("node basis must contain exactly three axes");
            return {
                {
                    read_vector(basis[0], "transform.basis[0]"),
                    read_vector(basis[1], "transform.basis[1]"),
                    read_vector(basis[2], "transform.basis[2]")
                },
                read_vector(required_field(transform, "origin"), "transform.origin")
            };
        }

        PersistentId read_id(const Json& p_node)
        {
            const Json& id = required_field(p_node, "id");
            if (id.is_number_unsigned())
            {
                const PersistentId value = id.get<PersistentId>();
                if (value == 0)
                    throw std::invalid_argument("node ID must be greater than zero");
                return value;
            }
            if (!id.is_number_integer())
                throw std::invalid_argument("node ID must be an unsigned integer");
            const std::int64_t value = id.get<std::int64_t>();
            if (value <= 0)
                throw std::invalid_argument("node ID must be greater than zero");
            return static_cast<PersistentId>(value);
        }

        std::string read_node_type(const Json& p_node)
        {
            const Json& type = required_field(p_node, "type");
            if (!type.is_string())
                throw std::invalid_argument("scene node type must be a string");
            return type.get<std::string>();
        }

        NodeHandle decode_node(
            World& r_world,
            NodeHandle p_parent,
            const Json& p_node_json,
            bool p_is_root,
            std::unordered_set<PersistentId>& r_ids,
            const StaticSceneAssetLoader& p_static_scene_loader)
        {
            if (!p_node_json.is_object())
                throw std::invalid_argument("each scene node must be a JSON object");
            const std::string type = read_node_type(p_node_json);

            const PersistentId id = read_id(p_node_json);
            if (!r_ids.insert(id).second)
                throw std::invalid_argument("scene contains duplicate persistent node IDs");
            if (p_is_root && id != 1)
                throw std::invalid_argument("scene root must use persistent ID 1");
            if (!p_is_root && id == 1)
                throw std::invalid_argument("persistent node ID 1 is reserved for the root");

            const Json& name = required_field(p_node_json, "name");
            if (!name.is_string())
                throw std::invalid_argument("node name must be a string");
            if (p_is_root && name.get<std::string>() != "root")
                throw std::invalid_argument("scene root name must be 'root'");
            const math::Transform3D transform = read_transform(p_node_json);
            if (!transform.is_finite())
                throw std::invalid_argument("node transform contains non-finite values");

            NodeHandle handle = p_parent;
            if (p_is_root)
            {
                if (type != "Node")
                    throw std::invalid_argument(
                        "scene root must use the built-in Node type");
                handle = r_world.root();
                r_world.try_get(handle)->set_local_transform(transform);
            }
            else
            {
                std::unique_ptr<Node> node;
                if (type == "Node")
                {
                    node = std::make_unique<Node>(name.get<std::string>());
                }
                else if (type == "StaticMeshNode")
                {
                    const Json& asset = required_field(p_node_json, "asset");
                    if (!asset.is_string())
                        throw std::invalid_argument(
                            "static mesh asset path must be a string");
                    const std::filesystem::path asset_path(
                        asset.get<std::string>());
                    if (asset_path.empty() || asset_path.is_absolute() ||
                        asset_path.has_root_path())
                    {
                        throw std::invalid_argument(
                            "static mesh asset path must be project-relative");
                    }
                    for (const auto& component : asset_path)
                    {
                        if (component == "..")
                            throw std::invalid_argument(
                                "static mesh asset path cannot escape the asset root");
                    }
                    if (!p_static_scene_loader)
                        throw std::invalid_argument(
                            "scene static mesh requires a configured asset loader");
                    std::shared_ptr<const assets::CpuStaticScene> scene_asset =
                        p_static_scene_loader(asset_path);
                    if (!scene_asset)
                        throw std::runtime_error(
                            "static mesh asset loader returned an empty resource");
                    node = std::make_unique<scene::StaticMeshNode>(
                        name.get<std::string>(), asset_path, std::move(scene_asset));
                }
                else if (type == "CameraNode")
                {
                    const Json& camera = required_field(p_node_json, "camera");
                    if (!camera.is_object())
                        throw std::invalid_argument(
                            "camera node settings must be an object");
                    auto camera_node =
                        std::make_unique<scene::CameraNode>(name.get<std::string>());
                    camera_node->set_perspective(
                        read_real(required_field(camera, "vertical_fov"),
                                  "camera.vertical_fov"),
                        read_real(required_field(camera, "near_clip"),
                                  "camera.near_clip"),
                        read_real(required_field(camera, "far_clip"),
                                  "camera.far_clip"));
                    node = std::move(camera_node);
                }
                else if (type == "DirectionalLightNode")
                {
                    const Json& light = required_field(p_node_json, "light");
                    if (!light.is_object())
                        throw std::invalid_argument(
                            "directional light settings must be an object");
                    const Json& casts_shadows =
                        required_field(light, "casts_shadows");
                    if (!casts_shadows.is_boolean())
                        throw std::invalid_argument(
                            "directional light casts_shadows must be a boolean");
                    auto light_node =
                        std::make_unique<scene::DirectionalLightNode>(
                            name.get<std::string>(),
                            read_vector(required_field(light, "direction"),
                                        "light.direction"),
                            read_vector(required_field(light, "color"),
                                        "light.color"),
                            read_real(required_field(light, "intensity"),
                                      "light.intensity"),
                            casts_shadows.get<bool>());
                    node = std::move(light_node);
                }
                else if (type == "PhysicsBodyNode")
                {
                    const Json& body =
                        required_field(p_node_json, "physics_body");
                    if (!body.is_object())
                        throw std::invalid_argument(
                            "physics_body settings must be an object");
                    auto body_node =
                        std::make_unique<scene::PhysicsBodyNode>(
                            name.get<std::string>());
                    body_node->set_motion_type(read_motion_type(
                        required_field(body, "motion_type")));
                    body_node->set_shape(read_shape(
                        required_field(body, "shape")));
                    body_node->set_mass(read_real(
                        required_field(body, "mass"),
                        "physics_body.mass"));
                    node = std::move(body_node);
                }
                else
                {
                    throw std::invalid_argument("scene contains an unknown node type");
                }
                node->set_local_transform(transform);
                handle = r_world.add_child(
                    p_parent, std::move(node), id);
            }

            const Json& children = required_field(p_node_json, "children");
            if (!children.is_array())
                throw std::invalid_argument("node children must be an array");
            for (const Json& child : children)
                decode_node(
                    r_world, handle, child, false, r_ids,
                    p_static_scene_loader);
            return handle;
        }
    }

    std::string serialize_scene(const scene::World& p_world)
    {
        return Json{
            { "format", "wednesday.scene" },
            { "version", 1 },
            { "root", encode_node(p_world, p_world.root()) }
        }.dump(2) + "\n";
    }

    std::unique_ptr<scene::World> deserialize_scene(
        std::string_view p_json,
        const StaticSceneAssetLoader& p_static_scene_loader)
    {
        const Json document = detail::parse_json(p_json, "scene");
        if (!document.is_object())
            throw std::invalid_argument("scene document root must be a JSON object");
        const Json& format = required_field(document, "format");
        if (!format.is_string() || format.get<std::string>() != "wednesday.scene")
            throw std::invalid_argument("unrecognized scene format");
        if (read_version(document) != 1)
            throw std::invalid_argument("unsupported scene schema version");

        std::unique_ptr<scene::World> world = std::make_unique<scene::World>();
        std::unordered_set<PersistentId> ids;
        decode_node(
            *world, {}, required_field(document, "root"), true, ids,
            p_static_scene_loader);
        return world;
    }

    void save_scene_file(const scene::World& p_world, const std::filesystem::path& p_path)
    {
        detail::write_text_file(p_path, serialize_scene(p_world));
    }

    std::unique_ptr<scene::World> load_scene_file(
        const std::filesystem::path& p_path,
        const StaticSceneAssetLoader& p_static_scene_loader)
    {
        try
        {
            return deserialize_scene(
                detail::read_text_file(p_path), p_static_scene_loader);
        }
        catch (const std::exception& exception)
        {
            throw std::runtime_error(p_path.string() + ": " + exception.what());
        }
    }
}
