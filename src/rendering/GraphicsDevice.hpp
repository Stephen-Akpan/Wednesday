#pragma once

#include "wednesday/rendering/RenderingManager.hpp"
#include "../platform/GlfwWindow.hpp"

#include "Common/interface/RefCntAutoPtr.hpp"
#include "Graphics/GraphicsEngine/interface/Buffer.h"
#include "Graphics/GraphicsEngine/interface/DeviceContext.h"
#include "Graphics/GraphicsEngine/interface/RenderDevice.h"
#include "Graphics/GraphicsEngine/interface/Sampler.h"
#include "Graphics/GraphicsEngine/interface/SwapChain.h"
#include "Graphics/GraphicsEngine/interface/Texture.h"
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
            const platform::NativeWindowHandle& p_window,
            std::uint32_t p_width,
            std::uint32_t p_height,
            std::string& r_diagnostic);
        bool resize(std::uint32_t p_width, std::uint32_t p_height,
                    std::string& r_diagnostic);
        bool present(bool p_vsync, std::string& r_diagnostic) const;
        void flush() const;
        bool swap_chain_size(std::uint32_t& r_width, std::uint32_t& r_height) const;

        bool create_buffer(
            const Diligent::BufferDesc& p_description,
            const Diligent::BufferData* p_initial_data,
            Diligent::RefCntAutoPtr<Diligent::IBuffer>& r_buffer,
            std::string& r_diagnostic) const;
        bool create_texture(
            const Diligent::TextureDesc& p_description,
            const Diligent::TextureData* p_initial_data,
            Diligent::RefCntAutoPtr<Diligent::ITexture>& r_texture,
            std::string& r_diagnostic) const;
        bool create_sampler(
            const Diligent::SamplerDesc& p_description,
            Diligent::RefCntAutoPtr<Diligent::ISampler>& r_sampler,
            std::string& r_diagnostic) const;

        Diligent::IRenderDevice* device() const;
        Diligent::IDeviceContext* context() const;
        Diligent::ISwapChain* swap_chain() const;

    private:
        Diligent::RefCntAutoPtr<Diligent::IRenderDevice> m_device;
        Diligent::RefCntAutoPtr<Diligent::IDeviceContext> m_context;
        Diligent::RefCntAutoPtr<Diligent::ISwapChain> m_swap_chain;
    };
} // namespace Wesd::rendering
