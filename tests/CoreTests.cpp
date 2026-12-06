#include "TestAssertions.hpp"
#include "TestRunner.hpp"

#include "wednesday/core/EngineContext.hpp"
#include "wednesday/core/Logger.hpp"

#include <sstream>

namespace wednesday::tests
{
    namespace
    {
        void logger_formats_and_serializes_records(const TestOptions&)
        {
            std::ostringstream output;
            Logger logger(output);
            logger.write(LogLevel::Info, "ready");
            logger.write(LogLevel::Error, "failed");
            require(output.str() == "[INFO] ready\n[ERROR] failed\n",
                "logger output did not match the stable record format");
        }

        void engine_context_shuts_down_explicitly(const TestOptions&)
        {
            std::ostringstream output;
            EngineContext engine({ 1, 2 }, output);
            auto submission = engine.workers().try_submit([]() { return 42; });
            require(static_cast<bool>(submission), "engine rejected a task before shutdown");

            engine.shutdown();
            engine.shutdown();
            require(engine.is_shutdown(), "engine did not report shutdown");
            require(submission.future->get() == 42, "accepted task did not finish during shutdown");

            auto after_shutdown = engine.workers().try_submit([]() { return 0; });
            require(!after_shutdown, "engine accepted a task after shutdown");
            require(after_shutdown.error == TaskSubmissionError::Stopped,
                "post-shutdown submission did not report Stopped");
        }

        void invalid_engine_configuration_fails_explicitly(const TestOptions&)
        {
            std::ostringstream output;
            bool rejected = false;
            try
            {
                EngineContext engine({ 0, 1 }, output);
            }
            catch (const std::invalid_argument&)
            {
                rejected = true;
            }
            require(rejected, "zero worker count was accepted");
        }

        void empty_test_selection_fails(const TestOptions& p_options)
        {
            std::ostringstream output;
            const int result = run_tests({}, "missing-suite", p_options, output);
            require(result == 3, "empty test selection did not return the no-tests status");
            require(output.str().find("No tests discovered") != std::string::npos,
                "empty test selection did not explain the failure");
        }

        void synthetic_failure(const TestOptions&)
        {
            throw std::runtime_error("synthetic runner failure");
        }

        void test_runner_propagates_failures(const TestOptions& p_options)
        {
            const std::vector<TestCase> failing_tests = {
                { "synthetic", "failure", synthetic_failure }
            };
            std::ostringstream output;
            const int result = run_tests(failing_tests, "all", p_options, output);
            require(result == 1, "test runner did not return failure status");
            require(output.str().find("[FAIL] synthetic/failure: synthetic runner failure") !=
                std::string::npos, "test runner did not report the failed test");
        }
    }

    void register_core_tests(std::vector<TestCase>& r_tests)
    {
        r_tests.push_back({ "core", "logger-format", logger_formats_and_serializes_records });
        r_tests.push_back({ "core", "engine-shutdown", engine_context_shuts_down_explicitly });
        r_tests.push_back({ "core", "invalid-configuration", invalid_engine_configuration_fails_explicitly });
        r_tests.push_back({ "core", "zero-tests-fails", empty_test_selection_fails });
        r_tests.push_back({ "core", "failure-propagation", test_runner_propagates_failures });
    }
}
