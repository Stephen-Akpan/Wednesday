#pragma once

#include "wednesday/application/DisplayManager.hpp"

namespace Wesd::platform
{
    std::unique_ptr<DisplayManager> create_glfw_display_manager(
        const ProjectConfig& p_configuration,
        InputBus& r_input_bus,
        std::string& r_diagnostic);
} // namespace Wesd::platform
