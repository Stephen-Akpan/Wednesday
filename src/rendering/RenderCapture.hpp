#pragma once

#include <filesystem>
#include <string>

namespace Diligent
{
    struct IDeviceContext;
    struct ITexture;
}

namespace Wesd::rendering
{
    class GraphicsDevice;

    class RenderCapture final
    {
    public:
        static bool capture_shadow_and_color(
            GraphicsDevice& r_graphics_device,
            Diligent::IDeviceContext* p_context,
            Diligent::ITexture* p_shadow_texture,
            Diligent::ITexture* p_color_texture,
            const std::filesystem::path& p_directory,
            std::string& r_diagnostic);
    };
} // namespace Wesd::rendering
