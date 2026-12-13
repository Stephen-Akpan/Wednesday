#pragma once

#include "wednesday/scene/World.hpp"

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <cstdint>

namespace Wesd::serialization
{
    struct ProjectManifest
    {
        std::string name = "Wednesday Application";
        std::filesystem::path scene_path;
        std::uint32_t window_width = 1280;
        std::uint32_t window_height = 720;
        std::optional<std::filesystem::path> asset_root;
        std::optional<std::string> renderer_backend;
        std::optional<bool> renderer_vsync;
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
    std::filesystem::path resolve_project_asset_root(
        const std::filesystem::path& p_project_path,
        const ProjectManifest& p_project);
    std::unique_ptr<scene::World> load_project_scene(
        const std::filesystem::path& p_project_path);
}
