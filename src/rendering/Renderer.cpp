#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define GLFW_EXPOSE_NATIVE_WIN32
#elif defined(__linux__)
#define GLFW_EXPOSE_NATIVE_X11
#endif

#include "wednesday/rendering/Renderer.hpp"
#include "wednesday/rendering/RenderSceneData.hpp"
#include "wednesday/rendering/RenderFrameAdapter.hpp"
#include "wednesday/rendering/FreeLookCameraController.hpp"

#include "wednesday/assets/AssetPipeline.hpp"

#include <GLFW/glfw3.h>
#include <GLFW/glfw3native.h>
#include <stb_image.h>

#include "Common/interface/RefCntAutoPtr.hpp"
#include "Graphics/GraphicsEngine/interface/Buffer.h"
#include "Graphics/GraphicsEngine/interface/DeviceContext.h"
#include "Graphics/GraphicsEngine/interface/Fence.h"
#include "Graphics/GraphicsEngine/interface/PipelineState.h"
#include "Graphics/GraphicsEngine/interface/Sampler.h"
#include "Graphics/GraphicsEngine/interface/RenderDevice.h"
#include "Graphics/GraphicsEngine/interface/Shader.h"
#include "Graphics/GraphicsEngine/interface/ShaderResourceBinding.h"
#include "Graphics/GraphicsEngine/interface/Texture.h"
#include "Graphics/GraphicsEngine/interface/SwapChain.h"
#include "Graphics/GraphicsTools/interface/MapHelper.hpp"
#include "Platforms/interface/NativeWindow.h"

#if defined(_WIN32)
#include "Graphics/GraphicsEngineD3D12/interface/EngineFactoryD3D12.h"
#endif

#if defined(_WIN32) || defined(__linux__)
#include "Graphics/GraphicsEngineVulkan/interface/EngineFactoryVk.h"
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace Wesd::rendering
{
    namespace
    {
        void input_key_callback(GLFWwindow* p_window, int p_key, int, int p_action, int)
        {
            auto* input = static_cast<InputBus*>(glfwGetWindowUserPointer(p_window));
            if (input == nullptr || p_key == GLFW_KEY_UNKNOWN)
                return;

            InputAction action;
            switch (p_action)
            {
            case GLFW_PRESS:
            case GLFW_REPEAT:
                action = InputAction::Press;
                break;
            case GLFW_RELEASE:
                action = InputAction::Release;
                break;
            default:
                return;
            }
            input->post(KeyInputEvent{static_cast<KeyCode>(p_key), action,
                                      p_action == GLFW_REPEAT});
        }

        void input_mouse_button_callback(GLFWwindow* p_window, int p_button, int p_action, int)
        {
            auto* input = static_cast<InputBus*>(glfwGetWindowUserPointer(p_window));
            if (input == nullptr || p_button < GLFW_MOUSE_BUTTON_1 ||
                p_button > GLFW_MOUSE_BUTTON_LAST)
                return;

            if (p_action == GLFW_PRESS || p_action == GLFW_RELEASE)
            {
                input->post(MouseButtonInputEvent{
                    static_cast<MouseButton>(p_button),
                    p_action == GLFW_PRESS ? InputAction::Press : InputAction::Release});
            }
        }

        void input_cursor_position_callback(GLFWwindow* p_window, double p_x, double p_y)
        {
            auto* input = static_cast<InputBus*>(glfwGetWindowUserPointer(p_window));
            if (input != nullptr)
                input->post(MouseMoveInputEvent{{p_x, p_y}});
        }

        void input_scroll_callback(GLFWwindow* p_window, double p_x_offset, double p_y_offset)
        {
            auto* input = static_cast<InputBus*>(glfwGetWindowUserPointer(p_window));
            if (input != nullptr)
                input->post(MouseScrollInputEvent{{p_x_offset, p_y_offset}});
        }

        void input_focus_callback(GLFWwindow* p_window, int p_focused)
        {
            auto* input = static_cast<InputBus*>(glfwGetWindowUserPointer(p_window));
            if (input != nullptr)
                input->post(FocusInputEvent{p_focused == GLFW_TRUE});
        }

        class GlfwLifetime final
        {
          public:
            ~GlfwLifetime()
            {
                if (m_initialized)
                    glfwTerminate();
            }

            bool initialize(std::string& r_error)
            {
                if (glfwInit() == GLFW_TRUE)
                {
                    m_initialized = true;
                    return true;
                }

                const char* description = nullptr;
                const int code = glfwGetError(&description);
                r_error = "GLFW initialization failed";
                if (description != nullptr)
                    r_error += ": " + std::string(description);
                else if (code != GLFW_NO_ERROR)
                    r_error += " (error " + std::to_string(code) + ")";
                return false;
            }

          private:
            bool m_initialized = false;
        };

        struct WindowDeleter
        {
            void operator()(GLFWwindow* p_window) const
            {
                if (p_window != nullptr)
                    glfwDestroyWindow(p_window);
            }
        };

        const char* backend_name(RendererBackend p_backend)
        {
            return p_backend == RendererBackend::D3D12 ? "D3D12" : "Vulkan";
        }

        constexpr float shadow_receiver_bias = 0.0015f;

        bool bmp_row_stride(std::uint32_t p_width, std::uint32_t p_height,
                            std::uint32_t& r_stride, std::string& r_diagnostic)
        {
            const std::uint64_t stride =
                (static_cast<std::uint64_t>(p_width) * 3 + 3) & ~std::uint64_t{3};
            const std::uint64_t file_size = 54 + stride * p_height;
            if (p_width == 0 || p_height == 0 ||
                p_width > static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max()) ||
                p_height >
                    static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max()) ||
                stride > std::numeric_limits<std::uint32_t>::max() ||
                file_size > std::numeric_limits<std::uint32_t>::max())
            {
                r_diagnostic = "Shadow capture image dimensions exceed the BMP format limits.";
                return false;
            }
            r_stride = static_cast<std::uint32_t>(stride);
            return true;
        }

        void write_u16(std::ostream& p_stream, std::uint16_t p_value)
        {
            p_stream.put(static_cast<char>(p_value & 0xff));
            p_stream.put(static_cast<char>((p_value >> 8) & 0xff));
        }

        void write_u32(std::ostream& p_stream, std::uint32_t p_value)
        {
            for (unsigned int shift = 0; shift < 32; shift += 8)
                p_stream.put(static_cast<char>((p_value >> shift) & 0xff));
        }

        bool write_bmp_header(std::ostream& p_stream, std::uint32_t p_width,
                              std::uint32_t p_height, std::uint32_t p_row_stride,
                              std::string& r_diagnostic)
        {
            const std::uint32_t image_size = p_row_stride * p_height;
            p_stream.put('B');
            p_stream.put('M');
            write_u32(p_stream, 54 + image_size);
            write_u32(p_stream, 0);
            write_u32(p_stream, 54);
            write_u32(p_stream, 40);
            write_u32(p_stream, p_width);
            write_u32(p_stream, p_height);
            write_u16(p_stream, 1);
            write_u16(p_stream, 24);
            write_u32(p_stream, 0);
            write_u32(p_stream, image_size);
            write_u32(p_stream, 2835);
            write_u32(p_stream, 2835);
            write_u32(p_stream, 0);
            write_u32(p_stream, 0);
            if (!p_stream)
            {
                r_diagnostic = "Failed to write a shadow capture BMP header.";
                return false;
            }
            return true;
        }

        bool write_color_bmp(const std::filesystem::path& p_path,
                             const Diligent::TextureDesc& p_description,
                             const Diligent::MappedTextureSubresource& p_mapped,
                             std::string& r_diagnostic)
        {
            const bool bgra = p_description.Format == Diligent::TEX_FORMAT_BGRA8_UNORM ||
                              p_description.Format == Diligent::TEX_FORMAT_BGRA8_UNORM_SRGB;
            const bool rgba = p_description.Format == Diligent::TEX_FORMAT_RGBA8_UNORM ||
                              p_description.Format == Diligent::TEX_FORMAT_RGBA8_UNORM_SRGB;
            if (!bgra && !rgba)
            {
                r_diagnostic = "Shadow capture does not support the swap-chain color format.";
                return false;
            }

            std::uint32_t row_stride = 0;
            if (!bmp_row_stride(p_description.Width, p_description.Height, row_stride,
                                r_diagnostic))
                return false;
            std::ofstream output(p_path, std::ios::binary);
            if (!output)
            {
                r_diagnostic = "Failed to open final-render capture file '" + p_path.string() +
                               "'.";
                return false;
            }
            if (!write_bmp_header(output, p_description.Width, p_description.Height, row_stride,
                                  r_diagnostic))
                return false;

            std::vector<char> row(row_stride, 0);
            const auto* pixels = static_cast<const std::uint8_t*>(p_mapped.pData);
            for (std::uint32_t y = p_description.Height; y > 0; --y)
            {
                const auto* source = pixels + static_cast<std::size_t>(y - 1) * p_mapped.Stride;
                for (std::uint32_t x = 0; x < p_description.Width; ++x)
                {
                    const std::size_t source_index = static_cast<std::size_t>(x) * 4;
                    const std::size_t target_index = static_cast<std::size_t>(x) * 3;
                    row[target_index] = static_cast<char>(source[source_index + (bgra ? 0 : 2)]);
                    row[target_index + 1] = static_cast<char>(source[source_index + 1]);
                    row[target_index + 2] = static_cast<char>(source[source_index + (bgra ? 2 : 0)]);
                }
                output.write(row.data(), static_cast<std::streamsize>(row.size()));
            }
            if (!output)
            {
                r_diagnostic = "Failed to write final-render capture file '" + p_path.string() +
                               "'.";
                return false;
            }
            return true;
        }

        bool write_shadow_depth_bmp(const std::filesystem::path& p_path,
                                    const Diligent::TextureDesc& p_description,
                                    const Diligent::MappedTextureSubresource& p_mapped,
                                    std::string& r_diagnostic)
        {
            if (p_description.Format != Diligent::TEX_FORMAT_D32_FLOAT)
            {
                r_diagnostic = "Shadow capture expected a 32-bit floating-point depth texture.";
                return false;
            }

            std::uint32_t row_stride = 0;
            if (!bmp_row_stride(p_description.Width, p_description.Height, row_stride,
                                r_diagnostic))
                return false;
            std::ofstream output(p_path, std::ios::binary);
            if (!output)
            {
                r_diagnostic = "Failed to open shadow-map capture file '" + p_path.string() +
                               "'.";
                return false;
            }
            if (!write_bmp_header(output, p_description.Width, p_description.Height, row_stride,
                                  r_diagnostic))
                return false;

            std::vector<char> row(row_stride, 0);
            const auto* pixels = static_cast<const std::uint8_t*>(p_mapped.pData);
            for (std::uint32_t y = p_description.Height; y > 0; --y)
            {
                const auto* source = pixels + static_cast<std::size_t>(y - 1) * p_mapped.Stride;
                for (std::uint32_t x = 0; x < p_description.Width; ++x)
                {
                    float depth = 1.0f;
                    std::memcpy(&depth, source + static_cast<std::size_t>(x) * sizeof(float),
                                sizeof(depth));
                    if (!std::isfinite(depth) || depth < 0.0f || depth > 1.0f)
                    {
                        r_diagnostic = "Shadow map readback contains an invalid depth value.";
                        return false;
                    }
                    const auto value = static_cast<std::uint8_t>(
                        std::lround((1.0f - depth) * 255.0f));
                    const std::size_t target_index = static_cast<std::size_t>(x) * 3;
                    row[target_index] = static_cast<char>(value);
                    row[target_index + 1] = static_cast<char>(value);
                    row[target_index + 2] = static_cast<char>(value);
                }
                output.write(row.data(), static_cast<std::streamsize>(row.size()));
            }
            if (!output)
            {
                r_diagnostic = "Failed to write shadow-map capture file '" + p_path.string() +
                               "'.";
                return false;
            }
            return true;
        }

        bool capture_shadow_debug_images(Diligent::IRenderDevice* p_device,
                                         Diligent::IDeviceContext* p_context,
                                         Diligent::ITexture* p_shadow_texture,
                                         Diligent::ITexture* p_color_texture,
                                         const std::filesystem::path& p_directory,
                                         std::string& r_diagnostic)
        {
            std::error_code error;
            std::filesystem::create_directories(p_directory, error);
            if (error)
            {
                r_diagnostic = "Failed to create shadow capture directory '" +
                               p_directory.string() + "': " + error.message();
                return false;
            }

            const auto create_staging_texture =
                [&](Diligent::ITexture* p_source, const char* p_name,
                    Diligent::RefCntAutoPtr<Diligent::ITexture>& r_staging)
            {
                Diligent::TextureDesc description = p_source->GetDesc();
                description.Name = p_name;
                description.BindFlags = Diligent::BIND_NONE;
                description.Usage = Diligent::USAGE_STAGING;
                description.CPUAccessFlags = Diligent::CPU_ACCESS_READ;
                p_device->CreateTexture(description, nullptr, &r_staging);
                if (!r_staging)
                {
                    r_diagnostic = std::string("Failed to create staging texture for ") + p_name +
                                   ".";
                    return false;
                }
                Diligent::CopyTextureAttribs copy{
                    p_source, Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION, r_staging,
                    Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION};
                p_context->CopyTexture(copy);
                return true;
            };

            Diligent::RefCntAutoPtr<Diligent::ITexture> shadow_staging;
            Diligent::RefCntAutoPtr<Diligent::ITexture> color_staging;
            Diligent::FenceDesc fence_description;
            fence_description.Name = "Wednesday shadow capture fence";
            Diligent::RefCntAutoPtr<Diligent::IFence> capture_fence;
            p_device->CreateFence(fence_description, &capture_fence);
            if (!capture_fence)
            {
                r_diagnostic = "Failed to create a fence for shadow capture readback.";
                return false;
            }
            if (!create_staging_texture(p_shadow_texture, "Wednesday shadow capture staging",
                                        shadow_staging) ||
                !create_staging_texture(p_color_texture, "Wednesday frame capture staging",
                                        color_staging))
                return false;
            p_context->EnqueueSignal(capture_fence, 1);
            p_context->Flush();
            capture_fence->Wait(1);

            const auto map_and_write =
                [&](Diligent::ITexture* p_staging, const std::filesystem::path& p_path,
                    bool p_shadow_depth)
            {
                Diligent::MappedTextureSubresource mapped;
                p_context->MapTextureSubresource(p_staging, 0, 0, Diligent::MAP_READ,
                                                  Diligent::MAP_FLAG_DO_NOT_WAIT, nullptr, mapped);
                if (mapped.pData == nullptr)
                {
                    r_diagnostic = "Failed to map a shadow capture staging texture.";
                    return false;
                }
                const Diligent::TextureDesc& description = p_staging->GetDesc();
                const bool saved = p_shadow_depth
                    ? write_shadow_depth_bmp(p_path, description, mapped, r_diagnostic)
                    : write_color_bmp(p_path, description, mapped, r_diagnostic);
                p_context->UnmapTextureSubresource(p_staging, 0, 0);
                return saved;
            };

            return map_and_write(shadow_staging, p_directory / "shadow-map.bmp", true) &&
                   map_and_write(color_staging, p_directory / "final-render.bmp", false);
        }

        bool make_native_window(GLFWwindow* p_window, Diligent::NativeWindow& r_native)
        {
#if defined(_WIN32)
            r_native.hWnd = glfwGetWin32Window(p_window);
            return r_native.hWnd != nullptr;
#elif defined(__linux__)
            r_native.WindowId = static_cast<Diligent::Uint32>(glfwGetX11Window(p_window));
            r_native.pDisplay = glfwGetX11Display();
            return r_native.WindowId != 0 && r_native.pDisplay != nullptr;
#else
            (void)p_window;
            (void)r_native;
            return false;
#endif
        }

        bool create_scene_pipeline(Diligent::IRenderDevice* p_device,
                                   const Diligent::SwapChainDesc& p_swap_chain_desc,
                                   Diligent::RefCntAutoPtr<Diligent::IPipelineState>& r_pipeline,
                                   Diligent::RefCntAutoPtr<Diligent::IPipelineState>&
                                       r_transparent_pipeline,
                                   Diligent::RefCntAutoPtr<Diligent::IPipelineState>&
                                       r_shadow_pipeline,
                                   std::string& r_diagnostic)
        {
            constexpr char vertex_source[] = R"(
struct VSInput
{
    float3 Position : ATTRIB0;
    float2 TexCoord : ATTRIB1;
    float3 Normal : ATTRIB2;
    float4 TransformX : ATTRIB3;
    float4 TransformY : ATTRIB4;
    float4 TransformZ : ATTRIB5;
    float4 TransformW : ATTRIB6;
    float3 NormalTransformX : ATTRIB7;
    float3 NormalTransformY : ATTRIB8;
    float3 NormalTransformZ : ATTRIB9;
    float4 WorldTransformX : ATTRIB10;
    float4 WorldTransformY : ATTRIB11;
    float4 WorldTransformZ : ATTRIB12;
    float4 WorldTransformW : ATTRIB13;
};

struct PSInput
{
    float4 Position : SV_POSITION;
    float2 TexCoord : TEX_COORD;
    float3 Normal : NORMAL;
    float3 WorldPosition : WORLD_POSITION;
};

void main(in VSInput Input, out PSInput Output)
{
    float4 Position = float4(Input.Position, 1.0);
    Output.Position = float4(dot(Position, Input.TransformX),
                             dot(Position, Input.TransformY),
                             dot(Position, Input.TransformZ),
                             dot(Position, Input.TransformW));
    Output.TexCoord = Input.TexCoord;
    Output.Normal = float3(dot(Input.Normal, Input.NormalTransformX),
                           dot(Input.Normal, Input.NormalTransformY),
                           dot(Input.Normal, Input.NormalTransformZ));
    Output.WorldPosition = float3(dot(Position, Input.WorldTransformX),
                                  dot(Position, Input.WorldTransformY),
                                  dot(Position, Input.WorldTransformZ));
}
)";
            constexpr char pixel_source[] = R"(
