#include "FrameCoordinator.hpp"

#include "GraphicsDevice.hpp"

#include <algorithm>
#include <limits>
#include <queue>
#include <utility>

namespace Wesd::rendering
{
    namespace
    {
        bool same_texture_description(
            const Diligent::TextureDesc& p_left,
            const Diligent::TextureDesc& p_right)
        {
            return p_left.Type == p_right.Type &&
                p_left.Width == p_right.Width &&
                p_left.Height == p_right.Height &&
                p_left.ArraySize == p_right.ArraySize &&
                p_left.Format == p_right.Format &&
                p_left.MipLevels == p_right.MipLevels &&
                p_left.SampleCount == p_right.SampleCount &&
                p_left.BindFlags == p_right.BindFlags &&
                p_left.Usage == p_right.Usage &&
                p_left.CPUAccessFlags == p_right.CPUAccessFlags &&
                p_left.MiscFlags == p_right.MiscFlags;
        }

        Diligent::RESOURCE_STATE resource_state(FrameResourceAccess p_access)
        {
            switch (p_access)
            {
            case FrameResourceAccess::ShaderRead:
                return Diligent::RESOURCE_STATE_SHADER_RESOURCE;
            case FrameResourceAccess::RenderTarget:
                return Diligent::RESOURCE_STATE_RENDER_TARGET;
            case FrameResourceAccess::DepthWrite:
                return Diligent::RESOURCE_STATE_DEPTH_WRITE;
            }
            return Diligent::RESOURCE_STATE_UNKNOWN;
        }

        bool create_views(
            Diligent::ITexture* p_texture,
            FrameTextureViews& r_views,
            std::string& r_diagnostic)
        {
            if (p_texture == nullptr)
            {
                r_diagnostic = "Frame graph transient texture allocation returned null.";
                return false;
            }

            const Diligent::TextureDesc& description = p_texture->GetDesc();
            if ((description.BindFlags & Diligent::BIND_SHADER_RESOURCE) != 0)
                r_views.shader_resource = p_texture->GetDefaultView(
                    Diligent::TEXTURE_VIEW_SHADER_RESOURCE);
            if ((description.BindFlags & Diligent::BIND_RENDER_TARGET) != 0)
                r_views.render_target = p_texture->GetDefaultView(
                    Diligent::TEXTURE_VIEW_RENDER_TARGET);
            if ((description.BindFlags & Diligent::BIND_DEPTH_STENCIL) != 0)
            {
                r_views.depth_slices.resize(description.ArraySize);
                for (std::uint32_t slice = 0; slice < description.ArraySize; ++slice)
                {
                    Diligent::TextureViewDesc view_description;
                    view_description.ViewType = Diligent::TEXTURE_VIEW_DEPTH_STENCIL;
                    view_description.TextureDim = description.ArraySize > 1
                        ? Diligent::RESOURCE_DIM_TEX_2D_ARRAY
                        : Diligent::RESOURCE_DIM_TEX_2D;
                    view_description.FirstArraySlice = slice;
                    view_description.NumArraySlices = 1;
                    p_texture->CreateView(
                        view_description, &r_views.depth_slices[slice]);
                }
                if (!r_views.depth_slices.empty())
                    r_views.depth_stencil = r_views.depth_slices.front();
            }

            if (((description.BindFlags & Diligent::BIND_SHADER_RESOURCE) != 0 &&
                 !r_views.shader_resource) ||
                ((description.BindFlags & Diligent::BIND_RENDER_TARGET) != 0 &&
                 !r_views.render_target) ||
                ((description.BindFlags & Diligent::BIND_DEPTH_STENCIL) != 0 &&
                 std::any_of(r_views.depth_slices.begin(), r_views.depth_slices.end(),
                             [](const auto& p_view) { return !p_view; })))
            {
                r_diagnostic = "DiligentCore failed to create a frame graph texture view.";
                return false;
            }
            return true;
        }
    } // namespace

    PassExecutionContext::PassExecutionContext(
        Diligent::IDeviceContext* p_device_context,
        const std::vector<FrameTextureViews>* p_resources)
        : m_device_context(p_device_context), m_resources(p_resources)
    {
    }

