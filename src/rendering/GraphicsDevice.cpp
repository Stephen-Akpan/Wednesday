#include "GraphicsDevice.hpp"

#if defined(_WIN32)
#include "Graphics/GraphicsEngineD3D12/interface/EngineFactoryD3D12.h"
#endif

#if defined(_WIN32) || defined(__linux__)
#include "Graphics/GraphicsEngineVulkan/interface/EngineFactoryVk.h"
#endif

#include <string>

namespace Wesd::rendering
{
    bool GraphicsDevice::initialize(
        RendererBackend p_backend,
        const platform::NativeWindowHandle& p_window,
        std::uint32_t p_width,
        std::uint32_t p_height,
        std::string& r_diagnostic)
    {
        Diligent::NativeWindow native_window{};
#if defined(_WIN32)
        native_window.hWnd = p_window.window;
        if (native_window.hWnd == nullptr)
        {
            r_diagnostic = "The native window handle is unavailable.";
            return false;
        }
#elif defined(__linux__)
        native_window.WindowId = static_cast<Diligent::Uint32>(p_window.window);
        native_window.pDisplay = p_window.display;
        if (native_window.WindowId == 0 || native_window.pDisplay == nullptr)
        {
            r_diagnostic = "The native window handle is unavailable.";
            return false;
        }
#else
        (void)p_window;
        r_diagnostic = "The native window adapter is not supported on this platform.";
        return false;
#endif

        const char* backend =
            p_backend == RendererBackend::D3D12 ? "D3D12" : "Vulkan";
        if (p_backend == RendererBackend::D3D12)
        {
#if defined(_WIN32)
            auto* factory = Diligent::GetEngineFactoryD3D12();
            if (factory == nullptr)
            {
                r_diagnostic = "DiligentCore did not provide the D3D12 engine factory.";
                return false;
            }

            Diligent::EngineD3D12CreateInfo engine_info;
            factory->CreateDeviceAndContextsD3D12(
                engine_info, &m_device, &m_context);
#else
            r_diagnostic = "The D3D12 backend is only available on Windows.";
            return false;
#endif
        }
        else
        {
#if defined(_WIN32) || defined(__linux__)
            auto* factory = Diligent::GetEngineFactoryVk();
            if (factory == nullptr)
            {
                r_diagnostic = "DiligentCore did not provide the Vulkan engine factory.";
                return false;
            }

            Diligent::EngineVkCreateInfo engine_info;
            factory->CreateDeviceAndContextsVk(
                engine_info, &m_device, &m_context);
#else
            r_diagnostic = "The Vulkan backend is not available on this platform.";
            return false;
#endif
        }

        if (!m_device || !m_context)
        {
            r_diagnostic = std::string("DiligentCore failed to create the ") +
                           backend + " device or immediate context.";
            return false;
        }

        Diligent::SwapChainDesc swap_chain_description;
        swap_chain_description.Width = p_width;
        swap_chain_description.Height = p_height;
        if (p_backend == RendererBackend::D3D12)
        {
#if defined(_WIN32)
            auto* factory = Diligent::GetEngineFactoryD3D12();
            factory->CreateSwapChainD3D12(
                m_device, m_context, swap_chain_description,
                Diligent::FullScreenModeDesc{}, native_window, &m_swap_chain);
#endif
        }
        else
        {
#if defined(_WIN32) || defined(__linux__)
            auto* factory = Diligent::GetEngineFactoryVk();
            factory->CreateSwapChainVk(
                m_device, m_context, swap_chain_description,
                native_window, &m_swap_chain);
#endif
        }

        if (!m_swap_chain)
        {
            r_diagnostic = std::string("DiligentCore failed to create the ") +
                           backend + " window swap chain.";
            return false;
        }
        return true;
    }

