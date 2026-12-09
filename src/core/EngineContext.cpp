#include "wednesday/core/EngineContext.hpp"

#include <stdexcept>

namespace Wesd
{
    EngineContext::EngineContext(const EngineConfig& p_config, std::ostream& p_log_output)
        : m_logger(p_log_output),
          m_workers(p_config.worker_count, p_config.task_queue_capacity, m_logger)
    {
    }

    EngineContext::~EngineContext()
    {
        shutdown();
    }

    void EngineContext::shutdown()
    {
        if (m_shutdown)
            return;

        m_workers.shutdown();
        m_shutdown = true;
    }

    bool EngineContext::is_shutdown() const noexcept
    {
        return m_shutdown;
    }

    Logger& EngineContext::logger() noexcept
    {
        return m_logger;
    }

    WorkerPool& EngineContext::workers() noexcept
    {
        return m_workers;
    }

    InputBus& EngineContext::input() noexcept
    {
        return m_input;
    }
}
