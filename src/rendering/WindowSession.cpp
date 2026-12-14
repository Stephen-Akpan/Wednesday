#include "WindowSession.hpp"

namespace Wesd::rendering
{
    bool WindowSession::initialize(
        std::uint32_t p_width,
        std::uint32_t p_height,
        const std::string& p_title,
        InputBus& p_input_bus,
        std::string& r_diagnostic)
    {
        if (!m_window.initialize(p_width, p_height, p_title, r_diagnostic))
            return false;
        if (!m_input_adapter.attach(m_window.glfw_handle(), p_input_bus))
        {
            r_diagnostic = "Failed to attach the GLFW input adapter.";
            return false;
        }
        m_input_bus = &p_input_bus;
        return true;
    }

    bool WindowSession::begin_frame()
    {
        m_window.poll_events();
        if (m_input_bus != nullptr)
        {
            m_input_bus->dispatch_pending();
            if (m_input_bus->is_key_down(KeyCode::Escape))
                m_window.request_close();
        }
        return !m_window.should_close();
    }

    void WindowSession::request_close() const
    {
        m_window.request_close();
    }

    bool WindowSession::should_close() const
    {
        return m_window.should_close();
    }

    platform::NativeWindowHandle WindowSession::native_handle() const
    {
        return m_window.native_handle();
    }

    void* WindowSession::glfw_handle() const
    {
        return m_window.glfw_handle();
    }

    void WindowSession::framebuffer_size(int& r_width, int& r_height) const
    {
        m_window.framebuffer_size(r_width, r_height);
    }

    void WindowSession::set_size(
        std::uint32_t p_width,
        std::uint32_t p_height) const
    {
        m_window.set_size(p_width, p_height);
    }

    void WindowSession::wait_events(double p_timeout_seconds) const
    {
        m_window.wait_events(p_timeout_seconds);
    }

    void WindowSession::set_cursor_captured(bool p_captured) const
    {
        m_window.set_cursor_captured(p_captured);
    }
} // namespace Wesd::rendering
