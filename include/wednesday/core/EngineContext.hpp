#pragma once

#include "wednesday/core/Logger.hpp"
#include "wednesday/core/WorkerPool.hpp"

#include <cstddef>
#include <iosfwd>

namespace wednesday
{
    struct EngineConfig
    {
        std::size_t worker_count = 1;
        std::size_t task_queue_capacity = 256;
    };

    class EngineContext
    {
    public:
        explicit EngineContext(const EngineConfig& p_config, std::ostream& p_log_output);
        ~EngineContext();

        EngineContext(const EngineContext&) = delete;
        EngineContext& operator=(const EngineContext&) = delete;

        void shutdown();
        bool is_shutdown() const noexcept;

        Logger& logger() noexcept;
        WorkerPool& workers() noexcept;

    private:
        Logger m_logger;
        WorkerPool m_workers;
        bool m_shutdown = false;
    };
}
