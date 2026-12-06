#pragma once

#include <stdexcept>
#include <string>

namespace wednesday::tests
{
    inline void require(bool p_condition, const char* p_message)
    {
        if (!p_condition)
            throw std::runtime_error(p_message);
    }

    inline void require(bool p_condition, const std::string& p_message)
    {
        if (!p_condition)
            throw std::runtime_error(p_message);
    }
}
