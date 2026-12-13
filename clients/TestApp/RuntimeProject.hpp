#pragma once

#include "wednesday/application/ApplicationHost.hpp"

#include <memory>
#include <stdexcept>

class RuntimeProjectError final : public std::runtime_error
{
public:
    RuntimeProjectError(int p_exit_code, std::string p_message);
    int exit_code() const noexcept;

private:
    int m_exit_code;
};

std::unique_ptr<Wesd::Project> create_project(Wesd::ProjectContext& p_context);
