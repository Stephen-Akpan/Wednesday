#include "wednesday/core/WorkerPool.hpp"

#include <stdexcept>
#include <string>

namespace wednesday
{
    WorkerPool::WorkerPool(
        std::size_t p_worker_count,
        std::size_t p_queue_capacity,
        Logger& p_logger)
        : m_logger(p_logger), m_queue_capacity(p_queue_capacity)
    {
        if (p_worker_count == 0)
            throw std::invalid_argument("worker count must be greater than zero");
        if (p_queue_capacity == 0)
            throw std::invalid_argument("task queue capacity must be greater than zero");

        m_workers.reserve(p_worker_count);
        try
        {
            for (std::size_t index = 0; index < p_worker_count; ++index)
                m_workers.emplace_back([this]() { worker_loop(); });
        }
        catch (...)
        {
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                m_stopping = true;
            }
            m_condition.notify_all();
            for (std::thread& worker : m_workers)
            {
                if (worker.joinable())
                    worker.join();
            }
            throw;
        }
    }

    WorkerPool::~WorkerPool()
    {
        shutdown();
    }

    std::optional<TaskSubmissionError> WorkerPool::enqueue(std::function<void()> p_task)
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_stopping)
                return TaskSubmissionError::Stopped;
            if (m_tasks.size() >= m_queue_capacity)
                return TaskSubmissionError::QueueFull;

            m_tasks.push(std::move(p_task));
            ++m_stats.accepted;
            m_stats.pending = m_tasks.size();
        }
        m_condition.notify_one();
        return std::nullopt;
    }

    void WorkerPool::worker_loop()
    {
        for (;;)
        {
            std::function<void()> task;
            {
                std::unique_lock<std::mutex> lock(m_mutex);
                m_condition.wait(lock, [this]()
                {
                    return m_stopping || !m_tasks.empty();
                });

                if (m_tasks.empty())
                {
                    if (m_stopping)
                        return;
                    continue;
                }

                task = std::move(m_tasks.front());
                m_tasks.pop();
                m_stats.pending = m_tasks.size();
            }

            try
            {
                task();
            }
            catch (...)
            {
                report_failure(std::current_exception());
            }

            {
                std::lock_guard<std::mutex> lock(m_mutex);
                ++m_stats.completed;
            }
        }
    }

    void WorkerPool::report_failure(std::exception_ptr p_exception)
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            ++m_stats.failed;
        }

        try
        {
            if (p_exception)
                std::rethrow_exception(p_exception);
        }
        catch (const std::exception& exception)
        {
            m_logger.write(LogLevel::Error, std::string("worker task failed: ") + exception.what());
            return;
        }
        catch (...)
        {
            m_logger.write(LogLevel::Error, "worker task failed with a non-standard exception");
            return;
        }

        m_logger.write(LogLevel::Error, "worker task failed with an empty exception");
    }

    void WorkerPool::shutdown()
    {
        for (const std::thread& worker : m_workers)
        {
            if (worker.joinable() && worker.get_id() == std::this_thread::get_id())
                throw std::logic_error("worker pool shutdown must be called outside its workers");
        }

        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_stopping = true;
        }
        m_condition.notify_all();

        for (std::thread& worker : m_workers)
        {
            if (worker.joinable())
                worker.join();
        }
    }

    std::size_t WorkerPool::worker_count() const noexcept
    {
        return m_workers.size();
    }

    WorkerPoolStats WorkerPool::stats() const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_stats;
    }
}
