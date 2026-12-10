#include "wednesday/assets/AssetPipeline.hpp"
#include "wednesday/assets/GltfStaticSceneImporter.hpp"
#include "wednesday/core/Logger.hpp"
#include "wednesday/math/Vector3.hpp"
#include "wednesday/rendering/Renderer.hpp"
#include "wednesday/core/WorkerPool.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <iostream>
#include <memory>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace
{
    using Wesd::assets::CpuMaterial;
    using Wesd::assets::CpuMesh;
    using Wesd::assets::CpuStaticScene;
    using Wesd::assets::CpuVertex;
    using Wesd::assets::AssetPipeline;
    using Wesd::assets::AssetState;
    using Wesd::assets::GltfStaticSceneImporter;
    using Wesd::math::Vector3;
    using Wesd::rendering::RendererBackend;
    using Wesd::rendering::RendererFrameCapture;
    using Wesd::rendering::RendererBenchmark;
    using Wesd::rendering::RendererResult;
    using Wesd::rendering::RendererStatus;
    using Wesd::rendering::DirectionalLight;
    using Wesd::rendering::SceneLighting;

    struct CameraBasis
    {
        Vector3 right;
        Vector3 up;
        Vector3 backward;
    };

    CameraBasis camera_basis()
    {
        constexpr float yaw = 0.7853981634f;
        constexpr float pitch = 0.6154797087f;
        const float cos_pitch = std::cos(pitch);
        const Vector3 backward{cos_pitch * std::sin(yaw), std::sin(pitch),
                               cos_pitch * std::cos(yaw)};
        const Vector3 right = Vector3{0.0f, 1.0f, 0.0f}.cross(backward).normalized();
        return {right, backward.cross(right).normalized(), backward};
    }

    Vector3 camera_plane_position(const CameraBasis& p_basis, float p_x, float p_y,
                                  float p_depth = 0.0f)
    {
        return p_basis.right * p_x + p_basis.up * p_y + p_basis.backward * p_depth;
    }

    CpuMesh make_quad(const CameraBasis& p_basis, float p_center_x, float p_center_y,
                      float p_depth, float p_half_width, float p_half_height,
                      std::size_t p_material)
    {
        CpuMesh mesh;
        mesh.material_index = p_material;
        const std::array<std::array<float, 2>, 4> corners{{
            {-p_half_width, -p_half_height},
            {p_half_width, -p_half_height},
            {p_half_width, p_half_height},
            {-p_half_width, p_half_height},
        }};
        const std::array<std::array<float, 2>, 4> tex_coords{{
            {0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f},
        }};
        for (std::size_t index = 0; index < corners.size(); ++index)
        {
            const Vector3 position = camera_plane_position(
                p_basis, p_center_x + corners[index][0], p_center_y + corners[index][1],
                p_depth);
            mesh.vertices.push_back(
                {position, p_basis.backward,
                 {tex_coords[index][0], tex_coords[index][1]}});
        }
        mesh.indices = {0, 1, 2, 0, 2, 3};
        return mesh;
    }

    CpuStaticScene make_material_scene()
    {
        const CameraBasis basis = camera_basis();
        CpuStaticScene scene;

        Wesd::assets::CpuImage green_image;
        green_image.name = "validation green base color";
        green_image.width = 1;
        green_image.height = 1;
        green_image.channels = 4;
        green_image.pixels = {24, 220, 32, 255};
        scene.images.push_back(std::move(green_image));

        Wesd::assets::CpuImage metal_image;
        metal_image.name = "validation metallic map";
        metal_image.width = 1;
        metal_image.height = 1;
        metal_image.channels = 4;
        metal_image.pixels = {255, 255, 255, 255};
        scene.images.push_back(std::move(metal_image));

        Wesd::assets::CpuImage roughness_image;
        roughness_image.name = "validation roughness map";
        roughness_image.width = 1;
        roughness_image.height = 1;
        roughness_image.channels = 4;
        roughness_image.pixels = {255, 26, 0, 255};
        scene.images.push_back(std::move(roughness_image));

        CpuMaterial dielectric;
        dielectric.name = "dielectric baseline";
        dielectric.base_color = {0.9f, 0.12f, 0.06f, 1.0f};
        dielectric.metallic = 0.0f;
        dielectric.roughness = 1.0f;
        scene.materials.push_back(dielectric);

        CpuMaterial textured;
        textured.name = "base color texture";
        textured.base_color = {1.0f, 1.0f, 1.0f, 1.0f};
        textured.metallic = 0.0f;
        textured.roughness = 1.0f;
        textured.base_color_image = 0;
        scene.materials.push_back(textured);

        CpuMaterial metallic;
        metallic.name = "metallic texture response";
        metallic.base_color = dielectric.base_color;
        metallic.metallic = 1.0f;
        metallic.roughness = 1.0f;
        metallic.metallic_roughness_image = 1;
        scene.materials.push_back(metallic);

        CpuMaterial smooth;
        smooth.name = "roughness texture response";
        smooth.base_color = dielectric.base_color;
        smooth.metallic = 0.0f;
        smooth.roughness = 1.0f;
        smooth.metallic_roughness_image = 2;
        scene.materials.push_back(smooth);

        constexpr std::array<float, 4> centers{-1.2f, -0.4f, 0.4f, 1.2f};
        for (std::size_t material = 0; material < centers.size(); ++material)
        {
            scene.meshes.push_back(
                make_quad(basis, centers[material], 0.0f, 0.0f, 0.22f, 0.22f, material));
        }
        return scene;
    }

    CpuStaticScene make_double_sided_scene()
    {
        const CameraBasis basis = camera_basis();
        CpuStaticScene scene;
        CpuMaterial material;
        material.name = "double-sided validation material";
        material.base_color = {0.72f, 0.3f, 0.12f, 1.0f};
        material.metallic = 0.0f;
        material.roughness = 0.8f;
        scene.materials.push_back(material);
        scene.meshes.push_back(
            make_quad(basis, -0.5f, 0.0f, 0.0f, 0.32f, 0.32f, 0));
        CpuMesh reversed = make_quad(basis, 0.5f, 0.0f, 0.0f, 0.32f, 0.32f, 0);
        reversed.indices = {0, 2, 1, 0, 3, 2};
        scene.meshes.push_back(std::move(reversed));
        return scene;
    }

    CpuStaticScene make_shadow_scene(SceneLighting& r_lighting)
    {
        const CameraBasis basis = camera_basis();
        CpuStaticScene scene;

        CpuMaterial receiver;
        receiver.name = "shadow receiver";
        receiver.base_color = {0.85f, 0.85f, 0.85f, 1.0f};
        receiver.metallic = 0.0f;
        receiver.roughness = 0.8f;
        scene.materials.push_back(receiver);
        scene.meshes.push_back(
            make_quad(basis, 0.0f, 0.0f, 0.0f, 1.5f, 1.2f, 0));
        scene.meshes.push_back(
            make_quad(basis, 0.0f, 0.0f, 0.65f, 0.2f, 0.2f, 0));

        const Vector3 to_light =
            (basis.backward + basis.right * 0.8f + basis.up * 0.2f).normalized();
        r_lighting.ambient_color = {0.01f, 0.01f, 0.01f};
        r_lighting.directional_lights[0].direction = {
            to_light.x, to_light.y, to_light.z};
        r_lighting.directional_lights[0].intensity = 1.5f;
        r_lighting.shadow_light_index = 0;
        return scene;
    }

    CpuStaticScene make_overhead_shadow_scene(SceneLighting& r_lighting)
    {
        const CameraBasis ground_basis{{1.0f, 0.0f, 0.0f},
                                       {0.0f, 0.0f, 1.0f},
                                       {0.0f, 1.0f, 0.0f}};
        CpuStaticScene scene;
        CpuMaterial receiver;
        receiver.name = "overhead shadow receiver";
        receiver.base_color = {0.85f, 0.85f, 0.85f, 1.0f};
        receiver.metallic = 0.0f;
        receiver.roughness = 0.8f;
        scene.materials.push_back(receiver);
        scene.meshes.push_back(
            make_quad(ground_basis, 0.0f, 0.0f, 0.0f, 4.0f, 4.0f, 0));
        scene.meshes.push_back(
            make_quad(ground_basis, 0.0f, 0.0f, 0.65f, 0.3f, 0.3f, 0));

        r_lighting.ambient_color = {0.01f, 0.01f, 0.01f};
        r_lighting.directional_lights[0].direction = {0.0f, 1.0f, 0.0f};
        r_lighting.directional_lights[0].intensity = 1.5f;
        r_lighting.shadow_light_index = 0;
        return scene;
    }

    CpuStaticScene make_batch_scene(bool p_split_materials)
    {
        const CameraBasis basis = camera_basis();
        CpuStaticScene scene;
        constexpr std::size_t grid_width = 8;
        constexpr float spacing = 0.36f;
        constexpr float half_extent = 0.13f;
        CpuMaterial material;
        material.name = "batch-equivalence material";
        material.base_color = {0.42f, 0.66f, 0.82f, 1.0f};
        material.metallic = 0.0f;
        material.roughness = 0.75f;
        scene.materials.push_back(material);

        Wesd::assets::CpuSceneNode shared_node;
        shared_node.name = "shared primitive node";
        for (std::size_t row = 0; row < grid_width; ++row)
        {
            for (std::size_t column = 0; column < grid_width; ++column)
            {
                std::size_t material_index = 0;
                if (p_split_materials)
                {
                    material_index = scene.materials.size();
                    CpuMaterial equivalent = material;
                    equivalent.name += " " + std::to_string(material_index);
                    scene.materials.push_back(equivalent);
                }
                const float center_x =
                    (static_cast<float>(column) -
                     (static_cast<float>(grid_width) - 1.0f) * 0.5f) *
                    spacing;
                const float center_y =
                    (static_cast<float>(row) -
                     (static_cast<float>(grid_width) - 1.0f) * 0.5f) *
                    spacing;
                shared_node.meshes.push_back(scene.meshes.size());
                scene.meshes.push_back(make_quad(basis, center_x, center_y, 0.0f,
                                                 half_extent, half_extent,
                                                 material_index));
            }
        }
        scene.nodes.push_back(std::move(shared_node));
        scene.root_nodes.push_back(0);
        return scene;
    }

    SceneLighting make_directional_lighting(std::size_t p_count)
    {
        const CameraBasis basis = camera_basis();
        const Vector3 right_direction =
            (basis.backward + basis.right * 0.65f).normalized();
        const Vector3 lower_direction =
            (basis.backward - basis.up * 0.55f).normalized();
        const Vector3 upper_direction =
            (basis.backward - basis.right * 0.45f + basis.up * 0.4f).normalized();
        const std::array<DirectionalLight, Wesd::rendering::max_directional_lights> lights{{
            {{basis.backward.x, basis.backward.y, basis.backward.z},
             {1.0f, 1.0f, 1.0f}, 2.0f},
            {{right_direction.x, right_direction.y, right_direction.z},
             {1.0f, 0.76f, 0.58f}, 2.0f},
            {{lower_direction.x, lower_direction.y, lower_direction.z},
             {0.58f, 0.8f, 1.0f}, 2.0f},
            {{upper_direction.x, upper_direction.y, upper_direction.z},
             {0.72f, 1.0f, 0.68f}, 2.0f},
        }};
        SceneLighting lighting;
        lighting.ambient_color = {0.025f, 0.025f, 0.025f};
        lighting.directional_lights.assign(lights.begin(), lights.begin() + p_count);
        for (DirectionalLight& light : lighting.directional_lights)
            light.intensity /= static_cast<float>(p_count);
        lighting.shadow_light_index.reset();
        return lighting;
    }

    RendererBackend parse_backend(std::string_view p_value)
    {
        if (p_value == "d3d12")
            return RendererBackend::D3D12;
        if (p_value == "vulkan")
            return RendererBackend::Vulkan;
        throw std::invalid_argument("expected backend argument d3d12 or vulkan");
    }

    const char* backend_name(RendererBackend p_backend)
    {
        return p_backend == RendererBackend::D3D12 ? "D3D12" : "Vulkan";
    }

    RendererResult run_render(const CpuStaticScene& p_scene, RendererBackend p_backend,
                              const SceneLighting& p_lighting, std::uint32_t p_width = 512,
                              std::uint32_t p_height = 256,
                              std::size_t p_frame_count = 1,
                              bool p_capture = true,
                              std::optional<std::size_t> p_warmup_frames = std::nullopt)
    {
        Wesd::rendering::ClearFrameOptions options;
        options.backend = p_backend;
        options.frame_count = p_frame_count;
        options.width = p_width;
        options.height = p_height;
        options.capture_final_frame = p_capture;
        options.benchmark_warmup_frames = p_warmup_frames;
        options.lighting = p_lighting;
        return Wesd::rendering::run_scene_frames(p_scene, options);
    }

    std::shared_ptr<const CpuStaticScene> import_fixture(std::string_view p_filename)
    {
        std::ostringstream log_output;
        Wesd::Logger logger(log_output);
        Wesd::WorkerPool workers(2, 8, logger);
        auto importer = std::make_shared<GltfStaticSceneImporter>();
        AssetPipeline pipeline(workers, importer, 1);
        const std::filesystem::path path =
            std::filesystem::path(WEDNESDAY_SOURCE_DIR) / "tests" / "fixtures" / p_filename;
        auto handle = pipeline.request_static_scene(path);
        std::shared_ptr<const CpuStaticScene> scene;
        std::string failure;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(5);
        while (std::chrono::steady_clock::now() < deadline)
        {
            pipeline.pump_completions();
            const AssetState state = handle.state();
            if (state == AssetState::Ready)
            {
                scene = handle.get();
                if (!scene)
                    failure = "asset pipeline reported Ready without publishing a scene";
                break;
            }
            if (state == AssetState::Failed || state == AssetState::Cancelled)
            {
                const auto error = handle.error();
                failure = error ? error->message : "import failed without an error diagnostic";
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        if (!scene && failure.empty())
        {
            handle.cancel();
            failure = "timed out waiting for fixture import";
        }
        pipeline.shutdown();
        workers.shutdown();
        if (!scene)
            throw std::runtime_error("fixture import failed for " + path.string() + ": " + failure);
        return scene;
    }

    RendererResult require_success(RendererResult p_result, std::string_view p_context);

    RendererResult render_capture(const CpuStaticScene& p_scene, RendererBackend p_backend,
                                  const SceneLighting& p_lighting)
    {
        return run_render(p_scene, p_backend, p_lighting);
    }

    std::size_t count_changed_pixels(const RendererFrameCapture& p_left,
                                     const RendererFrameCapture& p_right)
    {
        if (p_left.width != p_right.width || p_left.height != p_right.height ||
            p_left.rgba8_srgb.size() != p_right.rgba8_srgb.size())
        {
            throw std::runtime_error("cannot compare captures with different dimensions");
        }
        std::size_t changed_pixels = 0;
        for (std::size_t offset = 0; offset < p_left.rgba8_srgb.size(); offset += 4)
        {
            if (p_left.rgba8_srgb[offset] != p_right.rgba8_srgb[offset] ||
                p_left.rgba8_srgb[offset + 1] != p_right.rgba8_srgb[offset + 1] ||
                p_left.rgba8_srgb[offset + 2] != p_right.rgba8_srgb[offset + 2])
            {
                ++changed_pixels;
            }
        }
        return changed_pixels;
    }

    void validate_batching_and_lighting_sweep(RendererBackend p_backend)
    {
        const CpuStaticScene batched_scene = make_batch_scene(false);
        const CpuStaticScene unbatched_scene = make_batch_scene(true);
        const SceneLighting one_light = make_directional_lighting(1);
        constexpr std::size_t frame_count = 6;
        constexpr std::size_t warmup_frames = 2;

        RendererResult batched = require_success(
            run_render(batched_scene, p_backend, one_light, 512, 512, frame_count, true,
                       warmup_frames),
            "batched benchmark scene");
        RendererResult unbatched = require_success(
            run_render(unbatched_scene, p_backend, one_light, 512, 512, frame_count, true,
                       warmup_frames),
            "unbatched benchmark scene");
        if (!batched.benchmark || !unbatched.benchmark ||
            !batched.captured_frame || !unbatched.captured_frame)
        {
            throw std::runtime_error("batching benchmark did not return metrics and captures");
        }
        const RendererBenchmark& batched_metrics = *batched.benchmark;
        const RendererBenchmark& unbatched_metrics = *unbatched.benchmark;
        if (batched_metrics.frames_measured != frame_count - warmup_frames ||
            unbatched_metrics.frames_measured != frame_count - warmup_frames ||
            batched_metrics.batch_count != 1 ||
            unbatched_metrics.batch_count != 64 ||
            batched_metrics.indexed_draws != batched_metrics.frames_measured ||
            unbatched_metrics.indexed_draws != 64 * unbatched_metrics.frames_measured)
        {
            throw std::runtime_error("the 64-primitive workload did not reduce 64 draws to 1");
        }
        if (batched.captured_frame->rgba8_srgb != unbatched.captured_frame->rgba8_srgb)
            throw std::runtime_error("batching changed the deterministic rendered pixels");

        const auto average_gpu_us = [](const RendererBenchmark& p_metrics)
        {
            return static_cast<double>(p_metrics.gpu_render_microseconds) /
                   static_cast<double>(p_metrics.frames_measured);
        };
        const auto average_cpu_us = [](const RendererBenchmark& p_metrics)
        {
            return static_cast<double>(p_metrics.cpu_submission_microseconds) /
                   static_cast<double>(p_metrics.frames_measured);
        };
        std::cout << backend_name(p_backend)
                  << " batching gate: 64 primitives, draws 64 -> 1; "
                  << "CPU us/frame unbatched=" << average_cpu_us(unbatched_metrics)
                  << ", batched=" << average_cpu_us(batched_metrics) << "; "
                  << "GPU us/frame unbatched=" << average_gpu_us(unbatched_metrics)
                  << ", batched=" << average_gpu_us(batched_metrics) << '\n';

        std::array<RendererFrameCapture, 3> light_captures{
            std::move(*batched.captured_frame), RendererFrameCapture{},
            RendererFrameCapture{}};
        for (std::size_t light_count : {2u, 4u})
        {
            const SceneLighting lighting = make_directional_lighting(light_count);
            RendererResult result = require_success(
                run_render(batched_scene, p_backend, lighting, 512, 512, frame_count, true,
                           warmup_frames),
                "multi-light benchmark scene");
            if (!result.benchmark || !result.captured_frame ||
                result.benchmark->directional_light_count != light_count ||
                result.benchmark->frames_measured != frame_count - warmup_frames ||
                result.benchmark->batch_count != 1)
            {
                throw std::runtime_error("multi-light benchmark did not report valid GPU metrics");
            }
            light_captures[light_count == 2 ? 1 : 2] =
                std::move(*result.captured_frame);
            std::cout << backend_name(p_backend) << " lighting gate: "
                      << light_count << " directional lights, "
                      << average_gpu_us(*result.benchmark) << " GPU us/frame\n";
        }
        const std::size_t changed_pixels =
            count_changed_pixels(light_captures[0], light_captures[2]);
        if (changed_pixels < 100)
            throw std::runtime_error("four directional lights did not change visible output");
        std::cout << backend_name(p_backend) << " one-vs-four light readback: "
                  << changed_pixels << " pixels changed\n";
    }

    RendererResult require_success(RendererResult p_result, std::string_view p_context)
    {
        if (p_result.status == RendererStatus::EnvironmentUnavailable)
            throw std::runtime_error(std::string("environment unavailable: ") +
                                     p_result.diagnostic);
        if (p_result.status != RendererStatus::Succeeded)
            throw std::runtime_error(std::string(p_context) + ": " + p_result.diagnostic);
        return p_result;
    }

    RendererFrameCapture require_capture(RendererResult p_result, std::string_view p_context)
    {
        p_result = require_success(std::move(p_result), p_context);
        if (!p_result.captured_frame)
            throw std::runtime_error(std::string(p_context) + ": no frame was captured");
        const RendererFrameCapture& capture = *p_result.captured_frame;
        const std::size_t expected_size =
            static_cast<std::size_t>(capture.width) * capture.height * 4;
        if (capture.width == 0 || capture.height == 0 ||
            capture.rgba8_srgb.size() != expected_size)
        {
            throw std::runtime_error(std::string(p_context) +
                                     ": captured RGBA8 dimensions do not match pixel storage");
        }
        return std::move(*p_result.captured_frame);
    }

    std::array<int, 3> sample_world_position(const RendererFrameCapture& p_capture,
                                             float p_x, float p_y,
                                             float p_half_height)
    {
        const float aspect =
            static_cast<float>(p_capture.width) / static_cast<float>(p_capture.height);
        const float normalized_x = p_x / (p_half_height * aspect);
        const float normalized_y = p_y / p_half_height;
        const int center_x = static_cast<int>(
            std::lround((normalized_x + 1.0f) * 0.5f * p_capture.width));
        const int center_y = static_cast<int>(
            std::lround((1.0f - normalized_y) * 0.5f * p_capture.height));
        std::array<std::uint64_t, 3> total{};
        std::size_t count = 0;
        for (int y = center_y - 3; y <= center_y + 3; ++y)
        {
            for (int x = center_x - 3; x <= center_x + 3; ++x)
            {
                if (x < 0 || y < 0 || x >= static_cast<int>(p_capture.width) ||
                    y >= static_cast<int>(p_capture.height))
                    continue;
                const std::size_t offset =
                    (static_cast<std::size_t>(y) * p_capture.width +
                     static_cast<std::size_t>(x)) *
                    4;
                for (std::size_t channel = 0; channel < total.size(); ++channel)
                    total[channel] += p_capture.rgba8_srgb[offset + channel];
                ++count;
            }
        }
        if (count == 0)
            throw std::runtime_error("pixel probe fell outside the captured frame");
        return {static_cast<int>(total[0] / count), static_cast<int>(total[1] / count),
                static_cast<int>(total[2] / count)};
    }

    int luminance(const std::array<int, 3>& p_color)
    {
        return (3 * p_color[0] + 6 * p_color[1] + p_color[2]) / 10;
    }

    void validate_material_and_light_response(RendererBackend p_backend)
    {
        const CpuStaticScene scene = make_material_scene();
        SceneLighting lighting;
        const CameraBasis basis = camera_basis();
        lighting.ambient_color = {0.025f, 0.025f, 0.025f};
        lighting.directional_lights[0].direction = {
            basis.backward.x, basis.backward.y, basis.backward.z};
        lighting.directional_lights[0].intensity = 1.5f;
        lighting.shadow_light_index.reset();

        const RendererFrameCapture lit =
            require_capture(render_capture(scene, p_backend, lighting), "lit material scene");
        SceneLighting ambient_only = lighting;
        ambient_only.directional_lights[0].intensity = 0.0f;
        const RendererFrameCapture ambient =
            require_capture(render_capture(scene, p_backend, ambient_only),
                            "ambient-only material scene");

        const std::array<int, 3> dielectric = sample_world_position(lit, -1.2f, 0.0f, 0.77f);
        const std::array<int, 3> textured = sample_world_position(lit, -0.4f, 0.0f, 0.77f);
        const std::array<int, 3> metallic = sample_world_position(lit, 0.4f, 0.0f, 0.77f);
        const std::array<int, 3> smooth = sample_world_position(lit, 1.2f, 0.0f, 0.77f);
        const std::array<int, 3> ambient_dielectric =
            sample_world_position(ambient, -1.2f, 0.0f, 0.77f);

        std::cout << backend_name(p_backend) << " material readback: dielectric=("
                  << dielectric[0] << ',' << dielectric[1] << ',' << dielectric[2]
                  << "), base-textured=(" << textured[0] << ',' << textured[1] << ','
                  << textured[2] << "), metallic=(" << metallic[0] << ',' << metallic[1]
                  << ',' << metallic[2] << "), smooth=(" << smooth[0] << ','
                  << smooth[1] << ',' << smooth[2] << ")\n";
        if (textured[1] < textured[0] + 35)
            throw std::runtime_error("base-color texture did not produce the expected green surface");
        const int metallic_difference =
            std::abs(dielectric[0] - metallic[0]) +
            std::abs(dielectric[1] - metallic[1]) +
            std::abs(dielectric[2] - metallic[2]);
        if (metallic_difference < 12)
            throw std::runtime_error("metallic-roughness map did not change material output");
        if (smooth[0] < dielectric[0] + 8)
            throw std::runtime_error("roughness map did not change the aligned specular response");
        if (dielectric[0] < ambient_dielectric[0] + 12)
            throw std::runtime_error("directional light did not add visible direct illumination");
    }

    void validate_double_sided_response(RendererBackend p_backend)
    {
        const CpuStaticScene one_sided = make_double_sided_scene();
        CpuStaticScene double_sided = one_sided;
        double_sided.materials[0].double_sided = true;
        const SceneLighting lighting = make_directional_lighting(1);
        const RendererFrameCapture one_sided_capture =
            require_capture(render_capture(one_sided, p_backend, lighting),
                            "one-sided back-face scene");
        const RendererFrameCapture double_sided_capture =
            require_capture(render_capture(double_sided, p_backend, lighting),
                            "double-sided back-face scene");
        const std::size_t changed_pixels =
            count_changed_pixels(one_sided_capture, double_sided_capture);
        std::cout << backend_name(p_backend) << " double-sided readback: "
                  << changed_pixels << " pixels changed\n";
        if (changed_pixels < 100)
            throw std::runtime_error("double-sided material did not reverse back-face normals");
    }

    void validate_shadow_response(RendererBackend p_backend)
    {
        SceneLighting lighting;
        const CpuStaticScene scene = make_shadow_scene(lighting);
        SceneLighting no_shadows = lighting;
        no_shadows.shadow_light_index.reset();
        const RendererFrameCapture shadowed =
            require_capture(render_capture(scene, p_backend, lighting), "shadowed scene");
        const RendererFrameCapture unshadowed =
            require_capture(render_capture(scene, p_backend, no_shadows), "unshadowed scene");

        int max_luminance_reduction = 0;
        std::size_t changed_pixels = 0;
        constexpr float receiver_half_height = 1.32f;
        const float receiver_half_width =
            receiver_half_height * static_cast<float>(shadowed.width) /
            static_cast<float>(shadowed.height);
        for (std::size_t y = 0; y < shadowed.height; ++y)
        {
            for (std::size_t x = 0; x < shadowed.width; ++x)
            {
                const float world_x =
                    ((static_cast<float>(x) + 0.5f) / shadowed.width * 2.0f - 1.0f) *
                    receiver_half_width;
                const float world_y =
                    (1.0f - (static_cast<float>(y) + 0.5f) / shadowed.height * 2.0f) *
                    receiver_half_height;
                if (std::abs(world_x) < 0.3f && std::abs(world_y) < 0.3f)
                    continue;

                const std::size_t offset = (y * shadowed.width + x) * 4;
                const std::array<int, 3> with_shadow{
                    shadowed.rgba8_srgb[offset], shadowed.rgba8_srgb[offset + 1],
                    shadowed.rgba8_srgb[offset + 2]};
                const std::array<int, 3> without_shadow{
                    unshadowed.rgba8_srgb[offset], unshadowed.rgba8_srgb[offset + 1],
                    unshadowed.rgba8_srgb[offset + 2]};
                const int reduction = luminance(without_shadow) - luminance(with_shadow);
                if (reduction > 8)
                    ++changed_pixels;
                if (reduction > max_luminance_reduction)
                    max_luminance_reduction = reduction;
            }
        }
        std::cout << backend_name(p_backend) << " shadow readback: " << changed_pixels
                  << " receiver pixels darkened; maximum luminance reduction "
                  << max_luminance_reduction
                  << '\n';
        if (max_luminance_reduction < 10 || changed_pixels < 100)
        {
            throw std::runtime_error(
                "directional shadow map did not darken the expected receiver area");
        }

        SceneLighting overhead_lighting;
        const CpuStaticScene overhead_scene =
            make_overhead_shadow_scene(overhead_lighting);
        SceneLighting overhead_no_shadows = overhead_lighting;
        overhead_no_shadows.shadow_light_index.reset();
        const RendererFrameCapture overhead_shadowed =
            require_capture(render_capture(overhead_scene, p_backend, overhead_lighting),
                            "overhead shadowed scene");
        const RendererFrameCapture overhead_unshadowed =
            require_capture(render_capture(overhead_scene, p_backend, overhead_no_shadows),
                            "overhead unshadowed scene");
        std::size_t overhead_shadow_pixels = 0;
        std::size_t outside_expected_shadow_pixels = 0;
        for (std::size_t y = 0; y < overhead_shadowed.height; ++y)
        {
            const float normalized_y =
                1.0f - (static_cast<float>(y) + 0.5f) * 2.0f /
                           static_cast<float>(overhead_shadowed.height);
            for (std::size_t x = 0; x < overhead_shadowed.width; ++x)
            {
                const float normalized_x =
                    (static_cast<float>(x) + 0.5f) * 2.0f /
                        static_cast<float>(overhead_shadowed.width) -
                    1.0f;
                const std::size_t offset = (y * overhead_shadowed.width + x) * 4;
                const std::array<int, 3> with_shadow{
                    overhead_shadowed.rgba8_srgb[offset],
                    overhead_shadowed.rgba8_srgb[offset + 1],
                    overhead_shadowed.rgba8_srgb[offset + 2]};
                const std::array<int, 3> without_shadow{
                    overhead_unshadowed.rgba8_srgb[offset],
                    overhead_unshadowed.rgba8_srgb[offset + 1],
                    overhead_unshadowed.rgba8_srgb[offset + 2]};
                if (luminance(without_shadow) - luminance(with_shadow) > 8)
                {
                    if (std::abs(normalized_x) < 0.3f &&
                        std::abs(normalized_y) < 0.3f)
                    {
                        ++overhead_shadow_pixels;
                    }
                    else
                    {
                        ++outside_expected_shadow_pixels;
                    }
                }
            }
        }
        std::cout << backend_name(p_backend) << " overhead-shadow readback: "
                  << overhead_shadow_pixels << " expected-area and "
                  << outside_expected_shadow_pixels << " out-of-area darkened pixels\n";
        if (overhead_shadow_pixels < 10 || overhead_shadow_pixels > 4000 ||
            outside_expected_shadow_pixels > 3000)
        {
            throw std::runtime_error(
                "overhead directional light produced an implausibly large shadow footprint");
        }
    }

    void validate_imported_asset_pixel_response(RendererBackend p_backend)
    {
        const std::shared_ptr<const CpuStaticScene> bird = import_fixture("bird.glb");
        const std::shared_ptr<const CpuStaticScene> katana =
            import_fixture("damascus_steel_katana.glb");
        if (bird->materials.size() != 1 || !bird->materials[0].base_color_image)
            throw std::runtime_error("bird fixture is missing its imported base-color texture");
        if (katana->materials.size() != 1 ||
            !katana->materials[0].metallic_roughness_image)
        {
            throw std::runtime_error("katana fixture is missing its metallic-roughness texture");
        }

        const SceneLighting lighting = make_directional_lighting(1);
        CpuStaticScene bird_without_texture = *bird;
        bird_without_texture.materials[0].base_color_image.reset();
        const RendererFrameCapture bird_textured = require_capture(
            render_capture(*bird, p_backend, lighting), "textured bird fixture");
        const RendererFrameCapture bird_untextured = require_capture(
            render_capture(bird_without_texture, p_backend, lighting),
            "untextured bird fixture");
        const std::size_t bird_texture_pixels =
            count_changed_pixels(bird_textured, bird_untextured);
        SceneLighting bird_ambient_lighting = lighting;
        bird_ambient_lighting.directional_lights[0].intensity = 0.0f;
        const RendererFrameCapture bird_ambient = require_capture(
            render_capture(*bird, p_backend, bird_ambient_lighting),
            "ambient-only bird fixture");
        const std::size_t bird_lighting_pixels =
            count_changed_pixels(bird_textured, bird_ambient);
        std::cout << backend_name(p_backend) << " bird fixture readback: "
                  << bird_texture_pixels << " texture-responsive pixels, "
                  << bird_lighting_pixels << " light-responsive pixels\n";
        if (bird_texture_pixels < 500 || bird_lighting_pixels < 500)
            throw std::runtime_error(
                "imported bird fixture did not show base-color texture and direct-light response");

        CpuStaticScene katana_without_metallic_roughness = *katana;
        katana_without_metallic_roughness.materials[0].metallic_roughness_image.reset();
        const RendererFrameCapture katana_textured = require_capture(
            render_capture(*katana, p_backend, lighting), "textured katana fixture");
        const RendererFrameCapture katana_untextured = require_capture(
            render_capture(katana_without_metallic_roughness, p_backend, lighting),
            "katana without metallic-roughness texture");
        const std::size_t katana_texture_pixels =
            count_changed_pixels(katana_textured, katana_untextured);
        std::cout << backend_name(p_backend) << " katana fixture readback: "
                  << katana_texture_pixels << " metallic/roughness-responsive pixels\n";
        if (katana_texture_pixels < 100)
        {
            throw std::runtime_error(
                "imported katana metallic-roughness texture did not change rendered pixels");
        }
    }
} // namespace

int main(int p_argc, char** p_argv)
{
    try
    {
        if (p_argc != 2)
            throw std::invalid_argument("usage: wednesday_renderer_validation d3d12|vulkan");
        const RendererBackend backend = parse_backend(p_argv[1]);
        validate_material_and_light_response(backend);
        validate_double_sided_response(backend);
        validate_shadow_response(backend);
        validate_imported_asset_pixel_response(backend);
        validate_batching_and_lighting_sweep(backend);
        std::cout << "Renderer pixel validation passed.\n";
        return 0;
    }
    catch (const std::exception& exception)
    {
        const std::string message = exception.what();
        if (message.rfind("environment unavailable: ", 0) == 0)
        {
            std::cerr << "Renderer validation unavailable: "
                      << message.substr(std::string("environment unavailable: ").size()) << '\n';
            return 77;
        }
        std::cerr << "Renderer validation failed: " << message << '\n';
        return 1;
    }
}
