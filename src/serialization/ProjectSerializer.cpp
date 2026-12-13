#include "wednesday/serialization/ProjectSerializer.hpp"

#include "wednesday/serialization/SceneSerializer.hpp"

#include "SerializationIO.hpp"

#include <nlohmann/json.hpp>

#include <limits>
#include <stdexcept>
#include <string>

namespace Wesd::serialization
{
    namespace
    {
        using Json = nlohmann::json;

        const Json& required_field(const Json& p_object, const char* p_name)
        {
            if (!p_object.is_object())
                throw std::invalid_argument("project document values must be JSON objects");
            const auto field = p_object.find(p_name);
            if (field == p_object.end())
                throw std::invalid_argument(std::string("project is missing required field '") +
                    p_name + "'");
            return *field;
        }

        void validate_relative_path(
            const std::filesystem::path& p_path,
            const char* p_field)
        {
            if (p_path.empty())
                throw std::invalid_argument(
                    std::string("project ") + p_field + " path must not be empty");
            if (p_path.is_absolute() || p_path.has_root_name())
                throw std::invalid_argument(
                    std::string("project ") + p_field +
                    " path must be relative to the manifest");
            for (const auto& component : p_path)
            {
                if (component == "..")
                    throw std::invalid_argument(
                        std::string("project ") + p_field +
                        " path cannot escape the manifest directory");
            }
        }

        std::string read_string(
            const Json& p_object,
            const char* p_field,
            const char* p_description)
        {
            const Json& value = required_field(p_object, p_field);
            if (!value.is_string())
                throw std::invalid_argument(
                    std::string("project ") + p_description + " must be a string");
            return value.get<std::string>();
        }

        std::uint32_t read_positive_uint(
            const Json& p_value,
            const char* p_description)
        {
            std::uint64_t value = 0;
            if (p_value.is_number_unsigned())
                value = p_value.get<std::uint64_t>();
            else if (p_value.is_number_integer())
            {
                const std::int64_t signed_value = p_value.get<std::int64_t>();
                if (signed_value < 0)
                    throw std::invalid_argument(
                        std::string("project ") + p_description + " must be positive");
                value = static_cast<std::uint64_t>(signed_value);
            }
            else
            {
                throw std::invalid_argument(
                    std::string("project ") + p_description + " must be an integer");
            }
            if (value == 0 || value > std::numeric_limits<std::uint32_t>::max())
                throw std::invalid_argument(
                    std::string("project ") + p_description + " must be positive");
            return static_cast<std::uint32_t>(value);
        }

        void validate_manifest(ProjectManifest& r_project)
        {
            if (r_project.name.empty())
                throw std::invalid_argument("project name must not be empty");
            validate_relative_path(r_project.scene_path, "scene");
            if (r_project.asset_root)
                validate_relative_path(*r_project.asset_root, "asset root");
            if (r_project.renderer_backend &&
                *r_project.renderer_backend != "d3d12" &&
                *r_project.renderer_backend != "vulkan")
            {
                throw std::invalid_argument(
                    "project renderer backend must be 'd3d12' or 'vulkan'");
            }
        }
    }

    std::string serialize_project_document(const ProjectManifest& p_project)
    {
        ProjectManifest project = p_project;
        validate_manifest(project);
        Json renderer = Json::object();
        if (project.renderer_backend)
            renderer["backend"] = *project.renderer_backend;
        if (project.renderer_vsync)
            renderer["vsync"] = *project.renderer_vsync;
        Json document{
            { "format", "wednesday.project" },
            { "version", 2 },
            { "name", project.name },
            { "main_scene", project.scene_path.generic_string() },
            { "window", {
                { "width", project.window_width },
                { "height", project.window_height }
            } }
        };
        if (project.asset_root)
            document["asset_root"] = project.asset_root->generic_string();
        if (!renderer.empty())
            document["renderer"] = std::move(renderer);
        return document.dump(2) + "\n";
    }

    std::string serialize_project(const ProjectManifest& p_project)
    {
        return serialize_project_document(p_project);
    }

