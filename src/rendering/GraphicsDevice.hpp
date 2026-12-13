#pragma once

#include "wednesday/rendering/Renderer.hpp"

#include "Common/interface/RefCntAutoPtr.hpp"
#include "Graphics/GraphicsEngine/interface/DeviceContext.h"
#include "Graphics/GraphicsEngine/interface/RenderDevice.h"
#include "Graphics/GraphicsEngine/interface/SwapChain.h"
#include "Platforms/interface/NativeWindow.h"

#include <cstdint>
#include <string>

namespace Wesd::rendering
{
    class GraphicsDevice final
    {
    public:
        bool initialize(
            RendererBackend p_backend,
            const Diligent::NativeWindow& p_window,
            std::uint32_t p_width,
            std::uint32_t p_height,
            std::string& r_diagnostic);

        Diligent::IRenderDevice* device() const;
        Diligent::IDeviceContext* context() const;
        Diligent::ISwapChain* swap_chain() const;

    private:
        Diligent::RefCntAutoPtr<Diligent::IRenderDevice> m_device;
        Diligent::RefCntAutoPtr<Diligent::IDeviceContext> m_context;
        Diligent::RefCntAutoPtr<Diligent::ISwapChain> m_swap_chain;
    };
} // namespace Wesd::rendering
