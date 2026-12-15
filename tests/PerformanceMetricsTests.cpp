#include "TestAssertions.hpp"
#include "TestRunner.hpp"

#include "wednesday/rendering/PerformanceMetrics.hpp"

#include <string_view>
#include <vector>

namespace Wesd::tests
{
    namespace
    {
        void empty_frame_timing_summary_is_zero(const TestOptions&)
        {
            const rendering::FrameTimingSummary summary =
                rendering::FrameTimingSamples{}.summarize();
            require(summary.sample_count == 0 &&
                        summary.average_microseconds == 0.0 &&
                        summary.median_microseconds == 0.0 &&
                        summary.p95_microseconds == 0 &&
                        summary.p99_microseconds == 0 &&
                        summary.max_microseconds == 0,
                    "empty timing samples produced non-zero summary values");
        }

        void frame_timing_summary_reports_distribution(const TestOptions&)
        {
            rendering::FrameTimingSamples samples;
            for (std::uint64_t value = 1; value <= 100; ++value)
                samples.add(value);

            const rendering::FrameTimingSummary summary = samples.summarize();
            require(summary.sample_count == 100 &&
                        summary.average_microseconds == 50.5 &&
                        summary.median_microseconds == 50.5 &&
                        summary.p95_microseconds == 95 &&
                        summary.p99_microseconds == 99 &&
                        summary.max_microseconds == 100,
                    "timing summary reported incorrect values or percentiles");
        }

        void frame_timing_samples_keep_a_bounded_recent_window(const TestOptions&)
        {
            rendering::FrameTimingSamples samples;
            for (std::size_t value = 1;
                 value <= rendering::FrameTimingSamples::capacity + 1;
                 ++value)
                samples.add(value);

            const rendering::FrameTimingSummary summary = samples.summarize();
            require(summary.sample_count == rendering::FrameTimingSamples::capacity &&
                        summary.average_microseconds ==
                            (rendering::FrameTimingSamples::capacity + 3) / 2.0 &&
                        summary.median_microseconds ==
                            (rendering::FrameTimingSamples::capacity + 3) / 2.0 &&
                        summary.max_microseconds ==
                            rendering::FrameTimingSamples::capacity + 1,
                    "timing samples did not retain the bounded recent window");
        }

        void zero_duration_sample_is_distinct_from_unsupported_gpu_timing(
            const TestOptions&)
        {
            rendering::FrameTimingSamples samples;
            samples.add(0);
            const rendering::FrameTimingSummary summary = samples.summarize();
            require(summary.sample_count == 1 &&
                        summary.average_microseconds == 0.0 &&
                        std::string_view(
                            rendering::gpu_timing_availability_name(
                                rendering::GpuTimingAvailability::Available)) ==
                            "available" &&
                        std::string_view(
                            rendering::gpu_timing_availability_name(
                                rendering::GpuTimingAvailability::Unsupported)) ==
                            "unsupported",
                    "zero-duration GPU result was confused with unavailable timing");
        }
    } // namespace

    void register_performance_metrics_tests(std::vector<TestCase>& r_tests)
    {
        r_tests.push_back(
            {"performance", "empty-frame-timing-summary",
             empty_frame_timing_summary_is_zero});
        r_tests.push_back(
            {"performance", "frame-timing-distribution",
             frame_timing_summary_reports_distribution});
        r_tests.push_back(
            {"performance", "bounded-frame-timing-window",
             frame_timing_samples_keep_a_bounded_recent_window});
        r_tests.push_back(
            {"performance", "gpu-timing-availability",
             zero_duration_sample_is_distinct_from_unsupported_gpu_timing});
    }
} // namespace Wesd::tests
