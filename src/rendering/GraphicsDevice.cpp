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
        const Diligent::NativeWindow& p_window,
        std::uint32_t p_width,
        std::uint32_t p_height,
        std::string& r_diagnostic)
    {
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
                Diligent::FullScreenModeDesc{}, p_window, &m_swap_chain);
#endif
        }
        else
        {
#if defined(_WIN32) || defined(__linux__)
            auto* factory = Diligent::GetEngineFactoryVk();
            factory->CreateSwapChainVk(
                m_device, m_context, swap_chain_description,
                p_window, &m_swap_chain);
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