    Diligent::ITexture* PassExecutionContext::texture(
        FrameResourceHandle p_resource) const noexcept
    {
        if (m_resources == nullptr || !p_resource.is_valid() ||
            p_resource.index >= m_resources->size())
            return nullptr;
        return (*m_resources)[p_resource.index].texture;
    }

    Diligent::ITextureView* PassExecutionContext::view(
        FrameResourceHandle p_resource,
        Diligent::TEXTURE_VIEW_TYPE p_view_type,
        std::uint32_t p_array_slice) const noexcept
    {
        if (m_resources == nullptr || !p_resource.is_valid() ||
            p_resource.index >= m_resources->size())
            return nullptr;
        const FrameTextureViews& resource = (*m_resources)[p_resource.index];
        switch (p_view_type)
        {
        case Diligent::TEXTURE_VIEW_SHADER_RESOURCE:
            return resource.shader_resource;
        case Diligent::TEXTURE_VIEW_RENDER_TARGET:
            return resource.render_target;
        case Diligent::TEXTURE_VIEW_DEPTH_STENCIL:
            if (p_array_slice < resource.depth_slices.size())
                return resource.depth_slices[p_array_slice];
            return p_array_slice == 0 ? resource.depth_stencil.RawPtr() : nullptr;
        default:
            return nullptr;
        }
    }

    void FrameCoordinator::reset()
    {
        m_resources.clear();
        m_passes.clear();
        m_execution_resources.clear();
    }

    void FrameCoordinator::on_resize()
    {
        reset();
        m_transient_pool.clear();
    }

    FrameResourceHandle FrameCoordinator::import_texture(
        std::string p_name,
        Diligent::ITexture* p_texture,
        Diligent::ITextureView* p_render_target,
        Diligent::ITextureView* p_depth_stencil)
    {
        Resource resource;
        resource.name = std::move(p_name);
        resource.imported = true;
        resource.imported_views.texture = p_texture;
        resource.imported_views.render_target = p_render_target;
        resource.imported_views.depth_stencil = p_depth_stencil;
        if (p_texture != nullptr &&
            (p_texture->GetDesc().BindFlags & Diligent::BIND_SHADER_RESOURCE) != 0)
            resource.imported_views.shader_resource = p_texture->GetDefaultView(
                Diligent::TEXTURE_VIEW_SHADER_RESOURCE);
        return add_resource(std::move(resource));
    }

    FrameResourceHandle FrameCoordinator::create_transient_texture(
        std::string p_name,
        const Diligent::TextureDesc& p_description)
    {
        Resource resource;
        resource.name = std::move(p_name);
        resource.description = p_description;
        resource.description.Name = nullptr;
        return add_resource(std::move(resource));
    }

    bool FrameCoordinator::add_pass(
        std::string p_name,
        std::vector<FrameResourceUse> p_uses,
        PassCallback p_execute,
        std::string& r_diagnostic)
    {
        if (p_name.empty() || !p_execute)
        {
            r_diagnostic = "Frame graph passes require a name and execute callback.";
            return false;
        }
        std::vector<std::uint32_t> seen_resources;
        seen_resources.reserve(p_uses.size());
        for (const FrameResourceUse& use : p_uses)
        {
            if (!is_valid(use.resource))
            {
                r_diagnostic = "Frame graph pass references an invalid resource.";
                return false;
            }
            if (std::find(seen_resources.begin(), seen_resources.end(),
                          use.resource.index) != seen_resources.end())
            {
                r_diagnostic =
                    "Frame graph pass declares multiple accesses to the same resource.";
                return false;
            }
            seen_resources.push_back(use.resource.index);
        }
        m_passes.push_back(
            {std::move(p_name), std::move(p_uses), std::move(p_execute)});
        return true;
    }

