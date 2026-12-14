#include "SceneRenderer.hpp"
#include "RenderCapture.hpp"
#include "wednesday/rendering/Camera.hpp"
#include "ScenePipeline.hpp"
#include "GraphicsDevice.hpp"

#include "Graphics/GraphicsTools/interface/MapHelper.hpp"

namespace Wesd::rendering
{
    namespace
    {
        bool update_shadow_constants(
            Diligent::IDeviceContext* p_context,
            Diligent::IBuffer* p_buffer,
            const RenderShadowCascade& p_cascade,
            std::string& r_diagnostic)
        {
            if (p_context == nullptr || p_buffer == nullptr)
            {
                r_diagnostic = "Shadow pass constants are unavailable for update.";
                return false;
            }
            Diligent::MapHelper<ShadowPassConstants> mapped{
                p_context, p_buffer, Diligent::MAP_WRITE,
                Diligent::MAP_FLAG_DISCARD};
            ShadowPassConstants* destination = mapped;
            if (destination == nullptr)
            {
                r_diagnostic = "DiligentCore failed to map shadow pass constants.";
                return false;
            }
            destination->transform_x = p_cascade.transform_x;
            destination->transform_y = p_cascade.transform_y;
            destination->transform_z = p_cascade.transform_z;
            destination->transform_w = p_cascade.transform_w;
            return true;
        }
        constexpr float shadow_receiver_bias = 0.0015f;

        bool make_lighting_constants(const std::vector<DirectionalLight>& p_lights,
                                     const RenderView& p_view,
                                     const Camera* p_camera,
                                     const std::vector<RenderShadowCascade>* p_shadow_cascades,
                                     bool p_environment_enabled,
                                     float p_environment_max_mip,
                                     LightingConstants& r_constants,
                                     std::string& r_diagnostic)
        {
            const RenderSceneValidation validation = validate_directional_lights(p_lights);
            if (!validation.succeeded())
            {
                r_diagnostic = validation.diagnostic;
                return false;
            }

            const float cos_pitch = std::cos(p_view.pitch_radians);
            const math::Vector3 default_view_direction{
                cos_pitch * std::sin(p_view.yaw_radians),
                std::sin(p_view.pitch_radians),
                cos_pitch * std::cos(p_view.yaw_radians)};
            const math::Vector3 view_direction =
                p_camera == nullptr ? default_view_direction : -p_camera->forward();
            r_constants = {};
            r_constants.view_direction = {view_direction.x, view_direction.y,
                                           view_direction.z, 0.0f};
            const math::Vector3 camera_position =
                p_camera == nullptr ? math::Vector3{} : p_camera->position();
            const math::Vector3 camera_forward =
                p_camera == nullptr ? -default_view_direction : p_camera->forward();
            r_constants.camera_position = {camera_position.x, camera_position.y,
                                            camera_position.z, 1.0f};
            r_constants.camera_forward = {camera_forward.x, camera_forward.y,
                                           camera_forward.z, 0.0f};
            r_constants.directional_light_count =
                static_cast<std::uint32_t>(p_lights.size());
            const auto shadow_light = std::find_if(
                p_lights.begin(), p_lights.end(),
                [](const DirectionalLight& p_light) { return p_light.casts_shadows; });
            r_constants.shadow_enabled =
                shadow_light != p_lights.end() && p_shadow_cascades != nullptr &&
                        !p_shadow_cascades->empty()
                    ? 1u
                    : 0u;
            if (r_constants.shadow_enabled != 0)
            {
                r_constants.shadow_cascade_count =
                    static_cast<std::uint32_t>(p_shadow_cascades->size());
                for (std::size_t index = 0; index < p_shadow_cascades->size(); ++index)
                {
                    const RenderShadowCascade& cascade = (*p_shadow_cascades)[index];
                    r_constants.cascade_split_depths[index] = cascade.split_far;
                    r_constants.cascade_blend_starts[index] = cascade.blend_start;
                    r_constants.shadow_transform_x[index] = cascade.transform_x;
                    r_constants.shadow_transform_y[index] = cascade.transform_y;
                    r_constants.shadow_transform_z[index] = cascade.transform_z;
                    r_constants.shadow_transform_w[index] = cascade.transform_w;
                }
            }
            r_constants.shadow_texel_size =
                shadow_light != p_lights.end()
                    ? 1.0f / static_cast<float>(directional_shadow_map_resolution)
                    : 1.0f;
            r_constants.shadow_depth_bias = shadow_receiver_bias;
            r_constants.environment_enabled = p_environment_enabled ? 1u : 0u;
            r_constants.environment_max_mip = p_environment_max_mip;
            for (std::size_t index = 0; index < p_lights.size(); ++index)
            {
                const DirectionalLight& source = p_lights[index];
                const math::Vector3 direction = source.direction.normalized();
                GpuDirectionalLight& destination = r_constants.directional_lights[index];
                destination.direction = {
                    direction.x, direction.y, direction.z,
                    source.casts_shadows ? 1.0f : 0.0f};
                destination.color_intensity = {source.color.x, source.color.y, source.color.z,
                                               source.intensity};
            }
            return true;
        }

