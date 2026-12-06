#include "TestAssertions.hpp"
#include "TestRunner.hpp"

#include "wednesday/core/Logger.hpp"
#include "wednesday/core/WorkerPool.hpp"

#include <atomic>
#include <chrono>
#include <future>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace wednesday::tests
{
    namespace
    {
        using namespace std::chrono_literals;

        class ReleaseGate
        {
        public:
            ReleaseGate() : m_released(m_promise.get_future().share())
            {
            }

            ~ReleaseGate()
            {
                open();
            }

            void wait() const
            {
                m_released.wait();
            }

            void open()
            {
                if (!m_opened.exchange(true))
                    m_promise.set_value();
            }

        private:
            std::promise<void> m_promise;
            std::shared_future<void> m_released;
            std::atomic<bool> m_opened = false;
        };

        void worker_pool_executes_and_drains(const TestOptions& p_options)
        {
            std::ostringstream output;
            Logger logger(output);
            WorkerPool pool(p_options.worker_count, 512, logger);
            std::atomic<int> sum = 0;
            std::vector<std::future<void>> tasks;

            for (int value = 1; value <= 128; ++value)
            {
                auto submission = pool.try_submit([&sum, value]()
                {
                    sum.fetch_add(value);
                });
                require(static_cast<bool>(submission), "worker pool rejected work below capacity");
                tasks.push_back(std::move(*submission.future));
            }

            pool.shutdown();
            for (std::future<void>& task : tasks)
                task.get();

            const WorkerPoolStats stats = pool.stats();
            require(sum.load() == (128 * 129) / 2, "worker pool lost or duplicated work");
            require(stats.accepted == 128, "accepted task count was incorrect");
            require(stats.completed == 128, "completed task count was incorrect");
            require(stats.failed == 0, "successful tasks were counted as failed");
            require(stats.pending == 0, "pending task count was non-zero after shutdown");
        }

        void worker_pool_reports_task_exceptions(const TestOptions& p_options)
        {
            std::ostringstream output;
            Logger logger(output);
            WorkerPool pool(p_options.worker_count, 8, logger);

            auto failed = pool.try_submit([]() -> int
            {
                throw std::runtime_error("expected task failure");
            });
            auto succeeded = pool.try_submit([]() { return 7; });
            require(static_cast<bool>(failed) && static_cast<bool>(succeeded),
                "worker pool rejected exception-reporting test tasks");

            bool exception_observed = false;
            try
            {
                failed.future->get();
            }
            catch (const std::runtime_error& exception)
            {
                exception_observed = std::string(exception.what()) == "expected task failure";
            }
            require(exception_observed, "future did not preserve the task exception");
            require(succeeded.future->get() == 7, "a failed task stopped unrelated work");
            pool.shutdown();

            const WorkerPoolStats stats = pool.stats();
            require(stats.failed == 1, "failed task count was incorrect");
            require(stats.completed == 2, "executed task count was incorrect");
            require(output.str().find("expected task failure") != std::string::npos,
                "worker pool did not log the task failure");
        }

        void worker_pool_enforces_capacity_and_shutdown(const TestOptions&)
        {
            std::ostringstream output;
            Logger logger(output);
            WorkerPool pool(1, 1, logger);
            ReleaseGate gate;
            std::promise<void> started_promise;
            std::future<void> started = started_promise.get_future();

            auto running = pool.try_submit([&gate, &started_promise]()
            {
                started_promise.set_value();
                gate.wait();
                return 1;
            });
            require(static_cast<bool>(running), "worker pool rejected the first task");
            require(started.wait_for(5s) == std::future_status::ready,
                "worker did not begin the gated task");

            auto queued = pool.try_submit([]() { return 2; });
            require(static_cast<bool>(queued), "worker pool rejected a task within queue capacity");

            auto full = pool.try_submit([]() { return 3; });
            require(!full, "worker pool accepted a task beyond queue capacity");
            require(full.error == TaskSubmissionError::QueueFull,
                "full queue did not return QueueFull");

            gate.open();
            require(running.future->wait_for(5s) == std::future_status::ready,
                "running task did not finish after release");
            require(queued.future->wait_for(5s) == std::future_status::ready,
                "queued task did not finish after release");
            require(running.future->get() == 1 && queued.future->get() == 2,
                "worker pool returned incorrect task results");

            pool.shutdown();
            pool.shutdown();
            auto stopped = pool.try_submit([]() { return 4; });
            require(!stopped, "worker pool accepted work after shutdown");
            require(stopped.error == TaskSubmissionError::Stopped,
                "stopped worker pool did not return Stopped");
        }

        void worker_pool_repeats_cleanly(const TestOptions& p_options)
        {
            std::ostringstream output;
            Logger logger(output);
            for (int cycle = 0; cycle < 20; ++cycle)
            {
                WorkerPool pool(p_options.worker_count, 32, logger);
                std::vector<std::future<int>> tasks;
                for (int value = 0; value < 32; ++value)
                {
                    auto submission = pool.try_submit([value]() { return value * 2; });
                    require(static_cast<bool>(submission), "worker pool rejected stress task");
                    tasks.push_back(std::move(*submission.future));
                }
                pool.shutdown();
                for (int value = 0; value < 32; ++value)
                    require(tasks[value].get() == value * 2, "stress task returned an incorrect result");
            }
        }
    }

    void register_worker_pool_tests(std::vector<TestCase>& r_tests)
    {
        r_tests.push_back({ "scheduler", "execute-and-drain", worker_pool_executes_and_drains });
        r_tests.push_back({ "scheduler", "report-exceptions", worker_pool_reports_task_exceptions });
        r_tests.push_back({ "scheduler", "capacity-and-shutdown", worker_pool_enforces_capacity_and_shutdown });
        r_tests.push_back({ "scheduler", "repeated-lifecycle", worker_pool_repeats_cleanly });
    }
}
