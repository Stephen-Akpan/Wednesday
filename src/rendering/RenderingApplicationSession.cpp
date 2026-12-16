#include "wednesday/rendering/RenderingApplicationSession.hpp"

#include "wednesday/application/Project.hpp"
#include "wednesday/rendering/RenderingManager.hpp"

#include <utility>

namespace Wesd::rendering
{
    namespace
    {
        ApplicationServiceResult convert_result(const RendererResult& p_result)
        {
            std::string diagnostic = p_result.diagnostic;
            if (p_result.status != RendererStatus::Succeeded &&
                diagnostic.empty())
            {
                diagnostic =
                    "RenderingManager operation failed without a diagnostic";
            }
            return {
                p_result.status == RendererStatus::Succeeded,
                p_result.status == RendererStatus::EnvironmentUnavailable ? 77 : 1,
                std::move(diagnostic)
            };
        }

        class RenderingApplicationSession final : public RenderSession
        {
        public:
            explicit RenderingApplicationSession(
                InteractiveSceneOptions p_options)
                : m_options(std::move(p_options))
            {
            }

            ApplicationServiceResult initialize(
                const RenderFrameSnapshot& p_snapshot,
                const platform::NativeWindowHandle& p_window,
                std::uint32_t p_width,
                std::uint32_t p_height,
                scene::SceneEpoch p_scene_epoch) override
            {
                const RendererResult result = m_manager.initialize(
                    p_snapshot,
                    p_window,
                    p_width,
                    p_height,
                    m_options);
                if (result.status == RendererStatus::Succeeded)
                {
                    m_window = p_window;
                    m_scene_epoch = p_scene_epoch;
                    m_initialized = true;
                }
                return convert_result(result);
            }

            ApplicationServiceResult render_frame(
                const RenderFrameSnapshot& p_snapshot,
                std::uint32_t p_width,
                std::uint32_t p_height,
                scene::SceneEpoch p_scene_epoch) override
            {
                if (!m_initialized)
                    return { false, 1, "render session is not initialized" };

                if (!(p_scene_epoch == m_scene_epoch))
                {
                    const RendererResult shutdown_result = m_manager.shutdown();
                    if (shutdown_result.status != RendererStatus::Succeeded)
                        return convert_result(shutdown_result);
                    const RendererResult initialize_result = m_manager.initialize(
                        p_snapshot,
                        m_window,
                        p_width,
                        p_height,
                        m_options);
                    if (initialize_result.status != RendererStatus::Succeeded)
                        return convert_result(initialize_result);
                    m_scene_epoch = p_scene_epoch;
                }
                return convert_result(
                    m_manager.render_frame(p_snapshot, p_width, p_height));
            }

            ApplicationServiceResult shutdown() override
            {
                if (!m_initialized)
                    return { true, 0, {} };
                const RendererResult result = m_manager.shutdown();
                if (result.status == RendererStatus::Succeeded)
                    m_initialized = false;
                return convert_result(result);
            }

        private:
            RenderingManager m_manager;
            InteractiveSceneOptions m_options;
            platform::NativeWindowHandle m_window;
            scene::SceneEpoch m_scene_epoch;
            bool m_initialized = false;
        };
    } // namespace

    std::unique_ptr<RenderSession> create_application_render_session(
        const ProjectConfig& p_config,
        std::string& r_diagnostic)
    {
        InteractiveSceneOptions options;
        if (p_config.renderer_backend)
        {
            if (*p_config.renderer_backend == "d3d12")
                options.backend = RendererBackend::D3D12;
            else if (*p_config.renderer_backend == "vulkan")
                options.backend = RendererBackend::Vulkan;
            else
            {
                r_diagnostic =
                    "project selected an unsupported renderer backend";
                return {};
            }
        }
        if (p_config.renderer_vsync)
            options.vsync = *p_config.renderer_vsync;

        return std::make_unique<RenderingApplicationSession>(
            std::move(options));
    }
} // namespace Wesd::rendering
