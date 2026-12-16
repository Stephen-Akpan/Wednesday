#include "TestRunner.hpp"

#include <exception>
#include <ostream>
#include <string>

namespace Wesd::tests
{
    void register_core_tests(std::vector<TestCase>& r_tests);
    void register_application_host_tests(std::vector<TestCase>& r_tests);
    void register_asset_pipeline_tests(std::vector<TestCase>& r_tests);
    void register_camera_tests(std::vector<TestCase>& r_tests);
    void register_gltf_importer_tests(std::vector<TestCase>& r_tests);
    void register_input_tests(std::vector<TestCase>& r_tests);
    void register_math_tests(std::vector<TestCase>& r_tests);
    void register_memory_tests(std::vector<TestCase>& r_tests);
    void register_performance_metrics_tests(std::vector<TestCase>& r_tests);
    void register_physics_tests(std::vector<TestCase>& r_tests);
    void register_render_scene_data_tests(std::vector<TestCase>& r_tests);
    void register_render_world_tests(std::vector<TestCase>& r_tests);
    void register_scene_host_tests(std::vector<TestCase>& r_tests);
    void register_serialization_tests(std::vector<TestCase>& r_tests);
    void register_world_tests(std::vector<TestCase>& r_tests);
    void register_worker_pool_tests(std::vector<TestCase>& r_tests);
    void register_pong_tests(std::vector<TestCase>& r_tests);
#if defined(WEDNESDAY_WITH_RENDERER)
    void register_frame_coordinator_tests(std::vector<TestCase>& r_tests);
#endif

    std::vector<TestCase> make_test_cases()
    {
        std::vector<TestCase> tests;
        register_application_host_tests(tests);
        register_core_tests(tests);
        register_asset_pipeline_tests(tests);
        register_camera_tests(tests);
        register_gltf_importer_tests(tests);
        register_input_tests(tests);
        register_math_tests(tests);
        register_memory_tests(tests);
        register_performance_metrics_tests(tests);
        register_physics_tests(tests);
        register_render_scene_data_tests(tests);
        register_render_world_tests(tests);
        register_scene_host_tests(tests);
        register_serialization_tests(tests);
        register_world_tests(tests);
        register_worker_pool_tests(tests);
        register_pong_tests(tests);
#if defined(WEDNESDAY_WITH_RENDERER)
        register_frame_coordinator_tests(tests);
#endif
        return tests;
    }

    int run_tests(
        const std::vector<TestCase>& p_tests,
        std::string_view p_suite,
        const TestOptions& p_options,
        std::ostream& p_output)
    {
        std::size_t selected = 0;
        std::size_t passed = 0;
        std::size_t failed = 0;

        for (const TestCase& test : p_tests)
        {
            if (p_suite != "all" && p_suite != test.suite)
                continue;

            ++selected;
            try
            {
                test.run(p_options);
                ++passed;
                p_output << "[PASS] " << test.suite << '/' << test.name << '\n';
            }
            catch (const std::exception& exception)
            {
                ++failed;
                p_output << "[FAIL] " << test.suite << '/' << test.name
                    << ": " << exception.what() << '\n';
            }
            catch (...)
            {
                ++failed;
                p_output << "[FAIL] " << test.suite << '/' << test.name
                    << ": unknown exception\n";
            }
        }

        if (selected == 0)
        {
            p_output << "No tests discovered for suite '" << p_suite << "'.\n";
            return 3;
        }

        p_output << passed << " passed, " << failed << " failed, "
            << selected << " selected; worker_count=" << p_options.worker_count << ".\n";
        return failed == 0 ? 0 : 1;
    }
}
