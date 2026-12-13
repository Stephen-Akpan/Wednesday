#pragma once

#include <cstdint>
#include <memory>
#include <string>

namespace Wesd::platform
{
    struct NativeWindowHandle
    {
#if defined(_WIN32)
        void* window = nullptr;
#elif defined(__linux__)
        void* display = nullptr;
        unsigned long window = 0;
#endif
    };

    class GlfwWindow final
    {
    public:
        GlfwWindow();
        ~GlfwWindow();

        GlfwWindow(const GlfwWindow&) = delete;
        GlfwWindow& operator=(const GlfwWindow&) = delete;
        GlfwWindow(GlfwWindow&&) noexcept;
        GlfwWindow& operator=(GlfwWindow&&) noexcept;

        bool initialize(
            std::uint32_t p_width,
            std::uint32_t p_height,
            const std::string& p_title,
            std::string& r_diagnostic);

        NativeWindowHandle native_handle() const;
        void* glfw_handle() const;
        void poll_events() const;
        bool should_close() const;
        void request_close() const;
        void framebuffer_size(int& r_width, int& r_height) const;
        void set_size(std::uint32_t p_width, std::uint32_t p_height) const;
        void wait_events(double p_timeout_seconds) const;
        void set_cursor_captured(bool p_captured) const;

    private:
        class Impl;
        std::unique_ptr<Impl> m_impl;
    };

} // namespace Wesd::platform
