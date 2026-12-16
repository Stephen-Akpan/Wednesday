#pragma once

#include "wednesday/application/RenderSession.hpp"

namespace Wesd::rendering
{
    std::unique_ptr<RenderSession> create_application_render_session(
        const ProjectConfig& p_config,
        std::string& r_diagnostic);
} // namespace Wesd::rendering
