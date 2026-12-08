#if defined(_WIN32)
#    define GLFW_EXPOSE_NATIVE_WIN32
#elif defined(__linux__)
#    define GLFW_EXPOSE_NATIVE_X11
#endif

#include "wednesday/rendering/Renderer.hpp"

#include <GLFW/glfw3.h>
#include <GLFW/glfw3native.h>

#include "Graphics/GraphicsEngine/interface/SwapChain.h"
#include "Platforms/interface/NativeWindow.h"
#include "Common/interface/RefCntAutoPtr.hpp"

#if defined(_WIN32)
#    include "Graphics/GraphicsEngineD3D12/interface/EngineFactoryD3D12.h"
#endif

#if defined(_WIN32) || defined(__linux__)
#    include "Graphics/GraphicsEngineVulkan/interface/EngineFactoryVk.h"
#endif

#include <climits>
#include <chrono>
#include <exception>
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
    }

    RendererResult run_clear_frames(const ClearFrameOptions& p_options)
    {
        RendererResult result;
        if (p_options.backend != RendererBackend::D3D12 &&
            p_options.backend != RendererBackend::Vulkan)
        {
            result.diagnostic = "Unsupported renderer backend.";
            return result;
        }
        if (p_options.frame_count == 0 || p_options.width == 0 ||
            p_options.height == 0 ||
            p_options.width > static_cast<std::uint32_t>(INT_MAX) ||
            p_options.height > static_cast<std::uint32_t>(INT_MAX))
        {
            result.diagnostic =
                "Frame count and window dimensions must be positive and fit the window API.";
            return result;
        }

#if !defined(_WIN32) && !defined(__linux__)
        (void)p_options;
        result.diagnostic = "The GLFW native-window adapter is not supported on this platform.";
        return result;
#else
        GlfwLifetime glfw;
        if (!glfw.initialize(result.diagnostic))
            return result;

        glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
        std::unique_ptr<GLFWwindow, WindowDeleter> window{
            glfwCreateWindow(
                static_cast<int>(p_options.width),
                static_cast<int>(p_options.height),
                "Wednesday", nullptr, nullptr)};
        if (!window)
        {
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
            result.diagnostic = "Failed to get the native window handle for the selected platform.";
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
                result.diagnostic = "DiligentCore did not provide the D3D12 engine factory.";
                return result;
            }

            Diligent::EngineD3D12CreateInfo engine_info;
            factory->CreateDeviceAndContextsD3D12(engine_info, &device, &context);
#else
            result.diagnostic = "The D3D12 backend is only available on Windows.";
            return result;
#endif
        }
        else
        {
            auto* factory = Diligent::GetEngineFactoryVk();
            if (factory == nullptr)
            {
                result.diagnostic = "DiligentCore did not provide the Vulkan engine factory.";
                return result;
            }

            Diligent::EngineVkCreateInfo engine_info;
            factory->CreateDeviceAndContextsVk(engine_info, &device, &context);
        }

        if (!device || !context)
        {
            result.diagnostic = std::string("DiligentCore failed to create the ") +
                backend + " device or immediate context.";
            return result;
        }

        Diligent::SwapChainDesc swap_chain_desc;
        swap_chain_desc.Width = p_options.width;
        swap_chain_desc.Height = p_options.height;
        if (p_options.backend == RendererBackend::D3D12)
        {
#if defined(_WIN32)
            auto* factory = Diligent::GetEngineFactoryD3D12();
            factory->CreateSwapChainD3D12(
                device, context, swap_chain_desc,
                Diligent::FullScreenModeDesc{}, native_window, &swap_chain);
#endif
        }
        else
        {
            auto* factory = Diligent::GetEngineFactoryVk();
            factory->CreateSwapChainVk(
                device, context, swap_chain_desc, native_window, &swap_chain);
        }

        if (!swap_chain)
        {
            result.diagnostic = std::string("DiligentCore failed to create the ") +
                backend + " window swap chain.";
            return result;
        }

        bool was_minimized = false;
        std::chrono::steady_clock::time_point minimize_deadline{};
        while (result.frames_rendered < p_options.frame_count &&
            glfwWindowShouldClose(window.get()) == GLFW_FALSE)
        {
            glfwPollEvents();
            int width = 0;
            int height = 0;
            glfwGetFramebufferSize(window.get(), &width, &height);
            if (width <= 0 || height <= 0)
            {
                if (!was_minimized)
                {
                    minimize_deadline =
                        std::chrono::steady_clock::now() +
                        std::chrono::seconds(30);
                    was_minimized = true;
                }
                if (std::chrono::steady_clock::now() >= minimize_deadline)
                {
                    context->Flush();
                    result.diagnostic =
                        "Timed out waiting for a non-minimized render window.";
                    return result;
                }
                glfwWaitEventsTimeout(0.05);
                continue;
            }
            was_minimized = false;

            const Diligent::SwapChainDesc& current_desc = swap_chain->GetDesc();
            if (current_desc.Width != static_cast<Diligent::Uint32>(width) ||
                current_desc.Height != static_cast<Diligent::Uint32>(height))
            {
                swap_chain->Resize(
                    static_cast<Diligent::Uint32>(width),
                    static_cast<Diligent::Uint32>(height));
            }

            constexpr float clear_color[] = {0.08f, 0.12f, 0.18f, 1.0f};
            Diligent::ITextureView* back_buffer =
                swap_chain->GetCurrentBackBufferRTV();
            context->SetRenderTargets(
                1, &back_buffer, nullptr,
                Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
            context->ClearRenderTarget(
                back_buffer,
                clear_color,
                Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
            swap_chain->Present(1);
            ++result.frames_rendered;
        }

        context->Flush();
        if (result.frames_rendered != p_options.frame_count)
        {
            result.diagnostic =
                "The render window closed before the requested frame count was reached.";
            return result;
        }
        result.succeeded = true;
        return result;
#endif
    }
}