    bool FrameCoordinator::compile(
        std::vector<std::uint32_t>& r_execution_order,
        std::string& r_diagnostic) const
    {
        r_execution_order.clear();
        const std::size_t pass_count = m_passes.size();
        std::vector<std::vector<std::size_t>> edges(pass_count);
        std::vector<std::size_t> incoming_edges(pass_count, 0);
        std::vector<std::vector<std::size_t>> writers(m_resources.size());
        std::vector<std::vector<std::size_t>> readers(m_resources.size());
        const auto add_edge = [&](std::size_t p_from, std::size_t p_to)
        {
            if (p_from == p_to ||
                std::find(edges[p_from].begin(), edges[p_from].end(), p_to) !=
                    edges[p_from].end())
                return;
            edges[p_from].push_back(p_to);
            ++incoming_edges[p_to];
        };

        for (std::size_t pass_index = 0; pass_index < pass_count; ++pass_index)
        {
            for (const FrameResourceUse& use : m_passes[pass_index].uses)
            {
                if (!is_valid(use.resource))
                {
                    r_diagnostic = "Frame graph contains an invalid resource.";
                    return false;
                }
                const Resource& resource = m_resources[use.resource.index];
                const Diligent::BIND_FLAGS bind_flags = resource.imported
                    ? (resource.imported_views.texture
                           ? resource.imported_views.texture->GetDesc().BindFlags
                           : Diligent::BIND_NONE)
                    : resource.description.BindFlags;
                bool has_required_view = false;
                if (resource.imported)
                {
                    switch (use.access)
                    {
                    case FrameResourceAccess::ShaderRead:
                        has_required_view =
                            resource.imported_views.shader_resource != nullptr;
                        break;
                    case FrameResourceAccess::RenderTarget:
                        has_required_view =
                            resource.imported_views.render_target != nullptr;
                        break;
                    case FrameResourceAccess::DepthWrite:
                        has_required_view =
                            resource.imported_views.depth_stencil != nullptr;
                        break;
                    }
                }
                else
                {
                    const Diligent::BIND_FLAGS required_flag =
                        use.access == FrameResourceAccess::ShaderRead
                            ? Diligent::BIND_SHADER_RESOURCE
                            : use.access == FrameResourceAccess::RenderTarget
                                  ? Diligent::BIND_RENDER_TARGET
                                  : Diligent::BIND_DEPTH_STENCIL;
                    has_required_view = (bind_flags & required_flag) != 0;
                }
                if (!has_required_view)
                {
                    r_diagnostic =
                        "Frame graph resource '" + resource.name +
                        "' does not support its declared access.";
                    return false;
                }
                if (use.access == FrameResourceAccess::ShaderRead)
                    readers[use.resource.index].push_back(pass_index);
                else
                    writers[use.resource.index].push_back(pass_index);
            }
        }

        for (std::size_t resource_index = 0;
             resource_index < m_resources.size(); ++resource_index)
        {
            const std::vector<std::size_t>& resource_writers = writers[resource_index];
            const std::vector<std::size_t>& resource_readers = readers[resource_index];
            if (!m_resources[resource_index].imported &&
                resource_writers.empty() && !resource_readers.empty())
            {
                r_diagnostic =
                    "Frame graph pass '" +
                    m_passes[resource_readers.front()].name +
                    "' reads resource '" + m_resources[resource_index].name +
                    "' before it is written.";
                return false;
            }
            for (std::size_t index = 1; index < resource_writers.size(); ++index)
                add_edge(resource_writers[index - 1], resource_writers[index]);
            for (const std::size_t reader : resource_readers)
            {
                const auto next_writer = std::lower_bound(
                    resource_writers.begin(), resource_writers.end(), reader);
                if (next_writer != resource_writers.begin())
                {
                    add_edge(*(next_writer - 1), reader);
                    if (next_writer != resource_writers.end())
                        add_edge(reader, *next_writer);
                }
                else if (next_writer != resource_writers.end())
                {
                    add_edge(*next_writer, reader);
                }
            }
        }

        std::priority_queue<std::size_t, std::vector<std::size_t>,
                            std::greater<std::size_t>> ready;
        for (std::size_t index = 0; index < pass_count; ++index)
        {
            if (incoming_edges[index] == 0)
                ready.push(index);
        }
        while (!ready.empty())
        {
            const std::size_t pass_index = ready.top();
            ready.pop();
            r_execution_order.push_back(static_cast<std::uint32_t>(pass_index));
            for (const std::size_t next : edges[pass_index])
            {
                if (--incoming_edges[next] == 0)
                    ready.push(next);
            }
        }
        if (r_execution_order.size() != pass_count)
        {
            r_execution_order.clear();
            r_diagnostic = "Frame graph contains a pass dependency cycle.";
            return false;
        }
        return true;
    }

