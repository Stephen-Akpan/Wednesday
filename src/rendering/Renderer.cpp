#if defined(_WIN32)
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
#include "Graphics/GraphicsEngine/interface/RenderDevice.h"
#include "Graphics/GraphicsEngine/interface/Shader.h"
#include "Graphics/GraphicsEngine/interface/SwapChain.h"
#include "Platforms/interface/NativeWindow.h"

#if defined(_WIN32)
#include "Graphics/GraphicsEngineD3D12/interface/EngineFactoryD3D12.h"
#endif

#if defined(_WIN32) || defined(__linux__)
#include "Graphics/GraphicsEngineVulkan/interface/EngineFactoryVk.h"
#endif

#include <chrono>
#include <climits>
#include <exception>
#include <iterator>
#include <memory>
#include <string>

namespace Wesd::rendering
{
    namespace
    {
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
    float4 Color : ATTRIB1;
};

struct PSInput
{
    float4 Position : SV_POSITION;
    float4 Color : COLOR;
};

void main(in VSInput Input, out PSInput Output)
{
    Output.Position = float4(Input.Position, 1.0);
    Output.Color = Input.Color;
}
)";
            constexpr char pixel_source[] = R"(
struct PSInput
{
    float4 Position : SV_POSITION;
    float4 Color : COLOR;
};

struct PSOutput
{
    float4 Color : SV_TARGET;
};

void main(in PSInput Input, out PSOutput Output)
{
    Output.Color = Input.Color;
}
)";

            Diligent::RefCntAutoPtr<Diligent::IShader> vertex_shader;
            Diligent::ShaderCreateInfo shader_info;
            shader_info.SourceLanguage = Diligent::SHADER_SOURCE_LANGUAGE_HLSL;
            shader_info.Desc.UseCombinedTextureSamplers = true;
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

            Diligent::LayoutElement layout[] = {{0, 0, 3, Diligent::VT_FLOAT32, Diligent::False},
                                                {1, 0, 4, Diligent::VT_FLOAT32, Diligent::False}};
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
                Diligent::SHADER_RESOURCE_VARIABLE_TYPE_STATIC;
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

        RendererResult run_frames(const ClearFrameOptions& p_options,
                                  const assets::CpuStaticScene* p_scene)
        {
            RendererResult result;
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
            std::unique_ptr<GLFWwindow, WindowDeleter> window{glfwCreateWindow(
                static_cast<int>(p_options.width), static_cast<int>(p_options.height), "Wednesday",
                nullptr, nullptr)};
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
            std::size_t scene_index_count = 0;
            std::uint32_t prepared_width = 0;
            std::uint32_t prepared_height = 0;
            bool was_minimized = false;
            bool resize_requested = false;
            int initial_framebuffer_width = 0;
            int initial_framebuffer_height = 0;
            std::chrono::steady_clock::time_point minimize_deadline{};
            std::chrono::steady_clock::time_point resize_deadline{};
            while ((result.frames_rendered < p_options.frame_count ||
                    (resize_requested && !result.resize_observed)) &&
                   glfwWindowShouldClose(window.get()) == GLFW_FALSE)
            {
                glfwPollEvents();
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

                if (p_scene != nullptr && (prepared_width != static_cast<std::uint32_t>(width) ||
                                           prepared_height != static_cast<std::uint32_t>(height)))
                {
                    const RenderScenePreparation prepared = prepare_static_scene(
                        *p_scene, static_cast<float>(width) / static_cast<float>(height));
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

                    Diligent::RefCntAutoPtr<Diligent::IBuffer> updated_vertex_buffer;
                    if (!create_immutable_buffer(
                            device, "Wednesday scene vertex buffer", Diligent::BIND_VERTEX_BUFFER,
                            prepared.data->vertices.data(),
                            prepared.data->vertices.size() * sizeof(RenderVertex),
                            updated_vertex_buffer, result.diagnostic))
                    {
                        context->Flush();
                        return result;
                    }
                    if (!index_buffer)
                    {
                        Diligent::RefCntAutoPtr<Diligent::IBuffer> updated_index_buffer;
                        if (!create_immutable_buffer(
                                device, "Wednesday scene index buffer", Diligent::BIND_INDEX_BUFFER,
                                prepared.data->indices.data(),
                                prepared.data->indices.size() * sizeof(std::uint32_t),
                                updated_index_buffer, result.diagnostic))
                        {
                            context->Flush();
                            return result;
                        }
                        index_buffer = std::move(updated_index_buffer);
                        scene_index_count = prepared.data->indices.size();
                    }
                    vertex_buffer = std::move(updated_vertex_buffer);
                    result.warnings = prepared.data->warnings;
                    prepared_width = static_cast<std::uint32_t>(width);
                    prepared_height = static_cast<std::uint32_t>(height);
                }

                if (result.frames_rendered >= p_options.frame_count)
                {
                    if (!result.resize_observed)
                        glfwWaitEventsTimeout(0.05);
                    continue;
                }

                constexpr float clear_color[] = {0.08f, 0.12f, 0.18f, 1.0f};
                Diligent::ITextureView* back_buffer = swap_chain->GetCurrentBackBufferRTV();
                Diligent::ITextureView* depth_buffer =
                    p_scene == nullptr ? nullptr : swap_chain->GetDepthBufferDSV();
                context->SetRenderTargets(1, &back_buffer, depth_buffer,
                                          Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
                context->ClearRenderTarget(back_buffer, clear_color,
                                           Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
                if (p_scene != nullptr)
                {
                    context->ClearDepthStencil(depth_buffer, Diligent::CLEAR_DEPTH_FLAG, 1.0f, 0,
                                               Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
                    context->SetViewports(1, nullptr, 0, 0);
                    Diligent::IBuffer* vertex_buffers[] = {vertex_buffer};
                    constexpr Diligent::Uint64 vertex_offset = 0;
                    context->SetVertexBuffers(0, 1, vertex_buffers, &vertex_offset,
                                              Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION,
                                              Diligent::SET_VERTEX_BUFFERS_FLAG_RESET);
                    context->SetIndexBuffer(index_buffer, 0,
                                            Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
                    context->SetPipelineState(scene_pipeline);
                    Diligent::DrawIndexedAttribs draw;
                    draw.NumIndices = static_cast<Diligent::Uint32>(scene_index_count);
                    draw.IndexType = Diligent::VT_UINT32;
                    draw.Flags = Diligent::DRAW_FLAG_VERIFY_ALL;
                    context->DrawIndexed(draw);
                    ++result.indexed_draws;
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
            if (result.frames_rendered != p_options.frame_count)
            {
                result.diagnostic =
                    "The render window closed before the requested frame count was reached.";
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
} // namespace Wesd::rendering
