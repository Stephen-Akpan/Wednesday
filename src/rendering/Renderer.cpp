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

#include "wednesday/assets/AssetPipeline.hpp"

#include <GLFW/glfw3.h>
#include <GLFW/glfw3native.h>

#include "Common/interface/RefCntAutoPtr.hpp"
#include "Graphics/GraphicsEngine/interface/Buffer.h"
#include "Graphics/GraphicsEngine/interface/DeviceContext.h"
#include "Graphics/GraphicsEngine/interface/PipelineState.h"
#include "Graphics/GraphicsEngine/interface/Query.h"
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
#include <exception>
#include <iterator>
#include <limits>
#include <memory>
#include <string>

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

        void configure_scene_input_layout(Diligent::LayoutElement (&r_layout)[12])
        {
            r_layout[0] = {0, 0, 3, Diligent::VT_FLOAT32, Diligent::False};
            r_layout[1] = {1, 0, 3, Diligent::VT_FLOAT32, Diligent::False};
            r_layout[2] = {2, 0, 2, Diligent::VT_FLOAT32, Diligent::False};
            for (Diligent::Uint32 index = 3; index < std::size(r_layout); ++index)
            {
                r_layout[index] = {index, 1, 4, Diligent::VT_FLOAT32, Diligent::False};
                r_layout[index].Frequency = Diligent::INPUT_ELEMENT_FREQUENCY_PER_INSTANCE;
                r_layout[index].InstanceDataStepRate = 1;
            }
        }

        void configure_shadow_input_layout(Diligent::LayoutElement (&r_layout)[4])
        {
            r_layout[0] = {0, 0, 3, Diligent::VT_FLOAT32, Diligent::False};
            const Diligent::Uint32 instance_stride =
                static_cast<Diligent::Uint32>(sizeof(RenderInstance));
            r_layout[1] = {9, 1, 4, Diligent::VT_FLOAT32, Diligent::False,
                           static_cast<Diligent::Uint32>(
                               offsetof(RenderInstance, shadow_transform_x)),
                           instance_stride, Diligent::INPUT_ELEMENT_FREQUENCY_PER_INSTANCE, 1};
            r_layout[2] = {10, 1, 4, Diligent::VT_FLOAT32, Diligent::False,
                           static_cast<Diligent::Uint32>(
                               offsetof(RenderInstance, shadow_transform_y)),
                           instance_stride, Diligent::INPUT_ELEMENT_FREQUENCY_PER_INSTANCE, 1};
            r_layout[3] = {11, 1, 4, Diligent::VT_FLOAT32, Diligent::False,
                           static_cast<Diligent::Uint32>(
                               offsetof(RenderInstance, shadow_transform_z)),
                           instance_stride, Diligent::INPUT_ELEMENT_FREQUENCY_PER_INSTANCE, 1};
        }

        bool create_scene_pipeline(Diligent::IRenderDevice* p_device,
                                   const Diligent::SwapChainDesc& p_swap_chain_desc,
                                   Diligent::RefCntAutoPtr<Diligent::IPipelineState>& r_pipeline,
                                   std::string& r_diagnostic)
        {
            constexpr char vertex_source[] = R"(
struct VSInput
{
    float3 Position : ATTRIB0;
    float3 Normal : ATTRIB1;
    float2 TexCoord : ATTRIB2;
    float4 TransformX : ATTRIB3;
    float4 TransformY : ATTRIB4;
    float4 TransformZ : ATTRIB5;
    float4 NormalTransformX : ATTRIB6;
    float4 NormalTransformY : ATTRIB7;
    float4 NormalTransformZ : ATTRIB8;
    float4 ShadowTransformX : ATTRIB9;
    float4 ShadowTransformY : ATTRIB10;
    float4 ShadowTransformZ : ATTRIB11;
};

struct PSInput
{
    float4 Position : SV_POSITION;
    float2 TexCoord : TEX_COORD;
    float3 Normal : NORMAL;
    float4 ShadowPosition : SHADOW_POSITION;
};

void main(in VSInput Input, out PSInput Output)
{
    float4 Position = float4(Input.Position, 1.0);
    Output.Position = float4(dot(Position, Input.TransformX),
                             dot(Position, Input.TransformY),
                             dot(Position, Input.TransformZ), 1.0);
    float3 transformed_normal =
        float3(dot(Input.Normal, Input.NormalTransformX.xyz),
               dot(Input.Normal, Input.NormalTransformY.xyz),
               dot(Input.Normal, Input.NormalTransformZ.xyz));
    float normal_length_squared = dot(transformed_normal, transformed_normal);
    Output.Normal = normal_length_squared > 0.00000001
        ? transformed_normal * rsqrt(normal_length_squared)
        : float3(0.0, 0.0, 1.0);
    Output.ShadowPosition = float4(dot(Position, Input.ShadowTransformX),
                                   dot(Position, Input.ShadowTransformY),
                                   dot(Position, Input.ShadowTransformZ), 1.0);
    Output.TexCoord = Input.TexCoord;
}
)";
            constexpr char pixel_source[] = R"(
struct PSInput
{
    float4 Position : SV_POSITION;
    float2 TexCoord : TEX_COORD;
    float3 Normal : NORMAL;
    float4 ShadowPosition : SHADOW_POSITION;
};

struct PSOutput
{
    float4 Color : SV_TARGET;
};

Texture2D BaseColorTexture;
SamplerState BaseColorSampler;
Texture2D MetallicRoughnessTexture;
SamplerState MetallicRoughnessSampler;
Texture2D DirectionalShadowMap;
SamplerState DirectionalShadowSampler;

cbuffer MaterialConstants
{
    float4 BaseColorFactor;
    float AlphaCutoff;
    uint AlphaMode;
    float Metallic;
    float Roughness;
    uint HasMetallicRoughnessTexture;
    uint DoubleSided;
};

cbuffer LightingConstants
{
    float4 DirectionToLightAndIntensity[4];
    float4 DirectionalColor[4];
    float4 AmbientColor;
    float4 ViewDirection;
    float4 ShadowParameters;
    uint4 LightCountAndPadding;
};