    bool FrameCoordinator::execute(std::string& r_diagnostic) const
    {
        if (!m_resources.empty())
        {
            r_diagnostic =
                "Frame graph resources require a GraphicsDevice for execution.";
            return false;
        }
        std::vector<std::uint32_t> execution_order;
        if (!compile(execution_order, r_diagnostic))
            return false;
        const std::vector<FrameTextureViews> resources;
        const PassExecutionContext context{nullptr, &resources};
        for (const std::uint32_t pass_index : execution_order)
        {
            const Pass& pass = m_passes[pass_index];
            if (!pass.execute(context, r_diagnostic))
            {
                if (r_diagnostic.empty())
                    r_diagnostic = "Frame graph pass '" + pass.name + "' failed.";
                return false;
            }
        }
        return true;
    }

    bool FrameCoordinator::execute(
        GraphicsDevice& r_device,
        std::uint32_t p_width,
        std::uint32_t p_height,
        std::string& r_diagnostic)
    {
        if (p_width == 0 || p_height == 0)
        {
            r_diagnostic = "Frame graph execution dimensions must be positive.";
            return false;
        }
        Diligent::IDeviceContext* const context = r_device.context();
        if (context == nullptr)
        {
            r_diagnostic = "Frame graph requires an initialized graphics context.";
            return false;
        }

        std::vector<std::uint32_t> compiled_order;
        if (!compile(compiled_order, r_diagnostic))
            return false;
        const std::size_t pass_count = m_passes.size();
        std::vector<std::size_t> execution_order(
            compiled_order.begin(), compiled_order.end());

        std::vector<std::size_t> execution_position(pass_count);
        for (std::size_t position = 0; position < pass_count; ++position)
            execution_position[execution_order[position]] = position;
        std::vector<std::size_t> first_execution_use(m_resources.size(), pass_count);
        std::vector<std::size_t> last_execution_use(m_resources.size(), 0);
        for (std::size_t pass_index = 0; pass_index < pass_count; ++pass_index)
        {
            for (const FrameResourceUse& use : m_passes[pass_index].uses)
            {
                const std::size_t position = execution_position[pass_index];
                first_execution_use[use.resource.index] =
                    std::min(first_execution_use[use.resource.index], position);
                last_execution_use[use.resource.index] =
                    std::max(last_execution_use[use.resource.index], position);
            }
        }

        m_execution_resources.clear();
        m_execution_resources.resize(m_resources.size());
        for (PooledTexture& pooled : m_transient_pool)
            pooled.used_this_execution = false;

        std::vector<std::size_t> transient_order;
        transient_order.reserve(m_resources.size());
        for (std::size_t index = 0; index < m_resources.size(); ++index)
        {
            if (!m_resources[index].imported &&
                first_execution_use[index] != pass_count)
                transient_order.push_back(index);
        }
        std::sort(
            transient_order.begin(), transient_order.end(),
            [&](std::size_t p_left, std::size_t p_right)
            {
                return first_execution_use[p_left] < first_execution_use[p_right];
            });

        for (std::size_t resource_index = 0;
             resource_index < m_resources.size(); ++resource_index)
        {
            const Resource& resource = m_resources[resource_index];
            if (resource.imported)
            {
                if (!resource.imported_views.texture)
                {
                    r_diagnostic = "Imported frame graph resource '" +
                        resource.name + "' has no texture.";
                    return false;
                }
                m_execution_resources[resource_index] = resource.imported_views;
                continue;
            }
        }

        for (const std::size_t resource_index : transient_order)
        {
            const Resource& resource = m_resources[resource_index];
            Diligent::TextureDesc description = resource.description;
            description.Width = description.Width == 0 ? p_width : description.Width;
            description.Height = description.Height == 0 ? p_height : description.Height;
            description.Name = resource.name.c_str();
            if (description.Type == Diligent::RESOURCE_DIM_UNDEFINED ||
                description.Width == 0 || description.Height == 0 ||
                description.Format == Diligent::TEX_FORMAT_UNKNOWN ||
                description.BindFlags == Diligent::BIND_NONE)
            {
                r_diagnostic = "Transient frame graph resource '" +
                    resource.name + "' has an invalid texture description.";
                return false;
            }

            PooledTexture* selected = nullptr;
            for (PooledTexture& pooled : m_transient_pool)
            {
                if (same_texture_description(pooled.description, description) &&
                    (!pooled.used_this_execution ||
                     pooled.last_use < first_execution_use[resource_index]))
                {
                    selected = &pooled;
                    break;
                }
            }
            if (selected == nullptr)
            {
                PooledTexture pooled;
                pooled.description = description;
                pooled.description.Name = nullptr;
                if (!r_device.create_texture(
                        description, nullptr, pooled.views.texture, r_diagnostic) ||
                    !create_views(pooled.views.texture, pooled.views, r_diagnostic))
                    return false;
                m_transient_pool.push_back(std::move(pooled));
                selected = &m_transient_pool.back();
            }
            selected->used_this_execution = true;
            selected->last_use = last_execution_use[resource_index];
            m_execution_resources[resource_index] = selected->views;
        }

        PassExecutionContext pass_context{context, &m_execution_resources};
        for (const std::size_t pass_index : execution_order)
        {
            const Pass& pass = m_passes[pass_index];
            std::vector<Diligent::StateTransitionDesc> barriers;
            barriers.reserve(pass.uses.size());
            for (const FrameResourceUse& use : pass.uses)
            {
                Diligent::ITexture* const texture =
                    m_execution_resources[use.resource.index].texture;
                const Diligent::RESOURCE_STATE state = resource_state(use.access);
                if (texture == nullptr || state == Diligent::RESOURCE_STATE_UNKNOWN)
                {
                    r_diagnostic = "Frame graph could not resolve resource '" +
                        m_resources[use.resource.index].name + "'.";
                    return false;
                }
                barriers.emplace_back(
                    texture, Diligent::RESOURCE_STATE_UNKNOWN, state, 0,
                    Diligent::REMAINING_MIP_LEVELS, 0,
                    Diligent::REMAINING_ARRAY_SLICES,
                    Diligent::STATE_TRANSITION_TYPE_IMMEDIATE,
                    Diligent::STATE_TRANSITION_FLAG_UPDATE_STATE);
            }
            if (!barriers.empty())
                context->TransitionResourceStates(
                    static_cast<Diligent::Uint32>(barriers.size()), barriers.data());
            if (!pass.execute(pass_context, r_diagnostic))
            {
                if (r_diagnostic.empty())
                    r_diagnostic = "Frame graph pass '" + pass.name + "' failed.";
                return false;
            }
        }
        return true;
    }

    Diligent::ITexture* FrameCoordinator::texture(
        FrameResourceHandle p_resource) const noexcept
    {
        if (!p_resource.is_valid() ||
            p_resource.index >= m_execution_resources.size())
            return nullptr;
        return m_execution_resources[p_resource.index].texture;
    }

    FrameResourceHandle FrameCoordinator::add_resource(Resource p_resource)
    {
        if (p_resource.name.empty() ||
            m_resources.size() >= std::numeric_limits<std::uint32_t>::max())
            return {};
        const FrameResourceHandle handle{
            static_cast<std::uint32_t>(m_resources.size())};
        m_resources.push_back(std::move(p_resource));
        return handle;
    }

    bool FrameCoordinator::is_valid(FrameResourceHandle p_handle) const noexcept
    {
        return p_handle.is_valid() && p_handle.index < m_resources.size();
    }
} // namespace Wesd::rendering
