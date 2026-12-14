#pragma once

#include "wednesday/core/input/InputBus.hpp"
#include "wednesday/rendering/Camera.hpp"
#include "wednesday/rendering/RenderSceneData.hpp"
#include "wednesday/rendering/RenderWorld.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace Wesd::assets
{
    struct CpuStaticScene;
}

namespace Wesd::rendering
{
    enum class RendererBackend
    {
        D3D12,
        Vulkan
    };

    enum class RendererStatus
    {
        Failed,
        EnvironmentUnavailable,
        Succeeded
    };

    struct InteractiveSceneOptions
    {
        RendererBackend backend = RendererBackend::D3D12;
        std::uint32_t width = 1280;
        std::uint32_t height = 720;
        std::optional<std::size_t> frame_limit;
        std::optional<Camera> camera;
        bool vsync = true;
        std::string window_title = "Wednesday Application";
        std::vector<DirectionalLight> directional_lights{DirectionalLight{}};
        std::optional<std::filesystem::path> shadow_capture_directory;
        std::optional<std::filesystem::path> environment_map_path;
    };

    struct RendererResult
    {
        RendererStatus status = RendererStatus::Failed;
        std::size_t frames_rendered = 0;
        std::size_t indexed_draws = 0;
        std::size_t transparent_indexed_draws = 0;
        std::size_t shadow_indexed_draws = 0;
        std::size_t instances_submitted = 0;
        std::string diagnostic;
        std::vector<std::string> warnings;
    };

    struct RendererFrameBeginResult
    {
        RendererStatus status = RendererStatus::Failed;
        bool should_render = false;
        std::string diagnostic;
    };

    class RenderingManager final
    {
    public:
        RenderingManager();
        ~RenderingManager();

        RenderingManager(const RenderingManager&) = delete;
        RenderingManager& operator=(const RenderingManager&) = delete;

        RendererResult initialize(
            const RenderFrameSnapshot& p_initial_snapshot,
            InputBus& p_input_bus,
            const InteractiveSceneOptions& p_options);
        RendererFrameBeginResult begin_frame();
        void set_cursor_captured(bool p_captured);
        RendererResult render_frame(const RenderFrameSnapshot& p_snapshot);
        RendererResult shutdown();

    private:
        friend class RendererTestRunner;

        void enable_test_metrics();
        bool test_set_window_size(std::uint32_t p_width, std::uint32_t p_height);
        bool test_window_should_close() const;
        void test_wait_events(double p_timeout_seconds) const;
        bool test_swap_chain_size(std::uint32_t& r_width, std::uint32_t& r_height) const;
        std::size_t test_batch_count() const;
        std::uint64_t test_instance_upload_bytes() const;
        std::uint64_t test_scene_preparation_microseconds() const;
        std::uint64_t test_cpu_submission_microseconds() const;
        std::uint64_t test_geometry_upload_bytes() const;
        std::uint64_t test_texture_upload_bytes() const;

        class Impl;
        std::unique_ptr<Impl> m_impl;
    };
} // namespace Wesd::rendering