float DistributionGGX(float normal_half, float roughness)
{
    float alpha = max(roughness * roughness, 0.0025);
    float alpha_squared = alpha * alpha;
    float denominator = normal_half * normal_half * (alpha_squared - 1.0) + 1.0;
    return alpha_squared / max(3.14159265 * denominator * denominator, 0.000001);
}

float GeometrySchlickGGX(float normal_view, float roughness)
{
    float k = (roughness + 1.0) * (roughness + 1.0) / 8.0;
    return normal_view / max(normal_view * (1.0 - k) + k, 0.000001);
}

float3 FresnelSchlick(float view_half, float3 reflectance)
{
    return reflectance + (1.0 - reflectance) * pow(1.0 - view_half, 5.0);
}

void main(in PSInput Input, bool IsFrontFace : SV_IsFrontFace, out PSOutput Output)
{
    float4 Color = BaseColorTexture.Sample(BaseColorSampler, Input.TexCoord) * BaseColorFactor;
    if (AlphaMode == 1 && Color.a < AlphaCutoff)
        discard;

    float3 normal = normalize(Input.Normal);
    if (DoubleSided != 0 && !IsFrontFace)
        normal = -normal;
    float3 view = normalize(ViewDirection.xyz);
    float metallic = Metallic;
    float roughness = Roughness;
    if (HasMetallicRoughnessTexture != 0)
    {
        float4 metallic_roughness =
            MetallicRoughnessTexture.Sample(MetallicRoughnessSampler, Input.TexCoord);
        metallic *= metallic_roughness.b;
        roughness *= metallic_roughness.g;
    }
    float normal_view = max(saturate(dot(normal, view)), 0.0001);
    float3 ambient = AmbientColor.rgb * Color.rgb * (1.0 - metallic);
    float3 direct = 0.0;
    [loop]
    for (uint light_index = 0; light_index < LightCountAndPadding.x; ++light_index)
    {
        float3 light = normalize(DirectionToLightAndIntensity[light_index].xyz);
        float normal_light = saturate(dot(normal, light));
        float3 halfway = normalize(view + light);
        float normal_half = saturate(dot(normal, halfway));
        float view_half = saturate(dot(view, halfway));
        float3 reflectance = lerp(float3(0.04, 0.04, 0.04), Color.rgb, metallic);
        float3 fresnel = FresnelSchlick(view_half, reflectance);
        float distribution = DistributionGGX(normal_half, roughness);
        float geometry = GeometrySchlickGGX(normal_view, roughness) *
                         GeometrySchlickGGX(max(normal_light, 0.0001), roughness);
        float3 specular = distribution * geometry * fresnel /
                          max(4.0 * normal_view * max(normal_light, 0.0001), 0.0001);
        float3 diffuse_weight = (1.0 - fresnel) * (1.0 - metallic);
        float3 diffuse = diffuse_weight * Color.rgb / 3.14159265;
        float shadow = 1.0;
        if (ShadowParameters.x >= 0.5 &&
            light_index == (uint)ShadowParameters.w &&
            Input.ShadowPosition.w > 0.0)
        {
            float3 projected = Input.ShadowPosition.xyz / Input.ShadowPosition.w;
            if (projected.x >= -1.0 && projected.x <= 1.0 &&
                projected.y >= -1.0 && projected.y <= 1.0 &&
                projected.z >= 0.0 && projected.z <= 1.0)
            {
                float2 shadow_uv = float2(projected.x * 0.5 + 0.5,
                                          0.5 - projected.y * 0.5);
                shadow = 0.0;
                [unroll]
                for (int y = -1; y <= 1; ++y)
                {
                    [unroll]
                    for (int x = -1; x <= 1; ++x)
                    {
                        float2 offset = float2(x, y) * ShadowParameters.y;
                        float stored_depth =
                            DirectionalShadowMap.SampleLevel(DirectionalShadowSampler,
                                                             shadow_uv + offset, 0).r;
                        shadow += projected.z - ShadowParameters.z <= stored_depth ? 1.0 : 0.0;
                    }
                }
                shadow /= 9.0;
            }
        }
        direct += (diffuse + specular) * DirectionalColor[light_index].rgb *
                  DirectionToLightAndIntensity[light_index].w * normal_light * shadow;
    }
    Output.Color = float4(ambient + direct, Color.a);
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

            Diligent::LayoutElement layout[12];
            configure_scene_input_layout(layout);
            Diligent::GraphicsPipelineStateCreateInfo pipeline_info;
            pipeline_info.PSODesc.Name = "Wednesday lit-scene pipeline";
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
            return true;
        }

        bool create_shadow_pipeline(
            Diligent::IRenderDevice* p_device,
            Diligent::RefCntAutoPtr<Diligent::IPipelineState>& r_pipeline,
            std::string& r_diagnostic)
        {
            constexpr char vertex_source[] = R"(
struct VSInput
{
    float3 Position : ATTRIB0;
    float4 ShadowTransformX : ATTRIB9;
    float4 ShadowTransformY : ATTRIB10;
    float4 ShadowTransformZ : ATTRIB11;
};

void main(in VSInput Input, out float4 Position : SV_POSITION)
{
    float4 local_position = float4(Input.Position, 1.0);
    Position = float4(dot(local_position, Input.ShadowTransformX),
                      dot(local_position, Input.ShadowTransformY),
                      dot(local_position, Input.ShadowTransformZ), 1.0);
}
)";
            constexpr char pixel_source[] = R"(
