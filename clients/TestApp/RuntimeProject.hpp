#pragma once

#include "wednesday/application/ApplicationHost.hpp"

#include <memory>

std::unique_ptr<Wesd::Project> create_project(Wesd::ProjectContext& p_context);
