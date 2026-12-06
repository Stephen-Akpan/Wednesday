#pragma once

#include <cstddef>
#include <functional>
#include <iosfwd>
#include <string_view>
#include <vector>

namespace wednesday::tests
{
    struct TestOptions
    {
        std::size_t worker_count = 1;
    };

    struct TestCase
    {
        std::string_view suite;
        std::string_view name;
        std::function<void(const TestOptions&)> run;
    };

    std::vector<TestCase> make_test_cases();
    int run_tests(
        const std::vector<TestCase>& p_tests,
        std::string_view p_suite,
        const TestOptions& p_options,
        std::ostream& p_output);
}