void main(in float4 Position : SV_POSITION, out float Depth : SV_TARGET)
{
    Depth = Position.z;
}
)";

            Diligent::RefCntAutoPtr<Diligent::IShader> vertex_shader;
            Diligent::ShaderCreateInfo shader_info;
            shader_info.SourceLanguage = Diligent::SHADER_SOURCE_LANGUAGE_HLSL;
            shader_info.Desc.UseCombinedTextureSamplers = false;
            shader_info.EntryPoint = "main";
            shader_info.Source = vertex_source;
            shader_info.Desc.Name = "Wednesday directional shadow vertex shader";
            shader_info.Desc.ShaderType = Diligent::SHADER_TYPE_VERTEX;
            p_device->CreateShader(shader_info, &vertex_shader);
            if (!vertex_shader)
            {
                r_diagnostic = "DiligentCore failed to compile the shadow vertex shader.";
                return false;
            }

            Diligent::RefCntAutoPtr<Diligent::IShader> pixel_shader;
            shader_info.Source = pixel_source;
            shader_info.Desc.Name = "Wednesday directional shadow pixel shader";
            shader_info.Desc.ShaderType = Diligent::SHADER_TYPE_PIXEL;
            p_device->CreateShader(shader_info, &pixel_shader);
            if (!pixel_shader)
            {
                r_diagnostic = "DiligentCore failed to compile the shadow pixel shader.";
                return false;
            }

            Diligent::LayoutElement layout[4];
            configure_shadow_input_layout(layout);
            Diligent::GraphicsPipelineStateCreateInfo pipeline_info;
            pipeline_info.PSODesc.Name = "Wednesday directional shadow pipeline";
            pipeline_info.GraphicsPipeline.NumRenderTargets = 1;
            pipeline_info.GraphicsPipeline.RTVFormats[0] = Diligent::TEX_FORMAT_R32_FLOAT;
            pipeline_info.GraphicsPipeline.DSVFormat = Diligent::TEX_FORMAT_D32_FLOAT;
            pipeline_info.GraphicsPipeline.PrimitiveTopology =
                Diligent::PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
            pipeline_info.GraphicsPipeline.RasterizerDesc.CullMode = Diligent::CULL_MODE_NONE;
            pipeline_info.GraphicsPipeline.DepthStencilDesc.DepthEnable = Diligent::True;
            pipeline_info.GraphicsPipeline.DepthStencilDesc.DepthWriteEnable = Diligent::True;
            pipeline_info.GraphicsPipeline.InputLayout.LayoutElements = layout;
            pipeline_info.GraphicsPipeline.InputLayout.NumElements =
                static_cast<Diligent::Uint32>(std::size(layout));
            pipeline_info.pVS = vertex_shader;
            pipeline_info.pPS = pixel_shader;
            p_device->CreateGraphicsPipelineState(pipeline_info, &r_pipeline);
            if (!r_pipeline)
            {
                r_diagnostic = "DiligentCore failed to create the directional shadow pipeline.";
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
            float metallic = 1.0f;
            float roughness = 1.0f;
            std::uint32_t has_metallic_roughness_texture = 0;
            std::uint32_t double_sided = 0;
            std::array<std::uint32_t, 2> padding{};
        };
        static_assert(sizeof(MaterialConstants) == 48);

        constexpr Diligent::Uint32 shadow_map_resolution = 1024;
        constexpr float shadow_depth_bias = 0.0015f;
        constexpr std::size_t max_benchmark_query_frames = 128;

        struct alignas(16) LightingConstants
        {
            std::array<std::array<float, 4>, max_directional_lights>
                direction_to_light_and_intensity{};
            std::array<std::array<float, 4>, max_directional_lights> directional_color{};
            std::array<float, 4> ambient_color{};
            std::array<float, 4> view_direction{};
            std::array<float, 4> shadow_parameters{};
            std::array<std::uint32_t, 4> light_count_and_padding{};
        };
        static_assert(sizeof(LightingConstants) == 192);

        struct MaterialGpuResources
        {
            Diligent::RefCntAutoPtr<Diligent::IBuffer> constants;
            Diligent::RefCntAutoPtr<Diligent::ISampler> sampler;
            Diligent::RefCntAutoPtr<Diligent::ISampler> metallic_roughness_sampler;
            Diligent::RefCntAutoPtr<Diligent::IShaderResourceBinding> binding;
        };

        struct SceneGpuResources
        {
            Diligent::RefCntAutoPtr<Diligent::IBuffer> lighting_constants;
            Diligent::RefCntAutoPtr<Diligent::ITexture> white_texture;
            Diligent::RefCntAutoPtr<Diligent::ITexture> shadow_map;
            Diligent::RefCntAutoPtr<Diligent::ITexture> shadow_depth;
            Diligent::RefCntAutoPtr<Diligent::ITextureView> shadow_map_rtv;
            Diligent::RefCntAutoPtr<Diligent::ITextureView> shadow_map_srv;
            Diligent::RefCntAutoPtr<Diligent::ITextureView> shadow_depth_dsv;
            Diligent::RefCntAutoPtr<Diligent::ISampler> shadow_sampler;
            std::vector<Diligent::RefCntAutoPtr<Diligent::ITexture>> srgb_images;
            std::vector<Diligent::RefCntAutoPtr<Diligent::ITexture>> linear_images;
            std::vector<MaterialGpuResources> materials;
            MaterialGpuResources default_material;
        };

        bool create_texture(Diligent::IRenderDevice* p_device,
                            const assets::CpuImage& p_image, const char* p_name,
                            bool p_srgb,
                            Diligent::RefCntAutoPtr<Diligent::ITexture>& r_texture,
                            std::uint64_t& r_upload_bytes,
                            std::string& r_diagnostic)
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

        bool create_shadow_resources(Diligent::IRenderDevice* p_device,
                                     SceneGpuResources& r_resources,
                                     std::string& r_diagnostic)
        {
            Diligent::TextureDesc shadow_description;
            shadow_description.Name = "Wednesday directional shadow map";
            shadow_description.Type = Diligent::RESOURCE_DIM_TEX_2D;
            shadow_description.Width = shadow_map_resolution;
            shadow_description.Height = shadow_map_resolution;
            shadow_description.Format = Diligent::TEX_FORMAT_R32_FLOAT;
            shadow_description.BindFlags =
                Diligent::BIND_RENDER_TARGET | Diligent::BIND_SHADER_RESOURCE;
            p_device->CreateTexture(shadow_description, nullptr, &r_resources.shadow_map);
            if (!r_resources.shadow_map)
            {
                r_diagnostic = "DiligentCore failed to create the directional shadow map.";
                return false;
            }
            r_resources.shadow_map_rtv =
                r_resources.shadow_map->GetDefaultView(Diligent::TEXTURE_VIEW_RENDER_TARGET);
            r_resources.shadow_map_srv =
                r_resources.shadow_map->GetDefaultView(Diligent::TEXTURE_VIEW_SHADER_RESOURCE);

            Diligent::TextureDesc depth_description;
            depth_description.Name = "Wednesday directional shadow depth";
            depth_description.Type = Diligent::RESOURCE_DIM_TEX_2D;
            depth_description.Width = shadow_map_resolution;
            depth_description.Height = shadow_map_resolution;
            depth_description.Format = Diligent::TEX_FORMAT_D32_FLOAT;
            depth_description.BindFlags = Diligent::BIND_DEPTH_STENCIL;
            p_device->CreateTexture(depth_description, nullptr, &r_resources.shadow_depth);
            if (!r_resources.shadow_depth)
            {
                r_diagnostic = "DiligentCore failed to create directional shadow depth storage.";
                return false;
            }
            r_resources.shadow_depth_dsv =
                r_resources.shadow_depth->GetDefaultView(Diligent::TEXTURE_VIEW_DEPTH_STENCIL);
            if (!r_resources.shadow_map_rtv || !r_resources.shadow_map_srv ||
                !r_resources.shadow_depth_dsv)
            {
                r_diagnostic = "DiligentCore failed to create directional shadow map views.";
                return false;
            }

            Diligent::SamplerDesc sampler_description;
            sampler_description.MinFilter = Diligent::FILTER_TYPE_LINEAR;
            sampler_description.MagFilter = Diligent::FILTER_TYPE_LINEAR;
            sampler_description.MipFilter = Diligent::FILTER_TYPE_LINEAR;
            sampler_description.AddressU = Diligent::TEXTURE_ADDRESS_CLAMP;
            sampler_description.AddressV = Diligent::TEXTURE_ADDRESS_CLAMP;
            sampler_description.AddressW = Diligent::TEXTURE_ADDRESS_CLAMP;
            p_device->CreateSampler(sampler_description, &r_resources.shadow_sampler);
            if (!r_resources.shadow_sampler)
            {
                r_diagnostic = "DiligentCore failed to create the shadow-map sampler.";
                return false;
            }
            return true;
        }

        bool create_lighting_buffer(Diligent::IRenderDevice* p_device,
                                    Diligent::RefCntAutoPtr<Diligent::IBuffer>& r_buffer,
                                    std::string& r_diagnostic)
        {
            Diligent::BufferDesc description;
            description.Name = "Wednesday scene lighting constants";
            description.Size = sizeof(LightingConstants);
            description.BindFlags = Diligent::BIND_UNIFORM_BUFFER;
            description.Usage = Diligent::USAGE_DYNAMIC;
            description.CPUAccessFlags = Diligent::CPU_ACCESS_WRITE;
            p_device->CreateBuffer(description, nullptr, &r_buffer);
            if (!r_buffer)
            {
                r_diagnostic = "DiligentCore failed to create scene lighting constants.";
                return false;
            }
            return true;
        }

        bool update_lighting_buffer(Diligent::IDeviceContext* p_context,
                                Diligent::IBuffer* p_buffer,
                                const SceneLighting& p_lighting,
                                const std::array<float, 3>& p_view_direction,
                                std::string& r_diagnostic)
        {
            LightingConstants constants;
            constants.light_count_and_padding[0] =
                static_cast<std::uint32_t>(p_lighting.directional_lights.size());
            for (std::size_t index = 0; index < p_lighting.directional_lights.size(); ++index)
            {
                const DirectionalLight& light = p_lighting.directional_lights[index];
                constants.direction_to_light_and_intensity[index] = {
                    light.direction[0], light.direction[1], light.direction[2],
                    light.intensity};
                constants.directional_color[index] = {
                    light.color[0], light.color[1], light.color[2], 0.0f};
            }
            constants.ambient_color = {p_lighting.ambient_color[0],
                                       p_lighting.ambient_color[1],
                                       p_lighting.ambient_color[2], 0.0f};
            constants.view_direction = {p_view_direction[0],
                                        p_view_direction[1],
                                        p_view_direction[2], 0.0f};
            constants.shadow_parameters = {
                p_lighting.shadow_light_index ? 1.0f : 0.0f,
                1.0f / static_cast<float>(shadow_map_resolution),
                shadow_depth_bias,
                static_cast<float>(p_lighting.shadow_light_index.value_or(0))};

            Diligent::MapHelper<LightingConstants> mapped{
                p_context, p_buffer, Diligent::MAP_WRITE, Diligent::MAP_FLAG_DISCARD};
            LightingConstants* destination = mapped;
            if (destination == nullptr)
            {
                r_diagnostic = "DiligentCore failed to map scene lighting constants.";
                return false;
            }
            *destination = constants;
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
            Diligent::ITextureView* p_texture_view,
            Diligent::ITextureView* p_metallic_roughness_view,
            Diligent::IBuffer* p_lighting_buffer,
            Diligent::ITextureView* p_shadow_map_view,
            Diligent::ISampler* p_shadow_sampler,
            const assets::CpuTextureSampler& p_sampler_description,
            const assets::CpuTextureSampler& p_metallic_roughness_sampler_description,
            const assets::CpuMaterial* p_material, MaterialGpuResources& r_resources,
            std::string& r_diagnostic)
        {
            Diligent::SamplerDesc sampler_description;
            if (!configure_sampler(p_sampler_description, sampler_description))
            {
                r_diagnostic = "Material has an invalid base-color sampler.";
                return false;
            }
            p_device->CreateSampler(sampler_description, &r_resources.sampler);
            if (!r_resources.sampler)
            {
                r_diagnostic = "DiligentCore failed to create a material sampler.";
                return false;
            }
            if (!configure_sampler(p_metallic_roughness_sampler_description,
                                   sampler_description))
            {
                r_diagnostic = "Material has an invalid metallic-roughness sampler.";
                return false;
            }
            p_device->CreateSampler(sampler_description, &r_resources.metallic_roughness_sampler);
            if (!r_resources.metallic_roughness_sampler)
            {
                r_diagnostic = "DiligentCore failed to create a metallic-roughness sampler.";
                return false;
            }

            MaterialConstants constants;
            if (p_material != nullptr)
            {
                constants.base_color = p_material->base_color;
                constants.alpha_cutoff = p_material->alpha_cutoff;
                constants.metallic = p_material->metallic;
                constants.roughness = p_material->roughness;
                constants.has_metallic_roughness_texture =
                    p_material->metallic_roughness_image ? 1U : 0U;
                constants.double_sided = p_material->double_sided ? 1U : 0U;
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
            auto* texture_variable =
                r_resources.binding->GetVariableByName(Diligent::SHADER_TYPE_PIXEL,
                                                       "BaseColorTexture");
            auto* sampler_variable =
                r_resources.binding->GetVariableByName(Diligent::SHADER_TYPE_PIXEL,
                                                       "BaseColorSampler");
            auto* metallic_roughness_texture_variable =
                r_resources.binding->GetVariableByName(Diligent::SHADER_TYPE_PIXEL,
                                                       "MetallicRoughnessTexture");
            auto* metallic_roughness_sampler_variable =
                r_resources.binding->GetVariableByName(Diligent::SHADER_TYPE_PIXEL,
                                                       "MetallicRoughnessSampler");
            auto* constants_variable =
                r_resources.binding->GetVariableByName(Diligent::SHADER_TYPE_PIXEL,
                                                       "MaterialConstants");
            auto* lighting_variable =
                r_resources.binding->GetVariableByName(Diligent::SHADER_TYPE_PIXEL,
                                                       "LightingConstants");
            auto* shadow_map_variable =
                r_resources.binding->GetVariableByName(Diligent::SHADER_TYPE_PIXEL,
                                                       "DirectionalShadowMap");
            auto* shadow_sampler_variable =
                r_resources.binding->GetVariableByName(Diligent::SHADER_TYPE_PIXEL,
                                                       "DirectionalShadowSampler");
            if (texture_variable == nullptr || sampler_variable == nullptr ||
                metallic_roughness_texture_variable == nullptr ||
                metallic_roughness_sampler_variable == nullptr ||
                constants_variable == nullptr || lighting_variable == nullptr ||
                shadow_map_variable == nullptr || shadow_sampler_variable == nullptr ||
                p_texture_view == nullptr || p_metallic_roughness_view == nullptr ||
                p_lighting_buffer == nullptr ||
                p_shadow_map_view == nullptr || p_shadow_sampler == nullptr)
            {
                r_diagnostic = "Material shader resources do not match the scene pipeline layout.";
                return false;
            }
            texture_variable->Set(p_texture_view);
            sampler_variable->Set(r_resources.sampler);
            metallic_roughness_texture_variable->Set(p_metallic_roughness_view);
            metallic_roughness_sampler_variable->Set(r_resources.metallic_roughness_sampler);
            constants_variable->Set(r_resources.constants);
            lighting_variable->Set(p_lighting_buffer);
            shadow_map_variable->Set(p_shadow_map_view);
            shadow_sampler_variable->Set(p_shadow_sampler);
            return true;
        }

        bool create_scene_gpu_resources(Diligent::IRenderDevice* p_device,
                                        Diligent::IPipelineState* p_pipeline,
                                        const assets::CpuStaticScene& p_scene,
                                        const RenderSceneData& p_render_data,
                                        SceneGpuResources& r_resources,
                                        std::uint64_t& r_texture_upload_bytes,
                                        std::string& r_diagnostic)
        {
            if (!create_shadow_resources(p_device, r_resources, r_diagnostic) ||
                !create_lighting_buffer(p_device, r_resources.lighting_constants,
                                        r_diagnostic))
            {
                return false;
            }
            r_resources.srgb_images.resize(p_scene.images.size());
            r_resources.linear_images.resize(p_scene.images.size());
            r_resources.materials.resize(p_scene.materials.size());
            std::vector<bool> used_materials(p_scene.materials.size(), false);
            std::vector<bool> used_srgb_images(p_scene.images.size(), false);
            std::vector<bool> used_linear_images(p_scene.images.size(), false);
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
                    used_srgb_images[*material.base_color_image] = true;
                }
                if (material.metallic_roughness_image)
                {
                    if (*material.metallic_roughness_image >= p_scene.images.size())
                    {
                        r_diagnostic =
                            "Material references an invalid metallic-roughness image.";
                        return false;
                    }
                    used_linear_images[*material.metallic_roughness_image] = true;
                }
            }

            const std::array<std::uint8_t, 4> white_pixel{255, 255, 255, 255};
            assets::CpuImage white_image;
            white_image.width = 1;
            white_image.height = 1;
            white_image.channels = 4;
            white_image.pixels.assign(white_pixel.begin(), white_pixel.end());
            if (!create_texture(p_device, white_image, "Wednesday white texture", false,
                                r_resources.white_texture, r_texture_upload_bytes, r_diagnostic))
            {
                return false;
            }
            for (std::size_t image_index = 0; image_index < p_scene.images.size(); ++image_index)
            {
                const char* image_name = p_scene.images[image_index].name.empty()
                    ? "Wednesday scene texture"
                    : p_scene.images[image_index].name.c_str();
                if (used_srgb_images[image_index] &&
                    !create_texture(p_device, p_scene.images[image_index], image_name, true,
                                    r_resources.srgb_images[image_index],
                                    r_texture_upload_bytes, r_diagnostic))
                {
                    return false;
                }
                if (used_linear_images[image_index] &&
                    !create_texture(p_device, p_scene.images[image_index], image_name, false,
                                    r_resources.linear_images[image_index],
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
                Diligent::ITextureView* texture_view =
                    r_resources.white_texture->GetDefaultView(
                        Diligent::TEXTURE_VIEW_SHADER_RESOURCE);
                Diligent::ITextureView* metallic_roughness_view =
                    r_resources.white_texture->GetDefaultView(
                        Diligent::TEXTURE_VIEW_SHADER_RESOURCE);
                if (material.base_color_image)
                {
                    texture_view = r_resources.srgb_images[*material.base_color_image]
                                       ->GetDefaultView(
                                           Diligent::TEXTURE_VIEW_SHADER_RESOURCE);
                }
                if (material.metallic_roughness_image)
                {
                    metallic_roughness_view =
                        r_resources.linear_images[*material.metallic_roughness_image]
                            ->GetDefaultView(Diligent::TEXTURE_VIEW_SHADER_RESOURCE);
                }
                if (!create_material_gpu_resources(
                        p_device, p_pipeline, texture_view, metallic_roughness_view,
                        r_resources.lighting_constants, r_resources.shadow_map_srv,
                        r_resources.shadow_sampler, material.base_color_sampler,
                        material.metallic_roughness_sampler, &material,
                        r_resources.materials[material_index], r_diagnostic))
                {
                    return false;
                }
            }

            const assets::CpuTextureSampler default_sampler;
            return create_material_gpu_resources(
                p_device, p_pipeline,
                r_resources.white_texture->GetDefaultView(Diligent::TEXTURE_VIEW_SHADER_RESOURCE),
                r_resources.white_texture->GetDefaultView(
                    Diligent::TEXTURE_VIEW_SHADER_RESOURCE),
                r_resources.lighting_constants, r_resources.shadow_map_srv,
                r_resources.shadow_sampler, default_sampler, default_sampler, nullptr,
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

        bool capture_swap_chain_frame(
            Diligent::IRenderDevice* p_device, Diligent::IDeviceContext* p_context,
            Diligent::ISwapChain* p_swap_chain, RendererFrameCapture& r_capture,
            std::string& r_diagnostic)
        {
            Diligent::ITextureView* back_buffer_view =
                p_swap_chain->GetCurrentBackBufferRTV();
            Diligent::ITexture* back_buffer =
                back_buffer_view != nullptr ? back_buffer_view->GetTexture() : nullptr;
            if (back_buffer == nullptr)
            {
                r_diagnostic = "Cannot capture a missing swap-chain back buffer.";
                return false;
            }

            const Diligent::TextureDesc& source_description = back_buffer->GetDesc();
            bool source_is_srgb = false;
            bool source_is_bgra = false;
            switch (source_description.Format)
            {
            case Diligent::TEX_FORMAT_RGBA8_UNORM:
                break;
            case Diligent::TEX_FORMAT_RGBA8_UNORM_SRGB:
                source_is_srgb = true;
                break;
            case Diligent::TEX_FORMAT_BGRA8_UNORM:
                source_is_bgra = true;
                break;
            case Diligent::TEX_FORMAT_BGRA8_UNORM_SRGB:
                source_is_srgb = true;
                source_is_bgra = true;
                break;
            default:
                r_diagnostic =
                    "Frame capture requires an RGBA8 or BGRA8 UNORM swap-chain back buffer.";
                return false;
            }
            if (source_description.Width == 0 || source_description.Height == 0 ||
                source_description.Width > std::numeric_limits<std::size_t>::max() / 4 ||
                source_description.Height >
                    std::numeric_limits<std::size_t>::max() /
                        (static_cast<std::size_t>(source_description.Width) * 4))
            {
                r_diagnostic = "Swap-chain dimensions exceed frame capture limits.";
                return false;
            }

            Diligent::TextureDesc staging_description;
            staging_description.Name = "Wednesday final-frame readback";
            staging_description.Type = Diligent::RESOURCE_DIM_TEX_2D;
            staging_description.Width = source_description.Width;
            staging_description.Height = source_description.Height;
            staging_description.Format = source_description.Format;
            staging_description.Usage = Diligent::USAGE_STAGING;
            staging_description.CPUAccessFlags = Diligent::CPU_ACCESS_READ;
            Diligent::RefCntAutoPtr<Diligent::ITexture> staging_texture;
            p_device->CreateTexture(staging_description, nullptr, &staging_texture);
            if (!staging_texture)
            {
                r_diagnostic = "DiligentCore failed to create the frame readback texture.";
                return false;
            }

            const Diligent::CopyTextureAttribs copy_attributes{
                back_buffer, Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION,
                staging_texture, Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION};
            p_context->CopyTexture(copy_attributes);
            p_context->WaitForIdle();

            Diligent::MappedTextureSubresource mapped;
            p_context->MapTextureSubresource(staging_texture, 0, 0, Diligent::MAP_READ,
                                             Diligent::MAP_FLAG_DO_NOT_WAIT, nullptr, mapped);
            if (mapped.pData == nullptr)
            {
                r_diagnostic = "DiligentCore failed to map the frame readback texture.";
                return false;
            }
            const std::size_t row_bytes =
                static_cast<std::size_t>(source_description.Width) * 4;
            if (mapped.Stride < row_bytes)
            {
                p_context->UnmapTextureSubresource(staging_texture, 0, 0);
                r_diagnostic = "DiligentCore returned an invalid frame readback row stride.";
                return false;
            }

            RendererFrameCapture capture;
            capture.width = source_description.Width;
            capture.height = source_description.Height;
            capture.rgba8_srgb.resize(row_bytes * capture.height);
            const auto* source_bytes = static_cast<const std::uint8_t*>(mapped.pData);
            const auto to_srgb = [](std::uint8_t p_value)
            {
                const float linear = static_cast<float>(p_value) / 255.0f;
                const float srgb = linear <= 0.0031308f
                    ? linear * 12.92f
                    : 1.055f * std::pow(linear, 1.0f / 2.4f) - 0.055f;
                return static_cast<std::uint8_t>(
                    std::lround(std::clamp(srgb, 0.0f, 1.0f) * 255.0f));
            };
            for (std::size_t row = 0; row < capture.height; ++row)
            {
                const auto* source_row = source_bytes + row * mapped.Stride;
                auto* destination_row = capture.rgba8_srgb.data() + row * row_bytes;
                if (!source_is_bgra && source_is_srgb)
                {
                    std::copy_n(source_row, row_bytes, destination_row);
                    continue;
                }
                for (std::size_t column = 0; column < source_description.Width; ++column)
                {
                    const std::size_t offset = column * 4;
                    const std::uint8_t red =
                        source_row[offset + (source_is_bgra ? 2 : 0)];
                    const std::uint8_t green = source_row[offset + 1];
                    const std::uint8_t blue =
                        source_row[offset + (source_is_bgra ? 0 : 2)];
                    destination_row[offset] = source_is_srgb ? red : to_srgb(red);
                    destination_row[offset + 1] = source_is_srgb ? green : to_srgb(green);
                    destination_row[offset + 2] = source_is_srgb ? blue : to_srgb(blue);
                    destination_row[offset + 3] = source_row[offset + 3];
                }
            }
            p_context->UnmapTextureSubresource(staging_texture, 0, 0);
            r_capture = std::move(capture);
            return true;
        }

        RendererResult run_frames(const ClearFrameOptions& p_options,
                                  const assets::CpuStaticScene* p_scene, bool p_interactive = false,
                                  bool p_frame_limited = false, InputBus* p_input_bus = nullptr)
        {
            RendererResult result;
            if (p_interactive && p_input_bus == nullptr)
            {
                result.diagnostic = "Interactive rendering requires an input bus.";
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
                 p_options.frame_count - *p_options.benchmark_warmup_frames >
                     max_benchmark_query_frames ||
                 p_options.resize_probe.has_value()))
            {
                result.diagnostic =
                    "Benchmarking requires a scene, 1 to 128 measured frames, and no resize "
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
            const char* window_title =
                p_interactive ? "Wednesday Renderer Sandbox" : "Wednesday";
            std::unique_ptr<GLFWwindow, WindowDeleter> window{
                glfwCreateWindow(static_cast<int>(p_options.width),
                                 static_cast<int>(p_options.height), window_title, nullptr, nullptr)};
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
            if (result.benchmark && !device->GetDeviceInfo().Features.DurationQueries)
            {
                result.status = RendererStatus::EnvironmentUnavailable;
                result.diagnostic =
                    "The selected graphics device does not support duration queries required "
                    "for GPU benchmarks.";
                return result;
            }

            Diligent::SwapChainDesc swap_chain_desc;
            swap_chain_desc.Width = p_options.width;
            swap_chain_desc.Height = p_options.height;
            if (p_options.capture_final_frame)
            {
                swap_chain_desc.Usage = Diligent::SWAP_CHAIN_USAGE_RENDER_TARGET |
                                        Diligent::SWAP_CHAIN_USAGE_COPY_SOURCE;
            }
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
            Diligent::RefCntAutoPtr<Diligent::IPipelineState> shadow_pipeline;
            if (p_scene != nullptr)
            {
                if (swap_chain->GetDepthBufferDSV() == nullptr)
                {
                    result.diagnostic = "The selected swap chain did not provide a depth buffer.";
                    return result;
                }
                if (!create_scene_pipeline(device, swap_chain->GetDesc(), scene_pipeline,
                                           result.diagnostic))
                {
                    return result;
                }
                if (!create_shadow_pipeline(device, shadow_pipeline, result.diagnostic))
                    return result;
            }

            Diligent::RefCntAutoPtr<Diligent::IBuffer> vertex_buffer;
            Diligent::RefCntAutoPtr<Diligent::IBuffer> index_buffer;
            Diligent::RefCntAutoPtr<Diligent::IBuffer> instance_buffer;
            SceneGpuResources scene_gpu_resources;
            std::uint64_t ignored_texture_upload_bytes = 0;
            std::vector<RenderBatch> scene_batches;
            std::vector<RenderInstance> scene_instances;
            SceneLighting scene_lighting;
            std::array<float, 3> scene_view_direction{};
            std::uint32_t prepared_width = 0;
            std::uint32_t prepared_height = 0;
            bool scene_data_dirty = true;
            RenderView view;
            bool was_minimized = false;
            bool resize_requested = false;
            int initial_framebuffer_width = 0;
            int initial_framebuffer_height = 0;
            std::vector<Diligent::RefCntAutoPtr<Diligent::IQuery>> benchmark_queries;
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
                    if (yaw_direction != 0.0f || pitch_direction != 0.0f || zoom_direction != 0.0f)
                    {
                        constexpr float camera_speed = 1.2f;
                        constexpr float max_pitch = 1.4f;
                        constexpr float min_scale = 0.1f;
                        constexpr float max_scale = 10.0f;
                        constexpr float full_turn = 6.2831853072f;
                        view.yaw_radians = std::remainder(
                            view.yaw_radians + yaw_direction * camera_speed * elapsed, full_turn);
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
                    const RenderScenePreparation prepared = prepare_static_scene(
                        *p_scene, static_cast<float>(width) / static_cast<float>(height), view,
                        p_options.lighting);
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
                        if (!create_scene_gpu_resources(device, scene_pipeline, *p_scene,
                                                        *prepared.data, scene_gpu_resources,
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
                            result.benchmark->directional_light_count =
                                prepared.data->lighting.directional_lights.size();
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
                    scene_lighting = prepared.data->lighting;
                    scene_view_direction = prepared.data->view_direction;
                    result.warnings = prepared.data->warnings;
                    prepared_width = static_cast<std::uint32_t>(width);
                    prepared_height = static_cast<std::uint32_t>(height);
                    scene_data_dirty = false;
                }

                if (result.frames_rendered >= p_options.frame_count)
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
                if (p_scene != nullptr &&
                    (!update_lighting_buffer(context, scene_gpu_resources.lighting_constants,
                                             scene_lighting, scene_view_direction,
                                             result.diagnostic) ||
                     !update_dynamic_instance_buffer(context, instance_buffer, scene_instances,
                                                     result.diagnostic)))
                {
                    context->Flush();
                    return result;
                }

                Diligent::RefCntAutoPtr<Diligent::IQuery> gpu_duration_query;
                if (benchmark_frame)
                {
                    Diligent::QueryDesc query_description;
                    query_description.Name = "Wednesday measured render frame";
                    query_description.Type = Diligent::QUERY_TYPE_DURATION;
                    device->CreateQuery(query_description, &gpu_duration_query);
                    if (!gpu_duration_query)
                    {
                        context->Flush();
                        result.diagnostic =
                            "DiligentCore failed to create a GPU render-duration query.";
                        return result;
                    }
                    context->BeginQuery(gpu_duration_query);
                }

                constexpr float clear_color[] = {0.08f, 0.12f, 0.18f, 1.0f};
                Diligent::ITextureView* back_buffer = swap_chain->GetCurrentBackBufferRTV();
                Diligent::ITextureView* depth_buffer =
                    p_scene == nullptr ? nullptr : swap_chain->GetDepthBufferDSV();
                std::size_t frame_indexed_draws = 0;
                std::size_t frame_shadow_draws = 0;
                std::size_t frame_instances_submitted = 0;
                if (p_scene != nullptr && p_options.lighting.shadow_light_index)
                {
                    Diligent::ITextureView* shadow_target = scene_gpu_resources.shadow_map_rtv;
                    Diligent::ITextureView* shadow_depth = scene_gpu_resources.shadow_depth_dsv;
                    context->SetRenderTargets(
                        1, &shadow_target, shadow_depth,
                        Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
                    constexpr float shadow_clear[] = {1.0f, 1.0f, 1.0f, 1.0f};
                    context->ClearRenderTarget(
                        shadow_target, shadow_clear,
                        Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
                    context->ClearDepthStencil(
                        shadow_depth, Diligent::CLEAR_DEPTH_FLAG, 1.0f, 0,
                        Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
                    const Diligent::Viewport shadow_viewport{
                        shadow_map_resolution, shadow_map_resolution};
                    context->SetViewports(1, &shadow_viewport, 0, 0);
                    Diligent::IBuffer* shadow_vertex_buffers[] = {vertex_buffer, instance_buffer};
                    constexpr Diligent::Uint64 shadow_vertex_offsets[] = {0, 0};
                    context->SetVertexBuffers(
                        0, 2, shadow_vertex_buffers, shadow_vertex_offsets,
                        Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION,
                        Diligent::SET_VERTEX_BUFFERS_FLAG_RESET);
                    context->SetIndexBuffer(
                        index_buffer, 0,
                        Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
                    context->SetPipelineState(shadow_pipeline);
                    for (const RenderBatch& batch : scene_batches)
                    {
                        Diligent::DrawIndexedAttribs draw;
                        draw.NumIndices = batch.index_count;
                        draw.IndexType = Diligent::VT_UINT32;
                        draw.NumInstances = batch.instance_count;
                        draw.FirstIndexLocation = batch.first_index;
                        draw.BaseVertex = batch.base_vertex;
                        draw.FirstInstanceLocation = batch.first_instance;
                        draw.Flags = Diligent::DRAW_FLAG_VERIFY_ALL;
                        context->DrawIndexed(draw);
                        ++result.shadow_draws;
                        ++frame_shadow_draws;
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
                }
                if (benchmark_frame)
                {
                    context->EndQuery(gpu_duration_query);
                    benchmark_queries.push_back(gpu_duration_query);
                    const auto submission_end = std::chrono::steady_clock::now();
                    result.benchmark->cpu_submission_microseconds +=
                        static_cast<std::uint64_t>(
                            std::chrono::duration_cast<std::chrono::microseconds>(
                                submission_end - submission_start)
                                .count());
                    ++result.benchmark->frames_measured;
                    result.benchmark->indexed_draws += frame_indexed_draws;
                    result.benchmark->shadow_draws += frame_shadow_draws;
                    result.benchmark->instances_submitted += frame_instances_submitted;
                    result.benchmark->instance_upload_bytes +=
                        scene_instances.size() * sizeof(RenderInstance);
                }
                if (p_options.capture_final_frame &&
                    result.frames_rendered + 1 == p_options.frame_count)
                {
                    context->SetRenderTargets(
                        0, nullptr, nullptr,
                        Diligent::RESOURCE_STATE_TRANSITION_MODE_NONE);
                    if (!capture_swap_chain_frame(device, context, swap_chain,
                                                 result.captured_frame.emplace(),
                                                 result.diagnostic))
                    {
                        context->Flush();
                        return result;
                    }
                }
                swap_chain->Present(1);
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
            if (result.benchmark)
            {
                if (benchmark_queries.size() != result.benchmark->frames_measured)
                {
                    result.diagnostic =
                        "The renderer did not record a GPU duration query for every measured "
                        "frame.";
                    return result;
                }
                context->WaitForIdle();
                for (const auto& query : benchmark_queries)
                {
                    Diligent::QueryDataDuration duration;
                    if (!query->GetData(&duration, sizeof(duration), true) ||
                        duration.Frequency == 0)
                    {
                        result.diagnostic =
                            "DiligentCore did not return valid GPU render-duration data.";
                        return result;
                    }
                    const double frame_microseconds =
                        static_cast<double>(duration.Duration) * 1000000.0 /
                        static_cast<double>(duration.Frequency);
                    if (!std::isfinite(frame_microseconds) || frame_microseconds < 0.0 ||
                        frame_microseconds >
                            static_cast<double>(std::numeric_limits<std::uint64_t>::max() -
                                                result.benchmark->gpu_render_microseconds))
                    {
                        result.diagnostic = "GPU render-duration query overflowed its accumulator.";
                        return result;
                    }
                    result.benchmark->gpu_render_microseconds +=
                        static_cast<std::uint64_t>(std::llround(frame_microseconds));
                }
            }
            result.status = RendererStatus::Succeeded;
            return result;
#endif
        }
    } // namespace

    RendererResult run_clear_frames(const ClearFrameOptions& p_options)
    {
        return run_frames(p_options, nullptr);
    }

    RendererResult run_scene_frames(const assets::CpuStaticScene& p_scene,
                                    const ClearFrameOptions& p_options)
    {
        return run_frames(p_options, &p_scene);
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
        frame_options.lighting = p_options.lighting;
        return run_frames(frame_options, &p_scene, true, p_options.frame_limit.has_value(),
                          &p_input_bus);
    }
} // namespace Wesd::rendering
