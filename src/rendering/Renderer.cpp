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

        bool create_scene_pipeline(Diligent::IRenderDevice* p_device,
                                   const Diligent::SwapChainDesc& p_swap_chain_desc,
                                   Diligent::RefCntAutoPtr<Diligent::IPipelineState>& r_pipeline,
                                   std::string& r_diagnostic)
        {
            constexpr char vertex_source[] = R"(
struct VSInput
{
    float3 Position : ATTRIB0;
    float2 TexCoord : ATTRIB1;
    float4 TransformX : ATTRIB2;
    float4 TransformY : ATTRIB3;
    float4 TransformZ : ATTRIB4;
};

struct PSInput
{
    float4 Position : SV_POSITION;
    float2 TexCoord : TEX_COORD;
};

void main(in VSInput Input, out PSInput Output)
{
    float4 Position = float4(Input.Position, 1.0);
    Output.Position = float4(dot(Position, Input.TransformX),
                             dot(Position, Input.TransformY),
                             dot(Position, Input.TransformZ), 1.0);
    Output.TexCoord = Input.TexCoord;
}
)";
            constexpr char pixel_source[] = R"(
struct PSInput
{
    float4 Position : SV_POSITION;
    float2 TexCoord : TEX_COORD;
};

struct PSOutput
{
    float4 Color : SV_TARGET;
};

Texture2D BaseColorTexture;
SamplerState BaseColorSampler;

cbuffer MaterialConstants
{
    float4 BaseColorFactor;
    float AlphaCutoff;
    uint AlphaMode;
    float2 MaterialPadding;
};