        bool update_lighting_constants(Diligent::IDeviceContext* p_context,
                                       Diligent::IBuffer* p_buffer,
                                       const LightingConstants& p_constants,
                                       std::string& r_diagnostic)
        {
            if (p_context == nullptr || p_buffer == nullptr)
            {
                r_diagnostic = "Scene lighting buffer is unavailable for update.";
                return false;
            }
            Diligent::MapHelper<LightingConstants> mapped{
                p_context, p_buffer, Diligent::MAP_WRITE, Diligent::MAP_FLAG_DISCARD};
            LightingConstants* destination = mapped;
            if (destination == nullptr)
            {
                r_diagnostic = "DiligentCore failed to map scene lighting constants.";
                return false;
            }
            *destination = p_constants;
            return true;
        }

    } // namespace

    bool SceneRenderer::initialize(
        GraphicsDevice& r_device,
        std::string& r_diagnostic)
    {
        Diligent::IRenderDevice* const device = r_device.device();
        Diligent::ISwapChain* const swap_chain = r_device.swap_chain();
        if (device == nullptr || swap_chain == nullptr)
        {
            r_diagnostic = "Graphics device is unavailable for scene initialization.";
            return false;
        }
        if (swap_chain->GetDepthBufferDSV() == nullptr)
        {
            r_diagnostic = "The selected swap chain did not provide a depth buffer.";
            return false;
        }
        return create_scene_pipeline(
            device, swap_chain->GetDesc(), m_scene_pipeline,
            m_transparent_pipeline, m_shadow_pipeline, r_diagnostic);
    }

    bool SceneRenderer::initialize_scene(
        GraphicsDevice& r_device,
        const assets::CpuStaticScene& p_scene,
        float p_aspect_ratio,
        const RenderView& p_view,
        const Camera* p_camera,
        std::optional<math::Vector3> p_shadow_direction,
        bool p_shadows_enabled,
        const std::optional<std::filesystem::path>& p_environment_map_path,
        SceneRendererStats& r_stats,
        std::string& r_diagnostic)
    {
        const RenderScenePreparation prepared = p_camera
            ? prepare_static_scene(
                  p_scene, p_aspect_ratio, *p_camera, p_shadow_direction)
            : prepare_static_scene(
                  p_scene, p_aspect_ratio, p_view, p_shadow_direction);
        if (!prepared.succeeded())
        {
            r_diagnostic = "Scene preparation failed: " + prepared.diagnostic;
            return false;
        }
        const RenderSceneValidation validation =
            validate_render_scene_data(*prepared.data);
        if (!validation.succeeded())
        {
            r_diagnostic =
                "Prepared scene data is invalid: " + validation.diagnostic;
            return false;
        }
        Diligent::IDeviceContext* const context = r_device.context();
        if (context == nullptr)
        {
            r_diagnostic = "Graphics device context is unavailable for scene upload.";
            return false;
        }
        std::uint64_t texture_upload_bytes = 0;
        if (!m_resource_pool.initialize(
                r_device, context, m_scene_pipeline, m_transparent_pipeline,
                m_shadow_pipeline, p_scene, *prepared.data, p_shadows_enabled,
                p_environment_map_path, texture_upload_bytes, r_diagnostic))
            return false;
        m_batches = prepared.data->batches;
        m_instances = prepared.data->instances;
        m_shadow_cascades = prepared.data->shadow_cascades;
        m_transparent_draws = prepared.data->transparent_draws;
        r_stats.batch_count = m_batches.size();
        r_stats.geometry_upload_bytes =
            prepared.data->vertices.size() * sizeof(RenderVertex) +
            prepared.data->indices.size() * sizeof(std::uint32_t);
        r_stats.texture_upload_bytes = texture_upload_bytes;
        r_stats.warnings = prepared.data->warnings;
        return true;
    }

