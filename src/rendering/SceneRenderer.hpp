#pragma once

#include "wednesday/assets/AssetPipeline.hpp"
#include "wednesday/rendering/PerformanceMetrics.hpp"
#include "wednesday/rendering/RenderSceneData.hpp"
#include "FrameCoordinator.hpp"
#include "GpuTimestampProfiler.hpp"
#include "SceneResourcePool.hpp"

#include "Common/interface/RefCntAutoPtr.hpp"
#include "Graphics/GraphicsEngine/interface/DeviceContext.h"
#include "Graphics/GraphicsEngine/interface/PipelineState.h"
#include "Graphics/GraphicsEngine/interface/RenderDevice.h"
#include "Graphics/GraphicsEngine/interface/SwapChain.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace Wesd::rendering
{
    class Camera;

    struct SceneDrawFrame
    {
        Diligent::IDeviceContext* context = nullptr;
        const assets::CpuStaticScene* scene = nullptr;
        Diligent::ITextureView* back_buffer = nullptr;
        Diligent::ITextureView* depth_buffer = nullptr;
        Diligent::ITextureView* shadow_map_srv = nullptr;
        std::array<Diligent::ITextureView*,
                   directional_shadow_cascade_count> shadow_map_dsvs{};
        const std::vector<RenderBatch>* batches = nullptr;
        const std::vector<RenderShadowCascade>* shadow_cascades = nullptr;
        const std::vector<TransparentRenderDraw>* transparent_draws = nullptr;
        bool shadows_enabled = false;
        bool collect_cpu_timings = false;
        GpuTimestampProfiler* gpu_profiler = nullptr;
        GpuFrameToken gpu_frame_token;
        CpuPassTimings* pass_timings = nullptr;
    };

    struct SceneDrawCounts
    {
        std::size_t indexed_draws = 0;
        std::size_t transparent_indexed_draws = 0;
        std::size_t shadow_indexed_draws = 0;
        std::size_t instances_submitted = 0;
        CpuPassTimings pass_timings;
    };

    struct SceneRendererStats
    {
        std::size_t batch_count = 0;
        std::uint64_t geometry_upload_bytes = 0;
        std::uint64_t texture_upload_bytes = 0;
        std::vector<std::string> warnings;
    };

    struct SceneGraphResources
    {
        FrameResourceHandle color_target;
        FrameResourceHandle depth_target;
        FrameResourceHandle shadow_map;
    };

    class SceneRenderer final
    {
    public:
        bool initialize(
            GraphicsDevice& r_device,
            std::string& r_diagnostic);
        bool initialize_scene(
            GraphicsDevice& r_device,
            const assets::CpuStaticScene& p_scene,
            float p_aspect_ratio,
            const RenderView& p_view,
            const Camera* p_camera,
            std::optional<math::Vector3> p_shadow_direction,
            const std::optional<std::filesystem::path>& p_environment_map_path,
            SceneRendererStats& r_stats,
            std::string& r_diagnostic);
        bool update_scene(
            const assets::CpuStaticScene& p_scene,
            float p_aspect_ratio,
            const RenderView& p_view,
            const Camera* p_camera,
            std::optional<math::Vector3> p_shadow_direction,
            SceneRendererStats& r_stats,
            std::string& r_diagnostic);
        bool render_frame(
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
            std::string& r_diagnostic);
        bool capture_frame(
            GraphicsDevice& r_device,
            const FrameCoordinator& p_frame_coordinator,
            const std::filesystem::path& p_directory,
            std::string& r_diagnostic);
        std::size_t batch_count() const noexcept { return m_batches.size(); }
        std::uint64_t instance_upload_bytes() const noexcept
        {
            return m_instances.size() * sizeof(RenderInstance);
        }

    private:
        bool add_render_passes(
            FrameCoordinator& r_frame_coordinator,
            const SceneDrawFrame& p_frame,
            const SceneGraphResources& p_resources,
            SceneDrawCounts& r_counts,
            std::string& r_diagnostic);
        bool add_clear_pass(
            FrameCoordinator& r_frame_coordinator,
            const SceneDrawFrame& p_frame,
            FrameResourceHandle p_color_target,
            std::string& r_diagnostic);
        void clear_scene_targets(const SceneDrawFrame& p_frame);
        bool draw_shadow_pass(
            const SceneDrawFrame& p_frame,
            SceneDrawCounts& r_counts,
            std::string& r_diagnostic);
        void draw_opaque_pass(
            const SceneDrawFrame& p_frame,
            SceneDrawCounts& r_counts);
        void draw_transparent_pass(
            const SceneDrawFrame& p_frame,
            SceneDrawCounts& r_counts);

        Diligent::RefCntAutoPtr<Diligent::IPipelineState> m_scene_pipeline;
        Diligent::RefCntAutoPtr<Diligent::IPipelineState> m_transparent_pipeline;
        Diligent::RefCntAutoPtr<Diligent::IPipelineState> m_shadow_pipeline;
        SceneResourcePool m_resource_pool;
        std::vector<RenderBatch> m_batches;
        std::vector<RenderInstance> m_instances;
        std::vector<RenderShadowCascade> m_shadow_cascades;
        std::vector<TransparentRenderDraw> m_transparent_draws;
        FrameResourceHandle m_last_shadow_map;
    };
} // namespace Wesd::rendering
