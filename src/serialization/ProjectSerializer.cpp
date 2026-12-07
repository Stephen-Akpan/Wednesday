#include "wednesday/serialization/ProjectSerializer.hpp"

#include "wednesday/serialization/SceneSerializer.hpp"

#include "SerializationIO.hpp"

#include <nlohmann/json.hpp>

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

        void validate_scene_path(const std::filesystem::path& p_path)
        {
            if (p_path.empty())
                throw std::invalid_argument("project scene path must not be empty");
            if (p_path.is_absolute() || p_path.has_root_name())
                throw std::invalid_argument("project scene path must be relative to the manifest");
        }
    }

    std::string serialize_project(const ProjectManifest& p_project)
    {
        validate_scene_path(p_project.scene_path);
        return Json{
            { "format", "wednesday.project" },
            { "version", 1 },
            { "scene", p_project.scene_path.generic_string() }
        }.dump(2) + "\n";
    }

    ProjectManifest deserialize_project(std::string_view p_json)
    {
        const Json document = detail::parse_json(p_json, "project manifest");
        if (!document.is_object())
            throw std::invalid_argument("project document root must be a JSON object");

        const Json& format = required_field(document, "format");
        if (!format.is_string() || format.get<std::string>() != "wednesday.project")
            throw std::invalid_argument("unrecognized project format");

        const Json& version = required_field(document, "version");
        const bool supported_version =
            (version.is_number_unsigned() && version.get<std::uint64_t>() == 1) ||
            (version.is_number_integer() && !version.is_number_unsigned() &&
                version.get<std::int64_t>() == 1);
        if (!supported_version)
        {
            throw std::invalid_argument("unsupported project schema version");
        }

        const Json& scene = required_field(document, "scene");
        if (!scene.is_string())
            throw std::invalid_argument("project scene path must be a string");
        ProjectManifest project{ std::filesystem::path(scene.get<std::string>()) };
        validate_scene_path(project.scene_path);
        return project;
    }

    void save_project_file(
        const ProjectManifest& p_project,
        const std::filesystem::path& p_path)
    {
        detail::write_text_file(p_path, serialize_project(p_project));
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

    std::filesystem::path resolve_project_scene_path(
        const std::filesystem::path& p_project_path,
        const ProjectManifest& p_project)
    {
        validate_scene_path(p_project.scene_path);
        return std::filesystem::absolute(p_project_path).parent_path() /
            p_project.scene_path;
    }

    std::unique_ptr<scene::World> load_project_scene(
        const std::filesystem::path& p_project_path)
    {
        const ProjectManifest project = load_project_file(p_project_path);
        return load_scene_file(resolve_project_scene_path(p_project_path, project));
    }
}