    bool SceneRenderer::update_scene(
        const assets::CpuStaticScene& p_scene,
        float p_aspect_ratio,
        const RenderView& p_view,
        const Camera* p_camera,
        std::optional<math::Vector3> p_shadow_direction,
        SceneRendererStats& r_stats,
        std::string& r_diagnostic)
    {
        const RenderScenePreparation prepared = p_camera
            ? prepare_static_scene(
                  p_scene, p_aspect_ratio, *p_camera, p_shadow_direction)
            : prepare_static_scene(
                  p_scene, p_aspect_ratio, p_view, p_shadow_direction);
        if (!prepared.succeeded())
        {
            r_diagnostic = "Scene preparation failed: " + prepared.diagnostic;
            return false;
        }
        const RenderSceneValidation validation =
            validate_render_scene_data(*prepared.data);
        if (!validation.succeeded())
        {
            r_diagnostic =
                "Prepared scene data is invalid: " + validation.diagnostic;
            return false;
        }

        const SceneGpuResources& resources = m_resource_pool.resources();
        if (prepared.data->batches.size() != m_batches.size() ||
            resources.vertex_buffer == nullptr ||
            resources.index_buffer == nullptr ||
            resources.instance_buffer == nullptr ||
            prepared.data->vertices.size() * sizeof(RenderVertex) >
                resources.vertex_buffer->GetDesc().Size ||
            prepared.data->indices.size() * sizeof(std::uint32_t) >
                resources.index_buffer->GetDesc().Size ||
            prepared.data->instances.size() * sizeof(RenderInstance) >
                resources.instance_buffer->GetDesc().Size)
        {
            r_diagnostic =
                "Scene preparation changed immutable geometry or batch sizes during "
                "the renderer run.";
            return false;
        }
        m_instances = prepared.data->instances;
        m_shadow_cascades = prepared.data->shadow_cascades;
        m_transparent_draws = prepared.data->transparent_draws;
        r_stats.batch_count = m_batches.size();
        r_stats.warnings = prepared.data->warnings;
        return true;
    }

    bool SceneRenderer::render_frame(
        GraphicsDevice& r_device,
        FrameCoordinator& r_frame_coordinator,
        const assets::CpuStaticScene& p_scene,
        bool p_has_scene,
        const std::vector<DirectionalLight>& p_lights,
        const RenderView& p_view,
        const Camera* p_camera,
        bool p_shadows_enabled,
        SceneDrawCounts& r_counts,
        std::string& r_diagnostic)
    {
        Diligent::IDeviceContext* const context = r_device.context();
        Diligent::ISwapChain* const swap_chain = r_device.swap_chain();
        if (context == nullptr || swap_chain == nullptr)
        {
            r_diagnostic = "Graphics device frame interfaces are unavailable.";
            return false;
        }
        if (p_has_scene)
        {
            const SceneGpuResources& resources = m_resource_pool.resources();
            LightingConstants lighting;
            if (!make_lighting_constants(
                    p_lights, p_view, p_camera, &m_shadow_cascades,
                    resources.environment_enabled, resources.environment_max_mip,
                    lighting, r_diagnostic) ||
                !update_lighting_constants(
                    context, resources.lighting_constants, lighting, r_diagnostic) ||
                !m_resource_pool.update_instances(context, m_instances, r_diagnostic))
                return false;
        }

        SceneDrawFrame draw_frame{
            context,
            p_has_scene ? &p_scene : nullptr,
            swap_chain->GetCurrentBackBufferRTV(),
            swap_chain->GetDepthBufferDSV(),
            &m_batches,
            &m_shadow_cascades,
            &m_transparent_draws,
            p_shadows_enabled};
        r_frame_coordinator.reset();
        const SceneGraphResources graph_resources{
            r_frame_coordinator.import_resource("Swapchain color"),
            r_frame_coordinator.import_resource("Swapchain depth"),
            r_frame_coordinator.create_resource("Directional shadow map")};
        const bool passes_registered = p_has_scene
            ? add_render_passes(
                  r_frame_coordinator, draw_frame, graph_resources,
                  r_counts, r_diagnostic)
            : add_clear_pass(
                  r_frame_coordinator, draw_frame,
                  graph_resources.color_target, r_diagnostic);
        return passes_registered &&
            r_frame_coordinator.execute(r_diagnostic);
    }

