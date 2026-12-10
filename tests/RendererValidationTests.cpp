#include "wednesday/assets/AssetPipeline.hpp"
#include "wednesday/math/Vector3.hpp"
#include "wednesday/rendering/Renderer.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
    using Wesd::assets::CpuMaterial;
    using Wesd::assets::CpuMesh;
    using Wesd::assets::CpuStaticScene;
    using Wesd::assets::CpuVertex;
    using Wesd::math::Vector3;
    using Wesd::rendering::RendererBackend;
    using Wesd::rendering::RendererFrameCapture;
    using Wesd::rendering::RendererResult;
    using Wesd::rendering::RendererStatus;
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
        r_lighting.directional_direction = {to_light.x, to_light.y, to_light.z};
        r_lighting.directional_intensity = 1.5f;
        r_lighting.shadows_enabled = true;
        return scene;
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

    RendererResult render_capture(const CpuStaticScene& p_scene, RendererBackend p_backend,
                                  const SceneLighting& p_lighting)
    {
        Wesd::rendering::ClearFrameOptions options;
        options.backend = p_backend;
        options.frame_count = 1;
        options.width = 512;
        options.height = 256;
        options.capture_final_frame = true;
        options.lighting = p_lighting;
        return Wesd::rendering::run_scene_frames(p_scene, options);
    }

    RendererFrameCapture require_capture(RendererResult p_result, std::string_view p_context)
    {
        if (p_result.status == RendererStatus::EnvironmentUnavailable)
            throw std::runtime_error(std::string("environment unavailable: ") +
                                     p_result.diagnostic);
        if (p_result.status != RendererStatus::Succeeded || !p_result.captured_frame)
            throw std::runtime_error(std::string(p_context) + ": " + p_result.diagnostic);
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
        lighting.directional_direction = {
            basis.backward.x, basis.backward.y, basis.backward.z};
        lighting.directional_intensity = 1.5f;
        lighting.shadows_enabled = false;

        const RendererFrameCapture lit =
            require_capture(render_capture(scene, p_backend, lighting), "lit material scene");
        SceneLighting ambient_only = lighting;
        ambient_only.directional_intensity = 0.0f;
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

    void validate_shadow_response(RendererBackend p_backend)
    {
        SceneLighting lighting;
        const CpuStaticScene scene = make_shadow_scene(lighting);
        SceneLighting no_shadows = lighting;
        no_shadows.shadows_enabled = false;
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
        validate_shadow_response(backend);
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