    ProjectManifest deserialize_project(std::string_view p_json)
    {
        const Json document = detail::parse_json(p_json, "project manifest");
        if (!document.is_object())
            throw std::invalid_argument("project document root must be a JSON object");

        const Json& format = required_field(document, "format");
        if (!format.is_string() || format.get<std::string>() != "wednesday.project")
            throw std::invalid_argument("unrecognized project format");

        const Json& version_field = required_field(document, "version");
        std::uint64_t version = 0;
        if (version_field.is_number_unsigned())
            version = version_field.get<std::uint64_t>();
        else if (version_field.is_number_integer())
        {
            const std::int64_t signed_version = version_field.get<std::int64_t>();
            if (signed_version < 0)
                throw std::invalid_argument("project schema version must be non-negative");
            version = static_cast<std::uint64_t>(signed_version);
        }
        else
            throw std::invalid_argument("project schema version must be an integer");
        if (version != 1 && version != 2)
        {
            throw std::invalid_argument("unsupported project schema version");
        }

        ProjectManifest project;
        if (version == 1)
        {
            project.scene_path =
                std::filesystem::path(read_string(document, "scene", "scene"));
        }
        else
        {
            project.name = read_string(document, "name", "name");
            project.scene_path =
                std::filesystem::path(read_string(document, "main_scene", "main scene"));
            const Json& window = required_field(document, "window");
            if (!window.is_object())
                throw std::invalid_argument("project window must be an object");
            project.window_width = read_positive_uint(
                required_field(window, "width"), "window width");
            project.window_height = read_positive_uint(
                required_field(window, "height"), "window height");

            const auto asset_root = document.find("asset_root");
            if (asset_root != document.end())
            {
                if (!asset_root->is_string())
                    throw std::invalid_argument(
                        "project asset root must be a string");
                project.asset_root =
                    std::filesystem::path(asset_root->get<std::string>());
            }

            const auto renderer = document.find("renderer");
            if (renderer != document.end())
            {
                if (!renderer->is_object())
                    throw std::invalid_argument(
                        "project renderer settings must be an object");
                const auto backend = renderer->find("backend");
                if (backend != renderer->end())
                {
                    if (!backend->is_string())
                        throw std::invalid_argument(
                            "project renderer backend must be a string");
                    project.renderer_backend = backend->get<std::string>();
                }
                const auto vsync = renderer->find("vsync");
                if (vsync != renderer->end())
                {
                    if (!vsync->is_boolean())
                        throw std::invalid_argument(
                            "project renderer vsync must be a boolean");
                    project.renderer_vsync = vsync->get<bool>();
                }
            }
        }
        validate_manifest(project);
        return project;
    }

    void save_project_file(
        const ProjectManifest& p_project,
        const std::filesystem::path& p_path)
    {
        detail::write_text_file(p_path, serialize_project_document(p_project));
    }

    ProjectManifest load_project_file(const std::filesystem::path& p_path)
    {
        try
        {
            return deserialize_project(detail::read_text_file(p_path));
        }
        catch (const std::exception& exception)
        {
            throw std::runtime_error(p_path.string() + ": " + exception.what());
        }
    }

    std::filesystem::path resolve_project_scene_path_document(
        const std::filesystem::path& p_project_path,
        const ProjectManifest& p_project)
    {
        validate_relative_path(p_project.scene_path, "scene");
        return std::filesystem::absolute(p_project_path).parent_path() /
            p_project.scene_path;
    }

    std::filesystem::path resolve_project_scene_path(
        const std::filesystem::path& p_project_path,
        const ProjectManifest& p_project)
    {
        return resolve_project_scene_path_document(p_project_path, p_project);
    }

    std::filesystem::path resolve_project_asset_root_document(
        const std::filesystem::path& p_project_path,
        const ProjectManifest& p_project)
    {
        const std::filesystem::path base =
            std::filesystem::absolute(p_project_path).parent_path();
        if (!p_project.asset_root)
            return base;
        validate_relative_path(*p_project.asset_root, "asset root");
        return base / *p_project.asset_root;
    }

    std::filesystem::path resolve_project_asset_root(
        const std::filesystem::path& p_project_path,
        const ProjectManifest& p_project)
    {
        return resolve_project_asset_root_document(p_project_path, p_project);
    }

    std::unique_ptr<scene::World> load_project_scene(
        const std::filesystem::path& p_project_path)
    {
        const ProjectManifest project = load_project_file(p_project_path);
        return load_scene_file(
            resolve_project_scene_path_document(p_project_path, project));
    }
}