    bool SceneRenderer::capture_frame(
        GraphicsDevice& r_device,
        const std::filesystem::path& p_directory,
        std::string& r_diagnostic)
    {
        Diligent::IDeviceContext* const context = r_device.context();
        Diligent::ISwapChain* const swap_chain = r_device.swap_chain();
        const SceneGpuResources& resources = m_resource_pool.resources();
        if (context == nullptr || swap_chain == nullptr ||
            resources.shadow_map == nullptr)
        {
            r_diagnostic = "Scene capture resources are unavailable.";
            return false;
        }
        Diligent::ITextureView* const back_buffer =
            swap_chain->GetCurrentBackBufferRTV();
        if (back_buffer == nullptr)
        {
            r_diagnostic = "The swap chain has no current back buffer to capture.";
            return false;
        }
        context->SetRenderTargets(
            0, nullptr, nullptr,
            Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
        return RenderCapture::capture_shadow_and_color(
            r_device, context, resources.shadow_map,
            back_buffer->GetTexture(), p_directory, r_diagnostic);
    }

    bool SceneRenderer::add_render_passes(
        FrameCoordinator& r_frame_coordinator,
        const SceneDrawFrame& p_frame,
        const SceneGraphResources& p_resources,
        SceneDrawCounts& r_counts,
        std::string& r_diagnostic)
    {
        if (p_frame.context == nullptr || p_frame.scene == nullptr ||
            p_frame.back_buffer == nullptr || p_frame.depth_buffer == nullptr ||
            p_frame.batches == nullptr || p_frame.shadow_cascades == nullptr ||
            p_frame.transparent_draws == nullptr)
        {
            r_diagnostic = "Scene render inputs or render targets are unavailable.";
            return false;
        }
        if (p_frame.shadows_enabled)
        {
            if (p_frame.shadow_cascades->empty() ||
                p_frame.shadow_cascades->size() >
                    directional_shadow_cascade_count)
            {
                r_diagnostic =
                    "Scene preparation did not produce valid directional shadow cascades.";
                return false;
            }
            if (!r_frame_coordinator.add_pass(
                    "Directional Shadow",
                    {},
                    {p_resources.shadow_map},
                    [this, p_frame, &r_counts](std::string& r_pass_diagnostic)
                    {
                        return draw_shadow_pass(
                            p_frame, r_counts, r_pass_diagnostic);
                    },
                    r_diagnostic))
                return false;
        }

        std::vector<FrameResourceHandle> opaque_reads;
        if (p_frame.shadows_enabled)
            opaque_reads.push_back(p_resources.shadow_map);
        if (!r_frame_coordinator.add_pass(
                "Opaque",
                std::move(opaque_reads),
                {p_resources.color_target, p_resources.depth_target},
                [this, p_frame, &r_counts](std::string&)
                {
                    clear_scene_targets(p_frame);
                    draw_opaque_pass(p_frame, r_counts);
                    return true;
                },
                r_diagnostic))
            return false;

        if (!p_frame.transparent_draws->empty())
        {
            std::vector<FrameResourceHandle> transparent_reads{
                p_resources.depth_target};
            if (p_frame.shadows_enabled)
                transparent_reads.push_back(p_resources.shadow_map);
            if (!r_frame_coordinator.add_pass(
                    "Transparent",
                    std::move(transparent_reads),
                    {p_resources.color_target},
                    [this, p_frame, &r_counts](std::string&)
                    {
                        draw_transparent_pass(p_frame, r_counts);
                        return true;
                    },
                    r_diagnostic))
                return false;
        }
        return true;
    }

    bool SceneRenderer::add_clear_pass(
        FrameCoordinator& r_frame_coordinator,
        const SceneDrawFrame& p_frame,
        FrameResourceHandle p_color_target,
        std::string& r_diagnostic)
    {
        if (p_frame.context == nullptr || p_frame.back_buffer == nullptr)
        {
            r_diagnostic = "Clear pass is missing its context or color target.";
            return false;
        }
        return r_frame_coordinator.add_pass(
            "Clear", {}, {p_color_target},
            [p_frame](std::string&)
            {
                Diligent::ITextureView* back_buffer = p_frame.back_buffer;
                p_frame.context->SetRenderTargets(
                    1, &back_buffer, nullptr,
                    Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
                constexpr float clear_color[] = {0.08f, 0.12f, 0.18f, 1.0f};
                p_frame.context->ClearRenderTarget(
                    p_frame.back_buffer, clear_color,
                    Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
                return true;
            },
            r_diagnostic);
    }

    void SceneRenderer::clear_scene_targets(const SceneDrawFrame& p_frame)
    {
        Diligent::ITextureView* back_buffer = p_frame.back_buffer;
        p_frame.context->SetRenderTargets(
            1, &back_buffer, p_frame.depth_buffer,
            Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
        constexpr float clear_color[] = {0.08f, 0.12f, 0.18f, 1.0f};
        p_frame.context->ClearRenderTarget(
            p_frame.back_buffer, clear_color,
            Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
        p_frame.context->ClearDepthStencil(
            p_frame.depth_buffer, Diligent::CLEAR_DEPTH_FLAG, 1.0f, 0,
            Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    }

    bool SceneRenderer::draw_shadow_pass(
        const SceneDrawFrame& p_frame,
        SceneDrawCounts& r_counts,
        std::string& r_diagnostic)
    {
        Diligent::IDeviceContext* const context = p_frame.context;
        const SceneGpuResources& resources = m_resource_pool.resources();
        Diligent::Viewport shadow_viewport;
        shadow_viewport.TopLeftX = 0.0f;
        shadow_viewport.TopLeftY = 0.0f;
        shadow_viewport.Width =
            static_cast<float>(directional_shadow_map_resolution);
        shadow_viewport.Height =
            static_cast<float>(directional_shadow_map_resolution);
        shadow_viewport.MinDepth = 0.0f;
        shadow_viewport.MaxDepth = 1.0f;
        context->SetViewports(1, &shadow_viewport, 0, 0);

        Diligent::IBuffer* vertex_buffers[] = {
            resources.vertex_buffer, resources.instance_buffer};
        constexpr Diligent::Uint64 vertex_offsets[] = {0, 0};
        context->SetVertexBuffers(
            0, 2, vertex_buffers, vertex_offsets,
            Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION,
            Diligent::SET_VERTEX_BUFFERS_FLAG_RESET);
        context->SetIndexBuffer(
            resources.index_buffer, 0,
            Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
        context->SetPipelineState(m_shadow_pipeline);

        for (std::size_t cascade_index = 0;
             cascade_index < p_frame.shadow_cascades->size();
             ++cascade_index)
        {
            Diligent::ITextureView* const shadow_dsv =
                resources.shadow_map_dsvs[cascade_index];
            if (shadow_dsv == nullptr ||
                !update_shadow_constants(
                    context, resources.shadow_constants,
                    (*p_frame.shadow_cascades)[cascade_index], r_diagnostic))
            {
                if (r_diagnostic.empty())
                    r_diagnostic =
                        "Directional shadow cascade has no depth-stencil view.";
                return false;
            }
            context->SetRenderTargets(
                0, nullptr, shadow_dsv,
                Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
            context->ClearDepthStencil(
                shadow_dsv, Diligent::CLEAR_DEPTH_FLAG, 1.0f, 0,
                Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);

            for (const RenderBatch& batch : *p_frame.batches)
            {
                if (batch.material_index &&
                    p_frame.scene->materials[*batch.material_index].alpha_mode ==
                        assets::CpuMaterial::AlphaMode::Blend)
                    continue;
                const MaterialGpuResources& material =
                    batch.material_index
                        ? resources.materials[*batch.material_index]
                        : resources.default_material;
                context->CommitShaderResources(
                    material.shadow_binding,
                    Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
                Diligent::DrawIndexedAttribs draw;
                draw.NumIndices = batch.index_count;
                draw.IndexType = Diligent::VT_UINT32;
                draw.NumInstances = batch.instance_count;
                draw.FirstIndexLocation = batch.first_index;
                draw.BaseVertex = batch.base_vertex;
                draw.FirstInstanceLocation = batch.first_instance;
                draw.Flags = Diligent::DRAW_FLAG_VERIFY_ALL;
                context->DrawIndexed(draw);
                ++r_counts.shadow_indexed_draws;
            }
        }
        return true;
    }

    void SceneRenderer::draw_opaque_pass(
        const SceneDrawFrame& p_frame,
        SceneDrawCounts& r_counts)
    {
        Diligent::IDeviceContext* const context = p_frame.context;
        const SceneGpuResources& resources = m_resource_pool.resources();
        context->SetViewports(1, nullptr, 0, 0);
        Diligent::IBuffer* vertex_buffers[] = {
            resources.vertex_buffer, resources.instance_buffer};
        constexpr Diligent::Uint64 vertex_offsets[] = {0, 0};
        context->SetVertexBuffers(
            0, 2, vertex_buffers, vertex_offsets,
            Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION,
            Diligent::SET_VERTEX_BUFFERS_FLAG_RESET);
        context->SetIndexBuffer(
            resources.index_buffer, 0,
            Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
        context->SetPipelineState(m_scene_pipeline);
        for (const RenderBatch& batch : *p_frame.batches)
        {
            if (batch.material_index &&
                p_frame.scene->materials[*batch.material_index].alpha_mode ==
                    assets::CpuMaterial::AlphaMode::Blend)
                continue;
            const MaterialGpuResources& material =
                batch.material_index
                    ? resources.materials[*batch.material_index]
                    : resources.default_material;
            context->CommitShaderResources(
                material.binding,
                Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
            Diligent::DrawIndexedAttribs draw;
            draw.NumIndices = batch.index_count;
            draw.IndexType = Diligent::VT_UINT32;
            draw.NumInstances = batch.instance_count;
            draw.FirstIndexLocation = batch.first_index;
            draw.BaseVertex = batch.base_vertex;
            draw.FirstInstanceLocation = batch.first_instance;
            draw.Flags = Diligent::DRAW_FLAG_VERIFY_ALL;
            context->DrawIndexed(draw);
            ++r_counts.indexed_draws;
            r_counts.instances_submitted += batch.instance_count;
        }
    }

    void SceneRenderer::draw_transparent_pass(
        const SceneDrawFrame& p_frame,
        SceneDrawCounts& r_counts)
    {
        if (p_frame.transparent_draws->empty())
            return;

        Diligent::IDeviceContext* const context = p_frame.context;
        const SceneGpuResources& resources = m_resource_pool.resources();
        Diligent::ITextureView* back_buffer = p_frame.back_buffer;
        context->SetRenderTargets(
            1, &back_buffer, p_frame.depth_buffer,
            Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
        context->SetPipelineState(m_transparent_pipeline);
        for (const TransparentRenderDraw& transparent_draw :
             *p_frame.transparent_draws)
        {
            const RenderBatch& batch =
                (*p_frame.batches)[transparent_draw.batch_index];
            const MaterialGpuResources& material =
                resources.materials[*batch.material_index];
            context->CommitShaderResources(
                material.transparent_binding,
                Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
            Diligent::DrawIndexedAttribs draw;
            draw.NumIndices = batch.index_count;
            draw.IndexType = Diligent::VT_UINT32;
            draw.NumInstances = 1;
            draw.FirstIndexLocation = batch.first_index;
            draw.BaseVertex = batch.base_vertex;
            draw.FirstInstanceLocation = transparent_draw.instance_index;
            draw.Flags = Diligent::DRAW_FLAG_VERIFY_ALL;
            context->DrawIndexed(draw);
            ++r_counts.indexed_draws;
            ++r_counts.transparent_indexed_draws;
            ++r_counts.instances_submitted;
        }
    }
} // namespace Wesd::rendering