void main(in PSInput Input, out PSOutput Output)
{
    float4 Color = BaseColorTexture.Sample(BaseColorSampler, Input.TexCoord) * BaseColorFactor;
    if (AlphaMode == 1 && Color.a < AlphaCutoff)
        discard;
    Output.Color = Color;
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

            Diligent::LayoutElement layout[] = {
                {0, 0, 3, Diligent::VT_FLOAT32, Diligent::False},
                {1, 0, 2, Diligent::VT_FLOAT32, Diligent::False},
                {2, 1, 4, Diligent::VT_FLOAT32, Diligent::False},
                {3, 1, 4, Diligent::VT_FLOAT32, Diligent::False},
                {4, 1, 4, Diligent::VT_FLOAT32, Diligent::False}};
            for (std::size_t index = 2; index < std::size(layout); ++index)
            {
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
            std::array<float, 2> padding{};
        };
        static_assert(sizeof(MaterialConstants) == 32);

        struct MaterialGpuResources
        {
            Diligent::RefCntAutoPtr<Diligent::IBuffer> constants;
            Diligent::RefCntAutoPtr<Diligent::ISampler> sampler;
            Diligent::RefCntAutoPtr<Diligent::IShaderResourceBinding> binding;
        };

        struct SceneGpuResources
        {
            Diligent::RefCntAutoPtr<Diligent::ITexture> white_texture;
            std::vector<Diligent::RefCntAutoPtr<Diligent::ITexture>> images;
            std::vector<MaterialGpuResources> materials;
            MaterialGpuResources default_material;
        };

        bool create_srgb_texture(Diligent::IRenderDevice* p_device,
                                 const assets::CpuImage& p_image, const char* p_name,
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
            description.Format = Diligent::TEX_FORMAT_RGBA8_UNORM_SRGB;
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
            const assets::CpuTextureSampler& p_sampler_description,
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

            MaterialConstants constants;
            if (p_material != nullptr)
            {
                constants.base_color = p_material->base_color;
                constants.alpha_cutoff = p_material->alpha_cutoff;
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
            auto* constants_variable =
                r_resources.binding->GetVariableByName(Diligent::SHADER_TYPE_PIXEL,
                                                       "MaterialConstants");
            if (texture_variable == nullptr || sampler_variable == nullptr ||
                constants_variable == nullptr || p_texture_view == nullptr)
            {
                r_diagnostic = "Material shader resources do not match the scene pipeline layout.";
                return false;
            }
            texture_variable->Set(p_texture_view);
            sampler_variable->Set(r_resources.sampler);
            constants_variable->Set(r_resources.constants);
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
            r_resources.images.resize(p_scene.images.size());
            r_resources.materials.resize(p_scene.materials.size());
            std::vector<bool> used_materials(p_scene.materials.size(), false);
            std::vector<bool> used_images(p_scene.images.size(), false);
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
                const auto image_index = p_scene.materials[*batch.material_index].base_color_image;
                if (image_index)
                {
                    if (*image_index >= p_scene.images.size())
                    {
                        r_diagnostic = "Material references an invalid base-color image.";
                        return false;
                    }
                    used_images[*image_index] = true;
                }
            }

            const std::array<std::uint8_t, 4> white_pixel{255, 255, 255, 255};
            assets::CpuImage white_image;
            white_image.width = 1;
            white_image.height = 1;
            white_image.channels = 4;
            white_image.pixels.assign(white_pixel.begin(), white_pixel.end());
            if (!create_srgb_texture(p_device, white_image, "Wednesday white texture",
                                     r_resources.white_texture, r_texture_upload_bytes,
                                     r_diagnostic))
            {
                return false;
            }
            for (std::size_t image_index = 0; image_index < p_scene.images.size(); ++image_index)
            {
                if (used_images[image_index] &&
                    !create_srgb_texture(p_device, p_scene.images[image_index],
                                         p_scene.images[image_index].name.empty()
                                             ? "Wednesday scene texture"
                                             : p_scene.images[image_index].name.c_str(),
                                         r_resources.images[image_index], r_texture_upload_bytes,
                                         r_diagnostic))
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
                if (material.base_color_image)
                {
                    texture_view = r_resources.images[*material.base_color_image]
                                       ->GetDefaultView(
                                           Diligent::TEXTURE_VIEW_SHADER_RESOURCE);
                }
                if (!create_material_gpu_resources(
                        p_device, p_pipeline, texture_view, material.base_color_sampler, &material,
                        r_resources.materials[material_index], r_diagnostic))
                {
                    return false;
                }
            }

            const assets::CpuTextureSampler default_sampler;
            return create_material_gpu_resources(
                p_device, p_pipeline,
                r_resources.white_texture->GetDefaultView(Diligent::TEXTURE_VIEW_SHADER_RESOURCE),
                default_sampler, nullptr, r_resources.default_material, r_diagnostic);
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

        RendererResult run_frames(const ClearFrameOptions& p_options,
                                  const assets::CpuStaticScene* p_scene,
                                  assets::CpuStaticScene* p_mutable_scene,
                                  const std::function<bool(float)>* p_frame_update,
                                  bool p_interactive = false, bool p_frame_limited = false,
                                  InputBus* p_input_bus = nullptr)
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
            }

            Diligent::RefCntAutoPtr<Diligent::IBuffer> vertex_buffer;
            Diligent::RefCntAutoPtr<Diligent::IBuffer> index_buffer;
            Diligent::RefCntAutoPtr<Diligent::IBuffer> instance_buffer;
            SceneGpuResources scene_gpu_resources;
            std::uint64_t ignored_texture_upload_bytes = 0;
            std::vector<RenderBatch> scene_batches;
            std::vector<RenderInstance> scene_instances;
            std::uint32_t prepared_width = 0;
            std::uint32_t prepared_height = 0;
            bool scene_data_dirty = true;
            RenderView view;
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
                    if (p_mutable_scene != nullptr && p_frame_update != nullptr &&
                        *p_frame_update)
                    {
                        if (!(*p_frame_update)(elapsed))
                            glfwSetWindowShouldClose(window.get(), GLFW_TRUE);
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
                        *p_scene, static_cast<float>(width) / static_cast<float>(height), view);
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
                if (p_scene != nullptr &&
                    !update_dynamic_instance_buffer(context, instance_buffer, scene_instances,
                                                    result.diagnostic))
                {
                    context->Flush();
                    return result;
                }

                constexpr float clear_color[] = {0.08f, 0.12f, 0.18f, 1.0f};
                Diligent::ITextureView* back_buffer = swap_chain->GetCurrentBackBufferRTV();
                Diligent::ITextureView* depth_buffer =
                    p_scene == nullptr ? nullptr : swap_chain->GetDepthBufferDSV();
                std::size_t frame_indexed_draws = 0;
                std::size_t frame_instances_submitted = 0;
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
                    const auto submission_end = std::chrono::steady_clock::now();
                    result.benchmark->cpu_submission_microseconds +=
                        static_cast<std::uint64_t>(
                            std::chrono::duration_cast<std::chrono::microseconds>(
                                submission_end - submission_start)
                                .count());
                    ++result.benchmark->frames_measured;
                    result.benchmark->indexed_draws += frame_indexed_draws;
                    result.benchmark->instances_submitted += frame_instances_submitted;
                    result.benchmark->instance_upload_bytes +=
                        scene_instances.size() * sizeof(RenderInstance);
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
        return run_frames(frame_options, &p_scene, nullptr, nullptr, true,
                          p_options.frame_limit.has_value(), &p_input_bus);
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
        return run_frames(frame_options, &p_scene, &p_scene, &p_options.frame_update, true,
                          p_options.frame_limit.has_value(), &p_input_bus);
    }
} // namespace Wesd::rendering