    bool GraphicsDevice::resize(
        std::uint32_t p_width,
        std::uint32_t p_height,
        std::string& r_diagnostic)
    {
        if (!m_swap_chain)
        {
            r_diagnostic = "GraphicsDevice must be initialized before resizing.";
            return false;
        }
        if (p_width == 0 || p_height == 0)
        {
            r_diagnostic = "Swap-chain dimensions must be positive.";
            return false;
        }

        const Diligent::SwapChainDesc& current = m_swap_chain->GetDesc();
        if (current.Width == p_width && current.Height == p_height)
            return true;

        m_swap_chain->Resize(p_width, p_height);
        const Diligent::SwapChainDesc& resized = m_swap_chain->GetDesc();
        if (resized.Width != p_width || resized.Height != p_height)
        {
            r_diagnostic = "DiligentCore did not apply the requested swap-chain size.";
            return false;
        }
        return true;
    }

    bool GraphicsDevice::present(bool p_vsync, std::string& r_diagnostic) const
    {
        if (!m_swap_chain)
        {
            r_diagnostic = "GraphicsDevice must be initialized before presenting.";
            return false;
        }

        m_swap_chain->Present(p_vsync ? 1 : 0);
        return true;
    }

    void GraphicsDevice::flush() const
    {
        if (m_context)
            m_context->Flush();
    }

    bool GraphicsDevice::swap_chain_size(
        std::uint32_t& r_width, std::uint32_t& r_height) const
    {
        if (!m_swap_chain)
            return false;
        const Diligent::SwapChainDesc& description = m_swap_chain->GetDesc();
        r_width = description.Width;
        r_height = description.Height;
        return true;
    }

    bool GraphicsDevice::create_buffer(
        const Diligent::BufferDesc& p_description,
        const Diligent::BufferData* p_initial_data,
        Diligent::RefCntAutoPtr<Diligent::IBuffer>& r_buffer,
        std::string& r_diagnostic) const
    {
        if (!m_device)
        {
            r_diagnostic = "GraphicsDevice must be initialized before creating buffers.";
            return false;
        }
        m_device->CreateBuffer(p_description, p_initial_data, &r_buffer);
        if (!r_buffer)
        {
            const char* const name = p_description.Name != nullptr
                ? p_description.Name
                : "unnamed buffer";
            r_diagnostic = std::string("DiligentCore failed to create ") + name + ".";
            return false;
        }
        return true;
    }

    bool GraphicsDevice::create_texture(
        const Diligent::TextureDesc& p_description,
        const Diligent::TextureData* p_initial_data,
        Diligent::RefCntAutoPtr<Diligent::ITexture>& r_texture,
        std::string& r_diagnostic) const
    {
        if (!m_device)
        {
            r_diagnostic = "GraphicsDevice must be initialized before creating textures.";
            return false;
        }
        m_device->CreateTexture(p_description, p_initial_data, &r_texture);
        if (!r_texture)
        {
            const char* const name = p_description.Name != nullptr
                ? p_description.Name
                : "unnamed texture";
            r_diagnostic = std::string("DiligentCore failed to create ") + name + ".";
            return false;
        }
        return true;
    }

    bool GraphicsDevice::create_sampler(
        const Diligent::SamplerDesc& p_description,
        Diligent::RefCntAutoPtr<Diligent::ISampler>& r_sampler,
        std::string& r_diagnostic) const
    {
        if (!m_device)
        {
            r_diagnostic = "GraphicsDevice must be initialized before creating samplers.";
            return false;
        }
        m_device->CreateSampler(p_description, &r_sampler);
        if (!r_sampler)
        {
            r_diagnostic = "DiligentCore failed to create a sampler.";
            return false;
        }
        return true;
    }

    Diligent::IRenderDevice* GraphicsDevice::device() const
    {
        return m_device;
    }

    Diligent::IDeviceContext* GraphicsDevice::context() const
    {
        return m_context;
    }

    Diligent::ISwapChain* GraphicsDevice::swap_chain() const
    {
        return m_swap_chain;
    }
} // namespace Wesd::rendering
