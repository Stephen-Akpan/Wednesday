#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define GLFW_EXPOSE_NATIVE_WIN32
#elif defined(__linux__)
#define GLFW_EXPOSE_NATIVE_X11
#endif

#include "GlfwWindow.hpp"

#include <GLFW/glfw3.h>
#include <GLFW/glfw3native.h>

#include <memory>
#include <string>
#include <utility>

namespace Wesd::platform
{
    namespace
    {
        class GlfwLifetime final
        {
        public:
            ~GlfwLifetime()
            {
                if (m_initialized)
                    glfwTerminate();
            }

            bool initialize(std::string& r_diagnostic)
            {
                if (glfwInit() == GLFW_TRUE)
                {
                    m_initialized = true;
                    return true;
                }

                const char* description = nullptr;
                const int code = glfwGetError(&description);
                r_diagnostic = "GLFW initialization failed";
                if (description != nullptr)
                    r_diagnostic += ": " + std::string(description);
                else if (code != GLFW_NO_ERROR)
                    r_diagnostic += " (error " + std::to_string(code) + ")";
                return false;
            }

        private:
            bool m_initialized = false;
        };

        struct WindowDeleter
        {
            void operator()(GLFWwindow* p_window) const
            {
                if (p_window != nullptr)
                    glfwDestroyWindow(p_window);
            }
        };
    } // namespace

    class GlfwWindow::Impl final
    {
    public:
        GlfwLifetime lifetime;
        std::unique_ptr<GLFWwindow, WindowDeleter> window;
    };

    GlfwWindow::GlfwWindow() = default;

    GlfwWindow::~GlfwWindow() = default;

    GlfwWindow::GlfwWindow(GlfwWindow&&) noexcept = default;

    GlfwWindow& GlfwWindow::operator=(GlfwWindow&&) noexcept = default;

    bool GlfwWindow::initialize(
        std::uint32_t p_width,
        std::uint32_t p_height,
        const std::string& p_title,
        std::string& r_diagnostic)
    {
        if (m_impl)
        {
            r_diagnostic = "GLFW window is already initialized.";
            return false;
        }

        auto impl = std::make_unique<Impl>();
        if (!impl->lifetime.initialize(r_diagnostic))
            return false;

        glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
        impl->window.reset(glfwCreateWindow(
            static_cast<int>(p_width), static_cast<int>(p_height),
            p_title.c_str(), nullptr, nullptr));
        if (!impl->window)
        {
            const char* description = nullptr;
            const int code = glfwGetError(&description);
            r_diagnostic = "GLFW window creation failed";
            if (description != nullptr)
                r_diagnostic += ": " + std::string(description);
            else if (code != GLFW_NO_ERROR)
                r_diagnostic += " (error " + std::to_string(code) + ")";
            return false;
        }
        m_impl = std::move(impl);
        return true;
    }

    NativeWindowHandle GlfwWindow::native_handle() const
    {
        if (!m_impl || !m_impl->window)
            return {};

        NativeWindowHandle handle;
#if defined(_WIN32)
        handle.window = glfwGetWin32Window(m_impl->window.get());
#elif defined(__linux__)
        handle.display = glfwGetX11Display();
        handle.window = glfwGetX11Window(m_impl->window.get());
#endif
        return handle;
    }

    void* GlfwWindow::glfw_handle() const
    {
        return m_impl && m_impl->window ? m_impl->window.get() : nullptr;
    }

    void GlfwWindow::poll_events() const
    {
        glfwPollEvents();
    }

    bool GlfwWindow::should_close() const
    {
        return !m_impl || !m_impl->window ||
            glfwWindowShouldClose(m_impl->window.get()) == GLFW_TRUE;
    }

    void GlfwWindow::request_close() const
    {
        if (m_impl && m_impl->window)
            glfwSetWindowShouldClose(m_impl->window.get(), GLFW_TRUE);
    }

    void GlfwWindow::framebuffer_size(int& r_width, int& r_height) const
    {
        glfwGetFramebufferSize(m_impl->window.get(), &r_width, &r_height);
    }

    void GlfwWindow::set_size(
        std::uint32_t p_width, std::uint32_t p_height) const
    {
        glfwSetWindowSize(
            m_impl->window.get(), static_cast<int>(p_width),
            static_cast<int>(p_height));
    }

    void GlfwWindow::wait_events(double p_timeout_seconds) const
    {
        glfwWaitEventsTimeout(p_timeout_seconds);
    }

    void GlfwWindow::set_cursor_captured(bool p_captured) const
    {
        glfwSetInputMode(
            m_impl->window.get(), GLFW_CURSOR,
            p_captured ? GLFW_CURSOR_DISABLED : GLFW_CURSOR_NORMAL);
    }

} // namespace Wesd::platform
