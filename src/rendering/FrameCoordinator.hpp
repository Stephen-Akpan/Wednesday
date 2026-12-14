#pragma once

#include "Common/interface/RefCntAutoPtr.hpp"
#include "Graphics/GraphicsEngine/interface/DeviceContext.h"
#include "Graphics/GraphicsEngine/interface/Texture.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace Wesd::rendering
{
    class GraphicsDevice;

    struct FrameResourceHandle
    {
        std::uint32_t index = UINT32_MAX;

        bool is_valid() const noexcept { return index != UINT32_MAX; }
    };

    enum class FrameResourceAccess
    {
        ShaderRead,
        RenderTarget,
        DepthWrite
    };

    struct FrameResourceUse
    {
        FrameResourceHandle resource;
        FrameResourceAccess access = FrameResourceAccess::ShaderRead;
    };

    struct FrameTextureViews
    {
        Diligent::RefCntAutoPtr<Diligent::ITexture> texture;
        Diligent::RefCntAutoPtr<Diligent::ITextureView> shader_resource;
        Diligent::RefCntAutoPtr<Diligent::ITextureView> render_target;
        Diligent::RefCntAutoPtr<Diligent::ITextureView> depth_stencil;
        std::vector<Diligent::RefCntAutoPtr<Diligent::ITextureView>> depth_slices;
    };

    class PassExecutionContext final
    {
    public:
        Diligent::IDeviceContext* device_context() const noexcept
        {
            return m_device_context;
        }
        Diligent::ITexture* texture(FrameResourceHandle p_resource) const noexcept;
        Diligent::ITextureView* view(
            FrameResourceHandle p_resource,
            Diligent::TEXTURE_VIEW_TYPE p_view_type,
            std::uint32_t p_array_slice = 0) const noexcept;

    private:
        friend class FrameCoordinator;
        PassExecutionContext(
            Diligent::IDeviceContext* p_device_context,
            const std::vector<FrameTextureViews>* p_resources);

        Diligent::IDeviceContext* m_device_context = nullptr;
        const std::vector<FrameTextureViews>* m_resources = nullptr;
    };

    class FrameCoordinator final
    {
    public:
        using PassCallback =
            std::function<bool(const PassExecutionContext&, std::string&)>;

        void reset();
        void on_resize();

        FrameResourceHandle import_texture(
            std::string p_name,
            Diligent::ITexture* p_texture,
            Diligent::ITextureView* p_render_target,
            Diligent::ITextureView* p_depth_stencil);
        FrameResourceHandle create_transient_texture(
            std::string p_name,
            const Diligent::TextureDesc& p_description);
        bool add_pass(
            std::string p_name,
            std::vector<FrameResourceUse> p_uses,
            PassCallback p_execute,
            std::string& r_diagnostic);
        bool compile(
            std::vector<std::uint32_t>& r_execution_order,
            std::string& r_diagnostic) const;
        bool execute(std::string& r_diagnostic) const;
        bool execute(
            GraphicsDevice& r_device,
            std::uint32_t p_width,
            std::uint32_t p_height,
            std::string& r_diagnostic);
        Diligent::ITexture* texture(FrameResourceHandle p_resource) const noexcept;

    private:
        struct Resource
        {
            std::string name;
            bool imported = false;
            Diligent::TextureDesc description;
            FrameTextureViews imported_views;
        };

        struct Pass
        {
            std::string name;
            std::vector<FrameResourceUse> uses;
            PassCallback execute;
        };

        struct PooledTexture
        {
            Diligent::TextureDesc description;
            FrameTextureViews views;
            std::size_t last_use = 0;
            bool used_this_execution = false;
        };

        FrameResourceHandle add_resource(Resource p_resource);
        bool is_valid(FrameResourceHandle p_handle) const noexcept;

        std::vector<Resource> m_resources;
        std::vector<Pass> m_passes;
        std::vector<FrameTextureViews> m_execution_resources;
        std::vector<PooledTexture> m_transient_pool;
    };
} // namespace Wesd::rendering
