#include "SceneResourcePool.hpp"
#include "GraphicsDevice.hpp"

#include <stb_image.h>

#include "Graphics/GraphicsTools/interface/MapHelper.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace Wesd::rendering
{
    namespace
    {
        bool create_immutable_buffer(GraphicsDevice& p_device, const char* p_name,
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
            return p_device.create_buffer(description, &initial_data, r_buffer, r_diagnostic);
        }

        struct alignas(16) MaterialConstants
        {
            std::array<float, 4> base_color{1.0f, 1.0f, 1.0f, 1.0f};
            float alpha_cutoff = 0.5f;
            std::uint32_t alpha_mode = 0;
            float metallic_factor = 1.0f;
            float roughness_factor = 1.0f;
            float normal_scale = 1.0f;
            std::array<std::uint8_t, 12> padding0{};
            std::array<float, 4> padding{};
        };
        static_assert(sizeof(MaterialConstants) == 64);

        bool create_texture(GraphicsDevice& p_device,
                            const assets::CpuImage& p_image, const char* p_name, bool p_srgb,
                            Diligent::RefCntAutoPtr<Diligent::ITexture>& r_texture,
                            std::uint64_t& r_upload_bytes, std::string& r_diagnostic)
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
            if (!p_device.create_texture(description, &initial_data, r_texture, r_diagnostic))
                return false;
            r_upload_bytes += pixel_count * 4;
            return true;
        }

        bool create_shadow_fallback_texture(
            GraphicsDevice& p_device,
            Diligent::RefCntAutoPtr<Diligent::ITexture>& r_texture,
            std::string& r_diagnostic)
        {
            Diligent::TextureDesc description;
            description.Name = "Wednesday shadow fallback texture";
            description.Type = Diligent::RESOURCE_DIM_TEX_2D_ARRAY;
            description.Width = 1;
            description.Height = 1;
            description.ArraySize = 1;
            description.Format = Diligent::TEX_FORMAT_R32_FLOAT;
            description.BindFlags = Diligent::BIND_SHADER_RESOURCE;
            description.Usage = Diligent::USAGE_IMMUTABLE;
            constexpr float unshadowed_depth = 1.0f;
            Diligent::TextureSubResData subresource{
                &unshadowed_depth, sizeof(unshadowed_depth)};
            Diligent::TextureData initial_data{&subresource, 1};
            return p_device.create_texture(
                description, &initial_data, r_texture, r_diagnostic);
        }

        struct EnvironmentMapData
        {
            std::uint32_t width = 0;
            std::uint32_t height = 0;
            std::uint32_t mip_levels = 0;
            std::vector<float> rgba_pixels;
        };

        bool load_environment_map(const std::filesystem::path& p_path,
                                  EnvironmentMapData& r_environment,
                                  std::string& r_diagnostic)
        {
            std::error_code file_error;
            const std::uintmax_t file_size = std::filesystem::file_size(p_path, file_error);
            constexpr std::uintmax_t max_file_size = 256ull * 1024 * 1024;
            if (file_error || file_size == 0 || file_size > max_file_size ||
                file_size > static_cast<std::uintmax_t>(std::numeric_limits<int>::max()))
            {
                r_diagnostic = "Environment map file is missing, empty, or exceeds the supported "
                               "size: '" +
                               p_path.string() + "'.";
                return false;
            }

            std::vector<stbi_uc> file_data(static_cast<std::size_t>(file_size));
            std::ifstream input(p_path, std::ios::binary);
            if (!input ||
                !input.read(reinterpret_cast<char*>(file_data.data()),
                            static_cast<std::streamsize>(file_data.size())))
            {
                r_diagnostic = "Failed to read environment map '" + p_path.string() + "'.";
                return false;
            }
            if (stbi_is_hdr_from_memory(file_data.data(), static_cast<int>(file_data.size())) == 0)
            {
                r_diagnostic = "Environment map must be a Radiance RGBE .hdr image: '" +
                               p_path.string() + "'.";
                return false;
            }

            int width = 0;
            int height = 0;
            int source_channels = 0;
            std::unique_ptr<float, decltype(&stbi_image_free)> decoded{
                stbi_loadf_from_memory(file_data.data(), static_cast<int>(file_data.size()),
                                       &width, &height, &source_channels, 4),
                &stbi_image_free};
            if (!decoded)
            {
                const char* const reason = stbi_failure_reason();
                r_diagnostic = "Failed to decode environment map '" + p_path.string() + "'";
                if (reason != nullptr)
                    r_diagnostic += ": " + std::string(reason);
                r_diagnostic += ".";
                return false;
            }

            constexpr std::uint64_t max_pixel_count = 16ull * 1024 * 1024;
            if (width <= 0 || height <= 0 || width > 16384 || height > 8192 ||
                static_cast<std::uint64_t>(width) !=
                    static_cast<std::uint64_t>(height) * 2 ||
                static_cast<std::uint64_t>(width) * static_cast<std::uint64_t>(height) >
                    max_pixel_count)
            {
                r_diagnostic =
                    "Environment map must be a 2:1 equirectangular image no larger than "
                    "16 megapixels.";
                return false;
            }

            const std::size_t float_count =
                static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4;
            r_environment.rgba_pixels.assign(decoded.get(), decoded.get() + float_count);
            if (!std::all_of(r_environment.rgba_pixels.begin(),
                             r_environment.rgba_pixels.end(),
                             [](float p_value)
                             {
                                 return std::isfinite(p_value) && p_value >= 0.0f;
                             }))
            {
                r_environment = {};
                r_diagnostic = "Environment map contains non-finite or negative radiance values.";
                return false;
            }

            r_environment.width = static_cast<std::uint32_t>(width);
            r_environment.height = static_cast<std::uint32_t>(height);
            r_environment.mip_levels = 1;
            for (std::uint32_t mip_width = r_environment.width,
                              mip_height = r_environment.height;
                 mip_width > 1 || mip_height > 1;
                 mip_width = std::max(mip_width / 2, 1u),
                              mip_height = std::max(mip_height / 2, 1u))
            {
                ++r_environment.mip_levels;
            }
            return true;
        }

        bool create_environment_map_resources(
            GraphicsDevice& p_device, Diligent::IDeviceContext* p_context,
            const EnvironmentMapData* p_environment,
            Diligent::ITexture* p_fallback_texture,
            std::uint64_t& r_texture_upload_bytes,
            Diligent::RefCntAutoPtr<Diligent::ITexture>& r_environment_map,
            Diligent::RefCntAutoPtr<Diligent::ITextureView>& r_environment_map_srv,
            Diligent::RefCntAutoPtr<Diligent::ISampler>& r_environment_sampler,
            float& r_environment_max_mip, bool& r_environment_enabled,
            std::string& r_diagnostic)
        {
            Diligent::SamplerDesc sampler_description;
            sampler_description.MinFilter = Diligent::FILTER_TYPE_LINEAR;
            sampler_description.MagFilter = Diligent::FILTER_TYPE_LINEAR;
            sampler_description.MipFilter = Diligent::FILTER_TYPE_LINEAR;
            sampler_description.AddressU = Diligent::TEXTURE_ADDRESS_WRAP;
            sampler_description.AddressV = Diligent::TEXTURE_ADDRESS_CLAMP;
            sampler_description.AddressW = Diligent::TEXTURE_ADDRESS_CLAMP;
            if (!p_device.create_sampler(
                    sampler_description, r_environment_sampler, r_diagnostic))
                return false;

            if (p_environment == nullptr)
            {
                r_environment_map_srv = p_fallback_texture->GetDefaultView(
                    Diligent::TEXTURE_VIEW_SHADER_RESOURCE);
                if (!r_environment_map_srv)
                {
                    r_diagnostic = "DiligentCore failed to create the fallback environment view.";
                    return false;
                }
                return true;
            }

            Diligent::TextureDesc description;
            description.Name = "Wednesday HDR environment map";
            description.Type = Diligent::RESOURCE_DIM_TEX_2D;
            description.Width = p_environment->width;
            description.Height = p_environment->height;
            description.MipLevels = p_environment->mip_levels;
            description.Format = Diligent::TEX_FORMAT_RGBA32_FLOAT;
            description.BindFlags =
                Diligent::BIND_SHADER_RESOURCE | Diligent::BIND_RENDER_TARGET;
            description.Usage = Diligent::USAGE_DEFAULT;
            description.MiscFlags = Diligent::MISC_TEXTURE_FLAG_GENERATE_MIPS;
            if (!p_device.create_texture(
                    description, nullptr, r_environment_map, r_diagnostic))
                return false;
            r_environment_map_srv = r_environment_map->GetDefaultView(
                Diligent::TEXTURE_VIEW_SHADER_RESOURCE);
            if (!r_environment_map_srv)
            {
                r_diagnostic = "DiligentCore failed to create the environment-map shader view.";
                return false;
            }

            Diligent::TextureSubResData source_data;
            source_data.pData = p_environment->rgba_pixels.data();
            source_data.Stride =
                static_cast<Diligent::Uint64>(p_environment->width) * 4 * sizeof(float);
            const Diligent::Box full_image{0, p_environment->width, 0,
                                           p_environment->height, 0, 1};
            p_context->UpdateTexture(
                r_environment_map, 0, 0, full_image, source_data,
                Diligent::RESOURCE_STATE_TRANSITION_MODE_NONE,
                Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
            p_context->GenerateMips(r_environment_map_srv);
            r_environment_max_mip = static_cast<float>(p_environment->mip_levels - 1);
            r_environment_enabled = true;
            r_texture_upload_bytes +=
                static_cast<std::uint64_t>(p_environment->rgba_pixels.size()) * sizeof(float);
            return true;
        }

        bool create_shadow_sampler(GraphicsDevice& p_device,
                                   SceneGpuResources& r_resources,
                                   std::string& r_diagnostic)
        {
            Diligent::SamplerDesc sampler_description;
            sampler_description.MinFilter = Diligent::FILTER_TYPE_POINT;
            sampler_description.MagFilter = Diligent::FILTER_TYPE_POINT;
            sampler_description.MipFilter = Diligent::FILTER_TYPE_POINT;
            sampler_description.AddressU = Diligent::TEXTURE_ADDRESS_CLAMP;
            sampler_description.AddressV = Diligent::TEXTURE_ADDRESS_CLAMP;
            sampler_description.AddressW = Diligent::TEXTURE_ADDRESS_CLAMP;
            if (!p_device.create_sampler(
                    sampler_description, r_resources.shadow_sampler, r_diagnostic))
                return false;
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
            GraphicsDevice& p_device, Diligent::IPipelineState* p_pipeline,
            Diligent::IPipelineState* p_transparent_pipeline,
            Diligent::IPipelineState* p_shadow_pipeline,
            Diligent::ITextureView* p_base_color_view,
            const assets::CpuTextureSampler& p_base_color_sampler,
            Diligent::ITextureView* p_metallic_roughness_view,
            const assets::CpuTextureSampler& p_metallic_roughness_sampler,
            Diligent::ITextureView* p_normal_view,
            const assets::CpuTextureSampler& p_normal_sampler,
            Diligent::IBuffer* p_lighting_constants,
            Diligent::ITextureView* p_shadow_map_view,
            Diligent::ISampler* p_shadow_sampler,
            Diligent::ITextureView* p_environment_map_view,
            Diligent::ISampler* p_environment_sampler,
            Diligent::IBuffer* p_shadow_constants,
            const assets::CpuMaterial* p_material,
            MaterialGpuResources& r_resources, std::string& r_diagnostic)
        {
            const auto create_sampler =
                [&](const assets::CpuTextureSampler& p_description,
                    Diligent::RefCntAutoPtr<Diligent::ISampler>& r_sampler,
                    const char* p_sampler_name)
            {
                Diligent::SamplerDesc description;
                if (!configure_sampler(p_description, description))
                {
                    r_diagnostic = std::string("Material has an invalid ") + p_sampler_name +
                                   " sampler.";
                    return false;
                }
                if (!p_device.create_sampler(description, r_sampler, r_diagnostic))
                    return false;
                return true;
            };
            if (!create_sampler(p_base_color_sampler, r_resources.sampler, "base-color") ||
                !create_sampler(p_metallic_roughness_sampler,
                                r_resources.metallic_roughness_sampler,
                                "metallic-roughness") ||
                !create_sampler(p_normal_sampler, r_resources.normal_sampler, "normal"))
                return false;

            MaterialConstants constants;
            if (p_material != nullptr)
            {
                constants.base_color = p_material->base_color;
                constants.alpha_cutoff = p_material->alpha_cutoff;
                constants.metallic_factor = p_material->metallic;
                constants.roughness_factor = p_material->roughness;
                constants.normal_scale = p_material->normal_scale;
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
            p_transparent_pipeline->CreateShaderResourceBinding(
                &r_resources.transparent_binding, true);
            if (!r_resources.transparent_binding)
            {
                r_diagnostic =
                    "DiligentCore failed to create transparent material shader bindings.";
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
            auto* metallic_roughness_texture_variable =
                r_resources.binding->GetVariableByName(Diligent::SHADER_TYPE_PIXEL,
                                                       "MetallicRoughnessTexture");
            auto* metallic_roughness_sampler_variable =
                r_resources.binding->GetVariableByName(Diligent::SHADER_TYPE_PIXEL,
                                                       "MetallicRoughnessSampler");
            auto* normal_texture_variable =
                r_resources.binding->GetVariableByName(Diligent::SHADER_TYPE_PIXEL,
                                                       "NormalTexture");
            auto* normal_sampler_variable =
                r_resources.binding->GetVariableByName(Diligent::SHADER_TYPE_PIXEL,
                                                       "NormalSampler");
            auto* lighting_constants_variable =
                r_resources.binding->GetVariableByName(Diligent::SHADER_TYPE_PIXEL,
                                                       "LightingConstants");
            auto* shadow_map_variable =
                r_resources.binding->GetVariableByName(Diligent::SHADER_TYPE_PIXEL, "ShadowMap");
            auto* shadow_map_sampler_variable =
                r_resources.binding->GetVariableByName(Diligent::SHADER_TYPE_PIXEL,
                                                       "ShadowSampler");
            auto* environment_map_variable =
                r_resources.binding->GetVariableByName(Diligent::SHADER_TYPE_PIXEL,
                                                       "EnvironmentMap");
            auto* environment_sampler_variable =
                r_resources.binding->GetVariableByName(Diligent::SHADER_TYPE_PIXEL,
                                                       "EnvironmentSampler");
            auto* transparent_texture_variable =
                r_resources.transparent_binding->GetVariableByName(
                    Diligent::SHADER_TYPE_PIXEL, "BaseColorTexture");
            auto* transparent_sampler_variable =
                r_resources.transparent_binding->GetVariableByName(
                    Diligent::SHADER_TYPE_PIXEL, "BaseColorSampler");
            auto* transparent_constants_variable =
                r_resources.transparent_binding->GetVariableByName(
                    Diligent::SHADER_TYPE_PIXEL, "MaterialConstants");
            auto* transparent_metallic_roughness_texture_variable =
                r_resources.transparent_binding->GetVariableByName(
                    Diligent::SHADER_TYPE_PIXEL, "MetallicRoughnessTexture");
            auto* transparent_metallic_roughness_sampler_variable =
                r_resources.transparent_binding->GetVariableByName(
                    Diligent::SHADER_TYPE_PIXEL, "MetallicRoughnessSampler");
            auto* transparent_normal_texture_variable =
                r_resources.transparent_binding->GetVariableByName(
                    Diligent::SHADER_TYPE_PIXEL, "NormalTexture");
            auto* transparent_normal_sampler_variable =
                r_resources.transparent_binding->GetVariableByName(
                    Diligent::SHADER_TYPE_PIXEL, "NormalSampler");
            auto* transparent_lighting_constants_variable =
                r_resources.transparent_binding->GetVariableByName(
                    Diligent::SHADER_TYPE_PIXEL, "LightingConstants");
            auto* transparent_shadow_map_variable =
                r_resources.transparent_binding->GetVariableByName(
                    Diligent::SHADER_TYPE_PIXEL, "ShadowMap");
            auto* transparent_shadow_map_sampler_variable =
                r_resources.transparent_binding->GetVariableByName(
                    Diligent::SHADER_TYPE_PIXEL, "ShadowSampler");
            auto* transparent_environment_map_variable =
                r_resources.transparent_binding->GetVariableByName(
                    Diligent::SHADER_TYPE_PIXEL, "EnvironmentMap");
            auto* transparent_environment_sampler_variable =
                r_resources.transparent_binding->GetVariableByName(
                    Diligent::SHADER_TYPE_PIXEL, "EnvironmentSampler");
            if (texture_variable == nullptr || sampler_variable == nullptr ||
                constants_variable == nullptr || metallic_roughness_texture_variable == nullptr ||
                metallic_roughness_sampler_variable == nullptr ||
                normal_texture_variable == nullptr || normal_sampler_variable == nullptr ||
                lighting_constants_variable == nullptr || shadow_map_variable == nullptr ||
                shadow_map_sampler_variable == nullptr || p_base_color_view == nullptr ||
                p_metallic_roughness_view == nullptr || p_normal_view == nullptr ||
                p_lighting_constants == nullptr ||
                p_shadow_map_view == nullptr || p_shadow_sampler == nullptr ||
                environment_map_variable == nullptr ||
                environment_sampler_variable == nullptr ||
                p_environment_map_view == nullptr || p_environment_sampler == nullptr ||
                transparent_texture_variable == nullptr ||
                transparent_sampler_variable == nullptr ||
                transparent_constants_variable == nullptr ||
                transparent_metallic_roughness_texture_variable == nullptr ||
                transparent_metallic_roughness_sampler_variable == nullptr ||
                transparent_normal_texture_variable == nullptr ||
                transparent_normal_sampler_variable == nullptr ||
                transparent_lighting_constants_variable == nullptr ||
                transparent_shadow_map_variable == nullptr ||
                transparent_shadow_map_sampler_variable == nullptr ||
                transparent_environment_map_variable == nullptr ||
                transparent_environment_sampler_variable == nullptr)
            {
                r_diagnostic = "Material shader resources do not match the scene pipeline layout.";
                return false;
            }
            texture_variable->Set(p_base_color_view);
            sampler_variable->Set(r_resources.sampler);
            metallic_roughness_texture_variable->Set(p_metallic_roughness_view);
            metallic_roughness_sampler_variable->Set(r_resources.metallic_roughness_sampler);
            normal_texture_variable->Set(p_normal_view);
            normal_sampler_variable->Set(r_resources.normal_sampler);
            constants_variable->Set(r_resources.constants);
            lighting_constants_variable->Set(p_lighting_constants);
            shadow_map_variable->Set(p_shadow_map_view);
            shadow_map_sampler_variable->Set(p_shadow_sampler);
            environment_map_variable->Set(p_environment_map_view);
            environment_sampler_variable->Set(p_environment_sampler);
            transparent_texture_variable->Set(p_base_color_view);
            transparent_sampler_variable->Set(r_resources.sampler);
            transparent_metallic_roughness_texture_variable->Set(p_metallic_roughness_view);
            transparent_metallic_roughness_sampler_variable->Set(
                r_resources.metallic_roughness_sampler);
            transparent_normal_texture_variable->Set(p_normal_view);
            transparent_normal_sampler_variable->Set(r_resources.normal_sampler);
            transparent_constants_variable->Set(r_resources.constants);
            transparent_lighting_constants_variable->Set(p_lighting_constants);
            transparent_shadow_map_variable->Set(p_shadow_map_view);
            transparent_shadow_map_sampler_variable->Set(p_shadow_sampler);
            transparent_environment_map_variable->Set(p_environment_map_view);
            transparent_environment_sampler_variable->Set(p_environment_sampler);

            p_shadow_pipeline->CreateShaderResourceBinding(&r_resources.shadow_binding, true);
            if (!r_resources.shadow_binding)
            {
                r_diagnostic = "DiligentCore failed to create shadow material bindings.";
                return false;
            }
            auto* shadow_texture_variable =
                r_resources.shadow_binding->GetVariableByName(Diligent::SHADER_TYPE_PIXEL,
                                                              "BaseColorTexture");
            auto* shadow_sampler_variable =
                r_resources.shadow_binding->GetVariableByName(Diligent::SHADER_TYPE_PIXEL,
                                                              "BaseColorSampler");
            auto* shadow_constants_variable =
                r_resources.shadow_binding->GetVariableByName(Diligent::SHADER_TYPE_PIXEL,
                                                              "MaterialConstants");
            auto* shadow_pass_constants_variable =
                r_resources.shadow_binding->GetVariableByName(Diligent::SHADER_TYPE_VERTEX,
                                                              "ShadowConstants");
            if (shadow_texture_variable == nullptr || shadow_sampler_variable == nullptr ||
                shadow_constants_variable == nullptr ||
                shadow_pass_constants_variable == nullptr ||
                p_base_color_view == nullptr || p_shadow_constants == nullptr)
            {
                r_diagnostic = "Shadow material resources do not match the shadow pipeline layout.";
                return false;
            }
            shadow_texture_variable->Set(p_base_color_view);
            shadow_sampler_variable->Set(r_resources.sampler);
            shadow_constants_variable->Set(r_resources.constants);
            shadow_pass_constants_variable->Set(p_shadow_constants);
            return true;
        }

        bool create_scene_gpu_resources(GraphicsDevice& p_device,
                                        Diligent::IDeviceContext* p_context,
                                        Diligent::IPipelineState* p_pipeline,
                                        Diligent::IPipelineState* p_transparent_pipeline,
                                        Diligent::IPipelineState* p_shadow_pipeline,
                                        const assets::CpuStaticScene& p_scene,
                                        const RenderSceneData& p_render_data,
                                        const EnvironmentMapData* p_environment,
                                        SceneGpuResources& r_resources,
                                        std::uint64_t& r_texture_upload_bytes,
                                        std::string& r_diagnostic)
        {
            if (!create_shadow_sampler(p_device, r_resources, r_diagnostic))
                return false;
            r_resources.base_color_images.resize(p_scene.images.size());
            r_resources.data_images.resize(p_scene.images.size());
            r_resources.materials.resize(p_scene.materials.size());
            std::vector<bool> used_materials(p_scene.materials.size(), false);
            std::vector<bool> used_base_color_images(p_scene.images.size(), false);
            std::vector<bool> used_data_images(p_scene.images.size(), false);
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
                    used_base_color_images[*material.base_color_image] = true;
                }
                if (material.metallic_roughness_image)
                {
                    if (*material.metallic_roughness_image >= p_scene.images.size())
                    {
                        r_diagnostic =
                            "Material references an invalid metallic-roughness image.";
                        return false;
                    }
                    used_data_images[*material.metallic_roughness_image] = true;
                }
                if (material.normal_image)
                {
                    if (*material.normal_image >= p_scene.images.size())
                    {
                        r_diagnostic = "Material references an invalid normal image.";
                        return false;
                    }
                    if (p_scene.images[*material.normal_image].channels < 3)
                    {
                        r_diagnostic = "Material normal image must have RGB channels.";
                        return false;
                    }
                    used_data_images[*material.normal_image] = true;
                }
            }

            Diligent::BufferDesc lighting_description;
            lighting_description.Name = "Wednesday scene lighting constants";
            lighting_description.Size = sizeof(LightingConstants);
            lighting_description.BindFlags = Diligent::BIND_UNIFORM_BUFFER;
            lighting_description.Usage = Diligent::USAGE_DYNAMIC;
            lighting_description.CPUAccessFlags = Diligent::CPU_ACCESS_WRITE;
            if (!p_device.create_buffer(
                    lighting_description, nullptr, r_resources.lighting_constants,
                    r_diagnostic))
                return false;

            Diligent::BufferDesc shadow_constants_description;
            shadow_constants_description.Name = "Wednesday shadow pass constants";
            shadow_constants_description.Size = sizeof(ShadowPassConstants);
            shadow_constants_description.BindFlags = Diligent::BIND_UNIFORM_BUFFER;
            shadow_constants_description.Usage = Diligent::USAGE_DYNAMIC;
            shadow_constants_description.CPUAccessFlags = Diligent::CPU_ACCESS_WRITE;
            if (!p_device.create_buffer(
                    shadow_constants_description, nullptr, r_resources.shadow_constants,
                    r_diagnostic))
                return false;

            const std::array<std::uint8_t, 4> white_pixel{255, 255, 255, 255};
            assets::CpuImage white_image;
            white_image.width = 1;
            white_image.height = 1;
            white_image.channels = 4;
            white_image.pixels.assign(white_pixel.begin(), white_pixel.end());
            if (!create_texture(p_device, white_image, "Wednesday white texture", true,
                                r_resources.white_texture, r_texture_upload_bytes, r_diagnostic))
            {
                return false;
            }
            if (!create_shadow_fallback_texture(
                    p_device, r_resources.shadow_fallback_texture, r_diagnostic))
                return false;
            assets::CpuImage normal_fallback_image;
            normal_fallback_image.width = 1;
            normal_fallback_image.height = 1;
            normal_fallback_image.channels = 4;
            normal_fallback_image.pixels = {128, 128, 255, 255};
            if (!create_texture(p_device, normal_fallback_image,
                                "Wednesday neutral normal texture", false,
                                r_resources.normal_fallback_texture, r_texture_upload_bytes,
                                r_diagnostic))
            {
                return false;
            }
            if (!create_environment_map_resources(
                    p_device, p_context, p_environment, r_resources.white_texture,
                    r_texture_upload_bytes, r_resources.environment_map,
                    r_resources.environment_map_srv, r_resources.environment_sampler,
                    r_resources.environment_max_mip, r_resources.environment_enabled,
                    r_diagnostic))
            {
                return false;
            }
            for (std::size_t image_index = 0; image_index < p_scene.images.size(); ++image_index)
            {
                const char* const image_name =
                    p_scene.images[image_index].name.empty()
                        ? "Wednesday scene texture"
                        : p_scene.images[image_index].name.c_str();
                if (used_base_color_images[image_index] &&
                    !create_texture(p_device, p_scene.images[image_index], image_name, true,
                                    r_resources.base_color_images[image_index],
                                    r_texture_upload_bytes, r_diagnostic))
                {
                    return false;
                }
                if (used_data_images[image_index] &&
                    !create_texture(p_device, p_scene.images[image_index], image_name, false,
                                    r_resources.data_images[image_index],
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
                Diligent::ITextureView* base_color_view =
                    r_resources.white_texture->GetDefaultView(
                        Diligent::TEXTURE_VIEW_SHADER_RESOURCE);
                if (material.base_color_image)
                {
                    base_color_view =
                        r_resources.base_color_images[*material.base_color_image]
                            ->GetDefaultView(Diligent::TEXTURE_VIEW_SHADER_RESOURCE);
                }
                Diligent::ITextureView* metallic_roughness_view =
                    r_resources.white_texture->GetDefaultView(
                        Diligent::TEXTURE_VIEW_SHADER_RESOURCE);
                if (material.metallic_roughness_image)
                {
                    metallic_roughness_view =
                        r_resources.data_images[*material.metallic_roughness_image]
                            ->GetDefaultView(Diligent::TEXTURE_VIEW_SHADER_RESOURCE);
                }
                Diligent::ITextureView* normal_view =
                    r_resources.normal_fallback_texture->GetDefaultView(
                        Diligent::TEXTURE_VIEW_SHADER_RESOURCE);
                if (material.normal_image)
                {
                    normal_view =
                        r_resources.data_images[*material.normal_image]
                            ->GetDefaultView(Diligent::TEXTURE_VIEW_SHADER_RESOURCE);
                }
                if (!create_material_gpu_resources(
                        p_device, p_pipeline, p_transparent_pipeline, p_shadow_pipeline,
                        base_color_view,
                        material.base_color_sampler,
                        metallic_roughness_view, material.metallic_roughness_sampler,
                        normal_view, material.normal_sampler,
                        r_resources.lighting_constants,
                        r_resources.shadow_fallback_texture->GetDefaultView(
                            Diligent::TEXTURE_VIEW_SHADER_RESOURCE),
                        r_resources.shadow_sampler, r_resources.environment_map_srv,
                        r_resources.environment_sampler, r_resources.shadow_constants, &material,
                        r_resources.materials[material_index], r_diagnostic))
                {
                    return false;
                }
            }

            const assets::CpuTextureSampler default_sampler;
            return create_material_gpu_resources(
                p_device, p_pipeline, p_transparent_pipeline, p_shadow_pipeline,
                r_resources.white_texture->GetDefaultView(Diligent::TEXTURE_VIEW_SHADER_RESOURCE),
                default_sampler,
                r_resources.white_texture->GetDefaultView(Diligent::TEXTURE_VIEW_SHADER_RESOURCE),
                default_sampler,
                r_resources.normal_fallback_texture->GetDefaultView(
                    Diligent::TEXTURE_VIEW_SHADER_RESOURCE),
                default_sampler, r_resources.lighting_constants,
                r_resources.shadow_fallback_texture->GetDefaultView(
                    Diligent::TEXTURE_VIEW_SHADER_RESOURCE),
                r_resources.shadow_sampler, r_resources.environment_map_srv,
                r_resources.environment_sampler, r_resources.shadow_constants, nullptr,
                r_resources.default_material, r_diagnostic);
        }

        bool create_dynamic_instance_buffer(
            GraphicsDevice& p_device, std::size_t p_byte_count,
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
            if (!p_device.create_buffer(description, nullptr, r_buffer, r_diagnostic))
                return false;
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

    } // namespace

    bool SceneResourcePool::initialize(
        GraphicsDevice& r_device,
        Diligent::IDeviceContext* p_context,
        Diligent::IPipelineState* p_scene_pipeline,
        Diligent::IPipelineState* p_transparent_pipeline,
        Diligent::IPipelineState* p_shadow_pipeline,
        const assets::CpuStaticScene& p_scene,
        const RenderSceneData& p_render_data,
        const std::optional<std::filesystem::path>& p_environment_map_path,
        std::uint64_t& r_texture_upload_bytes,
        std::string& r_diagnostic)
    {
        if (p_context == nullptr || p_scene_pipeline == nullptr ||
            p_transparent_pipeline == nullptr || p_shadow_pipeline == nullptr)
        {
            r_diagnostic = "Scene GPU resource creation requires an initialized device and pipelines.";
            return false;
        }

        std::optional<EnvironmentMapData> environment;
        if (p_environment_map_path)
        {
            environment.emplace();
            if (!load_environment_map(*p_environment_map_path, *environment, r_diagnostic))
                return false;
        }

        if (!create_immutable_buffer(
                r_device, "Wednesday scene vertex buffer", Diligent::BIND_VERTEX_BUFFER,
                p_render_data.vertices.data(),
                p_render_data.vertices.size() * sizeof(RenderVertex),
                m_resources.vertex_buffer, r_diagnostic) ||
            !create_immutable_buffer(
                r_device, "Wednesday scene index buffer", Diligent::BIND_INDEX_BUFFER,
                p_render_data.indices.data(),
                p_render_data.indices.size() * sizeof(std::uint32_t),
                m_resources.index_buffer, r_diagnostic) ||
            !create_dynamic_instance_buffer(
                r_device, p_render_data.instances.size() * sizeof(RenderInstance),
                m_resources.instance_buffer, r_diagnostic) ||
            !create_scene_gpu_resources(
                r_device, p_context, p_scene_pipeline, p_transparent_pipeline,
                p_shadow_pipeline, p_scene, p_render_data,
                environment ? &*environment : nullptr, m_resources,
                r_texture_upload_bytes, r_diagnostic))
            return false;
        return true;
    }

    bool SceneResourcePool::update_instances(
        Diligent::IDeviceContext* p_context,
        const std::vector<RenderInstance>& p_instances,
        std::string& r_diagnostic)
    {
        return update_dynamic_instance_buffer(
            p_context, m_resources.instance_buffer, p_instances, r_diagnostic);
    }

    bool SceneResourcePool::bind_shadow_map(
        Diligent::ITextureView* p_shadow_map,
        std::string& r_diagnostic)
    {
        if (p_shadow_map == nullptr)
        {
            r_diagnostic = "Frame graph did not provide a shadow-map shader view.";
            return false;
        }
        const auto bind = [&](Diligent::IShaderResourceBinding* p_binding)
        {
            auto* const variable = p_binding != nullptr
                ? p_binding->GetVariableByName(
                      Diligent::SHADER_TYPE_PIXEL, "ShadowMap")
                : nullptr;
            if (variable == nullptr)
            {
                r_diagnostic =
                    "Material shader resources do not expose the ShadowMap variable.";
                return false;
            }
            variable->Set(p_shadow_map);
            return true;
        };
        for (MaterialGpuResources& material : m_resources.materials)
        {
            if (!bind(material.binding) || !bind(material.transparent_binding))
                return false;
        }
        return bind(m_resources.default_material.binding) &&
            bind(m_resources.default_material.transparent_binding);
    }

    SceneGpuResources& SceneResourcePool::resources()
    {
        return m_resources;
    }

    const SceneGpuResources& SceneResourcePool::resources() const
    {
        return m_resources;
    }
} // namespace Wesd::rendering
