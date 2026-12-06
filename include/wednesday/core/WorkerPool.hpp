#pragma once

#include "wednesday/core/Logger.hpp"

#include <condition_variable>
#include <cstddef>
#include <exception>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <queue>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace wednesday
{
    enum class TaskSubmissionError
    {
        QueueFull,
        Stopped
    };

    template <typename T>
    struct TaskSubmission
    {
        std::optional<std::future<T>> future;
        std::optional<TaskSubmissionError> error;

        explicit operator bool() const noexcept
        {
            return future.has_value();
        }
    };

    struct WorkerPoolStats
    {
        std::size_t accepted = 0;
        std::size_t completed = 0;
        std::size_t failed = 0;
        std::size_t pending = 0;
    };

    class WorkerPool
    {
    public:
        WorkerPool(std::size_t p_worker_count, std::size_t p_queue_capacity, Logger& p_logger);
        ~WorkerPool();

        WorkerPool(const WorkerPool&) = delete;
        WorkerPool& operator=(const WorkerPool&) = delete;

        template <typename F>
        auto try_submit(F&& p_function)
            -> TaskSubmission<std::invoke_result_t<std::decay_t<F>&>>
        {
            using Function = std::decay_t<F>;
            using ReturnType = std::invoke_result_t<Function&>;

            auto guarded_function = [this, function = Function(std::forward<F>(p_function))]() mutable -> ReturnType
            {
                try
                {
                    if constexpr (std::is_void_v<ReturnType>)
                    {
                        std::invoke(function);
                        return;
                    }
                    else
                    {
                        return std::invoke(function);
                    }
                }
                catch (...)
                {
                    report_failure(std::current_exception());
                    throw;
                }
            };

            auto task = std::make_shared<std::packaged_task<ReturnType()>>(
                std::move(guarded_function));
            std::future<ReturnType> future = task->get_future();
            const std::optional<TaskSubmissionError> error =
                enqueue([task]() { (*task)(); });

            if (error)
                return { std::nullopt, error };
            return { std::move(future), std::nullopt };
        }

        void shutdown();
        std::size_t worker_count() const noexcept;
        WorkerPoolStats stats() const;

    private:
        std::optional<TaskSubmissionError> enqueue(std::function<void()> p_task);
        void worker_loop();
        void report_failure(std::exception_ptr p_exception);

        Logger& m_logger;
        const std::size_t m_queue_capacity;
        mutable std::mutex m_mutex;
        std::condition_variable m_condition;
        std::queue<std::function<void()>> m_tasks;
        std::vector<std::thread> m_workers;
        WorkerPoolStats m_stats;
        bool m_stopping = false;
    };
}
