#pragma once

#include "wednesday/assets/AssetPipeline.hpp"
#include "wednesday/rendering/RenderSceneData.hpp"

#include "Common/interface/RefCntAutoPtr.hpp"
#include "Graphics/GraphicsEngine/interface/Buffer.h"
#include "Graphics/GraphicsEngine/interface/DeviceContext.h"
#include "Graphics/GraphicsEngine/interface/PipelineState.h"
#include "Graphics/GraphicsEngine/interface/RenderDevice.h"
#include "Graphics/GraphicsEngine/interface/Sampler.h"
#include "Graphics/GraphicsEngine/interface/ShaderResourceBinding.h"
#include "Graphics/GraphicsEngine/interface/Texture.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace Wesd::rendering
{
    class GraphicsDevice;

    struct alignas(16) ShadowPassConstants
    {
        std::array<float, 4> transform_x{};
        std::array<float, 4> transform_y{};
        std::array<float, 4> transform_z{};
        std::array<float, 4> transform_w{0.0f, 0.0f, 0.0f, 1.0f};
    };
    static_assert(sizeof(ShadowPassConstants) == 64);

    struct alignas(16) GpuDirectionalLight
    {
        std::array<float, 4> direction{};
        std::array<float, 4> color_intensity{};
    };
    static_assert(sizeof(GpuDirectionalLight) == 32);

    struct alignas(16) LightingConstants
    {
        std::array<float, 4> view_direction{};
        std::array<float, 4> camera_position{};
        std::array<float, 4> camera_forward{};
        std::uint32_t directional_light_count = 0;
        std::uint32_t shadow_enabled = 0;
        std::uint32_t shadow_cascade_count = 0;
        float shadow_texel_size = 1.0f;
        float shadow_depth_bias = 0.0015f;
        float environment_max_mip = 0.0f;
        std::uint32_t environment_enabled = 0;
        std::uint32_t lighting_padding = 0;
        std::array<float, 4> cascade_split_depths{};
        std::array<float, 4> cascade_blend_starts{};
        std::array<std::array<float, 4>, directional_shadow_cascade_count>
            shadow_transform_x{};
        std::array<std::array<float, 4>, directional_shadow_cascade_count>
            shadow_transform_y{};
        std::array<std::array<float, 4>, directional_shadow_cascade_count>
            shadow_transform_z{};
        std::array<std::array<float, 4>, directional_shadow_cascade_count>
            shadow_transform_w{};
        std::array<GpuDirectionalLight, max_directional_lights> directional_lights{};
    };
    static_assert(sizeof(LightingConstants) == 432);

    struct MaterialGpuResources
    {
        Diligent::RefCntAutoPtr<Diligent::IBuffer> constants;
        Diligent::RefCntAutoPtr<Diligent::ISampler> sampler;
        Diligent::RefCntAutoPtr<Diligent::ISampler> metallic_roughness_sampler;
        Diligent::RefCntAutoPtr<Diligent::ISampler> normal_sampler;
        Diligent::RefCntAutoPtr<Diligent::IShaderResourceBinding> binding;
        Diligent::RefCntAutoPtr<Diligent::IShaderResourceBinding> transparent_binding;
        Diligent::RefCntAutoPtr<Diligent::IShaderResourceBinding> shadow_binding;
    };

    struct SceneGpuResources
    {
        Diligent::RefCntAutoPtr<Diligent::IBuffer> vertex_buffer;
        Diligent::RefCntAutoPtr<Diligent::IBuffer> index_buffer;
        Diligent::RefCntAutoPtr<Diligent::IBuffer> instance_buffer;
        Diligent::RefCntAutoPtr<Diligent::ITexture> white_texture;
        Diligent::RefCntAutoPtr<Diligent::ITexture> normal_fallback_texture;
        Diligent::RefCntAutoPtr<Diligent::ITexture> shadow_map;
        Diligent::RefCntAutoPtr<Diligent::ITextureView> shadow_map_srv;
        std::array<Diligent::RefCntAutoPtr<Diligent::ITextureView>,
                   directional_shadow_cascade_count> shadow_map_dsvs;
        Diligent::RefCntAutoPtr<Diligent::ISampler> shadow_sampler;
        Diligent::RefCntAutoPtr<Diligent::ITexture> environment_map;
        Diligent::RefCntAutoPtr<Diligent::ITextureView> environment_map_srv;
        Diligent::RefCntAutoPtr<Diligent::ISampler> environment_sampler;
        float environment_max_mip = 0.0f;
        bool environment_enabled = false;
        std::vector<Diligent::RefCntAutoPtr<Diligent::ITexture>> base_color_images;
        std::vector<Diligent::RefCntAutoPtr<Diligent::ITexture>> data_images;
        Diligent::RefCntAutoPtr<Diligent::IBuffer> lighting_constants;
        Diligent::RefCntAutoPtr<Diligent::IBuffer> shadow_constants;
        std::vector<MaterialGpuResources> materials;
        MaterialGpuResources default_material;
    };

    class SceneResourcePool final
    {
    public:
        bool initialize(
            GraphicsDevice& r_device,
            Diligent::IDeviceContext* p_context,
            Diligent::IPipelineState* p_scene_pipeline,
            Diligent::IPipelineState* p_transparent_pipeline,
            Diligent::IPipelineState* p_shadow_pipeline,
            const assets::CpuStaticScene& p_scene,
            const RenderSceneData& p_render_data,
            bool p_shadows_enabled,
            const std::optional<std::filesystem::path>& p_environment_map_path,
            std::uint64_t& r_texture_upload_bytes,
            std::string& r_diagnostic);
        bool update_instances(
            Diligent::IDeviceContext* p_context,
            const std::vector<RenderInstance>& p_instances,
            std::string& r_diagnostic);

        SceneGpuResources& resources();
        const SceneGpuResources& resources() const;

    private:
        SceneGpuResources m_resources;
    };
} // namespace Wesd::rendering