struct PSInput
{
    float4 Position : SV_POSITION;
    float2 TexCoord : TEX_COORD;
    float3 Normal : NORMAL;
    float3 WorldPosition : WORLD_POSITION;
};

struct PSOutput
{
    float4 Color : SV_TARGET;
};

Texture2DArray<float> ShadowMap;
SamplerState ShadowSampler;
Texture2D BaseColorTexture;
SamplerState BaseColorSampler;
Texture2D MetallicRoughnessTexture;
SamplerState MetallicRoughnessSampler;
Texture2D NormalTexture;
SamplerState NormalSampler;
Texture2D<float4> EnvironmentMap;
SamplerState EnvironmentSampler;

cbuffer MaterialConstants
{
    float4 BaseColorFactor;
    float AlphaCutoff;
    uint AlphaMode;
    float MetallicFactor;
    float RoughnessFactor;
    float NormalScale;
    float4 MaterialPadding;
};

struct DirectionalLight
{
    float4 Direction;
    float4 ColorIntensity;
};

cbuffer LightingConstants
{
    float4 ViewDirection;
    float4 CameraPosition;
    float4 CameraForward;
    uint DirectionalLightCount;
    uint ShadowEnabled;
    uint ShadowCascadeCount;
    float ShadowTexelSize;
    float ShadowDepthBias;
    float EnvironmentMaxMip;
    uint EnvironmentEnabled;
    uint LightingPadding;
    float4 CascadeSplitDepths;
    float4 CascadeBlendStarts;
    float4 ShadowTransformX[3];
    float4 ShadowTransformY[3];
    float4 ShadowTransformZ[3];
    float4 ShadowTransformW[3];
    DirectionalLight DirectionalLights[4];
};

float2 EnvironmentUv(float3 Direction)
{
    const float Pi = 3.14159265359;
    Direction = normalize(Direction);
    return float2(atan2(Direction.z, Direction.x) / (2.0 * Pi) + 0.5,
                  0.5 - asin(clamp(Direction.y, -1.0, 1.0)) / Pi);
}

float3 ApplyNormalMap(float3 GeometricNormal, float3 WorldPosition, float2 TexCoord)
{
    float3 PerturbedNormal = GeometricNormal;
    const float3 EncodedNormal = NormalTexture.Sample(NormalSampler, TexCoord).xyz;
    float3 TangentNormal = EncodedNormal * 2.0 - 1.0;
    TangentNormal.xy *= NormalScale;
    const float TangentNormalLengthSquared = dot(TangentNormal, TangentNormal);
    if (TangentNormalLengthSquared > 0.00000001)
    {
        TangentNormal *= rsqrt(TangentNormalLengthSquared);

        const float3 PositionDx = ddx(WorldPosition);
        const float3 PositionDy = ddy(WorldPosition);
        const float2 TexCoordDx = ddx(TexCoord);
        const float2 TexCoordDy = ddy(TexCoord);
        const float Determinant = TexCoordDx.x * TexCoordDy.y -
                                  TexCoordDx.y * TexCoordDy.x;
        if (abs(Determinant) > 0.00000001)
        {
            const float InverseDeterminant = 1.0 / Determinant;
            float3 Tangent =
                (PositionDx * TexCoordDy.y - PositionDy * TexCoordDx.y) *
                InverseDeterminant;
            float3 Bitangent =
                (PositionDy * TexCoordDx.x - PositionDx * TexCoordDy.x) *
                InverseDeterminant;
            Tangent -= GeometricNormal * dot(GeometricNormal, Tangent);
            const float TangentLengthSquared = dot(Tangent, Tangent);
            if (TangentLengthSquared > 0.00000001)
            {
                Tangent *= rsqrt(TangentLengthSquared);
                Bitangent -= GeometricNormal * dot(GeometricNormal, Bitangent);
                Bitangent -= Tangent * dot(Tangent, Bitangent);
                const float Handedness =
                    dot(cross(GeometricNormal, Tangent), Bitangent) < 0.0
                        ? -1.0
                        : 1.0;
                Bitangent = normalize(cross(GeometricNormal, Tangent)) * Handedness;
                PerturbedNormal =
                    normalize(Tangent * TangentNormal.x +
                              Bitangent * TangentNormal.y +
                              GeometricNormal * TangentNormal.z);
            }
        }
    }
    return PerturbedNormal;
}

float SampleShadowCascade(float3 WorldPosition, uint CascadeIndex)
{
    float Visibility = 1.0;
    const float4 Position = float4(WorldPosition, 1.0);
    const float4 LightPosition = float4(
        dot(Position, ShadowTransformX[CascadeIndex]),
        dot(Position, ShadowTransformY[CascadeIndex]),
        dot(Position, ShadowTransformZ[CascadeIndex]),
        dot(Position, ShadowTransformW[CascadeIndex]));
    if (abs(LightPosition.w) > 0.000001)
    {
        float3 LightNdc = LightPosition.xyz / LightPosition.w;
        if (LightNdc.x >= -1.0 && LightNdc.x <= 1.0 &&
            LightNdc.y >= -1.0 && LightNdc.y <= 1.0 &&
            LightNdc.z >= 0.0 && LightNdc.z <= 1.0)
        {
            const float2 ShadowUv =
                float2(LightNdc.x * 0.5 + 0.5, 0.5 - LightNdc.y * 0.5);
            float VisibilitySum = 0.0;
            for (int Y = -1; Y <= 1; ++Y)
            {
                for (int X = -1; X <= 1; ++X)
                {
                    const float StoredDepth = ShadowMap.SampleLevel(
                        ShadowSampler,
                        float3(ShadowUv + float2(X, Y) * ShadowTexelSize,
                               (float)CascadeIndex),
                        0);
                    VisibilitySum +=
                        LightNdc.z - ShadowDepthBias <= StoredDepth ? 1.0 : 0.0;
                }
            }
            Visibility = VisibilitySum / 9.0;
        }
    }
    return Visibility;
}

void SampleShadow(float3 WorldPosition, out float Visibility)
{
    Visibility = 1.0;
    if (ShadowCascadeCount == 0)
        return;

    const float ViewDepth = dot(WorldPosition - CameraPosition.xyz, CameraForward.xyz);
    uint CascadeIndex = 0;
    while (CascadeIndex + 1 < ShadowCascadeCount &&
           ViewDepth > CascadeSplitDepths[CascadeIndex])
        ++CascadeIndex;
    Visibility = SampleShadowCascade(WorldPosition, CascadeIndex);
    if (CascadeIndex + 1 < ShadowCascadeCount &&
        ViewDepth > CascadeBlendStarts[CascadeIndex])
    {
        const float BlendRange =
            max(CascadeSplitDepths[CascadeIndex] - CascadeBlendStarts[CascadeIndex], 0.0001);
        const float Blend = saturate(
            (ViewDepth - CascadeBlendStarts[CascadeIndex]) / BlendRange);
        const float NextVisibility =
            SampleShadowCascade(WorldPosition, CascadeIndex + 1);
        Visibility = lerp(Visibility, NextVisibility, Blend);
    }
}

void main(in PSInput Input, out PSOutput Output)
{
    float4 BaseColor = BaseColorTexture.Sample(BaseColorSampler, Input.TexCoord) * BaseColorFactor;
    if (AlphaMode == 1 && BaseColor.a < AlphaCutoff)
        discard;

    const float Pi = 3.14159265359;
    float3 Normal = normalize(Input.Normal);
    Normal = ApplyNormalMap(Normal, Input.WorldPosition, Input.TexCoord);
    float3 View = normalize(ViewDirection.xyz);
    float4 MetallicRoughness =
        MetallicRoughnessTexture.Sample(MetallicRoughnessSampler, Input.TexCoord);
    float Metallic = saturate(MetallicFactor * MetallicRoughness.b);
    float Roughness = clamp(RoughnessFactor * MetallicRoughness.g, 0.045, 1.0);
    float3 F0 = lerp(0.04.xxx, BaseColor.rgb, Metallic);
    float3 DirectLighting = 0.0.xxx;

    for (uint LightIndex = 0; LightIndex < DirectionalLightCount; ++LightIndex)
    {
        float3 Light = normalize(-DirectionalLights[LightIndex].Direction.xyz);
        float3 HalfVector = normalize(View + Light);
        float NdotL = saturate(dot(Normal, Light));
        float NdotV = max(saturate(dot(Normal, View)), 0.001);
        float NdotH = saturate(dot(Normal, HalfVector));
        float VdotH = saturate(dot(View, HalfVector));
        float Alpha = Roughness * Roughness;
        float AlphaSquared = Alpha * Alpha;
        float Denominator = NdotH * NdotH * (AlphaSquared - 1.0) + 1.0;
        float Distribution = AlphaSquared /
            max(Pi * Denominator * Denominator, 0.000001);
        float GeometryK = (Roughness + 1.0) * (Roughness + 1.0) / 8.0;
        float GeometryView = NdotV / max(NdotV * (1.0 - GeometryK) + GeometryK, 0.000001);
        float GeometryLight = NdotL /
            max(NdotL * (1.0 - GeometryK) + GeometryK, 0.000001);
        float3 Fresnel = F0 + (1.0 - F0) * pow(1.0 - VdotH, 5.0);
        float3 Specular = Distribution * GeometryView * GeometryLight * Fresnel /
            max(4.0 * NdotV * NdotL, 0.0001);
        float3 DiffuseWeight = (1.0 - Fresnel) * (1.0 - Metallic);
        float3 Radiance = DirectionalLights[LightIndex].ColorIntensity.rgb *
            DirectionalLights[LightIndex].ColorIntensity.a;
        float Shadow = 1.0;
        if (ShadowEnabled != 0 && DirectionalLights[LightIndex].Direction.w > 0.5)
            SampleShadow(Input.WorldPosition, Shadow);
        DirectLighting +=
            (DiffuseWeight * BaseColor.rgb / Pi + Specular) * Radiance * NdotL * Shadow;
    }

    float3 Ambient = BaseColor.rgb * (1.0 - Metallic) * 0.025;
    float3 EnvironmentSpecular = 0.0.xxx;
    if (EnvironmentEnabled != 0)
    {
        float3 DiffuseEnvironment =
            EnvironmentMap.SampleLevel(EnvironmentSampler, EnvironmentUv(Normal),
                                       EnvironmentMaxMip).rgb;
        Ambient = DiffuseEnvironment * BaseColor.rgb * (1.0 - Metallic);
        float3 Reflection = reflect(-View, Normal);
        float3 SpecularEnvironment =
            EnvironmentMap.SampleLevel(EnvironmentSampler, EnvironmentUv(Reflection),
                                       Roughness * EnvironmentMaxMip).rgb;
        float NdotV = max(saturate(dot(Normal, View)), 0.001);
        float3 EnvironmentFresnel =
            F0 + (1.0 - F0) * pow(1.0 - NdotV, 5.0);
        EnvironmentSpecular = SpecularEnvironment * EnvironmentFresnel;
    }
    float3 LinearColor = max(DirectLighting + Ambient + EnvironmentSpecular, 0.0.xxx);
    float3 ToneMapped = LinearColor / (LinearColor + 1.0.xxx);
    Output.Color = float4(pow(ToneMapped, 1.0 / 2.2), BaseColor.a);
}
)";
            constexpr char shadow_vertex_source[] = R"(
struct VSInput
{
    float3 Position : ATTRIB0;
    float2 TexCoord : ATTRIB1;
    float4 WorldTransformX : ATTRIB10;
    float4 WorldTransformY : ATTRIB11;
    float4 WorldTransformZ : ATTRIB12;
    float4 WorldTransformW : ATTRIB13;
};

struct PSInput
{
    float4 Position : SV_POSITION;
    float2 TexCoord : TEX_COORD;
};

cbuffer ShadowConstants
{
    float4 ShadowTransformX;
    float4 ShadowTransformY;
    float4 ShadowTransformZ;
    float4 ShadowTransformW;
};

void main(in VSInput Input, out PSInput Output)
{
    float4 Position = float4(Input.Position, 1.0);
    float4 WorldPosition = float4(dot(Position, Input.WorldTransformX),
                                  dot(Position, Input.WorldTransformY),
                                  dot(Position, Input.WorldTransformZ),
                                  dot(Position, Input.WorldTransformW));
    Output.Position = float4(dot(WorldPosition, ShadowTransformX),
                             dot(WorldPosition, ShadowTransformY),
                             dot(WorldPosition, ShadowTransformZ),
                             dot(WorldPosition, ShadowTransformW));
    Output.TexCoord = Input.TexCoord;
}
)";
            constexpr char shadow_pixel_source[] = R"(
struct PSInput
{
    float4 Position : SV_POSITION;
    float2 TexCoord : TEX_COORD;
};

Texture2D BaseColorTexture;
SamplerState BaseColorSampler;

cbuffer MaterialConstants
{
    float4 BaseColorFactor;
    float AlphaCutoff;
    uint AlphaMode;
    float MetallicFactor;
    float RoughnessFactor;
};

