#pragma once

#include "wednesday/scene/World.hpp"

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace Wesd::assets
{
    struct CpuStaticScene;
}

namespace Wesd::serialization
{
    using StaticSceneAssetLoader = std::function<
        std::shared_ptr<const assets::CpuStaticScene>(const std::filesystem::path&)>;

    std::string serialize_scene(const scene::World& p_world);
    std::unique_ptr<scene::World> deserialize_scene(
        std::string_view p_json,
        const StaticSceneAssetLoader& p_static_scene_loader = {});
    void save_scene_file(const scene::World& p_world, const std::filesystem::path& p_path);
    std::unique_ptr<scene::World> load_scene_file(
        const std::filesystem::path& p_path,
        const StaticSceneAssetLoader& p_static_scene_loader = {});
}
