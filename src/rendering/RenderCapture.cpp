#include "RenderCapture.hpp"
#include "GraphicsDevice.hpp"

#include "Common/interface/RefCntAutoPtr.hpp"
#include "Graphics/GraphicsEngine/interface/DeviceContext.h"
#include "Graphics/GraphicsEngine/interface/Fence.h"
#include "Graphics/GraphicsEngine/interface/RenderDevice.h"
#include "Graphics/GraphicsEngine/interface/Texture.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <vector>

namespace Wesd::rendering
{
    namespace
    {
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

        bool capture_shadow_and_color_impl(GraphicsDevice& r_graphics_device,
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
                if (!r_graphics_device.create_texture(
                        description, nullptr, r_staging, r_diagnostic))
                    return false;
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
            r_graphics_device.device()->CreateFence(fence_description, &capture_fence);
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

    } // namespace

    bool RenderCapture::capture_shadow_and_color(
        GraphicsDevice& r_graphics_device,
        Diligent::IDeviceContext* p_context,
        Diligent::ITexture* p_shadow_texture,
        Diligent::ITexture* p_color_texture,
        const std::filesystem::path& p_directory,
        std::string& r_diagnostic)
    {
        return capture_shadow_and_color_impl(
            r_graphics_device, p_context, p_shadow_texture, p_color_texture,
            p_directory, r_diagnostic);
    }
} // namespace Wesd::rendering