void main(in PSInput Input)
{
    if (AlphaMode == 1 &&
        BaseColorTexture.Sample(BaseColorSampler, Input.TexCoord).a * BaseColorFactor.a <
            AlphaCutoff)
        discard;
}
)";
            Diligent::RefCntAutoPtr<Diligent::IShader> vertex_shader;
            Diligent::ShaderCreateInfo shader_info;
            shader_info.SourceLanguage = Diligent::SHADER_SOURCE_LANGUAGE_HLSL;
            shader_info.Desc.UseCombinedTextureSamplers = false;
            shader_info.EntryPoint = "main";
            shader_info.Source = vertex_source;
            shader_info.Desc.Name = "Wednesday static-scene vertex shader";
            shader_info.Desc.ShaderType = Diligent::SHADER_TYPE_VERTEX;
            p_device->CreateShader(shader_info, &vertex_shader);
            if (!vertex_shader)
            {
                r_diagnostic = "DiligentCore failed to compile the scene vertex shader.";
                return false;
            }

            Diligent::RefCntAutoPtr<Diligent::IShader> pixel_shader;
            shader_info.Source = pixel_source;
            shader_info.Desc.Name = "Wednesday static-scene pixel shader";
            shader_info.Desc.ShaderType = Diligent::SHADER_TYPE_PIXEL;
            p_device->CreateShader(shader_info, &pixel_shader);
            if (!pixel_shader)
            {
                r_diagnostic = "DiligentCore failed to compile the scene pixel shader.";
                return false;
            }
            Diligent::RefCntAutoPtr<Diligent::IShader> shadow_vertex_shader;
            shader_info.Source = shadow_vertex_source;
            shader_info.Desc.Name = "Wednesday shadow vertex shader";
            shader_info.Desc.ShaderType = Diligent::SHADER_TYPE_VERTEX;
            p_device->CreateShader(shader_info, &shadow_vertex_shader);
            if (!shadow_vertex_shader)
            {
                r_diagnostic = "DiligentCore failed to compile the shadow vertex shader.";
                return false;
            }
            Diligent::RefCntAutoPtr<Diligent::IShader> shadow_pixel_shader;
            shader_info.Source = shadow_pixel_source;
            shader_info.Desc.Name = "Wednesday shadow alpha-mask shader";
            shader_info.Desc.ShaderType = Diligent::SHADER_TYPE_PIXEL;
            p_device->CreateShader(shader_info, &shadow_pixel_shader);
            if (!shadow_pixel_shader)
            {
                r_diagnostic = "DiligentCore failed to compile the shadow pixel shader.";
                return false;
            }

            Diligent::LayoutElement layout[] = {
                {0, 0, 3, Diligent::VT_FLOAT32, Diligent::False},
                {1, 0, 2, Diligent::VT_FLOAT32, Diligent::False},
                {2, 0, 3, Diligent::VT_FLOAT32, Diligent::False},
                {3, 1, 4, Diligent::VT_FLOAT32, Diligent::False},
                {4, 1, 4, Diligent::VT_FLOAT32, Diligent::False},
                {5, 1, 4, Diligent::VT_FLOAT32, Diligent::False},
                {6, 1, 4, Diligent::VT_FLOAT32, Diligent::False},
                {7, 1, 3, Diligent::VT_FLOAT32, Diligent::False},
                {8, 1, 3, Diligent::VT_FLOAT32, Diligent::False},
                {9, 1, 3, Diligent::VT_FLOAT32, Diligent::False},
                {10, 1, 4, Diligent::VT_FLOAT32, Diligent::False},
                {11, 1, 4, Diligent::VT_FLOAT32, Diligent::False},
                {12, 1, 4, Diligent::VT_FLOAT32, Diligent::False},
                {13, 1, 4, Diligent::VT_FLOAT32, Diligent::False}};
            constexpr std::array<std::size_t, 11> instance_offsets{
                offsetof(RenderInstance, clip_transform_x),
                offsetof(RenderInstance, clip_transform_y),
                offsetof(RenderInstance, clip_transform_z),
                offsetof(RenderInstance, clip_transform_w),
                offsetof(RenderInstance, normal_transform_x),
                offsetof(RenderInstance, normal_transform_y),
                offsetof(RenderInstance, normal_transform_z),
                offsetof(RenderInstance, world_transform_x),
                offsetof(RenderInstance, world_transform_y),
                offsetof(RenderInstance, world_transform_z),
                offsetof(RenderInstance, world_transform_w)};
            for (std::size_t index = 3; index < std::size(layout); ++index)
            {
                layout[index].RelativeOffset =
                    static_cast<Diligent::Uint32>(instance_offsets[index - 3]);
                layout[index].Stride =
                    static_cast<Diligent::Uint32>(sizeof(RenderInstance));
                layout[index].Frequency = Diligent::INPUT_ELEMENT_FREQUENCY_PER_INSTANCE;
                layout[index].InstanceDataStepRate = 1;
            }
            Diligent::GraphicsPipelineStateCreateInfo pipeline_info;
            pipeline_info.PSODesc.Name = "Wednesday static-scene pipeline";
            pipeline_info.GraphicsPipeline.NumRenderTargets = 1;
            pipeline_info.GraphicsPipeline.RTVFormats[0] = p_swap_chain_desc.ColorBufferFormat;
            pipeline_info.GraphicsPipeline.DSVFormat = p_swap_chain_desc.DepthBufferFormat;
            pipeline_info.GraphicsPipeline.PrimitiveTopology =
                Diligent::PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
            pipeline_info.GraphicsPipeline.RasterizerDesc.CullMode = Diligent::CULL_MODE_NONE;
            pipeline_info.GraphicsPipeline.RasterizerDesc.FillMode = Diligent::FILL_MODE_SOLID;
            pipeline_info.GraphicsPipeline.DepthStencilDesc.DepthEnable = Diligent::True;
            pipeline_info.GraphicsPipeline.DepthStencilDesc.DepthWriteEnable = Diligent::True;
            pipeline_info.GraphicsPipeline.InputLayout.LayoutElements = layout;
            pipeline_info.GraphicsPipeline.InputLayout.NumElements =
                static_cast<Diligent::Uint32>(std::size(layout));
            pipeline_info.pVS = vertex_shader;
            pipeline_info.pPS = pixel_shader;
            pipeline_info.PSODesc.ResourceLayout.DefaultVariableType =
                Diligent::SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE;
            p_device->CreateGraphicsPipelineState(pipeline_info, &r_pipeline);
            if (!r_pipeline)
            {
                r_diagnostic = "DiligentCore failed to create the scene graphics pipeline.";
                return false;
            }

            Diligent::GraphicsPipelineStateCreateInfo transparent_pipeline_info = pipeline_info;
            transparent_pipeline_info.PSODesc.Name =
                "Wednesday transparent static-scene pipeline";
            transparent_pipeline_info.GraphicsPipeline.DepthStencilDesc.DepthWriteEnable =
                Diligent::False;
            auto& transparent_blend =
                transparent_pipeline_info.GraphicsPipeline.BlendDesc.RenderTargets[0];
            transparent_blend.BlendEnable = Diligent::True;
            transparent_blend.SrcBlend = Diligent::BLEND_FACTOR_SRC_ALPHA;
            transparent_blend.DestBlend = Diligent::BLEND_FACTOR_INV_SRC_ALPHA;
            transparent_blend.BlendOp = Diligent::BLEND_OPERATION_ADD;
            transparent_blend.SrcBlendAlpha = Diligent::BLEND_FACTOR_ONE;
            transparent_blend.DestBlendAlpha = Diligent::BLEND_FACTOR_INV_SRC_ALPHA;
            transparent_blend.BlendOpAlpha = Diligent::BLEND_OPERATION_ADD;
            p_device->CreateGraphicsPipelineState(transparent_pipeline_info,
                                                  &r_transparent_pipeline);
            if (!r_transparent_pipeline)
            {
                r_diagnostic =
                    "DiligentCore failed to create the transparent scene graphics pipeline.";
                return false;
            }

            Diligent::LayoutElement shadow_layout[] = {
                {0, 0, 3, Diligent::VT_FLOAT32, Diligent::False},
                {1, 0, 2, Diligent::VT_FLOAT32, Diligent::False},
                {10, 1, 4, Diligent::VT_FLOAT32, Diligent::False},
                {11, 1, 4, Diligent::VT_FLOAT32, Diligent::False},
                {12, 1, 4, Diligent::VT_FLOAT32, Diligent::False},
                {13, 1, 4, Diligent::VT_FLOAT32, Diligent::False}};
            shadow_layout[0].Stride = static_cast<Diligent::Uint32>(sizeof(RenderVertex));
            shadow_layout[1].Stride = static_cast<Diligent::Uint32>(sizeof(RenderVertex));
            shadow_layout[2].RelativeOffset =
                static_cast<Diligent::Uint32>(offsetof(RenderInstance, world_transform_x));
            shadow_layout[3].RelativeOffset =
                static_cast<Diligent::Uint32>(offsetof(RenderInstance, world_transform_y));
            shadow_layout[4].RelativeOffset =
                static_cast<Diligent::Uint32>(offsetof(RenderInstance, world_transform_z));
            shadow_layout[5].RelativeOffset =
                static_cast<Diligent::Uint32>(offsetof(RenderInstance, world_transform_w));
            for (std::size_t index = 2; index < std::size(shadow_layout); ++index)
            {
                shadow_layout[index].Stride =
                    static_cast<Diligent::Uint32>(sizeof(RenderInstance));
                shadow_layout[index].Frequency =
                    Diligent::INPUT_ELEMENT_FREQUENCY_PER_INSTANCE;
                shadow_layout[index].InstanceDataStepRate = 1;
            }
            Diligent::GraphicsPipelineStateCreateInfo shadow_pipeline_info;
            shadow_pipeline_info.PSODesc.Name = "Wednesday directional shadow pipeline";
            shadow_pipeline_info.GraphicsPipeline.NumRenderTargets = 0;
            shadow_pipeline_info.GraphicsPipeline.DSVFormat = Diligent::TEX_FORMAT_D32_FLOAT;
            shadow_pipeline_info.GraphicsPipeline.PrimitiveTopology =
                Diligent::PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
            shadow_pipeline_info.GraphicsPipeline.RasterizerDesc.CullMode =
                Diligent::CULL_MODE_NONE;
            shadow_pipeline_info.GraphicsPipeline.RasterizerDesc.FillMode =
                Diligent::FILL_MODE_SOLID;
            shadow_pipeline_info.GraphicsPipeline.DepthStencilDesc.DepthEnable =
                Diligent::True;
            shadow_pipeline_info.GraphicsPipeline.DepthStencilDesc.DepthWriteEnable =
                Diligent::True;
            shadow_pipeline_info.GraphicsPipeline.DepthStencilDesc.DepthFunc =
                Diligent::COMPARISON_FUNC_LESS_EQUAL;
            shadow_pipeline_info.GraphicsPipeline.InputLayout.LayoutElements = shadow_layout;
            shadow_pipeline_info.GraphicsPipeline.InputLayout.NumElements =
                static_cast<Diligent::Uint32>(std::size(shadow_layout));
            shadow_pipeline_info.pVS = shadow_vertex_shader;
            shadow_pipeline_info.pPS = shadow_pixel_shader;
            shadow_pipeline_info.PSODesc.ResourceLayout.DefaultVariableType =
                Diligent::SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE;
            p_device->CreateGraphicsPipelineState(shadow_pipeline_info, &r_shadow_pipeline);
            if (!r_shadow_pipeline)
            {
                r_diagnostic =
                    "DiligentCore failed to create the directional shadow pipeline.";
                return false;
            }
            return true;
        }

        bool create_immutable_buffer(Diligent::IRenderDevice* p_device, const char* p_name,
                                     Diligent::BIND_FLAGS p_bind_flags, const void* p_data,
                                     std::size_t p_byte_count,
                                     Diligent::RefCntAutoPtr<Diligent::IBuffer>& r_buffer,
                                     std::string& r_diagnostic)
        {
            Diligent::BufferDesc description;
            description.Name = p_name;
            description.Size = static_cast<Diligent::Uint64>(p_byte_count);
            description.BindFlags = p_bind_flags;
            description.Usage = Diligent::USAGE_IMMUTABLE;
            Diligent::BufferData initial_data{p_data, description.Size};
            p_device->CreateBuffer(description, &initial_data, &r_buffer);
            if (!r_buffer)
            {
                r_diagnostic = std::string("DiligentCore failed to create ") + p_name + ".";
                return false;
            }
            return true;
        }

        struct alignas(16) MaterialConstants
        {
            std::array<float, 4> base_color{1.0f, 1.0f, 1.0f, 1.0f};
            float alpha_cutoff = 0.5f;
            std::uint32_t alpha_mode = 0;
            float metallic_factor = 1.0f;
            float roughness_factor = 1.0f;
            float normal_scale = 1.0f;
            std::array<std::uint8_t, 12> padding0{};
            std::array<float, 4> padding{};
        };
        static_assert(sizeof(MaterialConstants) == 64);

        struct alignas(16) GpuDirectionalLight
        {
            std::array<float, 4> direction{};
            std::array<float, 4> color_intensity{};
        };
        static_assert(sizeof(GpuDirectionalLight) == 32);

        struct alignas(16) LightingConstants
        {
            std::array<float, 4> view_direction{};
            std::array<float, 4> camera_position{};
            std::array<float, 4> camera_forward{};
            std::uint32_t directional_light_count = 0;
            std::uint32_t shadow_enabled = 0;
            std::uint32_t shadow_cascade_count = 0;
            float shadow_texel_size = 1.0f;
            float shadow_depth_bias = shadow_receiver_bias;
            float environment_max_mip = 0.0f;
            std::uint32_t environment_enabled = 0;
            std::uint32_t lighting_padding = 0;
            std::array<float, 4> cascade_split_depths{};
            std::array<float, 4> cascade_blend_starts{};
            std::array<std::array<float, 4>, directional_shadow_cascade_count>
                shadow_transform_x{};
            std::array<std::array<float, 4>, directional_shadow_cascade_count>
                shadow_transform_y{};
            std::array<std::array<float, 4>, directional_shadow_cascade_count>
                shadow_transform_z{};
            std::array<std::array<float, 4>, directional_shadow_cascade_count>
                shadow_transform_w{};
            std::array<GpuDirectionalLight, max_directional_lights> directional_lights{};
        };
        static_assert(sizeof(LightingConstants) == 432);

        struct alignas(16) ShadowPassConstants
        {
            std::array<float, 4> transform_x{};
            std::array<float, 4> transform_y{};
            std::array<float, 4> transform_z{};
            std::array<float, 4> transform_w{0.0f, 0.0f, 0.0f, 1.0f};
        };
        static_assert(sizeof(ShadowPassConstants) == 64);

        struct MaterialGpuResources
        {
            Diligent::RefCntAutoPtr<Diligent::IBuffer> constants;
            Diligent::RefCntAutoPtr<Diligent::ISampler> sampler;
            Diligent::RefCntAutoPtr<Diligent::ISampler> metallic_roughness_sampler;
            Diligent::RefCntAutoPtr<Diligent::ISampler> normal_sampler;
            Diligent::RefCntAutoPtr<Diligent::IShaderResourceBinding> binding;
            Diligent::RefCntAutoPtr<Diligent::IShaderResourceBinding> transparent_binding;
            Diligent::RefCntAutoPtr<Diligent::IShaderResourceBinding> shadow_binding;
        };

        struct SceneGpuResources
        {
            Diligent::RefCntAutoPtr<Diligent::ITexture> white_texture;
            Diligent::RefCntAutoPtr<Diligent::ITexture> normal_fallback_texture;
            Diligent::RefCntAutoPtr<Diligent::ITexture> shadow_map;
            Diligent::RefCntAutoPtr<Diligent::ITextureView> shadow_map_srv;
            std::array<Diligent::RefCntAutoPtr<Diligent::ITextureView>,
                       directional_shadow_cascade_count>
                shadow_map_dsvs;
            Diligent::RefCntAutoPtr<Diligent::ISampler> shadow_sampler;
            Diligent::RefCntAutoPtr<Diligent::ITexture> environment_map;
            Diligent::RefCntAutoPtr<Diligent::ITextureView> environment_map_srv;
            Diligent::RefCntAutoPtr<Diligent::ISampler> environment_sampler;
            float environment_max_mip = 0.0f;
            bool environment_enabled = false;
            std::vector<Diligent::RefCntAutoPtr<Diligent::ITexture>> base_color_images;
            std::vector<Diligent::RefCntAutoPtr<Diligent::ITexture>> data_images;
            Diligent::RefCntAutoPtr<Diligent::IBuffer> lighting_constants;
            Diligent::RefCntAutoPtr<Diligent::IBuffer> shadow_constants;
            std::vector<MaterialGpuResources> materials;
            MaterialGpuResources default_material;
        };

        bool make_lighting_constants(const std::vector<DirectionalLight>& p_lights,
                                     const RenderView& p_view,
                                     const Camera* p_camera,
                                     const std::vector<RenderShadowCascade>* p_shadow_cascades,
                                     bool p_environment_enabled,
                                     float p_environment_max_mip,
                                     LightingConstants& r_constants,
                                     std::string& r_diagnostic)
        {
            const RenderSceneValidation validation = validate_directional_lights(p_lights);
            if (!validation.succeeded())
            {
                r_diagnostic = validation.diagnostic;
                return false;
            }

            const float cos_pitch = std::cos(p_view.pitch_radians);
            const math::Vector3 default_view_direction{
                cos_pitch * std::sin(p_view.yaw_radians),
                std::sin(p_view.pitch_radians),
                cos_pitch * std::cos(p_view.yaw_radians)};
            const math::Vector3 view_direction =
                p_camera == nullptr ? default_view_direction : -p_camera->forward();
            r_constants = {};
            r_constants.view_direction = {view_direction.x, view_direction.y,
                                           view_direction.z, 0.0f};
            const math::Vector3 camera_position =
                p_camera == nullptr ? math::Vector3{} : p_camera->position();
            const math::Vector3 camera_forward =
                p_camera == nullptr ? -default_view_direction : p_camera->forward();
            r_constants.camera_position = {camera_position.x, camera_position.y,
                                            camera_position.z, 1.0f};
            r_constants.camera_forward = {camera_forward.x, camera_forward.y,
                                           camera_forward.z, 0.0f};
            r_constants.directional_light_count =
                static_cast<std::uint32_t>(p_lights.size());
            const auto shadow_light = std::find_if(
                p_lights.begin(), p_lights.end(),
                [](const DirectionalLight& p_light) { return p_light.casts_shadows; });
            r_constants.shadow_enabled =
                shadow_light != p_lights.end() && p_shadow_cascades != nullptr &&
                        !p_shadow_cascades->empty()
                    ? 1u
                    : 0u;
            if (r_constants.shadow_enabled != 0)
            {
                r_constants.shadow_cascade_count =
                    static_cast<std::uint32_t>(p_shadow_cascades->size());
                for (std::size_t index = 0; index < p_shadow_cascades->size(); ++index)
                {
                    const RenderShadowCascade& cascade = (*p_shadow_cascades)[index];
                    r_constants.cascade_split_depths[index] = cascade.split_far;
                    r_constants.cascade_blend_starts[index] = cascade.blend_start;
                    r_constants.shadow_transform_x[index] = cascade.transform_x;
                    r_constants.shadow_transform_y[index] = cascade.transform_y;
                    r_constants.shadow_transform_z[index] = cascade.transform_z;
                    r_constants.shadow_transform_w[index] = cascade.transform_w;
                }
            }
            r_constants.shadow_texel_size =
                shadow_light != p_lights.end()
                    ? 1.0f / static_cast<float>(directional_shadow_map_resolution)
                    : 1.0f;
            r_constants.shadow_depth_bias = shadow_receiver_bias;
            r_constants.environment_enabled = p_environment_enabled ? 1u : 0u;
            r_constants.environment_max_mip = p_environment_max_mip;
            for (std::size_t index = 0; index < p_lights.size(); ++index)
            {
                const DirectionalLight& source = p_lights[index];
                const math::Vector3 direction = source.direction.normalized();
                GpuDirectionalLight& destination = r_constants.directional_lights[index];
                destination.direction = {
                    direction.x, direction.y, direction.z,
                    source.casts_shadows ? 1.0f : 0.0f};
                destination.color_intensity = {source.color.x, source.color.y, source.color.z,
                                               source.intensity};
            }
            return true;
        }

        bool create_texture(Diligent::IRenderDevice* p_device,
                            const assets::CpuImage& p_image, const char* p_name, bool p_srgb,
                            Diligent::RefCntAutoPtr<Diligent::ITexture>& r_texture,
                            std::uint64_t& r_upload_bytes, std::string& r_diagnostic)
        {
            const std::uint64_t pixel_count =
                static_cast<std::uint64_t>(p_image.width) * p_image.height;
            if (p_image.width == 0 || p_image.height == 0 || p_image.channels == 0 ||
                p_image.channels > 4 ||
                pixel_count > std::numeric_limits<std::uint64_t>::max() / p_image.channels ||
                pixel_count > std::numeric_limits<std::size_t>::max() / 4 ||
                p_image.pixels.size() != pixel_count * p_image.channels)
            {
                r_diagnostic = std::string("Invalid CPU image data for texture '") + p_name + "'.";
                return false;
            }

            std::vector<std::uint8_t> rgba_pixels;
            const std::uint8_t* pixels = p_image.pixels.data();
            if (p_image.channels != 4)
            {
                rgba_pixels.resize(static_cast<std::size_t>(pixel_count) * 4);
                for (std::size_t pixel = 0; pixel < pixel_count; ++pixel)
                {
                    const std::size_t source = pixel * p_image.channels;
                    const std::size_t destination = pixel * 4;
                    if (p_image.channels <= 2)
                    {
                        rgba_pixels[destination] = p_image.pixels[source];
                        rgba_pixels[destination + 1] = p_image.pixels[source];
                        rgba_pixels[destination + 2] = p_image.pixels[source];
                        rgba_pixels[destination + 3] =
                            p_image.channels == 2 ? p_image.pixels[source + 1] : 255;
                    }
                    else
                    {
                        rgba_pixels[destination] = p_image.pixels[source];
                        rgba_pixels[destination + 1] = p_image.pixels[source + 1];
                        rgba_pixels[destination + 2] = p_image.pixels[source + 2];
                        rgba_pixels[destination + 3] = 255;
                    }
                }
                pixels = rgba_pixels.data();
            }

            Diligent::TextureDesc description;
            description.Name = p_name;
            description.Type = Diligent::RESOURCE_DIM_TEX_2D;
            description.Width = p_image.width;
            description.Height = p_image.height;
            description.MipLevels = 1;
            description.Format = p_srgb ? Diligent::TEX_FORMAT_RGBA8_UNORM_SRGB
                                         : Diligent::TEX_FORMAT_RGBA8_UNORM;
            description.BindFlags = Diligent::BIND_SHADER_RESOURCE;
            description.Usage = Diligent::USAGE_IMMUTABLE;
            Diligent::TextureSubResData subresource{
                pixels, static_cast<Diligent::Uint64>(p_image.width) * 4};
            Diligent::TextureData initial_data{&subresource, 1};
            p_device->CreateTexture(description, &initial_data, &r_texture);
            if (!r_texture)
            {
                r_diagnostic = std::string("DiligentCore failed to upload texture '") + p_name +
                               "'.";
                return false;
            }
            r_upload_bytes += pixel_count * 4;
            return true;
        }

        struct EnvironmentMapData
        {
            std::uint32_t width = 0;
            std::uint32_t height = 0;
            std::uint32_t mip_levels = 0;
            std::vector<float> rgba_pixels;
        };

        bool load_environment_map(const std::filesystem::path& p_path,
                                  EnvironmentMapData& r_environment,
                                  std::string& r_diagnostic)
        {
            std::error_code file_error;
            const std::uintmax_t file_size = std::filesystem::file_size(p_path, file_error);
            constexpr std::uintmax_t max_file_size = 256ull * 1024 * 1024;
            if (file_error || file_size == 0 || file_size > max_file_size ||
                file_size > static_cast<std::uintmax_t>(std::numeric_limits<int>::max()))
            {
                r_diagnostic = "Environment map file is missing, empty, or exceeds the supported "
                               "size: '" +
                               p_path.string() + "'.";
                return false;
            }

            std::vector<stbi_uc> file_data(static_cast<std::size_t>(file_size));
            std::ifstream input(p_path, std::ios::binary);
            if (!input ||
                !input.read(reinterpret_cast<char*>(file_data.data()),
                            static_cast<std::streamsize>(file_data.size())))
            {
                r_diagnostic = "Failed to read environment map '" + p_path.string() + "'.";
                return false;
            }
            if (stbi_is_hdr_from_memory(file_data.data(), static_cast<int>(file_data.size())) == 0)
            {
                r_diagnostic = "Environment map must be a Radiance RGBE .hdr image: '" +
                               p_path.string() + "'.";
                return false;
            }

            int width = 0;
            int height = 0;
            int source_channels = 0;
            std::unique_ptr<float, decltype(&stbi_image_free)> decoded{
                stbi_loadf_from_memory(file_data.data(), static_cast<int>(file_data.size()),
                                       &width, &height, &source_channels, 4),
                &stbi_image_free};
            if (!decoded)
            {
                const char* const reason = stbi_failure_reason();
                r_diagnostic = "Failed to decode environment map '" + p_path.string() + "'";
                if (reason != nullptr)
                    r_diagnostic += ": " + std::string(reason);
                r_diagnostic += ".";
                return false;
            }

            constexpr std::uint64_t max_pixel_count = 16ull * 1024 * 1024;
            if (width <= 0 || height <= 0 || width > 16384 || height > 8192 ||
                static_cast<std::uint64_t>(width) !=
                    static_cast<std::uint64_t>(height) * 2 ||
                static_cast<std::uint64_t>(width) * static_cast<std::uint64_t>(height) >
                    max_pixel_count)
            {
                r_diagnostic =
                    "Environment map must be a 2:1 equirectangular image no larger than "
                    "16 megapixels.";
                return false;
            }

            const std::size_t float_count =
                static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4;
            r_environment.rgba_pixels.assign(decoded.get(), decoded.get() + float_count);
            if (!std::all_of(r_environment.rgba_pixels.begin(),
                             r_environment.rgba_pixels.end(),
                             [](float p_value)
                             {
                                 return std::isfinite(p_value) && p_value >= 0.0f;
                             }))
            {
                r_environment = {};
                r_diagnostic = "Environment map contains non-finite or negative radiance values.";
                return false;
            }

            r_environment.width = static_cast<std::uint32_t>(width);
            r_environment.height = static_cast<std::uint32_t>(height);
            r_environment.mip_levels = 1;
            for (std::uint32_t mip_width = r_environment.width,
                              mip_height = r_environment.height;
                 mip_width > 1 || mip_height > 1;
                 mip_width = std::max(mip_width / 2, 1u),
                              mip_height = std::max(mip_height / 2, 1u))
            {
                ++r_environment.mip_levels;
            }
            return true;
        }

        bool create_environment_map_resources(
            Diligent::IRenderDevice* p_device, Diligent::IDeviceContext* p_context,
            const EnvironmentMapData* p_environment,
            Diligent::ITexture* p_fallback_texture,
            std::uint64_t& r_texture_upload_bytes,
            Diligent::RefCntAutoPtr<Diligent::ITexture>& r_environment_map,
            Diligent::RefCntAutoPtr<Diligent::ITextureView>& r_environment_map_srv,
            Diligent::RefCntAutoPtr<Diligent::ISampler>& r_environment_sampler,
            float& r_environment_max_mip, bool& r_environment_enabled,
            std::string& r_diagnostic)
        {
            Diligent::SamplerDesc sampler_description;
            sampler_description.MinFilter = Diligent::FILTER_TYPE_LINEAR;
            sampler_description.MagFilter = Diligent::FILTER_TYPE_LINEAR;
            sampler_description.MipFilter = Diligent::FILTER_TYPE_LINEAR;
            sampler_description.AddressU = Diligent::TEXTURE_ADDRESS_WRAP;
            sampler_description.AddressV = Diligent::TEXTURE_ADDRESS_CLAMP;
            sampler_description.AddressW = Diligent::TEXTURE_ADDRESS_CLAMP;
            p_device->CreateSampler(sampler_description, &r_environment_sampler);
            if (!r_environment_sampler)
            {
                r_diagnostic = "DiligentCore failed to create the environment-map sampler.";
                return false;
            }

            if (p_environment == nullptr)
            {
                r_environment_map_srv = p_fallback_texture->GetDefaultView(
                    Diligent::TEXTURE_VIEW_SHADER_RESOURCE);
                if (!r_environment_map_srv)
                {
                    r_diagnostic = "DiligentCore failed to create the fallback environment view.";
                    return false;
                }
                return true;
            }

            Diligent::TextureDesc description;
            description.Name = "Wednesday HDR environment map";
            description.Type = Diligent::RESOURCE_DIM_TEX_2D;
            description.Width = p_environment->width;
            description.Height = p_environment->height;
            description.MipLevels = p_environment->mip_levels;
            description.Format = Diligent::TEX_FORMAT_RGBA32_FLOAT;
            description.BindFlags =
                Diligent::BIND_SHADER_RESOURCE | Diligent::BIND_RENDER_TARGET;
            description.Usage = Diligent::USAGE_DEFAULT;
            description.MiscFlags = Diligent::MISC_TEXTURE_FLAG_GENERATE_MIPS;
            p_device->CreateTexture(description, nullptr, &r_environment_map);
            if (!r_environment_map)
            {
                r_diagnostic =
                    "DiligentCore failed to create the floating-point environment texture.";
                return false;
            }
            r_environment_map_srv = r_environment_map->GetDefaultView(
                Diligent::TEXTURE_VIEW_SHADER_RESOURCE);
            if (!r_environment_map_srv)
            {
                r_diagnostic = "DiligentCore failed to create the environment-map shader view.";
                return false;
            }

            Diligent::TextureSubResData source_data;
            source_data.pData = p_environment->rgba_pixels.data();
            source_data.Stride =
                static_cast<Diligent::Uint64>(p_environment->width) * 4 * sizeof(float);
            const Diligent::Box full_image{0, p_environment->width, 0,
                                           p_environment->height, 0, 1};
            p_context->UpdateTexture(
                r_environment_map, 0, 0, full_image, source_data,
                Diligent::RESOURCE_STATE_TRANSITION_MODE_NONE,
                Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
            p_context->GenerateMips(r_environment_map_srv);
            r_environment_max_mip = static_cast<float>(p_environment->mip_levels - 1);
            r_environment_enabled = true;
            r_texture_upload_bytes +=
                static_cast<std::uint64_t>(p_environment->rgba_pixels.size()) * sizeof(float);
            return true;
        }

        bool create_shadow_map_resources(Diligent::IRenderDevice* p_device,
                                         bool p_shadows_enabled,
                                         SceneGpuResources& r_resources,
                                         std::string& r_diagnostic)
        {
            Diligent::TextureDesc description;
            description.Name = "Wednesday directional shadow map";
            description.Type = Diligent::RESOURCE_DIM_TEX_2D_ARRAY;
            description.ArraySize = p_shadows_enabled
                ? static_cast<Diligent::Uint32>(directional_shadow_cascade_count)
                : 1;
            description.Width = p_shadows_enabled ? directional_shadow_map_resolution : 1;
            description.Height = p_shadows_enabled ? directional_shadow_map_resolution : 1;
            description.Format = Diligent::TEX_FORMAT_D32_FLOAT;
            description.BindFlags =
                Diligent::BIND_DEPTH_STENCIL | Diligent::BIND_SHADER_RESOURCE;
            p_device->CreateTexture(description, nullptr, &r_resources.shadow_map);
            if (!r_resources.shadow_map)
            {
                r_diagnostic = "DiligentCore failed to create the directional shadow map.";
                return false;
            }

            r_resources.shadow_map_srv = r_resources.shadow_map->GetDefaultView(
                Diligent::TEXTURE_VIEW_SHADER_RESOURCE);
            const std::size_t cascade_views =
                p_shadows_enabled ? directional_shadow_cascade_count : 1;
            for (std::size_t cascade = 0; cascade < cascade_views; ++cascade)
            {
                Diligent::TextureViewDesc view_description;
                view_description.ViewType = Diligent::TEXTURE_VIEW_DEPTH_STENCIL;
                view_description.TextureDim = Diligent::RESOURCE_DIM_TEX_2D_ARRAY;
                view_description.FirstArraySlice =
                    static_cast<Diligent::Uint32>(cascade);
                view_description.NumArraySlices = 1;
                r_resources.shadow_map->CreateView(
                    view_description, &r_resources.shadow_map_dsvs[cascade]);
            }
            if (!r_resources.shadow_map_srv ||
                std::any_of(r_resources.shadow_map_dsvs.begin(),
                            r_resources.shadow_map_dsvs.begin() + cascade_views,
                            [](const auto& p_view) { return !p_view; }))
            {
                r_diagnostic = "DiligentCore failed to create directional shadow map views.";
                return false;
            }

            Diligent::SamplerDesc sampler_description;
            sampler_description.MinFilter = Diligent::FILTER_TYPE_POINT;
            sampler_description.MagFilter = Diligent::FILTER_TYPE_POINT;
            sampler_description.MipFilter = Diligent::FILTER_TYPE_POINT;
            sampler_description.AddressU = Diligent::TEXTURE_ADDRESS_CLAMP;
            sampler_description.AddressV = Diligent::TEXTURE_ADDRESS_CLAMP;
            sampler_description.AddressW = Diligent::TEXTURE_ADDRESS_CLAMP;
            p_device->CreateSampler(sampler_description, &r_resources.shadow_sampler);
            if (!r_resources.shadow_sampler)
            {
                r_diagnostic = "DiligentCore failed to create the shadow map sampler.";
                return false;
            }
            return true;
        }

        bool configure_sampler(const assets::CpuTextureSampler& p_source,
                              Diligent::SamplerDesc& r_description)
        {
            switch (p_source.min_filter)
            {
            case assets::CpuTextureFilter::Nearest:
                r_description.MinFilter = Diligent::FILTER_TYPE_POINT;
                break;
            case assets::CpuTextureFilter::Linear:
                r_description.MinFilter = Diligent::FILTER_TYPE_LINEAR;
                break;
            default:
                return false;
            }
            switch (p_source.mag_filter)
            {
            case assets::CpuTextureFilter::Nearest:
                r_description.MagFilter = Diligent::FILTER_TYPE_POINT;
                break;
            case assets::CpuTextureFilter::Linear:
                r_description.MagFilter = Diligent::FILTER_TYPE_LINEAR;
                break;
            default:
                return false;
            }
            const auto address_mode = [](assets::CpuTextureAddressMode p_mode,
                                         Diligent::TEXTURE_ADDRESS_MODE& r_mode)
            {
                switch (p_mode)
                {
                case assets::CpuTextureAddressMode::Repeat:
                    r_mode = Diligent::TEXTURE_ADDRESS_WRAP;
                    return true;
                case assets::CpuTextureAddressMode::MirroredRepeat:
                    r_mode = Diligent::TEXTURE_ADDRESS_MIRROR;
                    return true;
                case assets::CpuTextureAddressMode::ClampToEdge:
                    r_mode = Diligent::TEXTURE_ADDRESS_CLAMP;
                    return true;
                default:
                    return false;
                }
            };
            return address_mode(p_source.wrap_s, r_description.AddressU) &&
                   address_mode(p_source.wrap_t, r_description.AddressV);
        }

        bool create_material_gpu_resources(
            Diligent::IRenderDevice* p_device, Diligent::IPipelineState* p_pipeline,
            Diligent::IPipelineState* p_transparent_pipeline,
            Diligent::IPipelineState* p_shadow_pipeline,
            Diligent::ITextureView* p_base_color_view,
            const assets::CpuTextureSampler& p_base_color_sampler,
            Diligent::ITextureView* p_metallic_roughness_view,
            const assets::CpuTextureSampler& p_metallic_roughness_sampler,
            Diligent::ITextureView* p_normal_view,
            const assets::CpuTextureSampler& p_normal_sampler,
            Diligent::IBuffer* p_lighting_constants,
            Diligent::ITextureView* p_shadow_map_view,
            Diligent::ISampler* p_shadow_sampler,
            Diligent::ITextureView* p_environment_map_view,
            Diligent::ISampler* p_environment_sampler,
            Diligent::IBuffer* p_shadow_constants,
            const assets::CpuMaterial* p_material,
            MaterialGpuResources& r_resources, std::string& r_diagnostic)
        {
            const auto create_sampler =
                [&](const assets::CpuTextureSampler& p_description,
                    Diligent::RefCntAutoPtr<Diligent::ISampler>& r_sampler,
                    const char* p_sampler_name)
            {
                Diligent::SamplerDesc description;
                if (!configure_sampler(p_description, description))
                {
                    r_diagnostic = std::string("Material has an invalid ") + p_sampler_name +
                                   " sampler.";
                    return false;
                }
                p_device->CreateSampler(description, &r_sampler);
                if (!r_sampler)
                {
                    r_diagnostic = std::string("DiligentCore failed to create the ") +
                                   p_sampler_name + " sampler.";
                    return false;
                }
                return true;
            };
            if (!create_sampler(p_base_color_sampler, r_resources.sampler, "base-color") ||
                !create_sampler(p_metallic_roughness_sampler,
                                r_resources.metallic_roughness_sampler,
                                "metallic-roughness") ||
                !create_sampler(p_normal_sampler, r_resources.normal_sampler, "normal"))
                return false;

            MaterialConstants constants;
            if (p_material != nullptr)
            {
                constants.base_color = p_material->base_color;
                constants.alpha_cutoff = p_material->alpha_cutoff;
                constants.metallic_factor = p_material->metallic;
                constants.roughness_factor = p_material->roughness;
                constants.normal_scale = p_material->normal_scale;
                switch (p_material->alpha_mode)
                {
                case assets::CpuMaterial::AlphaMode::Opaque:
                    constants.alpha_mode = 0;
                    break;
                case assets::CpuMaterial::AlphaMode::Mask:
                    constants.alpha_mode = 1;
                    break;
                case assets::CpuMaterial::AlphaMode::Blend:
                    constants.alpha_mode = 2;
                    break;
                }
            }
            if (!create_immutable_buffer(p_device, "Wednesday material constants",
                                         Diligent::BIND_UNIFORM_BUFFER, &constants,
                                         sizeof(constants), r_resources.constants, r_diagnostic))
            {
                return false;
            }

            p_pipeline->CreateShaderResourceBinding(&r_resources.binding, true);
            if (!r_resources.binding)
            {
                r_diagnostic = "DiligentCore failed to create material shader bindings.";
                return false;
            }
            p_transparent_pipeline->CreateShaderResourceBinding(
                &r_resources.transparent_binding, true);
            if (!r_resources.transparent_binding)
            {
                r_diagnostic =
                    "DiligentCore failed to create transparent material shader bindings.";
                return false;
            }
            auto* texture_variable =
                r_resources.binding->GetVariableByName(Diligent::SHADER_TYPE_PIXEL,
                                                       "BaseColorTexture");
            auto* sampler_variable =
                r_resources.binding->GetVariableByName(Diligent::SHADER_TYPE_PIXEL,
                                                       "BaseColorSampler");
            auto* constants_variable =
                r_resources.binding->GetVariableByName(Diligent::SHADER_TYPE_PIXEL,
                                                       "MaterialConstants");
            auto* metallic_roughness_texture_variable =
                r_resources.binding->GetVariableByName(Diligent::SHADER_TYPE_PIXEL,
                                                       "MetallicRoughnessTexture");
            auto* metallic_roughness_sampler_variable =
                r_resources.binding->GetVariableByName(Diligent::SHADER_TYPE_PIXEL,
                                                       "MetallicRoughnessSampler");
            auto* normal_texture_variable =
                r_resources.binding->GetVariableByName(Diligent::SHADER_TYPE_PIXEL,
                                                       "NormalTexture");
            auto* normal_sampler_variable =
                r_resources.binding->GetVariableByName(Diligent::SHADER_TYPE_PIXEL,
                                                       "NormalSampler");
            auto* lighting_constants_variable =
                r_resources.binding->GetVariableByName(Diligent::SHADER_TYPE_PIXEL,
                                                       "LightingConstants");
            auto* shadow_map_variable =
                r_resources.binding->GetVariableByName(Diligent::SHADER_TYPE_PIXEL, "ShadowMap");
            auto* shadow_map_sampler_variable =
                r_resources.binding->GetVariableByName(Diligent::SHADER_TYPE_PIXEL,
                                                       "ShadowSampler");
            auto* environment_map_variable =
                r_resources.binding->GetVariableByName(Diligent::SHADER_TYPE_PIXEL,
                                                       "EnvironmentMap");
            auto* environment_sampler_variable =
                r_resources.binding->GetVariableByName(Diligent::SHADER_TYPE_PIXEL,
                                                       "EnvironmentSampler");
            auto* transparent_texture_variable =
                r_resources.transparent_binding->GetVariableByName(
                    Diligent::SHADER_TYPE_PIXEL, "BaseColorTexture");
            auto* transparent_sampler_variable =
                r_resources.transparent_binding->GetVariableByName(
                    Diligent::SHADER_TYPE_PIXEL, "BaseColorSampler");
            auto* transparent_constants_variable =
                r_resources.transparent_binding->GetVariableByName(
                    Diligent::SHADER_TYPE_PIXEL, "MaterialConstants");
            auto* transparent_metallic_roughness_texture_variable =
                r_resources.transparent_binding->GetVariableByName(
                    Diligent::SHADER_TYPE_PIXEL, "MetallicRoughnessTexture");
            auto* transparent_metallic_roughness_sampler_variable =
                r_resources.transparent_binding->GetVariableByName(
                    Diligent::SHADER_TYPE_PIXEL, "MetallicRoughnessSampler");
            auto* transparent_normal_texture_variable =
                r_resources.transparent_binding->GetVariableByName(
                    Diligent::SHADER_TYPE_PIXEL, "NormalTexture");
            auto* transparent_normal_sampler_variable =
                r_resources.transparent_binding->GetVariableByName(
                    Diligent::SHADER_TYPE_PIXEL, "NormalSampler");
            auto* transparent_lighting_constants_variable =
                r_resources.transparent_binding->GetVariableByName(
                    Diligent::SHADER_TYPE_PIXEL, "LightingConstants");
            auto* transparent_shadow_map_variable =
                r_resources.transparent_binding->GetVariableByName(
                    Diligent::SHADER_TYPE_PIXEL, "ShadowMap");
            auto* transparent_shadow_map_sampler_variable =
                r_resources.transparent_binding->GetVariableByName(
                    Diligent::SHADER_TYPE_PIXEL, "ShadowSampler");
            auto* transparent_environment_map_variable =
                r_resources.transparent_binding->GetVariableByName(
                    Diligent::SHADER_TYPE_PIXEL, "EnvironmentMap");
            auto* transparent_environment_sampler_variable =
                r_resources.transparent_binding->GetVariableByName(
                    Diligent::SHADER_TYPE_PIXEL, "EnvironmentSampler");
            if (texture_variable == nullptr || sampler_variable == nullptr ||
                constants_variable == nullptr || metallic_roughness_texture_variable == nullptr ||
                metallic_roughness_sampler_variable == nullptr ||
                normal_texture_variable == nullptr || normal_sampler_variable == nullptr ||
                lighting_constants_variable == nullptr || shadow_map_variable == nullptr ||
                shadow_map_sampler_variable == nullptr || p_base_color_view == nullptr ||
                p_metallic_roughness_view == nullptr || p_normal_view == nullptr ||
                p_lighting_constants == nullptr ||
                p_shadow_map_view == nullptr || p_shadow_sampler == nullptr ||
                environment_map_variable == nullptr ||
                environment_sampler_variable == nullptr ||
                p_environment_map_view == nullptr || p_environment_sampler == nullptr ||
                transparent_texture_variable == nullptr ||
                transparent_sampler_variable == nullptr ||
                transparent_constants_variable == nullptr ||
                transparent_metallic_roughness_texture_variable == nullptr ||
                transparent_metallic_roughness_sampler_variable == nullptr ||
                transparent_normal_texture_variable == nullptr ||
                transparent_normal_sampler_variable == nullptr ||
                transparent_lighting_constants_variable == nullptr ||
                transparent_shadow_map_variable == nullptr ||
                transparent_shadow_map_sampler_variable == nullptr ||
                transparent_environment_map_variable == nullptr ||
                transparent_environment_sampler_variable == nullptr)
            {
                r_diagnostic = "Material shader resources do not match the scene pipeline layout.";
                return false;
            }
            texture_variable->Set(p_base_color_view);
            sampler_variable->Set(r_resources.sampler);
            metallic_roughness_texture_variable->Set(p_metallic_roughness_view);
            metallic_roughness_sampler_variable->Set(r_resources.metallic_roughness_sampler);
            normal_texture_variable->Set(p_normal_view);
            normal_sampler_variable->Set(r_resources.normal_sampler);
            constants_variable->Set(r_resources.constants);
            lighting_constants_variable->Set(p_lighting_constants);
            shadow_map_variable->Set(p_shadow_map_view);
            shadow_map_sampler_variable->Set(p_shadow_sampler);
            environment_map_variable->Set(p_environment_map_view);
            environment_sampler_variable->Set(p_environment_sampler);
            transparent_texture_variable->Set(p_base_color_view);
            transparent_sampler_variable->Set(r_resources.sampler);
            transparent_metallic_roughness_texture_variable->Set(p_metallic_roughness_view);
            transparent_metallic_roughness_sampler_variable->Set(
                r_resources.metallic_roughness_sampler);
            transparent_normal_texture_variable->Set(p_normal_view);
            transparent_normal_sampler_variable->Set(r_resources.normal_sampler);
            transparent_constants_variable->Set(r_resources.constants);
            transparent_lighting_constants_variable->Set(p_lighting_constants);
            transparent_shadow_map_variable->Set(p_shadow_map_view);
            transparent_shadow_map_sampler_variable->Set(p_shadow_sampler);
            transparent_environment_map_variable->Set(p_environment_map_view);
            transparent_environment_sampler_variable->Set(p_environment_sampler);

            p_shadow_pipeline->CreateShaderResourceBinding(&r_resources.shadow_binding, true);
            if (!r_resources.shadow_binding)
            {
                r_diagnostic = "DiligentCore failed to create shadow material bindings.";
                return false;
            }
            auto* shadow_texture_variable =
                r_resources.shadow_binding->GetVariableByName(Diligent::SHADER_TYPE_PIXEL,
                                                              "BaseColorTexture");
            auto* shadow_sampler_variable =
                r_resources.shadow_binding->GetVariableByName(Diligent::SHADER_TYPE_PIXEL,
                                                              "BaseColorSampler");
            auto* shadow_constants_variable =
                r_resources.shadow_binding->GetVariableByName(Diligent::SHADER_TYPE_PIXEL,
                                                              "MaterialConstants");
            auto* shadow_pass_constants_variable =
                r_resources.shadow_binding->GetVariableByName(Diligent::SHADER_TYPE_VERTEX,
                                                              "ShadowConstants");
            if (shadow_texture_variable == nullptr || shadow_sampler_variable == nullptr ||
                shadow_constants_variable == nullptr ||
                shadow_pass_constants_variable == nullptr ||
                p_base_color_view == nullptr || p_shadow_constants == nullptr)
            {
                r_diagnostic = "Shadow material resources do not match the shadow pipeline layout.";
                return false;
            }
            shadow_texture_variable->Set(p_base_color_view);
            shadow_sampler_variable->Set(r_resources.sampler);
            shadow_constants_variable->Set(r_resources.constants);
            shadow_pass_constants_variable->Set(p_shadow_constants);
            return true;
        }

        bool create_scene_gpu_resources(Diligent::IRenderDevice* p_device,
                                        Diligent::IDeviceContext* p_context,
                                        Diligent::IPipelineState* p_pipeline,
                                        Diligent::IPipelineState* p_transparent_pipeline,
                                        Diligent::IPipelineState* p_shadow_pipeline,
                                        const assets::CpuStaticScene& p_scene,
                                        const RenderSceneData& p_render_data,
                                        bool p_shadows_enabled,
                                        const EnvironmentMapData* p_environment,
                                        SceneGpuResources& r_resources,
                                        std::uint64_t& r_texture_upload_bytes,
                                        std::string& r_diagnostic)
        {
            if (!create_shadow_map_resources(p_device, p_shadows_enabled, r_resources,
                                             r_diagnostic))
                return false;
            r_resources.base_color_images.resize(p_scene.images.size());
            r_resources.data_images.resize(p_scene.images.size());
            r_resources.materials.resize(p_scene.materials.size());
            std::vector<bool> used_materials(p_scene.materials.size(), false);
            std::vector<bool> used_base_color_images(p_scene.images.size(), false);
            std::vector<bool> used_data_images(p_scene.images.size(), false);
            for (const RenderBatch& batch : p_render_data.batches)
            {
                if (!batch.material_index)
                    continue;
                if (*batch.material_index >= p_scene.materials.size())
                {
                    r_diagnostic = "Render batch references an invalid material.";
                    return false;
                }
                used_materials[*batch.material_index] = true;
                const assets::CpuMaterial& material =
                    p_scene.materials[*batch.material_index];
                if (material.base_color_image)
                {
                    if (*material.base_color_image >= p_scene.images.size())
                    {
                        r_diagnostic = "Material references an invalid base-color image.";
                        return false;
                    }
                    used_base_color_images[*material.base_color_image] = true;
                }
                if (material.metallic_roughness_image)
                {
                    if (*material.metallic_roughness_image >= p_scene.images.size())
                    {
                        r_diagnostic =
                            "Material references an invalid metallic-roughness image.";
                        return false;
                    }
                    used_data_images[*material.metallic_roughness_image] = true;
                }
                if (material.normal_image)
                {
                    if (*material.normal_image >= p_scene.images.size())
                    {
                        r_diagnostic = "Material references an invalid normal image.";
                        return false;
                    }
                    if (p_scene.images[*material.normal_image].channels < 3)
                    {
                        r_diagnostic = "Material normal image must have RGB channels.";
                        return false;
                    }
                    used_data_images[*material.normal_image] = true;
                }
            }

            Diligent::BufferDesc lighting_description;
            lighting_description.Name = "Wednesday scene lighting constants";
            lighting_description.Size = sizeof(LightingConstants);
            lighting_description.BindFlags = Diligent::BIND_UNIFORM_BUFFER;
            lighting_description.Usage = Diligent::USAGE_DYNAMIC;
            lighting_description.CPUAccessFlags = Diligent::CPU_ACCESS_WRITE;
            p_device->CreateBuffer(lighting_description, nullptr, &r_resources.lighting_constants);
            if (!r_resources.lighting_constants)
            {
                r_diagnostic = "DiligentCore failed to create scene lighting constants.";
                return false;
            }

            Diligent::BufferDesc shadow_constants_description;
            shadow_constants_description.Name = "Wednesday shadow pass constants";
            shadow_constants_description.Size = sizeof(ShadowPassConstants);
            shadow_constants_description.BindFlags = Diligent::BIND_UNIFORM_BUFFER;
            shadow_constants_description.Usage = Diligent::USAGE_DYNAMIC;
            shadow_constants_description.CPUAccessFlags = Diligent::CPU_ACCESS_WRITE;
            p_device->CreateBuffer(shadow_constants_description, nullptr,
                                   &r_resources.shadow_constants);
            if (!r_resources.shadow_constants)
            {
                r_diagnostic = "DiligentCore failed to create shadow pass constants.";
                return false;
            }

            const std::array<std::uint8_t, 4> white_pixel{255, 255, 255, 255};
            assets::CpuImage white_image;
            white_image.width = 1;
            white_image.height = 1;
            white_image.channels = 4;
            white_image.pixels.assign(white_pixel.begin(), white_pixel.end());
            if (!create_texture(p_device, white_image, "Wednesday white texture", true,
                                r_resources.white_texture, r_texture_upload_bytes, r_diagnostic))
            {
                return false;
            }
            assets::CpuImage normal_fallback_image;
            normal_fallback_image.width = 1;
            normal_fallback_image.height = 1;
            normal_fallback_image.channels = 4;
            normal_fallback_image.pixels = {128, 128, 255, 255};
            if (!create_texture(p_device, normal_fallback_image,
                                "Wednesday neutral normal texture", false,
                                r_resources.normal_fallback_texture, r_texture_upload_bytes,
                                r_diagnostic))
            {
                return false;
            }
            if (!create_environment_map_resources(
                    p_device, p_context, p_environment, r_resources.white_texture,
                    r_texture_upload_bytes, r_resources.environment_map,
                    r_resources.environment_map_srv, r_resources.environment_sampler,
                    r_resources.environment_max_mip, r_resources.environment_enabled,
                    r_diagnostic))
            {
                return false;
            }
            for (std::size_t image_index = 0; image_index < p_scene.images.size(); ++image_index)
            {
                const char* const image_name =
                    p_scene.images[image_index].name.empty()
                        ? "Wednesday scene texture"
                        : p_scene.images[image_index].name.c_str();
                if (used_base_color_images[image_index] &&
                    !create_texture(p_device, p_scene.images[image_index], image_name, true,
                                    r_resources.base_color_images[image_index],
                                    r_texture_upload_bytes, r_diagnostic))
                {
                    return false;
                }
                if (used_data_images[image_index] &&
                    !create_texture(p_device, p_scene.images[image_index], image_name, false,
                                    r_resources.data_images[image_index],
                                    r_texture_upload_bytes, r_diagnostic))
                {
                    return false;
                }
            }

            for (std::size_t material_index = 0; material_index < p_scene.materials.size();
                 ++material_index)
            {
                if (!used_materials[material_index])
                    continue;
                const assets::CpuMaterial& material = p_scene.materials[material_index];
                Diligent::ITextureView* base_color_view =
                    r_resources.white_texture->GetDefaultView(
                        Diligent::TEXTURE_VIEW_SHADER_RESOURCE);
                if (material.base_color_image)
                {
                    base_color_view =
                        r_resources.base_color_images[*material.base_color_image]
                            ->GetDefaultView(Diligent::TEXTURE_VIEW_SHADER_RESOURCE);
                }
                Diligent::ITextureView* metallic_roughness_view =
                    r_resources.white_texture->GetDefaultView(
                        Diligent::TEXTURE_VIEW_SHADER_RESOURCE);
                if (material.metallic_roughness_image)
                {
                    metallic_roughness_view =
                        r_resources.data_images[*material.metallic_roughness_image]
                            ->GetDefaultView(Diligent::TEXTURE_VIEW_SHADER_RESOURCE);
                }
                Diligent::ITextureView* normal_view =
                    r_resources.normal_fallback_texture->GetDefaultView(
                        Diligent::TEXTURE_VIEW_SHADER_RESOURCE);
                if (material.normal_image)
                {
                    normal_view =
                        r_resources.data_images[*material.normal_image]
                            ->GetDefaultView(Diligent::TEXTURE_VIEW_SHADER_RESOURCE);
                }
                if (!create_material_gpu_resources(
                        p_device, p_pipeline, p_transparent_pipeline, p_shadow_pipeline,
                        base_color_view,
                        material.base_color_sampler,
                        metallic_roughness_view, material.metallic_roughness_sampler,
                        normal_view, material.normal_sampler,
                        r_resources.lighting_constants, r_resources.shadow_map_srv,
                        r_resources.shadow_sampler, r_resources.environment_map_srv,
                        r_resources.environment_sampler, r_resources.shadow_constants, &material,
                        r_resources.materials[material_index], r_diagnostic))
                {
                    return false;
                }
            }

            const assets::CpuTextureSampler default_sampler;
            return create_material_gpu_resources(
                p_device, p_pipeline, p_transparent_pipeline, p_shadow_pipeline,
                r_resources.white_texture->GetDefaultView(Diligent::TEXTURE_VIEW_SHADER_RESOURCE),
                default_sampler,
                r_resources.white_texture->GetDefaultView(Diligent::TEXTURE_VIEW_SHADER_RESOURCE),
                default_sampler,
                r_resources.normal_fallback_texture->GetDefaultView(
                    Diligent::TEXTURE_VIEW_SHADER_RESOURCE),
                default_sampler, r_resources.lighting_constants, r_resources.shadow_map_srv,
                r_resources.shadow_sampler, r_resources.environment_map_srv,
                r_resources.environment_sampler, r_resources.shadow_constants, nullptr,
                r_resources.default_material, r_diagnostic);
        }

        bool create_dynamic_instance_buffer(
            Diligent::IRenderDevice* p_device, std::size_t p_byte_count,
            Diligent::RefCntAutoPtr<Diligent::IBuffer>& r_buffer, std::string& r_diagnostic)
        {
            if (p_byte_count == 0)
            {
                r_diagnostic = "Cannot create an empty dynamic instance buffer.";
                return false;
            }

            Diligent::BufferDesc description;
            description.Name = "Wednesday scene instance buffer";
            description.Size = static_cast<Diligent::Uint64>(p_byte_count);
            description.BindFlags = Diligent::BIND_VERTEX_BUFFER;
            description.Usage = Diligent::USAGE_DYNAMIC;
            description.CPUAccessFlags = Diligent::CPU_ACCESS_WRITE;
            p_device->CreateBuffer(description, nullptr, &r_buffer);
            if (!r_buffer)
            {
                r_diagnostic = "DiligentCore failed to create the scene instance buffer.";
                return false;
            }
            return true;
        }

        bool update_dynamic_instance_buffer(Diligent::IDeviceContext* p_context,
                                            Diligent::IBuffer* p_buffer,
                                            const std::vector<RenderInstance>& p_instances,
                                            std::string& r_diagnostic)
        {
            Diligent::MapHelper<RenderInstance> mapped{p_context, p_buffer, Diligent::MAP_WRITE,
                                                       Diligent::MAP_FLAG_DISCARD};
            RenderInstance* destination = mapped;
            if (destination == nullptr)
            {
                r_diagnostic = "DiligentCore failed to map the scene instance buffer.";
                return false;
            }
            std::copy(p_instances.begin(), p_instances.end(), destination);
            return true;
        }

        bool update_lighting_constants(Diligent::IDeviceContext* p_context,
                                       Diligent::IBuffer* p_buffer,
                                       const LightingConstants& p_constants,
                                       std::string& r_diagnostic)
        {
            if (p_context == nullptr || p_buffer == nullptr)
            {
                r_diagnostic = "Scene lighting buffer is unavailable for update.";
                return false;
            }
            Diligent::MapHelper<LightingConstants> mapped{
                p_context, p_buffer, Diligent::MAP_WRITE, Diligent::MAP_FLAG_DISCARD};
            LightingConstants* destination = mapped;
            if (destination == nullptr)
            {
                r_diagnostic = "DiligentCore failed to map scene lighting constants.";
                return false;
            }
            *destination = p_constants;
            return true;
        }

        bool update_shadow_constants(Diligent::IDeviceContext* p_context,
                                     Diligent::IBuffer* p_buffer,
                                     const RenderShadowCascade& p_cascade,
                                     std::string& r_diagnostic)
        {
            if (p_context == nullptr || p_buffer == nullptr)
            {
                r_diagnostic = "Shadow pass constants are unavailable for update.";
                return false;
            }
            Diligent::MapHelper<ShadowPassConstants> mapped{
                p_context, p_buffer, Diligent::MAP_WRITE, Diligent::MAP_FLAG_DISCARD};
            ShadowPassConstants* destination = mapped;
            if (destination == nullptr)
            {
                r_diagnostic = "DiligentCore failed to map shadow pass constants.";
                return false;
            }
            destination->transform_x = p_cascade.transform_x;
            destination->transform_y = p_cascade.transform_y;
            destination->transform_z = p_cascade.transform_z;
            destination->transform_w = p_cascade.transform_w;
            return true;
        }

        RendererResult run_frames(const ClearFrameOptions& p_options,
                                  const assets::CpuStaticScene* p_scene,
                                  assets::CpuStaticScene* p_mutable_scene,
                                  const std::function<bool(float)>* p_frame_update,
                                  bool p_interactive = false, bool p_frame_limited = false,
                                  InputBus* p_input_bus = nullptr,
                                  const Camera* p_camera = nullptr,
                                  bool p_free_look_camera = false,
                                  const std::function<RenderFrameSnapshot()>*
                                      p_frame_snapshot = nullptr,
                                  const RenderFrameSnapshot* p_initial_snapshot = nullptr)
        {
            RendererResult result;
            if (p_interactive && p_input_bus == nullptr)
            {
                result.diagnostic = "Interactive rendering requires an input bus.";
                return result;
            }
            if (p_free_look_camera && (!p_interactive || p_camera == nullptr))
            {
                result.diagnostic =
                    "Free-look camera controls require an interactive explicit camera.";
                return result;
            }
            if (p_camera != nullptr && !p_camera->is_valid())
            {
                result.diagnostic = "Camera perspective parameters are invalid.";
                return result;
            }
            if (p_options.backend != RendererBackend::D3D12 &&
                p_options.backend != RendererBackend::Vulkan)
            {
                result.diagnostic = "Unsupported renderer backend.";
                return result;
            }
            if (p_options.frame_count == 0 || p_options.width == 0 || p_options.height == 0 ||
                p_options.width > static_cast<std::uint32_t>(INT_MAX) ||
                p_options.height > static_cast<std::uint32_t>(INT_MAX))
            {
                result.diagnostic =
                    "Frame count and window dimensions must be positive and fit the window API.";
                return result;
            }
            std::optional<Camera> camera;
            if (p_camera != nullptr)
                camera = *p_camera;
            std::vector<DirectionalLight> directional_lights =
                p_options.directional_lights;
            const auto shadow_light = std::find_if(
                directional_lights.begin(), directional_lights.end(),
                [](const DirectionalLight& p_light) { return p_light.casts_shadows; });
            std::optional<math::Vector3> shadow_direction =
                shadow_light == directional_lights.end()
                    ? std::nullopt
                    : std::optional<math::Vector3>(shadow_light->direction);
            if (p_options.shadow_capture_directory &&
                (p_scene == nullptr || !shadow_direction))
            {
                result.diagnostic =
                    "Shadow capture requires a scene and a shadow-casting directional light.";
                return result;
            }
            std::optional<EnvironmentMapData> environment_map;
            if (p_options.environment_map_path)
            {
                if (p_scene == nullptr)
                {
                    result.diagnostic = "An environment map requires a scene to render.";
                    return result;
                }
                environment_map.emplace();
                if (!load_environment_map(*p_options.environment_map_path,
                                          *environment_map, result.diagnostic))
                    return result;
            }
            if (p_scene != nullptr)
            {
                LightingConstants initial_lighting;
                if (!make_lighting_constants(directional_lights, RenderView{},
                                             camera ? &*camera : nullptr,
                                             nullptr,
                                             environment_map.has_value(),
                                             environment_map
                                                 ? static_cast<float>(
                                                       environment_map->mip_levels - 1)
                                                 : 0.0f,
                                             initial_lighting, result.diagnostic))
                    return result;
            }
            if (p_options.resize_probe &&
                (p_options.resize_probe->after_frame == 0 ||
                 p_options.resize_probe->after_frame >= p_options.frame_count ||
                 p_options.resize_probe->width == 0 || p_options.resize_probe->height == 0 ||
                 p_options.resize_probe->width > static_cast<std::uint32_t>(INT_MAX) ||
                 p_options.resize_probe->height > static_cast<std::uint32_t>(INT_MAX) ||
                 (p_options.resize_probe->width == p_options.width &&
                  p_options.resize_probe->height == p_options.height)))
            {
                result.diagnostic =
                    "Resize probe requires a positive frame before the run ends and a distinct, "
                    "valid window size.";
                return result;
            }
            if (p_options.benchmark_warmup_frames &&
                (p_scene == nullptr ||
                 *p_options.benchmark_warmup_frames >= p_options.frame_count ||
                 p_options.resize_probe.has_value()))
            {
                result.diagnostic =
                    "Benchmarking requires a scene, at least one measured frame, and no resize "
                    "probe.";
                return result;
            }
            if (p_options.benchmark_warmup_frames)
                result.benchmark.emplace();

#if !defined(_WIN32) && !defined(__linux__)
            (void)p_options;
            (void)p_scene;
            result.status = RendererStatus::EnvironmentUnavailable;
            result.diagnostic = "The GLFW native-window adapter is not supported on this platform.";
            return result;
#else
            GlfwLifetime glfw;
            if (!glfw.initialize(result.diagnostic))
            {
                result.status = RendererStatus::EnvironmentUnavailable;
                return result;
            }

            glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
            std::unique_ptr<GLFWwindow, WindowDeleter> window{
                glfwCreateWindow(static_cast<int>(p_options.width),
                                 static_cast<int>(p_options.height),
                                 p_options.window_title.c_str(), nullptr, nullptr)};
            if (!window)
            {
                result.status = RendererStatus::EnvironmentUnavailable;
                const char* description = nullptr;
                const int code = glfwGetError(&description);
                result.diagnostic = "GLFW window creation failed";
                if (description != nullptr)
                    result.diagnostic += ": " + std::string(description);
                else if (code != GLFW_NO_ERROR)
                    result.diagnostic += " (error " + std::to_string(code) + ")";
                return result;
            }
            if (p_interactive)
            {
                glfwSetWindowUserPointer(window.get(), p_input_bus);
                glfwSetKeyCallback(window.get(), input_key_callback);
                glfwSetMouseButtonCallback(window.get(), input_mouse_button_callback);
                glfwSetCursorPosCallback(window.get(), input_cursor_position_callback);
                glfwSetScrollCallback(window.get(), input_scroll_callback);
                glfwSetWindowFocusCallback(window.get(), input_focus_callback);
            }

            Diligent::NativeWindow native_window{};
            if (!make_native_window(window.get(), native_window))
            {
                result.status = RendererStatus::EnvironmentUnavailable;
                result.diagnostic =
                    "Failed to get the native window handle for the selected platform.";
                return result;
            }

            Diligent::RefCntAutoPtr<Diligent::IRenderDevice> device;
            Diligent::RefCntAutoPtr<Diligent::IDeviceContext> context;
            Diligent::RefCntAutoPtr<Diligent::ISwapChain> swap_chain;
            const char* backend = backend_name(p_options.backend);

            if (p_options.backend == RendererBackend::D3D12)
            {
#if defined(_WIN32)
                auto* factory = Diligent::GetEngineFactoryD3D12();
                if (factory == nullptr)
                {
                    result.status = RendererStatus::EnvironmentUnavailable;
                    result.diagnostic = "DiligentCore did not provide the D3D12 engine factory.";
                    return result;
                }

                Diligent::EngineD3D12CreateInfo engine_info;
                factory->CreateDeviceAndContextsD3D12(engine_info, &device, &context);
#else
                result.status = RendererStatus::EnvironmentUnavailable;
                result.diagnostic = "The D3D12 backend is only available on Windows.";
                return result;
#endif
            }
            else
            {
                auto* factory = Diligent::GetEngineFactoryVk();
                if (factory == nullptr)
                {
                    result.status = RendererStatus::EnvironmentUnavailable;
                    result.diagnostic = "DiligentCore did not provide the Vulkan engine factory.";
                    return result;
                }

                Diligent::EngineVkCreateInfo engine_info;
                factory->CreateDeviceAndContextsVk(engine_info, &device, &context);
            }

            if (!device || !context)
            {
                result.status = RendererStatus::EnvironmentUnavailable;
                result.diagnostic = std::string("DiligentCore failed to create the ") + backend +
                                    " device or immediate context.";
                return result;
            }

            Diligent::SwapChainDesc swap_chain_desc;
            swap_chain_desc.Width = p_options.width;
            swap_chain_desc.Height = p_options.height;
            if (p_options.backend == RendererBackend::D3D12)
            {
#if defined(_WIN32)
                auto* factory = Diligent::GetEngineFactoryD3D12();
                factory->CreateSwapChainD3D12(device, context, swap_chain_desc,
                                              Diligent::FullScreenModeDesc{}, native_window,
                                              &swap_chain);
#endif
            }
            else
            {
                auto* factory = Diligent::GetEngineFactoryVk();
                factory->CreateSwapChainVk(device, context, swap_chain_desc, native_window,
                                           &swap_chain);
            }

            if (!swap_chain)
            {
                result.status = RendererStatus::EnvironmentUnavailable;
                result.diagnostic = std::string("DiligentCore failed to create the ") + backend +
                                    " window swap chain.";
                return result;
            }

            Diligent::RefCntAutoPtr<Diligent::IPipelineState> scene_pipeline;
            Diligent::RefCntAutoPtr<Diligent::IPipelineState> transparent_pipeline;
            Diligent::RefCntAutoPtr<Diligent::IPipelineState> shadow_pipeline;
            if (p_scene != nullptr)
            {
                if (swap_chain->GetDepthBufferDSV() == nullptr)
                {
                    result.diagnostic = "The selected swap chain did not provide a depth buffer.";
                    return result;
                }
                if (!create_scene_pipeline(device, swap_chain->GetDesc(), scene_pipeline,
                                           transparent_pipeline, shadow_pipeline,
                                           result.diagnostic))
                {
                    return result;
                }
            }

            Diligent::RefCntAutoPtr<Diligent::IBuffer> vertex_buffer;
            Diligent::RefCntAutoPtr<Diligent::IBuffer> index_buffer;
            Diligent::RefCntAutoPtr<Diligent::IBuffer> instance_buffer;
            SceneGpuResources scene_gpu_resources;
            std::uint64_t ignored_texture_upload_bytes = 0;
            std::vector<RenderBatch> scene_batches;
            std::vector<RenderInstance> scene_instances;
            std::vector<RenderShadowCascade> scene_shadow_cascades;
            std::vector<TransparentRenderDraw> scene_transparent_draws;
            std::uint32_t prepared_width = 0;
            std::uint32_t prepared_height = 0;
            bool scene_data_dirty = true;
            std::optional<assets::CpuStaticScene> dynamic_scene;
            if (p_frame_snapshot != nullptr && *p_frame_snapshot &&
                p_scene != nullptr && p_mutable_scene == nullptr)
            {
                dynamic_scene = *p_scene;
                p_scene = &*dynamic_scene;
                p_mutable_scene = &*dynamic_scene;
            }
            bool shadow_capture_completed = false;
            RenderView view;
            FreeLookCameraController free_look_controller;
            bool cursor_captured = false;
            bool was_minimized = false;
            bool resize_requested = false;
            int initial_framebuffer_width = 0;
            int initial_framebuffer_height = 0;
            std::chrono::steady_clock::time_point minimize_deadline{};
            std::chrono::steady_clock::time_point resize_deadline{};
            auto previous_frame_time = std::chrono::steady_clock::now();
            while (((p_interactive && !p_frame_limited) ||
                    result.frames_rendered < p_options.frame_count ||
                    (resize_requested && !result.resize_observed)) &&
                   glfwWindowShouldClose(window.get()) == GLFW_FALSE)
            {
                glfwPollEvents();
                if (p_interactive)
                {
                    p_input_bus->dispatch_pending();
                    if (p_input_bus->is_key_down(KeyCode::Escape))
                    {
                        glfwSetWindowShouldClose(window.get(), GLFW_TRUE);
                        break;
                    }

                    const auto now = std::chrono::steady_clock::now();
                    const float elapsed = std::min(
                        std::chrono::duration<float>(now - previous_frame_time).count(), 0.1f);
                    previous_frame_time = now;
                    if (p_free_look_camera)
                    {
                        const bool should_capture_cursor =
                            p_input_bus->is_focused() &&
                            p_input_bus->is_mouse_button_down(MouseButton::Right);
                        if (should_capture_cursor != cursor_captured)
                        {
                            glfwSetInputMode(window.get(), GLFW_CURSOR,
                                             should_capture_cursor
                                                 ? GLFW_CURSOR_DISABLED
                                                 : GLFW_CURSOR_NORMAL);
                            cursor_captured = should_capture_cursor;
                        }
                        if (free_look_controller.update(*camera, *p_input_bus, elapsed))
                            scene_data_dirty = true;
                    }
                    else if (!camera)
                    {
                        const float yaw_direction =
                            (p_input_bus->is_key_down(KeyCode::Right) ? 1.0f : 0.0f) -
                            (p_input_bus->is_key_down(KeyCode::Left) ? 1.0f : 0.0f);
                        const float pitch_direction =
                            (p_input_bus->is_key_down(KeyCode::Up) ? 1.0f : 0.0f) -
                            (p_input_bus->is_key_down(KeyCode::Down) ? 1.0f : 0.0f);
                        const float zoom_direction =
                            (p_input_bus->is_key_down(KeyCode::Minus) ||
                                     p_input_bus->is_key_down(KeyCode::KeypadSubtract)
                                 ? 1.0f
                                 : 0.0f) -
                            (p_input_bus->is_key_down(KeyCode::Equal) ||
                                     p_input_bus->is_key_down(KeyCode::KeypadAdd)
                                 ? 1.0f
                                 : 0.0f);
                        if (yaw_direction != 0.0f || pitch_direction != 0.0f ||
                            zoom_direction != 0.0f)
                        {
                            constexpr float camera_speed = 1.2f;
                            constexpr float max_pitch = 1.4f;
                            constexpr float min_scale = 0.1f;
                            constexpr float max_scale = 10.0f;
                            constexpr float full_turn = 6.2831853072f;
                            view.yaw_radians = std::remainder(
                                view.yaw_radians + yaw_direction * camera_speed * elapsed,
                                full_turn);
                            view.pitch_radians = std::clamp(
                                view.pitch_radians + pitch_direction * camera_speed * elapsed,
                                -max_pitch, max_pitch);
                            view.orthographic_scale =
                                std::clamp(view.orthographic_scale *
                                               std::exp(zoom_direction * camera_speed * elapsed),
                                           min_scale, max_scale);
                            scene_data_dirty = true;
                        }
                    }
                    if (p_frame_update != nullptr && *p_frame_update)
                    {
                        if (!(*p_frame_update)(elapsed))
                            glfwSetWindowShouldClose(window.get(), GLFW_TRUE);
                        if (p_mutable_scene != nullptr)
                            scene_data_dirty = true;
                    }
                    if (p_frame_snapshot != nullptr && *p_frame_snapshot)
                    {
                        const RenderFrameSnapshot snapshot =
                            (*p_frame_snapshot)();
                        if (p_initial_snapshot != nullptr)
                        {
                            const auto& initial_meshes =
                                p_initial_snapshot->static_meshes();
                            const auto& current_meshes = snapshot.static_meshes();
                            if (initial_meshes.size() != current_meshes.size())
                            {
                                context->Flush();
                                result.diagnostic =
                                    "Render snapshot changed the static scene resource layout.";
                                return result;
                            }
                            for (std::size_t index = 0;
                                 index < initial_meshes.size();
                                 ++index)
                            {
                                if (initial_meshes[index].scene !=
                                    current_meshes[index].scene)
                                {
                                    context->Flush();
                                    result.diagnostic =
                                        "Render snapshot changed a static scene resource "
                                        "during the renderer run.";
                                    return result;
                                }
                            }
                        }

                        if (p_mutable_scene == nullptr)
                        {
                            context->Flush();
                            result.diagnostic =
                                "Frame snapshot updates require a mutable static scene.";
                            return result;
                        }
                        const RenderFrameUpdateResult update =
                            update_static_scene_transforms(
                                snapshot, *p_mutable_scene);
                        if (!update.succeeded())
                        {
                            context->Flush();
                            result.diagnostic = update.diagnostic;
                            return result;
                        }
                        scene_data_dirty = true;

                        if (!p_free_look_camera)
                            camera = snapshot.active_camera();
                        directional_lights = snapshot.directional_lights();
                        const auto current_shadow_light = std::find_if(
                            directional_lights.begin(), directional_lights.end(),
                            [](const DirectionalLight& p_light)
                            { return p_light.casts_shadows; });
                        shadow_direction =
                            current_shadow_light == directional_lights.end()
                                ? std::nullopt
                                : std::optional<math::Vector3>(
                                      current_shadow_light->direction);
                        if (p_options.shadow_capture_directory && !shadow_direction)
                        {
                            context->Flush();
                            result.diagnostic =
                                "Shadow capture requires a scene and a shadow-casting "
                                "directional light.";
                            return result;
                        }
                    }
                }
                int width = 0;
                int height = 0;
                glfwGetFramebufferSize(window.get(), &width, &height);
                if (resize_requested && !result.resize_observed &&
                    std::chrono::steady_clock::now() >= resize_deadline)
                {
                    context->Flush();
                    result.diagnostic = "Timed out waiting for the requested window resize.";
                    return result;
                }
                if (width <= 0 || height <= 0)
                {
                    if (!was_minimized)
                    {
                        minimize_deadline =
                            std::chrono::steady_clock::now() + std::chrono::seconds(30);
                        was_minimized = true;
                    }
                    if (std::chrono::steady_clock::now() >= minimize_deadline)
                    {
                        context->Flush();
                        result.diagnostic = "Timed out waiting for a non-minimized render window.";
                        return result;
                    }
                    glfwWaitEventsTimeout(0.05);
                    continue;
                }
                was_minimized = false;
                if (initial_framebuffer_width == 0)
                {
                    initial_framebuffer_width = width;
                    initial_framebuffer_height = height;
                }

                const Diligent::SwapChainDesc& current_desc = swap_chain->GetDesc();
                if (current_desc.Width != static_cast<Diligent::Uint32>(width) ||
                    current_desc.Height != static_cast<Diligent::Uint32>(height))
                {
                    swap_chain->Resize(static_cast<Diligent::Uint32>(width),
                                       static_cast<Diligent::Uint32>(height));
                }
                if (resize_requested && !result.resize_observed &&
                    (width != initial_framebuffer_width || height != initial_framebuffer_height))
                {
                    const Diligent::SwapChainDesc& resized_desc = swap_chain->GetDesc();
                    result.resize_observed =
                        resized_desc.Width == static_cast<Diligent::Uint32>(width) &&
                        resized_desc.Height == static_cast<Diligent::Uint32>(height);
                }

                if (p_scene != nullptr &&
                    (scene_data_dirty || prepared_width != static_cast<std::uint32_t>(width) ||
                     prepared_height != static_cast<std::uint32_t>(height)))
                {
                    const auto preparation_start = std::chrono::steady_clock::now();
                    const float aspect_ratio =
                        static_cast<float>(width) / static_cast<float>(height);
                    const RenderScenePreparation prepared = camera
                        ? prepare_static_scene(*p_scene, aspect_ratio, *camera,
                                               shadow_direction)
                        : prepare_static_scene(*p_scene, aspect_ratio, view,
                                               shadow_direction);
                    if (result.benchmark)
                    {
                        const auto preparation_end = std::chrono::steady_clock::now();
                        result.benchmark->scene_preparation_microseconds +=
                            static_cast<std::uint64_t>(
                                std::chrono::duration_cast<std::chrono::microseconds>(
                                    preparation_end - preparation_start)
                                    .count());
                    }
                    if (!prepared.succeeded())
                    {
                        context->Flush();
                        result.diagnostic = "Scene preparation failed: " + prepared.diagnostic;
                        return result;
                    }
                    const RenderSceneValidation validation =
                        validate_render_scene_data(*prepared.data);
                    if (!validation.succeeded())
                    {
                        context->Flush();
                        result.diagnostic =
                            "Prepared scene data is invalid: " + validation.diagnostic;
                        return result;
                    }

                    if (!index_buffer)
                    {
                        if (!create_immutable_buffer(
                                device, "Wednesday scene vertex buffer",
                                Diligent::BIND_VERTEX_BUFFER, prepared.data->vertices.data(),
                                prepared.data->vertices.size() * sizeof(RenderVertex),
                                vertex_buffer, result.diagnostic))
                        {
                            context->Flush();
                            return result;
                        }
                        if (!create_immutable_buffer(
                                device, "Wednesday scene index buffer", Diligent::BIND_INDEX_BUFFER,
                                prepared.data->indices.data(),
                                prepared.data->indices.size() * sizeof(std::uint32_t),
                                index_buffer, result.diagnostic))
                        {
                            context->Flush();
                            return result;
                        }
                        if (!create_dynamic_instance_buffer(
                                device, prepared.data->instances.size() * sizeof(RenderInstance),
                                instance_buffer, result.diagnostic))
                        {
                            context->Flush();
                            return result;
                        }
                        if (!create_scene_gpu_resources(
                                device, context, scene_pipeline, transparent_pipeline,
                                shadow_pipeline, *p_scene,
                                *prepared.data, shadow_direction.has_value(),
                                environment_map ? &*environment_map : nullptr,
                                scene_gpu_resources,
                                result.benchmark
                                    ? result.benchmark->texture_upload_bytes
                                    : ignored_texture_upload_bytes,
                                result.diagnostic))
                        {
                            context->Flush();
                            return result;
                        }
                        scene_batches = prepared.data->batches;
                        if (result.benchmark)
                        {
                            result.benchmark->batch_count = scene_batches.size();
                            result.benchmark->geometry_upload_bytes =
                                prepared.data->vertices.size() * sizeof(RenderVertex) +
                                prepared.data->indices.size() * sizeof(std::uint32_t);
                        }
                    }
                    else if (prepared.data->batches.size() != scene_batches.size() ||
                             prepared.data->vertices.size() * sizeof(RenderVertex) >
                                 vertex_buffer->GetDesc().Size ||
                             prepared.data->indices.size() * sizeof(std::uint32_t) >
                                 index_buffer->GetDesc().Size ||
                             prepared.data->instances.size() * sizeof(RenderInstance) >
                                 instance_buffer->GetDesc().Size)
                    {
                        context->Flush();
                        result.diagnostic =
                            "Scene preparation changed immutable geometry or batch sizes during "
                            "the renderer run.";
                        return result;
                    }
                    scene_instances = prepared.data->instances;
                    scene_shadow_cascades = prepared.data->shadow_cascades;
                    scene_transparent_draws = prepared.data->transparent_draws;
                    result.warnings = prepared.data->warnings;
                    prepared_width = static_cast<std::uint32_t>(width);
                    prepared_height = static_cast<std::uint32_t>(height);
                    scene_data_dirty = false;
                }

                if (p_frame_limited && result.frames_rendered >= p_options.frame_count)
                {
                    if (!result.resize_observed)
                        glfwWaitEventsTimeout(0.05);
                    continue;
                }

                const bool benchmark_frame =
                    result.benchmark &&
                    result.frames_rendered >= *p_options.benchmark_warmup_frames;
                const auto submission_start =
                    benchmark_frame ? std::chrono::steady_clock::now()
                                    : std::chrono::steady_clock::time_point{};
                if (p_scene != nullptr)
                {
                    LightingConstants lighting;
                    if (!make_lighting_constants(directional_lights, view,
                                                 camera ? &*camera : nullptr,
                                                 &scene_shadow_cascades,
                                                 scene_gpu_resources.environment_enabled,
                                                 scene_gpu_resources.environment_max_mip,
                                                 lighting,
                                                 result.diagnostic) ||
                        !update_lighting_constants(context, scene_gpu_resources.lighting_constants,
                                                   lighting, result.diagnostic) ||
                        !update_dynamic_instance_buffer(context, instance_buffer, scene_instances,
                                                        result.diagnostic))
                    {
                        context->Flush();
                        return result;
                    }
                }

                constexpr float clear_color[] = {0.08f, 0.12f, 0.18f, 1.0f};
                Diligent::ITextureView* back_buffer = swap_chain->GetCurrentBackBufferRTV();
                Diligent::ITextureView* depth_buffer =
                    p_scene == nullptr ? nullptr : swap_chain->GetDepthBufferDSV();
                std::size_t frame_indexed_draws = 0;
                std::size_t frame_shadow_indexed_draws = 0;
                std::size_t frame_instances_submitted = 0;
                if (p_scene != nullptr && shadow_direction)
                {
                    if (scene_shadow_cascades.empty() ||
                        scene_shadow_cascades.size() > directional_shadow_cascade_count)
                    {
                        context->Flush();
                        result.diagnostic =
                            "Scene preparation did not produce valid directional shadow cascades.";
                        return result;
                    }
                    Diligent::Viewport shadow_viewport;
                    shadow_viewport.TopLeftX = 0.0f;
                    shadow_viewport.TopLeftY = 0.0f;
                    shadow_viewport.Width =
                        static_cast<float>(directional_shadow_map_resolution);
                    shadow_viewport.Height =
                        static_cast<float>(directional_shadow_map_resolution);
                    shadow_viewport.MinDepth = 0.0f;
                    shadow_viewport.MaxDepth = 1.0f;
                    context->SetViewports(1, &shadow_viewport, 0, 0);
                    Diligent::IBuffer* shadow_vertex_buffers[] = {vertex_buffer, instance_buffer};
                    constexpr Diligent::Uint64 shadow_vertex_offsets[] = {0, 0};
                    context->SetVertexBuffers(
                        0, 2, shadow_vertex_buffers, shadow_vertex_offsets,
                        Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION,
                        Diligent::SET_VERTEX_BUFFERS_FLAG_RESET);
                    context->SetIndexBuffer(index_buffer, 0,
                                            Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
                    context->SetPipelineState(shadow_pipeline);
                    for (std::size_t cascade_index = 0;
                         cascade_index < scene_shadow_cascades.size(); ++cascade_index)
                    {
                        Diligent::ITextureView* const shadow_dsv =
                            scene_gpu_resources.shadow_map_dsvs[cascade_index];
                        if (shadow_dsv == nullptr ||
                            !update_shadow_constants(
                                context, scene_gpu_resources.shadow_constants,
                                scene_shadow_cascades[cascade_index], result.diagnostic))
                        {
                            context->Flush();
                            if (result.diagnostic.empty())
                                result.diagnostic =
                                    "Directional shadow cascade has no depth-stencil view.";
                            return result;
                        }
                        context->SetRenderTargets(
                            0, nullptr, shadow_dsv,
                            Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
                        context->ClearDepthStencil(
                            shadow_dsv, Diligent::CLEAR_DEPTH_FLAG, 1.0f, 0,
                            Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
                        for (const RenderBatch& batch : scene_batches)
                        {
                            if (batch.material_index &&
                                p_scene->materials[*batch.material_index].alpha_mode ==
                                    assets::CpuMaterial::AlphaMode::Blend)
                                continue;
                            const MaterialGpuResources& material =
                                batch.material_index
                                    ? scene_gpu_resources.materials[*batch.material_index]
                                    : scene_gpu_resources.default_material;
                            context->CommitShaderResources(
                                material.shadow_binding,
                                Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
                            Diligent::DrawIndexedAttribs draw;
                            draw.NumIndices = batch.index_count;
                            draw.IndexType = Diligent::VT_UINT32;
                            draw.NumInstances = batch.instance_count;
                            draw.FirstIndexLocation = batch.first_index;
                            draw.BaseVertex = batch.base_vertex;
                            draw.FirstInstanceLocation = batch.first_instance;
                            draw.Flags = Diligent::DRAW_FLAG_VERIFY_ALL;
                            context->DrawIndexed(draw);
                            ++result.shadow_indexed_draws;
                            ++frame_shadow_indexed_draws;
                        }
                    }
                }
                context->SetRenderTargets(1, &back_buffer, depth_buffer,
                                          Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
                context->ClearRenderTarget(back_buffer, clear_color,
                                           Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
                if (p_scene != nullptr)
                {
                    context->ClearDepthStencil(depth_buffer, Diligent::CLEAR_DEPTH_FLAG, 1.0f, 0,
                                               Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
                    context->SetViewports(1, nullptr, 0, 0);
                    Diligent::IBuffer* vertex_buffers[] = {vertex_buffer, instance_buffer};
                    constexpr Diligent::Uint64 vertex_offsets[] = {0, 0};
                    context->SetVertexBuffers(0, 2, vertex_buffers, vertex_offsets,
                                              Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION,
                                              Diligent::SET_VERTEX_BUFFERS_FLAG_RESET);
                    context->SetIndexBuffer(index_buffer, 0,
                                            Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
                    context->SetPipelineState(scene_pipeline);
                    for (const RenderBatch& batch : scene_batches)
                    {
                        if (batch.material_index &&
                            p_scene->materials[*batch.material_index].alpha_mode ==
                                assets::CpuMaterial::AlphaMode::Blend)
                            continue;
                        const MaterialGpuResources& material =
                            batch.material_index
                                ? scene_gpu_resources.materials[*batch.material_index]
                                : scene_gpu_resources.default_material;
                        context->CommitShaderResources(
                            material.binding, Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
                        Diligent::DrawIndexedAttribs draw;
                        draw.NumIndices = batch.index_count;
                        draw.IndexType = Diligent::VT_UINT32;
                        draw.NumInstances = batch.instance_count;
                        draw.FirstIndexLocation = batch.first_index;
                        draw.BaseVertex = batch.base_vertex;
                        draw.FirstInstanceLocation = batch.first_instance;
                        draw.Flags = Diligent::DRAW_FLAG_VERIFY_ALL;
                        context->DrawIndexed(draw);
                        ++result.indexed_draws;
                        result.instances_submitted += batch.instance_count;
                        ++frame_indexed_draws;
                        frame_instances_submitted += batch.instance_count;
                    }

                    if (!scene_transparent_draws.empty())
                    {
                        context->SetPipelineState(transparent_pipeline);
                        for (const TransparentRenderDraw& transparent_draw :
                             scene_transparent_draws)
                        {
                            const RenderBatch& batch =
                                scene_batches[transparent_draw.batch_index];
                            const MaterialGpuResources& material =
                                scene_gpu_resources.materials[*batch.material_index];
                            context->CommitShaderResources(
                                material.transparent_binding,
                                Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
                            Diligent::DrawIndexedAttribs draw;
                            draw.NumIndices = batch.index_count;
                            draw.IndexType = Diligent::VT_UINT32;
                            draw.NumInstances = 1;
                            draw.FirstIndexLocation = batch.first_index;
                            draw.BaseVertex = batch.base_vertex;
                            draw.FirstInstanceLocation = transparent_draw.instance_index;
                            draw.Flags = Diligent::DRAW_FLAG_VERIFY_ALL;
                            context->DrawIndexed(draw);
                            ++result.indexed_draws;
                            ++result.transparent_indexed_draws;
                            ++frame_indexed_draws;
                            ++result.instances_submitted;
                            ++frame_instances_submitted;
                        }
                    }
                }
                if (benchmark_frame)
                {
                    const auto submission_end = std::chrono::steady_clock::now();
                    result.benchmark->cpu_submission_microseconds +=
                        static_cast<std::uint64_t>(
                            std::chrono::duration_cast<std::chrono::microseconds>(
                                submission_end - submission_start)
                                .count());
                    ++result.benchmark->frames_measured;
                    result.benchmark->indexed_draws += frame_indexed_draws;
                    result.benchmark->shadow_indexed_draws +=
                        frame_shadow_indexed_draws;
                    result.benchmark->instances_submitted += frame_instances_submitted;
                    result.benchmark->instance_upload_bytes +=
                        scene_instances.size() * sizeof(RenderInstance);
                }
                if (p_options.shadow_capture_directory && !shadow_capture_completed)
                {
                    context->SetRenderTargets(
                        0, nullptr, nullptr,
                        Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
                    if (!capture_shadow_debug_images(
                            device, context, scene_gpu_resources.shadow_map,
                            back_buffer->GetTexture(), *p_options.shadow_capture_directory,
                            result.diagnostic))
                    {
                        context->Flush();
                        return result;
                    }
                    shadow_capture_completed = true;
                }
                swap_chain->Present(p_options.vsync ? 1 : 0);
                ++result.frames_rendered;
                if (p_options.resize_probe && !resize_requested &&
                    result.frames_rendered == p_options.resize_probe->after_frame)
                {
                    glfwSetWindowSize(window.get(), static_cast<int>(p_options.resize_probe->width),
                                      static_cast<int>(p_options.resize_probe->height));
                    resize_requested = true;
                    resize_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
                }
            }

            context->Flush();
            if ((!p_interactive || p_frame_limited) &&
                result.frames_rendered != p_options.frame_count)
            {
                result.diagnostic =
                    "The render window closed before the requested frame count was reached.";
                return result;
            }
            if (p_interactive && !p_frame_limited && result.frames_rendered == 0)
            {
                result.diagnostic = "The interactive window closed before the first frame.";
                return result;
            }
            if (p_scene != nullptr && result.indexed_draws == 0)
            {
                result.diagnostic = "The imported scene completed without an indexed draw.";
                return result;
            }
            if (p_options.resize_probe && !result.resize_observed)
            {
                result.diagnostic = "The requested framebuffer resize was not observed.";
                return result;
            }
            if (result.benchmark &&
                result.benchmark->frames_measured !=
                    p_options.frame_count - *p_options.benchmark_warmup_frames)
            {
                result.diagnostic = "The renderer did not complete all requested benchmark frames.";
                return result;
            }
            result.status = RendererStatus::Succeeded;
            return result;
#endif
        }
    } // namespace

    RendererResult run_clear_frames(const ClearFrameOptions& p_options)
    {
        return run_frames(p_options, nullptr, nullptr, nullptr);
    }

    RendererResult run_scene_frames(const assets::CpuStaticScene& p_scene,
                                    const ClearFrameOptions& p_options)
    {
        return run_frames(p_options, &p_scene, nullptr, nullptr);
    }

    RendererResult run_interactive_scene(const assets::CpuStaticScene& p_scene,
                                         InputBus& p_input_bus,
                                         const InteractiveSceneOptions& p_options)
    {
        if (p_options.frame_limit && *p_options.frame_limit == 0)
        {
            RendererResult result;
            result.diagnostic = "Interactive frame limit must be positive.";
            return result;
        }

        ClearFrameOptions frame_options;
        frame_options.backend = p_options.backend;
        frame_options.frame_count = p_options.frame_limit.value_or(1);
        frame_options.width = p_options.width;
        frame_options.height = p_options.height;
        frame_options.window_title = p_options.window_title;
        frame_options.vsync = p_options.vsync;
        frame_options.directional_lights = p_options.directional_lights;
        frame_options.shadow_capture_directory = p_options.shadow_capture_directory;
        frame_options.environment_map_path = p_options.environment_map_path;
        return run_frames(frame_options, &p_scene, nullptr, &p_options.frame_update, true,
                          p_options.frame_limit.has_value(), &p_input_bus,
                          p_options.camera ? &*p_options.camera : nullptr,
                          p_options.free_look_camera,
                          p_options.frame_snapshot
                              ? &p_options.frame_snapshot
                              : nullptr);
    }

    RendererResult run_interactive_scene(assets::CpuStaticScene& p_scene,
                                         InputBus& p_input_bus,
                                         const InteractiveSceneOptions& p_options)
    {
        if (p_options.frame_limit && *p_options.frame_limit == 0)
        {
            RendererResult result;
            result.diagnostic = "Interactive frame limit must be positive.";
            return result;
        }

        ClearFrameOptions frame_options;
        frame_options.backend = p_options.backend;
        frame_options.frame_count = p_options.frame_limit.value_or(1);
        frame_options.width = p_options.width;
        frame_options.height = p_options.height;
        frame_options.window_title = p_options.window_title;
        frame_options.vsync = p_options.vsync;
        frame_options.directional_lights = p_options.directional_lights;
        frame_options.shadow_capture_directory = p_options.shadow_capture_directory;
        frame_options.environment_map_path = p_options.environment_map_path;
        return run_frames(frame_options, &p_scene, &p_scene, &p_options.frame_update, true,
                          p_options.frame_limit.has_value(), &p_input_bus,
                          p_options.camera ? &*p_options.camera : nullptr,
                          p_options.free_look_camera,
                          p_options.frame_snapshot
                              ? &p_options.frame_snapshot
                              : nullptr);
    }

    RendererResult run_interactive_scene(
        const RenderFrameSnapshot& p_snapshot,
        InputBus& p_input_bus,
        const InteractiveSceneOptions& p_options)
    {
        RenderFrameSceneResult composed =
            compose_static_scene(p_snapshot);
        if (!composed.succeeded())
        {
            RendererResult result;
            result.diagnostic = composed.diagnostic;
            return result;
        }

        if (p_options.frame_limit && *p_options.frame_limit == 0)
        {
            RendererResult result;
            result.diagnostic = "Interactive frame limit must be positive.";
            return result;
        }

        ClearFrameOptions frame_options;
        frame_options.backend = p_options.backend;
        frame_options.frame_count = p_options.frame_limit.value_or(1);
        frame_options.width = p_options.width;
        frame_options.height = p_options.height;
        frame_options.window_title = p_options.window_title;
        frame_options.vsync = p_options.vsync;
        frame_options.directional_lights = p_snapshot.directional_lights();
        frame_options.shadow_capture_directory =
            p_options.shadow_capture_directory;
        frame_options.environment_map_path = p_options.environment_map_path;
        const std::optional<Camera> camera =
            p_snapshot.active_camera()
                ? p_snapshot.active_camera()
                : p_options.camera;

        return run_frames(
            frame_options,
            &*composed.scene,
            &*composed.scene,
            &p_options.frame_update,
            true,
            p_options.frame_limit.has_value(),
            &p_input_bus,
            camera ? &*camera : nullptr,
            p_options.free_look_camera,
            p_options.frame_snapshot
                ? &p_options.frame_snapshot
                : nullptr,
            &p_snapshot);
    }
} // namespace Wesd::rendering
