#pragma once

#include "wednesday/scene/World.hpp"

#include <filesystem>
#include <memory>
#include <string>
#include <string_view>

namespace Wesd::serialization
{
    struct ProjectManifest
    {
        std::filesystem::path scene_path;
    };

    std::string serialize_project(const ProjectManifest& p_project);
    ProjectManifest deserialize_project(std::string_view p_json);
    void save_project_file(
        const ProjectManifest& p_project,
        const std::filesystem::path& p_path);
    ProjectManifest load_project_file(const std::filesystem::path& p_path);
    std::filesystem::path resolve_project_scene_path(
        const std::filesystem::path& p_project_path,
        const ProjectManifest& p_project);
    std::unique_ptr<scene::World> load_project_scene(
        const std::filesystem::path& p_project_path);
}
