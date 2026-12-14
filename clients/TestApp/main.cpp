#include "wednesday/assets/AssetPipeline.hpp"
#include "wednesday/assets/GltfStaticSceneImporter.hpp"
#include "wednesday/application/ApplicationHost.hpp"
#include "wednesday/application/Project.hpp"
#include "wednesday/core/EngineContext.hpp"
#include "wednesday/math/Scalar.hpp"
#include "wednesday/rendering/RenderingManager.hpp"
#include "wednesday/rendering/FreeLookCameraController.hpp"
#include "wednesday/scene/RenderNodes.hpp"
#include "wednesday/rendering/RenderWorld.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace
{
    constexpr int usage_error = 2;
    struct AppOptions
    {
        Wesd::rendering::InteractiveSceneOptions renderer;
        std::optional<std::size_t> frame_limit;
        std::filesystem::path scene_path;
        std::filesystem::path shadow_capture_directory;
        bool shadow_test_scene = false;
        bool verify_shadow_output = false;
        bool verify_alpha_output = false;
        bool verify_normal_output = false;
        bool verify_sponza_output = false;
    };

    class TestAppRendererError final : public std::runtime_error
    {
    public:
        TestAppRendererError(
            Wesd::rendering::RendererStatus p_status,
            std::string p_diagnostic)
            : std::runtime_error(std::move(p_diagnostic)),
              m_status(p_status)
        {
        }

        Wesd::rendering::RendererStatus status() const noexcept
        {
            return m_status;
        }

    private:
        Wesd::rendering::RendererStatus m_status;
    };

    struct PixelRegion
    {
        std::uint64_t count = 0;
        std::uint32_t min_x = std::numeric_limits<std::uint32_t>::max();
        std::uint32_t min_y = std::numeric_limits<std::uint32_t>::max();
        std::uint32_t max_x = 0;
        std::uint32_t max_y = 0;

        void include(std::uint32_t p_x, std::uint32_t p_y)
        {
            ++count;
            min_x = std::min(min_x, p_x);
            min_y = std::min(min_y, p_y);
            max_x = std::max(max_x, p_x);
            max_y = std::max(max_y, p_y);
        }

        std::uint32_t width() const { return count == 0 ? 0 : max_x - min_x + 1; }
        std::uint32_t height() const { return count == 0 ? 0 : max_y - min_y + 1; }
    };

    std::uint16_t bmp_u16(const std::array<std::uint8_t, 54>& p_header,
                          std::size_t p_offset)
    {
        return static_cast<std::uint16_t>(p_header[p_offset]) |
               static_cast<std::uint16_t>(p_header[p_offset + 1] << 8);
    }

    std::uint32_t bmp_u32(const std::array<std::uint8_t, 54>& p_header,
                          std::size_t p_offset)
    {
        return static_cast<std::uint32_t>(p_header[p_offset]) |
               (static_cast<std::uint32_t>(p_header[p_offset + 1]) << 8) |
               (static_cast<std::uint32_t>(p_header[p_offset + 2]) << 16) |
               (static_cast<std::uint32_t>(p_header[p_offset + 3]) << 24);
    }

    template <typename PixelVisitor>
    bool visit_bmp_pixels(const std::filesystem::path& p_path, PixelVisitor&& p_visit,
                          std::string& r_diagnostic)
    {
        std::ifstream input(p_path, std::ios::binary);
        if (!input)
        {
            r_diagnostic = "Failed to open captured image '" + p_path.string() + "'.";
            return false;
        }

        std::array<std::uint8_t, 54> header{};
        input.read(reinterpret_cast<char*>(header.data()),
                   static_cast<std::streamsize>(header.size()));
        if (input.gcount() != static_cast<std::streamsize>(header.size()) ||
            header[0] != 'B' || header[1] != 'M')
        {
            r_diagnostic = "Captured image '" + p_path.string() +
                           "' has an invalid BMP header.";
            return false;
        }

        const std::uint32_t pixel_offset = bmp_u32(header, 10);
        const std::uint32_t dib_size = bmp_u32(header, 14);
        const std::uint32_t width = bmp_u32(header, 18);
        const std::uint32_t height = bmp_u32(header, 22);
        if (dib_size < 40 || pixel_offset < 14ull + dib_size || width == 0 || height == 0 ||
            width > 8192 || height > 8192 || bmp_u16(header, 26) != 1 ||
            bmp_u16(header, 28) != 24 || bmp_u32(header, 30) != 0)
        {
            r_diagnostic = "Captured image '" + p_path.string() +
                           "' has an unsupported BMP layout.";
            return false;
        }

        const std::uint64_t row_stride =
            (static_cast<std::uint64_t>(width) * 3 + 3) & ~std::uint64_t{3};
        const std::uint64_t image_size = row_stride * height;
        constexpr std::uint64_t maximum_capture_size = 256ull * 1024 * 1024;
        std::error_code file_error;
        const std::uintmax_t file_size = std::filesystem::file_size(p_path, file_error);
        if (file_error || image_size > maximum_capture_size ||
            static_cast<std::uint64_t>(pixel_offset) + image_size > file_size)
        {
            r_diagnostic = "Captured image '" + p_path.string() +
                           "' is truncated or exceeds the supported size.";
            return false;
        }

        input.seekg(static_cast<std::streamoff>(pixel_offset));
        std::vector<std::uint8_t> row(static_cast<std::size_t>(row_stride));
        for (std::uint32_t y = 0; y < height; ++y)
        {
            input.read(reinterpret_cast<char*>(row.data()),
                       static_cast<std::streamsize>(row.size()));
            if (input.gcount() != static_cast<std::streamsize>(row.size()))
            {
                r_diagnostic = "Failed to read captured image '" + p_path.string() + "'.";
                return false;
            }
            for (std::uint32_t x = 0; x < width; ++x)
            {
                const std::size_t pixel_offset_in_row = static_cast<std::size_t>(x) * 3;
                p_visit(x, y, row[pixel_offset_in_row + 2], row[pixel_offset_in_row + 1],
                        row[pixel_offset_in_row]);
            }
        }
        return true;
    }

    bool verify_shadow_test_output(const std::filesystem::path& p_directory,
                                   std::string& r_diagnostic)
    {
        PixelRegion depth_coverage;
        if (!visit_bmp_pixels(
                p_directory / "shadow-map.bmp",
                [&depth_coverage](std::uint32_t p_x, std::uint32_t p_y, std::uint8_t p_red,
                                  std::uint8_t, std::uint8_t)
                {
                    if (p_red > 8)
                        depth_coverage.include(p_x, p_y);
                },
                r_diagnostic))
            return false;

        constexpr std::uint64_t minimum_depth_pixels = 300000;
        constexpr std::uint32_t minimum_depth_extent = 800;
        if (depth_coverage.count < minimum_depth_pixels ||
            depth_coverage.width() < minimum_depth_extent ||
            depth_coverage.height() < minimum_depth_extent)
        {
            r_diagnostic = "Shadow map coverage check failed: found " +
                           std::to_string(depth_coverage.count) + " depth pixels in a " +
                           std::to_string(depth_coverage.width()) + "x" +
                           std::to_string(depth_coverage.height()) +
                           " footprint; expected at least 300000 pixels and an 800x800 footprint.";
            return false;
        }

        PixelRegion floor_pixels;
        PixelRegion cube_pixels;
        PixelRegion shadow_pixels;
        if (!visit_bmp_pixels(
                p_directory / "final-render.bmp",
                [&floor_pixels, &cube_pixels, &shadow_pixels](
                    std::uint32_t p_x, std::uint32_t p_y, std::uint8_t p_red,
                    std::uint8_t p_green, std::uint8_t p_blue)
                {
                    const std::uint8_t minimum =
                        std::min({p_red, p_green, p_blue});
                    const std::uint8_t maximum =
                        std::max({p_red, p_green, p_blue});
                    if (minimum >= 150 && maximum - minimum <= 30)
                        floor_pixels.include(p_x, p_y);
                    if (p_red > p_green + 15 && p_green > p_blue + 8 && p_red > 80)
                        cube_pixels.include(p_x, p_y);
                    if (minimum >= 60 && maximum <= 145 && maximum - minimum <= 15)
                        shadow_pixels.include(p_x, p_y);
                },
                r_diagnostic))
            return false;

        constexpr std::uint64_t minimum_floor_pixels = 100000;
        constexpr std::uint64_t minimum_cube_pixels = 5000;
        constexpr std::uint64_t minimum_shadow_pixels = 100;
        constexpr std::uint64_t maximum_shadow_pixels = 5000;
        constexpr std::uint32_t maximum_shadow_extent = 200;
        if (floor_pixels.count < minimum_floor_pixels ||
            cube_pixels.count < minimum_cube_pixels ||
            shadow_pixels.count < minimum_shadow_pixels ||
            shadow_pixels.count > maximum_shadow_pixels ||
            shadow_pixels.width() > maximum_shadow_extent ||
            shadow_pixels.height() > maximum_shadow_extent)
        {
            r_diagnostic = "Final render check failed: floor_pixels=" +
                           std::to_string(floor_pixels.count) + ", cube_pixels=" +
                           std::to_string(cube_pixels.count) + ", shadow_pixels=" +
                           std::to_string(shadow_pixels.count) + ", shadow_extent=" +
                           std::to_string(shadow_pixels.width()) + "x" +
                           std::to_string(shadow_pixels.height()) + ".";
            return false;
        }
        return true;
    }

    bool verify_alpha_blended_output(const std::filesystem::path& p_directory,
                                     std::string& r_diagnostic)
    {
        std::uint64_t blended_pixels = 0;
        if (!visit_bmp_pixels(
                p_directory / "final-render.bmp",
                [&blended_pixels](std::uint32_t, std::uint32_t, std::uint8_t p_red,
                                  std::uint8_t p_green, std::uint8_t p_blue)
                {
                    if (p_red >= 125 && p_red <= 160 &&
                        p_green >= 95 && p_green <= 130 &&
                        p_blue >= 90 && p_blue <= 125)
                        ++blended_pixels;
                },
                r_diagnostic))
            return false;
        if (blended_pixels < 500)
        {
            r_diagnostic =
                "Alpha blend check found only " + std::to_string(blended_pixels) +
                " intermediate-color pixels; expected at least 500.";
            return false;
        }
        return true;
    }

    bool verify_normal_mapped_output(const std::filesystem::path& p_directory,
                                     std::string& r_diagnostic)
    {
        std::uint64_t lit_pixels = 0;
        if (!visit_bmp_pixels(
                p_directory / "final-render.bmp",
                [&lit_pixels](std::uint32_t, std::uint32_t, std::uint8_t p_red,
                              std::uint8_t p_green, std::uint8_t p_blue)
                {
                    if (p_red >= 100 && p_green >= 100 && p_blue >= 100)
                        ++lit_pixels;
                },
                r_diagnostic))
            return false;
        if (lit_pixels < 200)
        {
            r_diagnostic =
                "Normal-map check found only " + std::to_string(lit_pixels) +
                " bright pixels; expected at least 200.";
            return false;
        }
        return true;
    }

    bool verify_sponza_output(const std::filesystem::path& p_directory,
                              std::string& r_diagnostic)
    {
        std::uint64_t distinct_colors = 0;
        std::uint64_t mid_tone_pixels = 0;
        std::uint64_t neutral_pixels = 0;
        std::uint64_t warm_pixels = 0;
        std::uint64_t cool_pixels = 0;
        std::array<std::uint8_t, 4096> seen_colors{};
        if (!visit_bmp_pixels(
                p_directory / "final-render.bmp",
                [&](std::uint32_t, std::uint32_t, std::uint8_t p_red,
                    std::uint8_t p_green, std::uint8_t p_blue)
                {
                    const std::uint8_t quantized_red = p_red >> 3;
                    const std::uint8_t quantized_green = p_green >> 3;
                    const std::uint8_t quantized_blue = p_blue >> 3;
                    const std::size_t color_key =
                        (static_cast<std::size_t>(quantized_red) << 10) |
                        (static_cast<std::size_t>(quantized_green) << 5) |
                        static_cast<std::size_t>(quantized_blue);
                    const std::uint8_t color_bit = static_cast<std::uint8_t>(
                        1u << (color_key & 7u));
                    const std::size_t bucket = color_key >> 3;
                    if ((seen_colors[bucket] & color_bit) == 0)
                    {
                        seen_colors[bucket] |= color_bit;
                        ++distinct_colors;
                    }
                    const std::uint8_t maximum =
                        std::max({p_red, p_green, p_blue});
                    const std::uint8_t minimum =
                        std::min({p_red, p_green, p_blue});
                    if (maximum >= 60 && maximum < 150)
                        ++mid_tone_pixels;
                    if (maximum - minimum <= 12)
                        ++neutral_pixels;
                    if (p_red > p_green + 12 && p_green > p_blue + 5)
                        ++warm_pixels;
                    if (p_blue > p_red + 12 && p_blue > p_green + 5)
                        ++cool_pixels;
                },
                r_diagnostic))
            return false;

        PixelRegion shadow_coverage;
        if (!visit_bmp_pixels(
                p_directory / "shadow-map.bmp",
                [&shadow_coverage](std::uint32_t p_x, std::uint32_t p_y,
                                   std::uint8_t p_red, std::uint8_t,
                                   std::uint8_t)
                {
                    if (p_red > 8)
                        shadow_coverage.include(p_x, p_y);
                },
                r_diagnostic))
            return false;

        constexpr std::uint64_t minimum_distinct_colors = 1000;
        constexpr std::uint64_t minimum_mid_tones = 800000;
        constexpr std::uint64_t minimum_neutral_pixels = 350000;
        constexpr std::uint64_t minimum_warm_pixels = 15000;
        constexpr std::uint64_t minimum_cool_pixels = 80000;
        constexpr std::uint64_t minimum_shadow_pixels = 1500000;
        constexpr std::uint32_t minimum_shadow_extent = 1300;
        if (distinct_colors < minimum_distinct_colors ||
            mid_tone_pixels < minimum_mid_tones ||
            neutral_pixels < minimum_neutral_pixels ||
            warm_pixels < minimum_warm_pixels ||
            cool_pixels < minimum_cool_pixels ||
            shadow_coverage.count < minimum_shadow_pixels ||
            shadow_coverage.width() < minimum_shadow_extent ||
            shadow_coverage.height() < minimum_shadow_extent)
        {
            r_diagnostic =
                "Sponza output check failed: distinct_colors=" +
                std::to_string(distinct_colors) + ", mid_tones=" +
                std::to_string(mid_tone_pixels) + ", neutral=" +
                std::to_string(neutral_pixels) + ", warm=" +
                std::to_string(warm_pixels) + ", cool=" +
                std::to_string(cool_pixels) + ", shadow_pixels=" +
                std::to_string(shadow_coverage.count) + ", shadow_extent=" +
                std::to_string(shadow_coverage.width()) + "x" +
                std::to_string(shadow_coverage.height()) + ".";
            return false;
        }
        return true;
    }

    void append_quad(Wesd::assets::CpuMesh& r_mesh,
                     const std::array<Wesd::math::Vector3, 4>& p_positions,
                     Wesd::math::Vector3 p_normal)
    {
        const auto first_vertex = static_cast<std::uint32_t>(r_mesh.vertices.size());
        constexpr std::array<Wesd::math::Vector2, 4> tex_coords{
            Wesd::math::Vector2{0.0f, 0.0f}, Wesd::math::Vector2{0.0f, 1.0f},
            Wesd::math::Vector2{1.0f, 1.0f}, Wesd::math::Vector2{1.0f, 0.0f}};
        for (std::size_t index = 0; index < p_positions.size(); ++index)
            r_mesh.vertices.push_back({p_positions[index], p_normal, tex_coords[index]});
        r_mesh.indices.insert(r_mesh.indices.end(),
                              {first_vertex, first_vertex + 1, first_vertex + 2,
                               first_vertex, first_vertex + 2, first_vertex + 3});
    }

    Wesd::assets::CpuStaticScene make_shadow_test_scene()
    {
        using Wesd::assets::CpuMaterial;
        using Wesd::assets::CpuMesh;
        using Wesd::math::Vector3;

        Wesd::assets::CpuStaticScene scene;
        CpuMesh floor;
        floor.name = "shadow-test-floor";
        floor.material_index = 0;
        append_quad(floor,
                    {Vector3{-6.0f, 0.0f, -6.0f}, Vector3{-6.0f, 0.0f, 6.0f},
                     Vector3{6.0f, 0.0f, 6.0f}, Vector3{6.0f, 0.0f, -6.0f}},
                    {0.0f, 1.0f, 0.0f});
        scene.meshes.push_back(std::move(floor));

        CpuMesh cube;
        cube.name = "shadow-test-cube";
        cube.material_index = 1;
        append_quad(cube,
                    {Vector3{1.0f, -1.0f, -1.0f}, Vector3{1.0f, 1.0f, -1.0f},
                     Vector3{1.0f, 1.0f, 1.0f}, Vector3{1.0f, -1.0f, 1.0f}},
                    {1.0f, 0.0f, 0.0f});
        append_quad(cube,
                    {Vector3{-1.0f, -1.0f, 1.0f}, Vector3{-1.0f, 1.0f, 1.0f},
                     Vector3{-1.0f, 1.0f, -1.0f}, Vector3{-1.0f, -1.0f, -1.0f}},
                    {-1.0f, 0.0f, 0.0f});
        append_quad(cube,
                    {Vector3{-1.0f, 1.0f, -1.0f}, Vector3{-1.0f, 1.0f, 1.0f},
                     Vector3{1.0f, 1.0f, 1.0f}, Vector3{1.0f, 1.0f, -1.0f}},
                    {0.0f, 1.0f, 0.0f});
        append_quad(cube,
                    {Vector3{-1.0f, -1.0f, 1.0f}, Vector3{-1.0f, -1.0f, -1.0f},
                     Vector3{1.0f, -1.0f, -1.0f}, Vector3{1.0f, -1.0f, 1.0f}},
                    {0.0f, -1.0f, 0.0f});
        append_quad(cube,
                    {Vector3{-1.0f, -1.0f, 1.0f}, Vector3{1.0f, -1.0f, 1.0f},
                     Vector3{1.0f, 1.0f, 1.0f}, Vector3{-1.0f, 1.0f, 1.0f}},
                    {0.0f, 0.0f, 1.0f});
        append_quad(cube,
                    {Vector3{1.0f, -1.0f, -1.0f}, Vector3{-1.0f, -1.0f, -1.0f},
                     Vector3{-1.0f, 1.0f, -1.0f}, Vector3{1.0f, 1.0f, -1.0f}},
                    {0.0f, 0.0f, -1.0f});
        scene.meshes.push_back(std::move(cube));

        CpuMaterial floor_material;
        floor_material.name = "shadow-test-floor-material";
        floor_material.base_color = {0.72f, 0.72f, 0.72f, 1.0f};
        floor_material.metallic = 0.0f;
        floor_material.roughness = 0.9f;
        scene.materials.push_back(floor_material);

        CpuMaterial cube_material;
        cube_material.name = "shadow-test-cube-material";
        cube_material.base_color = {0.8f, 0.22f, 0.08f, 1.0f};
        cube_material.metallic = 0.0f;
        cube_material.roughness = 0.65f;
        scene.materials.push_back(cube_material);

        Wesd::assets::CpuSceneNode floor_node;
        floor_node.name = "shadow-test-floor";
        floor_node.meshes = {0};
        scene.nodes.push_back(floor_node);
        scene.root_nodes.push_back(0);

        Wesd::assets::CpuSceneNode cube_node;
        cube_node.name = "shadow-test-cube";
        cube_node.local_transform.origin = {0.0f, 1.0f, 0.0f};
        cube_node.meshes = {1};
        scene.nodes.push_back(cube_node);
        scene.root_nodes.push_back(1);
        return scene;
    }

    std::optional<Wesd::assets::AssetError> import_scene(
        Wesd::EngineContext& p_engine,
        const std::filesystem::path& p_scene_path,
        Wesd::assets::CpuStaticScene& r_scene);

    class TestProject final : public Wesd::Project
    {
    public:
        TestProject(
            Wesd::EngineContext& p_engine,
            Wesd::ProjectConfig p_config,
            std::filesystem::path p_scene_path,
            std::optional<std::size_t> p_frame_limit,
            bool p_shadow_test_scene,
            bool p_environment_map,
            bool p_verify_normal_output,
            Wesd::rendering::InteractiveSceneOptions p_renderer_options,
            Wesd::rendering::RendererResult& r_renderer_result)
            : Wesd::Project(std::move(p_config)),
              m_engine(p_engine),
              m_scene_path(std::move(p_scene_path)),
              m_frame_limit(p_frame_limit),
              m_shadow_test_scene(p_shadow_test_scene),
              m_environment_map(p_environment_map),
              m_verify_normal_output(p_verify_normal_output),
              m_renderer_options(std::move(p_renderer_options)),
              m_renderer_result(r_renderer_result)
        {
        }

        void initialise() override
        {
            Wesd::assets::CpuStaticScene scene;
            if (m_shadow_test_scene)
            {
                scene = make_shadow_test_scene();
            }
            else
            {
                const std::optional<Wesd::assets::AssetError> import_error =
                    import_scene(m_engine, m_scene_path, scene);
                if (import_error)
                {
                    throw std::runtime_error(
                        "Scene import failed [" +
                        std::to_string(static_cast<int>(import_error->code)) +
                        "] " + import_error->source_path.string() + " (" +
                        import_error->stage + "): " + import_error->message);
                }
            }

            if (m_shadow_test_scene && m_environment_map)
            {
                Wesd::assets::CpuMaterial& reflective_cube = scene.materials.at(1);
                reflective_cube.metallic = 1.0f;
                reflective_cube.roughness = 0.2f;
            }
            if (m_verify_normal_output)
            {
                for (Wesd::assets::CpuMaterial& material : scene.materials)
                {
                    if (!material.normal_image)
                        continue;
                    material.base_color = {1.0f, 1.0f, 1.0f, 1.0f};
                    material.metallic = 0.0f;
                }
            }

            std::shared_ptr<const Wesd::assets::CpuStaticScene> scene_resource =
                std::make_shared<Wesd::assets::CpuStaticScene>(std::move(scene));
            auto world = std::make_unique<Wesd::scene::World>();
            world->add_child(
                world->root(),
                std::make_unique<Wesd::scene::StaticMeshNode>(
                    "Static Scene", std::move(scene_resource)));

            if (!m_renderer_options.camera)
                throw std::logic_error("TestApp requires a configured camera");
            auto camera = std::make_unique<Wesd::scene::CameraNode>("Camera");
            const Wesd::rendering::Camera& source_camera =
                *m_renderer_options.camera;
            m_camera = source_camera;
            camera->set_perspective(
                source_camera.vertical_fov_radians(),
                source_camera.near_clip(),
                source_camera.far_clip());
            camera->set_local_transform({
                {
                    source_camera.right(),
                    source_camera.up(),
                    -source_camera.forward()
                },
                source_camera.position()
            });
            m_camera_node = camera.get();
            world->add_child(world->root(), std::move(camera));

            for (std::size_t index = 0;
                 index < m_renderer_options.directional_lights.size();
                 ++index)
            {
                const Wesd::rendering::DirectionalLight& source_light =
                    m_renderer_options.directional_lights[index];
                world->add_child(
                    world->root(),
                    std::make_unique<Wesd::scene::DirectionalLightNode>(
                        "Directional Light " + std::to_string(index),
                        source_light.direction,
                        source_light.color,
                        source_light.intensity,
                        source_light.casts_shadows));
            }

            set_initial_world(std::move(world));
            Wesd::Project::initialise();
            m_render_snapshot =
                Wesd::rendering::extract_render_frame(scene_host().active_world());
            m_renderer_result = m_rendering_manager.initialize(
                m_render_snapshot, m_engine.input(), m_renderer_options);
            if (m_renderer_result.status !=
                Wesd::rendering::RendererStatus::Succeeded)
            {
                throw TestAppRendererError(
                    m_renderer_result.status, m_renderer_result.diagnostic);
            }
        }

    private:
        bool begin_frame(float p_delta) override
        {
            const auto result = m_rendering_manager.begin_frame();
            if (result.status != Wesd::rendering::RendererStatus::Succeeded)
            {
                m_renderer_result.status = result.status;
                m_renderer_result.diagnostic = result.diagnostic;
                throw TestAppRendererError(result.status, result.diagnostic);
            }
            if (!result.should_render && m_frames_processed == 0)
            {
                m_renderer_result.status =
                    Wesd::rendering::RendererStatus::Failed;
                m_renderer_result.diagnostic =
                    "The interactive window closed before the first frame.";
                throw TestAppRendererError(
                    m_renderer_result.status, m_renderer_result.diagnostic);
            }
            if (!result.should_render)
                request_quit();
            if (result.should_render && m_camera && m_camera_node)
            {
                const bool capture_cursor =
                    m_engine.input().is_focused() &&
                    m_engine.input().is_mouse_button_down(Wesd::MouseButton::Right);
                if (capture_cursor != m_cursor_captured)
                {
                    m_rendering_manager.set_cursor_captured(capture_cursor);
                    m_cursor_captured = capture_cursor;
                }
                if (m_camera_controller.update(
                        *m_camera, m_engine.input(), p_delta))
                {
                    m_camera_node->set_local_transform({
                        {m_camera->right(), m_camera->up(), -m_camera->forward()},
                        m_camera->position()
                    });
                }
            }
            return result.should_render && Wesd::Project::begin_frame(p_delta);
        }

        bool end_frame(float p_delta) override
        {
            m_render_snapshot =
                Wesd::rendering::extract_render_frame(scene_host().active_world());
            m_renderer_result = m_rendering_manager.render_frame(m_render_snapshot);
            if (m_renderer_result.status !=
                Wesd::rendering::RendererStatus::Succeeded)
            {
                throw TestAppRendererError(
                    m_renderer_result.status, m_renderer_result.diagnostic);
            }
            ++m_frames_processed;
            if (m_frame_limit && m_frames_processed >= *m_frame_limit)
                request_quit();
            return Wesd::Project::end_frame(p_delta);
        }

        void finalise() override
        {
            m_renderer_result = m_rendering_manager.shutdown();
            Wesd::Project::finalise();
        }

        Wesd::EngineContext& m_engine;
        std::filesystem::path m_scene_path;
        std::optional<std::size_t> m_frame_limit;
        bool m_shadow_test_scene;
        bool m_environment_map;
        bool m_verify_normal_output;
        Wesd::rendering::InteractiveSceneOptions m_renderer_options;
        Wesd::rendering::RendererResult& m_renderer_result;
        Wesd::rendering::RenderFrameSnapshot m_render_snapshot;
        Wesd::rendering::RenderingManager m_rendering_manager;
        std::optional<Wesd::rendering::Camera> m_camera;
        Wesd::rendering::FreeLookCameraController m_camera_controller;
        Wesd::scene::CameraNode* m_camera_node = nullptr;
        bool m_cursor_captured = false;
        std::size_t m_frames_processed = 0;
    };

    bool parse_options(int argc, char** argv, AppOptions& r_options)
    {
        bool backend_seen = false;
        bool frames_seen = false;
        bool scene_seen = false;
        bool shadow_test_seen = false;
        bool shadow_capture_seen = false;
        bool shadow_verification_seen = false;
        bool alpha_verification_seen = false;
        bool normal_verification_seen = false;
        bool sponza_verification_seen = false;
        bool environment_map_seen = false;
        for (int index = 1; index < argc; ++index)
        {
            const std::string_view argument(argv[index]);
            if (argument == "--backend" && !backend_seen && index + 1 < argc)
            {
                const std::string_view backend(argv[++index]);
                if (backend == "d3d12")
                    r_options.renderer.backend = Wesd::rendering::RendererBackend::D3D12;
                else if (backend == "vulkan")
                    r_options.renderer.backend = Wesd::rendering::RendererBackend::Vulkan;
                else
                {
                    std::cerr << "Unsupported backend; choose d3d12 or vulkan.\n";
                    return false;
                }
                backend_seen = true;
            }
            else if (argument == "--frames" && !frames_seen && index + 1 < argc)
            {
                std::size_t frame_limit = 0;
                const char* const begin = argv[++index];
                const char* const end = begin + std::char_traits<char>::length(begin);
                const auto conversion = std::from_chars(begin, end, frame_limit);
                if (conversion.ec != std::errc{} || conversion.ptr != end || frame_limit == 0)
                {
                    std::cerr << "Frame limit must be a positive number.\n";
                    return false;
                }
                r_options.frame_limit = frame_limit;
                frames_seen = true;
            }
            else if (argument == "--scene" && !scene_seen && index + 1 < argc)
            {
                r_options.scene_path = argv[++index];
                if (r_options.scene_path.empty())
                {
                    std::cerr << "Scene path must not be empty.\n";
                    return false;
                }
                scene_seen = true;
            }
            else if (argument == "--environment-map" && !environment_map_seen &&
                     index + 1 < argc)
            {
                r_options.renderer.environment_map_path = argv[++index];
                if (r_options.renderer.environment_map_path->empty())
                {
                    std::cerr << "Environment map path must not be empty.\n";
                    return false;
                }
                environment_map_seen = true;
            }
            else if (argument == "--shadow-test" && !shadow_test_seen)
            {
                r_options.shadow_test_scene = true;
                shadow_test_seen = true;
            }
            else if (argument == "--capture-shadow" && !shadow_capture_seen &&
                     index + 1 < argc)
            {
                r_options.shadow_capture_directory = argv[++index];
                if (r_options.shadow_capture_directory.empty())
                {
                    std::cerr << "Shadow capture directory must not be empty.\n";
                    return false;
                }
                shadow_capture_seen = true;
            }
            else if (argument == "--verify-shadow-output" && !shadow_verification_seen)
            {
                r_options.verify_shadow_output = true;
                shadow_verification_seen = true;
            }
            else if (argument == "--verify-alpha-output" && !alpha_verification_seen)
            {
                r_options.verify_alpha_output = true;
                alpha_verification_seen = true;
            }
            else if (argument == "--verify-normal-output" && !normal_verification_seen)
            {
                r_options.verify_normal_output = true;
                normal_verification_seen = true;
            }
            else if (argument == "--verify-sponza-output" && !sponza_verification_seen)
            {
                r_options.verify_sponza_output = true;
                sponza_verification_seen = true;
            }
            else
            {
                std::cerr << "Invalid or repeated TestApp option.\n";
                return false;
            }
        }
        if (scene_seen && r_options.shadow_test_scene)
        {
            std::cerr << "--scene and --shadow-test cannot be used together.\n";
            return false;
        }
        if (r_options.verify_shadow_output &&
            (!r_options.shadow_test_scene || r_options.shadow_capture_directory.empty()))
        {
            std::cerr << "--verify-shadow-output requires --shadow-test and --capture-shadow.\n";
            return false;
        }
        if (r_options.verify_alpha_output &&
            (r_options.shadow_test_scene || !scene_seen ||
             r_options.shadow_capture_directory.empty()))
        {
            std::cerr << "--verify-alpha-output requires --scene and --capture-shadow.\n";
            return false;
        }
        if (r_options.verify_normal_output &&
            (r_options.shadow_test_scene || !scene_seen ||
             r_options.shadow_capture_directory.empty()))
        {
            std::cerr << "--verify-normal-output requires --scene and --capture-shadow.\n";
            return false;
        }
        if (r_options.verify_sponza_output &&
            (r_options.shadow_test_scene || !scene_seen ||
             r_options.shadow_capture_directory.empty()))
        {
            std::cerr << "--verify-sponza-output requires --scene and --capture-shadow.\n";
            return false;
        }
        return true;
    }

    std::optional<Wesd::assets::AssetError> import_scene(
        Wesd::EngineContext& p_engine,
        const std::filesystem::path& p_scene_path,
        Wesd::assets::CpuStaticScene& r_scene)
    {
        auto importer = std::make_shared<Wesd::assets::GltfStaticSceneImporter>();
        Wesd::assets::AssetPipeline pipeline(p_engine.workers(), importer, 1);
        auto handle = pipeline.request_static_scene(p_scene_path);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(10);

        for (;;)
        {
            pipeline.pump_completions();
            const Wesd::assets::AssetState state = handle.state();
            if (state == Wesd::assets::AssetState::Ready)
            {
                const std::shared_ptr<const Wesd::assets::CpuStaticScene> scene = handle.get();
                if (!scene)
                {
                    pipeline.shutdown();
                    return Wesd::assets::AssetError{
                        Wesd::assets::AssetErrorCode::InvalidAsset, p_scene_path, "publication",
                        "asset pipeline reported Ready without publishing a scene"};
                }
                r_scene = *scene;
                pipeline.shutdown();
                return std::nullopt;
            }
            if (state == Wesd::assets::AssetState::Failed ||
                state == Wesd::assets::AssetState::Cancelled)
            {
                std::optional<Wesd::assets::AssetError> error = handle.error();
                pipeline.shutdown();
                return error;
            }
            if (std::chrono::steady_clock::now() >= deadline)
            {
                handle.cancel();
                pipeline.shutdown();
                return Wesd::assets::AssetError{
                    Wesd::assets::AssetErrorCode::ImportFailed, p_scene_path, "worker",
                    "timed out waiting for asset workers"};
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }

    void print_usage()
    {
        std::cerr << "Usage: TestApp [--scene path | --shadow-test] "
                     "[--environment-map path] [--backend d3d12|vulkan] [--frames N] "
                     "[--capture-shadow directory] [--verify-shadow-output | "
                     "--verify-alpha-output | --verify-normal-output | "
                     "--verify-sponza-output]\n"
                  << "Default scene: local Sponza when available, otherwise the bundled triangle. "
                     "Hold right mouse to look; WASD moves, Space/Control "
                     "move vertically, Shift moves faster, Escape closes. "
                     "--shadow-test uses a cube over a floor. "
                     "--environment-map loads a Radiance HDR equirectangular image for reflections. "
                     "--capture-shadow saves the shadow map and rendered frame as BMP files. "
                     "--verify-shadow-output checks captured shadow-fixture pixels. "
                     "--verify-alpha-output checks blended material pixels. "
                     "--verify-normal-output checks normal-mapped lighting. "
                     "--verify-sponza-output checks corridor material and shadow coverage.\n";
    }
} // namespace

int main(int argc, char** argv)
{
    if (argc == 2 && std::string_view(argv[1]) == "--help")
    {
        print_usage();
        return 0;
    }

    AppOptions options;
    if (!parse_options(argc, argv, options))
    {
        print_usage();
        return usage_error;
    }

    try
    {
        const std::filesystem::path fixture_directory =
            std::filesystem::path(WEDNESDAY_SOURCE_DIR) /
            "tests" / "fixtures";
        const std::filesystem::path sponza_path =
            fixture_directory / "sponza.glb";
        const std::filesystem::path scene_path =
            options.scene_path.empty() && !options.shadow_test_scene
            ? (std::filesystem::exists(sponza_path)
                   ? sponza_path
                   : fixture_directory / "static_triangle.gltf")
            : options.scene_path;
        if (options.shadow_test_scene)
        {
            options.renderer.directional_lights = {
                {{-0.55f, -1.0f, -0.35f}, {1.0f, 0.95f, 0.85f}, 2.5f}};
            options.renderer.camera = Wesd::rendering::Camera(
                {3.0f, 3.2f, 7.0f}, 0.4f, 0.22f,
                Wesd::math::radians(60.0f), 0.05f, 100.0f);
        }
        else
        {
            options.renderer.directional_lights = {
                {{-0.45f, -1.0f, -0.3f}, {1.0f, 0.86f, 0.68f}, 2.0f},
                {{0.65f, -0.25f, 0.7f}, {0.35f, 0.52f, 1.0f}, 1.4f}
            };
            options.renderer.camera = Wesd::rendering::Camera(
                {0.0f, 1.55f, 0.0f}, -Wesd::math::pi * 0.5f, 0.0f,
                Wesd::math::radians(70.0f), 0.05f, 100.0f);
        }
        if (options.verify_normal_output)
        {
            options.renderer.camera = Wesd::rendering::Camera(
                {0.0f, 0.0f, 80.0f}, 0.0f, 0.0f,
                Wesd::math::radians(60.0f), 0.1f, 500.0f);
            options.renderer.directional_lights = {
                {{-1.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}, 2.0f, true}
            };
        }
        options.renderer.directional_lights.front().casts_shadows = true;
        if (!options.shadow_capture_directory.empty())
            options.renderer.shadow_capture_directory = options.shadow_capture_directory;
        Wesd::ProjectConfig project_config;
        project_config.title = "TestApp";
        project_config.window_width = options.renderer.width;
        project_config.window_height = options.renderer.height;
        Wesd::rendering::RendererResult result;
        Wesd::ApplicationHost host({ {1, 8}, 0 }, std::cerr);
        host.run(
            [&options, &scene_path, &project_config, &result](
                Wesd::ProjectContext& p_context)
            {
                return std::make_unique<TestProject>(
                    p_context.engine,
                    project_config,
                    scene_path,
                    options.frame_limit,
                    options.shadow_test_scene,
                    options.renderer.environment_map_path.has_value(),
                    options.verify_normal_output,
                    options.renderer,
                    result);
            });
        if (result.status != Wesd::rendering::RendererStatus::Succeeded)
        {
            const bool unavailable =
                result.status == Wesd::rendering::RendererStatus::EnvironmentUnavailable;
            std::cerr << (unavailable ? "Renderer unavailable: " : "Renderer failed: ")
                      << result.diagnostic << '\n';
            return unavailable ? 77 : 1;
        }

        if (options.verify_shadow_output)
        {
            std::string diagnostic;
            if (!verify_shadow_test_output(options.shadow_capture_directory, diagnostic))
            {
                std::cerr << "Shadow output verification failed: " << diagnostic << '\n';
                return 1;
            }
            std::cout << "Shadow output checks passed.\n";
        }
        if (options.verify_alpha_output)
        {
            std::string diagnostic;
            if (!verify_alpha_blended_output(options.shadow_capture_directory, diagnostic))
            {
                std::cerr << "Alpha blend output verification failed: " << diagnostic << '\n';
                return 1;
            }
            std::cout << "Alpha blend output checks passed.\n";
        }
        if (options.verify_normal_output)
        {
            std::string diagnostic;
            if (!verify_normal_mapped_output(
                    options.shadow_capture_directory, diagnostic))
            {
                std::cerr << "Normal-map output verification failed: "
                          << diagnostic << '\n';
                return 1;
            }
            std::cout << "Normal-map output checks passed.\n";
        }
        if (options.verify_sponza_output)
        {
            std::string diagnostic;
            if (!verify_sponza_output(options.shadow_capture_directory, diagnostic))
            {
                std::cerr << "Sponza output verification failed: "
                          << diagnostic << '\n';
                return 1;
            }
            std::cout << "Sponza output checks passed.\n";
        }

        std::cout << "Frames rendered: " << result.frames_rendered
                  << "; Transparent indexed draws: "
                  << result.transparent_indexed_draws
                  << "; Shadow indexed draws: " << result.shadow_indexed_draws << '\n';
        if (options.renderer.environment_map_path)
            std::cout << "Environment map loaded: "
                      << options.renderer.environment_map_path->string() << '\n';
        if (options.renderer.shadow_capture_directory)
        {
            std::cout << "Shadow debug images: "
                      << (*options.renderer.shadow_capture_directory / "shadow-map.bmp").string()
                      << " and "
                      << (*options.renderer.shadow_capture_directory / "final-render.bmp").string()
                      << '\n';
        }
        for (const std::string& warning : result.warnings)
            std::cout << "Warning: " << warning << '\n';
        return 0;
    }
    catch (const TestAppRendererError& exception)
    {
        const bool unavailable =
            exception.status() ==
            Wesd::rendering::RendererStatus::EnvironmentUnavailable;
        std::cerr << (unavailable ? "Renderer unavailable: " : "Renderer failed: ")
                  << exception.what() << '\n';
        return unavailable ? 77 : 1;
    }
    catch (const std::exception& exception)
    {
        std::cerr << "TestApp failed: " << exception.what() << '\n';
        return 1;
    }
}
