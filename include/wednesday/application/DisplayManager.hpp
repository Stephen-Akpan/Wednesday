#pragma once

#include "wednesday/core/input/InputBus.hpp"
#include "wednesday/platform/NativeWindowHandle.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace Wesd
{
    struct ProjectConfig;

    class DisplayManager
    {
    public:
        virtual ~DisplayManager() = default;

        virtual void poll_events() = 0;
        virtual bool should_close() const = 0;
        virtual void request_close() = 0;
        virtual platform::NativeWindowHandle native_window_handle() const = 0;
        virtual void framebuffer_size(int& r_width, int& r_height) const = 0;
        virtual void set_size(std::uint32_t p_width, std::uint32_t p_height) = 0;
        virtual void wait_events(double p_timeout_seconds) = 0;
        virtual void set_cursor_captured(bool p_captured) = 0;
    };

    using DisplayManagerFactory = std::function<std::unique_ptr<DisplayManager>(
        const ProjectConfig&, InputBus&, std::string&)>;
} // namespace Wesd
