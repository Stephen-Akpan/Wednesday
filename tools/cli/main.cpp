#include "TestRunner.hpp"

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <iostream>
#include <string_view>
#include <thread>

#ifndef WEDNESDAY_VERSION
#define WEDNESDAY_VERSION "0.1.0"
#endif

namespace
{
    constexpr int usage_error = 2;
    constexpr int no_tests_error = 3;
    constexpr std::size_t max_auto_workers = 32;

    void print_usage(std::ostream& p_output)
    {
        p_output
            << "Wednesday " << WEDNESDAY_VERSION << "\n"
            << "Usage:\n"
            << "  wednesday --help\n"
            << "  wednesday --version\n"
            << "  wednesday test [--suite all|core|math|scheduler] [--workers N|auto]\n";
    }

    std::size_t automatic_worker_count()
    {
        const unsigned int available = std::thread::hardware_concurrency();
        const std::size_t count = available > 1 ? available - 1 : 1;
        return std::min(count, max_auto_workers);
    }

    bool parse_worker_count(std::string_view p_value, std::size_t& r_count)
    {
        if (p_value == "auto")
        {
            r_count = automatic_worker_count();
            return true;
        }

        std::size_t parsed = 0;
        const char* begin = p_value.data();
        const char* end = begin + p_value.size();
        const auto result = std::from_chars(begin, end, parsed);
        if (result.ec != std::errc{} || result.ptr != end || parsed == 0)
        {
            return false;
        }
        r_count = parsed;
        return true;
    }

    int run_test_command(int argc, char** argv)
    {
        std::string_view suite = "all";
        std::size_t worker_count = automatic_worker_count();
        bool suite_seen = false;
        bool worker_count_seen = false;

        for (int index = 2; index < argc; ++index)
        {
            const std::string_view argument(argv[index]);
            if (argument == "--suite")
            {
                if (suite_seen || index + 1 >= argc)
                {
                    std::cerr << "Invalid or repeated --suite option.\n";
                    return usage_error;
                }
                suite = argv[++index];
                suite_seen = true;
            }
            else if (argument == "--workers")
            {
                if (worker_count_seen || index + 1 >= argc ||
                    !parse_worker_count(argv[index + 1], worker_count))
                {
                    std::cerr << "Invalid or repeated --workers option; use a positive number or 'auto'.\n";
                    return usage_error;
                }
                ++index;
                worker_count_seen = true;
            }
            else
            {
                std::cerr << "Unknown test option: " << argument << '\n';
                return usage_error;
            }
        }

        const auto tests = wednesday::tests::make_test_cases();
        const int result = wednesday::tests::run_tests(
            tests, suite, { worker_count }, std::cout);
        if (result == no_tests_error)
            return no_tests_error;
        return result;
    }
}

int main(int argc, char** argv)
{
    if (argc == 1 || std::string_view(argv[1]) == "--help" ||
        std::string_view(argv[1]) == "-h")
    {
        print_usage(std::cout);
        return 0;
    }

    if (std::string_view(argv[1]) == "--version")
    {
        std::cout << "Wednesday " << WEDNESDAY_VERSION << '\n';
        return 0;
    }

    if (std::string_view(argv[1]) == "test")
        return run_test_command(argc, argv);

    std::cerr << "Unknown command: " << argv[1] << "\n\n";
    print_usage(std::cerr);
    return usage_error;
}
