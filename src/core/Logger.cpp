#include "wednesday/core/Logger.hpp"

#include <ostream>

namespace wednesday
{
    namespace
    {
        const char* level_name(LogLevel p_level)
        {
            switch (p_level)
            {
            case LogLevel::Info: return "INFO";
            case LogLevel::Warning: return "WARN";
            case LogLevel::Error: return "ERROR";
            }
            return "UNKNOWN";
        }
    }

    Logger::Logger(std::ostream& p_output) : m_output(p_output)
    {
    }

    void Logger::write(LogLevel p_level, std::string_view p_message)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_output << '[' << level_name(p_level) << "] " << p_message << '\n';
        m_output.flush();
    }
}
