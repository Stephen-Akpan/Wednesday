#include "TestAssertions.hpp"
#include "TestRunner.hpp"

#include "wednesday/application/ApplicationHost.hpp"

#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>

namespace Wesd::tests
{
    namespace
    {
        class HostProject final : public Project
        {
        public:
            HostProject(
                std::size_t& r_initializations,
                std::size_t& r_processes,
                std::size_t& r_finalizations,
                bool p_fail_during_process = false)
                : Project({ "HostProject", 640, 480 }),
                  m_initializations(r_initializations),
                  m_processes(r_processes),
                  m_finalizations(r_finalizations),
                  m_fail_during_process(p_fail_during_process)
            {
            }

            void initialise() override
            {
                Project::initialise();
                ++m_initializations;
            }

            bool process(float p_delta) override
            {
                if (!Project::process(p_delta))
                    return false;
                ++m_processes;
                if (m_fail_during_process)
                    throw std::runtime_error("project process failure");
                return is_running();
            }

            void finalise() override
            {
                Project::finalise();
                ++m_finalizations;
            }

        private:
            std::size_t& m_initializations;
            std::size_t& m_processes;
            std::size_t& m_finalizations;
            bool m_fail_during_process;
        };

        void application_host_runs_bounded_project_lifecycle(const TestOptions&)
        {
            std::size_t initializations = 0;
            std::size_t processes = 0;
            std::size_t finalizations = 0;
            std::ostringstream log_output;
            ApplicationHost host(
                { { 1, 8 }, 3 },
                log_output);

            const int result = host.run(
                [&initializations, &processes, &finalizations](ProjectContext&)
                {
                    return std::make_unique<HostProject>(
                        initializations, processes, finalizations);
                });

            require(result == 0, "bounded application host run failed");
            require(initializations == 1 && processes == 3 && finalizations == 1,
                "application host did not execute the exact project lifecycle");
            require(host.engine().is_shutdown(),
                "application host did not shut down its engine context");
        }

        void application_host_finalizes_after_project_failure(const TestOptions&)
        {
            std::size_t initializations = 0;
            std::size_t processes = 0;
            std::size_t finalizations = 0;
            std::ostringstream log_output;
            ApplicationHost host(
                { { 1, 8 }, 1 },
                log_output);

            bool failure_reported = false;
            try
            {
                host.run(
                    [&initializations, &processes, &finalizations](ProjectContext&)
                    {
                        return std::make_unique<HostProject>(
                            initializations, processes, finalizations, true);
                    });
            }
            catch (const std::runtime_error&)
            {
                failure_reported = true;
            }

            require(failure_reported, "application host hid project process failure");
            require(initializations == 1 && processes == 1 && finalizations == 1,
                "application host did not finalize a failed project");
            require(host.engine().is_shutdown(),
                "application host did not shut down after project failure");
        }

        void application_host_rejects_missing_factory(const TestOptions&)
        {
            std::ostringstream log_output;
            ApplicationHost host({ { 1, 8 }, 1 }, log_output);
            bool rejected = false;
            try
            {
                host.run({});
            }
            catch (const std::invalid_argument&)
            {
                rejected = true;
            }
            require(rejected, "application host accepted a missing project factory");
            require(host.engine().is_shutdown(),
                "application host did not shut down after invalid factory");
        }

        void application_host_finalizes_engine_after_factory_failure(const TestOptions&)
        {
            std::ostringstream log_output;
            ApplicationHost host({ { 1, 8 }, 1 }, log_output);
            bool failure_reported = false;
            try
            {
                host.run([](ProjectContext&) -> std::unique_ptr<Project>
                {
                    throw std::runtime_error("factory failure");
                });
            }
            catch (const std::runtime_error&)
            {
                failure_reported = true;
            }
            require(failure_reported, "application host hid project factory failure");
            require(host.engine().is_shutdown(),
                "application host did not shut down after factory failure");
        }
    }

    void register_application_host_tests(std::vector<TestCase>& r_tests)
    {
        r_tests.push_back({ "application", "bounded-lifecycle",
            application_host_runs_bounded_project_lifecycle });
        r_tests.push_back({ "application", "failure-cleanup",
            application_host_finalizes_after_project_failure });
        r_tests.push_back({ "application", "missing-factory",
            application_host_rejects_missing_factory });
        r_tests.push_back({ "application", "factory-failure",
            application_host_finalizes_engine_after_factory_failure });
    }
} // namespace Wesd::tests
