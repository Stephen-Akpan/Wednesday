#include "SceneRenderer.hpp"
#include "RenderCapture.hpp"
#include "wednesday/rendering/Camera.hpp"
#include "ScenePipeline.hpp"
#include "GraphicsDevice.hpp"

#include "Graphics/GraphicsTools/interface/MapHelper.hpp"

#include <chrono>

namespace Wesd::rendering
{
    namespace
    {
        template <typename Callback>
        bool run_profiled_pass(
            const SceneDrawFrame& p_frame,
            RenderTimingScope p_scope,
            Callback&& p_callback)
        {
            const auto start = p_frame.collect_cpu_timings
                ? std::chrono::steady_clock::now()
                : std::chrono::steady_clock::time_point{};
            if (p_frame.gpu_profiler != nullptr)
                p_frame.gpu_profiler->begin_scope(
                    p_frame.context, p_frame.gpu_frame_token, p_scope);

            const bool succeeded = p_callback();

            if (p_frame.gpu_profiler != nullptr)
                p_frame.gpu_profiler->end_scope(
                    p_frame.context, p_frame.gpu_frame_token, p_scope);
            if (p_frame.collect_cpu_timings && p_frame.pass_timings != nullptr)
            {
                const std::size_t index = static_cast<std::size_t>(p_scope);
                p_frame.pass_timings->microseconds[index] =
                    static_cast<std::uint64_t>(
                        std::chrono::duration_cast<std::chrono::microseconds>(
                            std::chrono::steady_clock::now() - start).count());
                p_frame.pass_timings->executed[index] = true;
            }
            return succeeded;
        }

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
                m_shadow_pipeline, p_scene, *prepared.data,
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
        bool p_collect_cpu_timings,
        GpuTimestampProfiler* p_gpu_profiler,
        GpuFrameToken p_gpu_frame_token,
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
                    context, resources.lighting_constants, lighting, r_diagnostic))
                return false;
            // Diligent discards dynamic buffer contents at the end of every frame.
            if (!m_resource_pool.update_instances(context, m_instances, r_diagnostic))
                return false;
        }

        Diligent::ITextureView* const back_buffer =
            swap_chain->GetCurrentBackBufferRTV();
        Diligent::ITextureView* const depth_buffer =
            swap_chain->GetDepthBufferDSV();
        if (back_buffer == nullptr || depth_buffer == nullptr)
        {
            r_diagnostic = "Swap chain render-target views are unavailable.";
            return false;
        }

        r_frame_coordinator.reset();
        const Diligent::SwapChainDesc& swap_chain_description =
            swap_chain->GetDesc();
        const SceneGraphResources graph_resources{
            r_frame_coordinator.import_texture(
                "Swapchain color", back_buffer->GetTexture(), back_buffer, nullptr),
            r_frame_coordinator.import_texture(
                "Swapchain depth", depth_buffer->GetTexture(), nullptr, depth_buffer),
            {}};
        Diligent::TextureDesc shadow_description;
        shadow_description.Type = Diligent::RESOURCE_DIM_TEX_2D_ARRAY;
        shadow_description.ArraySize =
            static_cast<Diligent::Uint32>(directional_shadow_cascade_count);
        shadow_description.Width = directional_shadow_map_resolution;
        shadow_description.Height = directional_shadow_map_resolution;
        shadow_description.Format = Diligent::TEX_FORMAT_D32_FLOAT;
        shadow_description.BindFlags =
            Diligent::BIND_DEPTH_STENCIL | Diligent::BIND_SHADER_RESOURCE;
        SceneGraphResources resources = graph_resources;
        resources.shadow_map = r_frame_coordinator.create_transient_texture(
            "Directional shadow map", shadow_description);
        m_last_shadow_map = resources.shadow_map;
        const SceneDrawFrame draw_frame{
            context,
            p_has_scene ? &p_scene : nullptr,
            nullptr,
            nullptr,
            nullptr,
            {},
            &m_batches,
            &m_shadow_cascades,
            &m_transparent_draws,
            p_shadows_enabled,
            p_collect_cpu_timings,
            p_gpu_profiler,
            p_gpu_frame_token,
            &r_counts.pass_timings};
        const bool passes_registered = p_has_scene
            ? add_render_passes(
                  r_frame_coordinator, draw_frame, resources,
                  r_counts, r_diagnostic)
            : add_clear_pass(
                  r_frame_coordinator, draw_frame,
                  resources.color_target, r_diagnostic);
        if (!passes_registered)
            return false;

        const auto graph_start = p_collect_cpu_timings
            ? std::chrono::steady_clock::now()
            : std::chrono::steady_clock::time_point{};
        if (p_gpu_profiler != nullptr)
            p_gpu_profiler->begin_scope(
                context, p_gpu_frame_token, RenderTimingScope::FrameGraph);
        const bool succeeded = r_frame_coordinator.execute(
            r_device, swap_chain_description.Width,
            swap_chain_description.Height, r_diagnostic);
        if (p_gpu_profiler != nullptr)
            p_gpu_profiler->end_scope(
                context, p_gpu_frame_token, RenderTimingScope::FrameGraph);
        if (p_collect_cpu_timings)
        {
            const std::size_t index =
                static_cast<std::size_t>(RenderTimingScope::FrameGraph);
            r_counts.pass_timings.microseconds[index] =
                static_cast<std::uint64_t>(
                    std::chrono::duration_cast<std::chrono::microseconds>(
                        std::chrono::steady_clock::now() - graph_start).count());
            r_counts.pass_timings.executed[index] = true;
        }
        return succeeded;
    }

    bool SceneRenderer::capture_frame(
        GraphicsDevice& r_device,
        const FrameCoordinator& p_frame_coordinator,
        const std::filesystem::path& p_directory,
        std::string& r_diagnostic)
    {
        Diligent::IDeviceContext* const context = r_device.context();
        Diligent::ISwapChain* const swap_chain = r_device.swap_chain();
        Diligent::ITexture* const shadow_map =
            p_frame_coordinator.texture(m_last_shadow_map);
        if (context == nullptr || swap_chain == nullptr ||
            shadow_map == nullptr)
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
            r_device, context, shadow_map,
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
                    {{p_resources.shadow_map, FrameResourceAccess::DepthWrite}},
                    [this, p_frame, p_resources, &r_counts](
                        const PassExecutionContext& p_context,
                        std::string& r_pass_diagnostic)
                    {
                        return run_profiled_pass(
                            p_frame, RenderTimingScope::Shadow,
                            [&]
                            {
                                SceneDrawFrame frame = p_frame;
                                for (std::size_t cascade = 0;
                                     cascade < frame.shadow_map_dsvs.size();
                                     ++cascade)
                                {
                                    frame.shadow_map_dsvs[cascade] =
                                        p_context.view(
                                            p_resources.shadow_map,
                                            Diligent::TEXTURE_VIEW_DEPTH_STENCIL,
                                            static_cast<std::uint32_t>(cascade));
                                }
                                return draw_shadow_pass(
                                    frame, r_counts, r_pass_diagnostic);
                            });
                    },
                    r_diagnostic))
                return false;
        }

        std::vector<FrameResourceUse> opaque_uses{
            {p_resources.color_target, FrameResourceAccess::RenderTarget},
            {p_resources.depth_target, FrameResourceAccess::DepthWrite}};
        if (p_frame.shadows_enabled)
            opaque_uses.push_back(
                {p_resources.shadow_map, FrameResourceAccess::ShaderRead});
        if (!r_frame_coordinator.add_pass(
                "Opaque",
                std::move(opaque_uses),
                [this, p_frame, p_resources, &r_counts](
                    const PassExecutionContext& p_context,
                    std::string& r_pass_diagnostic)
                {
                    return run_profiled_pass(
                        p_frame, RenderTimingScope::Opaque,
                        [&]
                        {
                            SceneDrawFrame frame = p_frame;
                            frame.back_buffer = p_context.view(
                                p_resources.color_target,
                                Diligent::TEXTURE_VIEW_RENDER_TARGET);
                            frame.depth_buffer = p_context.view(
                                p_resources.depth_target,
                                Diligent::TEXTURE_VIEW_DEPTH_STENCIL);
                            if (p_frame.shadows_enabled)
                            {
                                frame.shadow_map_srv = p_context.view(
                                    p_resources.shadow_map,
                                    Diligent::TEXTURE_VIEW_SHADER_RESOURCE);
                                if (!m_resource_pool.bind_shadow_map(
                                        frame.shadow_map_srv,
                                        r_pass_diagnostic))
                                    return false;
                            }
                            clear_scene_targets(frame);
                            draw_opaque_pass(frame, r_counts);
                            return true;
                        });
                },
                r_diagnostic))
            return false;

        if (!p_frame.transparent_draws->empty())
        {
            std::vector<FrameResourceUse> transparent_uses{
                {p_resources.color_target, FrameResourceAccess::RenderTarget},
                {p_resources.depth_target, FrameResourceAccess::DepthWrite}};
            if (p_frame.shadows_enabled)
                transparent_uses.push_back(
                    {p_resources.shadow_map, FrameResourceAccess::ShaderRead});
            if (!r_frame_coordinator.add_pass(
                    "Transparent",
                    std::move(transparent_uses),
                    [this, p_frame, p_resources, &r_counts](
                        const PassExecutionContext& p_context,
                        std::string& r_pass_diagnostic)
                    {
                        return run_profiled_pass(
                            p_frame, RenderTimingScope::Transparent,
                            [&]
                            {
                                SceneDrawFrame frame = p_frame;
                                frame.back_buffer = p_context.view(
                                    p_resources.color_target,
                                    Diligent::TEXTURE_VIEW_RENDER_TARGET);
                                frame.depth_buffer = p_context.view(
                                    p_resources.depth_target,
                                    Diligent::TEXTURE_VIEW_DEPTH_STENCIL);
                                if (p_frame.shadows_enabled)
                                {
                                    frame.shadow_map_srv = p_context.view(
                                        p_resources.shadow_map,
                                        Diligent::TEXTURE_VIEW_SHADER_RESOURCE);
                                    if (!m_resource_pool.bind_shadow_map(
                                            frame.shadow_map_srv,
                                            r_pass_diagnostic))
                                        return false;
                                }
                                draw_transparent_pass(frame, r_counts);
                                return true;
                            });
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
        if (p_frame.context == nullptr)
        {
            r_diagnostic = "Clear pass is missing its context or color target.";
            return false;
        }
        return r_frame_coordinator.add_pass(
            "Clear",
            {{p_color_target, FrameResourceAccess::RenderTarget}},
            [p_frame, p_color_target](
                const PassExecutionContext& p_context, std::string&)
            {
                Diligent::ITextureView* back_buffer = p_context.view(
                    p_color_target, Diligent::TEXTURE_VIEW_RENDER_TARGET);
                if (back_buffer == nullptr)
                    return false;
                return run_profiled_pass(
                    p_frame, RenderTimingScope::Clear,
                    [&]
                    {
                        p_frame.context->SetRenderTargets(
                            1, &back_buffer, nullptr,
                            Diligent::RESOURCE_STATE_TRANSITION_MODE_NONE);
                        constexpr float clear_color[] = {0.08f, 0.12f, 0.18f, 1.0f};
                        p_frame.context->ClearRenderTarget(
                            back_buffer, clear_color,
                            Diligent::RESOURCE_STATE_TRANSITION_MODE_NONE);
                        return true;
                    });
            },
            r_diagnostic);
    }

    void SceneRenderer::clear_scene_targets(const SceneDrawFrame& p_frame)
    {
        Diligent::ITextureView* back_buffer = p_frame.back_buffer;
        if (back_buffer == nullptr || p_frame.depth_buffer == nullptr)
            return;
        p_frame.context->SetRenderTargets(
            1, &back_buffer, p_frame.depth_buffer,
            Diligent::RESOURCE_STATE_TRANSITION_MODE_NONE);
        constexpr float clear_color[] = {0.08f, 0.12f, 0.18f, 1.0f};
        p_frame.context->ClearRenderTarget(
            p_frame.back_buffer, clear_color,
            Diligent::RESOURCE_STATE_TRANSITION_MODE_NONE);
        p_frame.context->ClearDepthStencil(
            p_frame.depth_buffer, Diligent::CLEAR_DEPTH_FLAG, 1.0f, 0,
            Diligent::RESOURCE_STATE_TRANSITION_MODE_NONE);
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
                p_frame.shadow_map_dsvs[cascade_index];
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
                Diligent::RESOURCE_STATE_TRANSITION_MODE_NONE);
            context->ClearDepthStencil(
                shadow_dsv, Diligent::CLEAR_DEPTH_FLAG, 1.0f, 0,
                Diligent::RESOURCE_STATE_TRANSITION_MODE_NONE);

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
        if (back_buffer == nullptr || p_frame.depth_buffer == nullptr)
            return;
        context->SetRenderTargets(
            1, &back_buffer, p_frame.depth_buffer,
            Diligent::RESOURCE_STATE_TRANSITION_MODE_NONE);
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
