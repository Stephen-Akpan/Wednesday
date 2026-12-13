#pragma once

#include "wednesday/core/input/InputBus.hpp"

namespace Wesd::platform
{
    class GlfwInputAdapter final
    {
    public:
        GlfwInputAdapter() = default;
        ~GlfwInputAdapter();

        GlfwInputAdapter(const GlfwInputAdapter&) = delete;
        GlfwInputAdapter& operator=(const GlfwInputAdapter&) = delete;
        GlfwInputAdapter(GlfwInputAdapter&&) = delete;
        GlfwInputAdapter& operator=(GlfwInputAdapter&&) = delete;

        bool attach(void* p_glfw_window, InputBus& r_input_bus);

    private:
        void* m_glfw_window = nullptr;
    };
} // namespace Wesd::platform
