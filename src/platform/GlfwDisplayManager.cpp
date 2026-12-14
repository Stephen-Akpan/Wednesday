#include "wednesday/platform/GlfwDisplayManager.hpp"

#include "wednesday/application/Project.hpp"
#include "GlfwInputAdapter.hpp"
#include "GlfwWindow.hpp"

namespace Wesd::platform
{
    namespace
    {
        class GlfwDisplayManager final : public Wesd::DisplayManager
        {
        public:
            bool initialize(
                const ProjectConfig& p_configuration,
                InputBus& r_input_bus,
                std::string& r_diagnostic)
            {
                if (!m_window.initialize(
                        p_configuration.window_width,
                        p_configuration.window_height,
                        p_configuration.title, r_diagnostic))
                    return false;
                if (!m_input_adapter.attach(
                        m_window.glfw_handle(), r_input_bus))
                {
                    r_diagnostic = "Failed to attach the GLFW input adapter.";
                    return false;
                }
                return true;
            }

            void poll_events() override { m_window.poll_events(); }
            bool should_close() const override { return m_window.should_close(); }
            void request_close() override { m_window.request_close(); }
            NativeWindowHandle native_window_handle() const override
            {
                return m_window.native_handle();
            }
            void framebuffer_size(int& r_width, int& r_height) const override
            {
                m_window.framebuffer_size(r_width, r_height);
            }
            void set_size(std::uint32_t p_width, std::uint32_t p_height) override
            {
                m_window.set_size(p_width, p_height);
            }
            void wait_events(double p_timeout_seconds) override
            {
                m_window.wait_events(p_timeout_seconds);
            }
            void set_cursor_captured(bool p_captured) override
            {
                m_window.set_cursor_captured(p_captured);
            }

        private:
            GlfwWindow m_window;
            GlfwInputAdapter m_input_adapter;
        };
    } // namespace

    std::unique_ptr<Wesd::DisplayManager> create_glfw_display_manager(
        const ProjectConfig& p_configuration,
        InputBus& r_input_bus,
        std::string& r_diagnostic)
    {
        auto display = std::make_unique<GlfwDisplayManager>();
        if (!display->initialize(p_configuration, r_input_bus, r_diagnostic))
            return nullptr;
        return display;
    }
} // namespace Wesd::platform
