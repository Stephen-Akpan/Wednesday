#pragma once

#include "wednesday/core/input/InputBus.hpp"
#include "platform/GlfwInputAdapter.hpp"
#include "platform/GlfwWindow.hpp"

#include <cstdint>
#include <string>

namespace Wesd::rendering
{
    class WindowSession final
    {
    public:
        bool initialize(
            std::uint32_t p_width,
            std::uint32_t p_height,
            const std::string& p_title,
            InputBus& p_input_bus,
            std::string& r_diagnostic);

        bool begin_frame();
        void request_close() const;
        bool should_close() const;
        platform::NativeWindowHandle native_handle() const;
        void* glfw_handle() const;
        void framebuffer_size(int& r_width, int& r_height) const;
        void set_size(std::uint32_t p_width, std::uint32_t p_height) const;
        void wait_events(double p_timeout_seconds) const;
        void set_cursor_captured(bool p_captured) const;

    private:
        platform::GlfwWindow m_window;
        platform::GlfwInputAdapter m_input_adapter;
        InputBus* m_input_bus = nullptr;
    };
} // namespace Wesd::rendering
