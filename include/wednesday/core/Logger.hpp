#pragma once

#include <iosfwd>
#include <mutex>
#include <string_view>

namespace wednesday
{
    enum class LogLevel
    {
        Info,
        Warning,
        Error
    };

    class Logger
    {
    public:
        explicit Logger(std::ostream& p_output);

        void write(LogLevel p_level, std::string_view p_message);

    private:
        std::ostream& m_output;
        std::mutex m_mutex;
    };
}
