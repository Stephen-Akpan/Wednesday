#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace Wesd::rendering
{
    enum class RenderTimingScope : std::uint8_t
    {
        FrameGraph,
        Shadow,
        Opaque,
        Transparent,
        Clear,
        Count
    };

    inline constexpr std::size_t render_timing_scope_count =
        static_cast<std::size_t>(RenderTimingScope::Count);

    inline constexpr const char* render_timing_scope_name(
        RenderTimingScope p_scope) noexcept
    {
        switch (p_scope)
        {
        case RenderTimingScope::FrameGraph:
            return "Frame graph";
        case RenderTimingScope::Shadow:
            return "Shadow";
        case RenderTimingScope::Opaque:
            return "Opaque";
        case RenderTimingScope::Transparent:
            return "Transparent";
        case RenderTimingScope::Clear:
            return "Clear";
        case RenderTimingScope::Count:
            return "Unknown";
        }
        return "Unknown";
    }

    enum class GpuTimingAvailability : std::uint8_t
    {
        NotRequested,
        Available,
        Unsupported,
        QueryCreationFailed
    };

    inline constexpr const char* gpu_timing_availability_name(
        GpuTimingAvailability p_availability) noexcept
    {
        switch (p_availability)
        {
        case GpuTimingAvailability::NotRequested:
            return "not requested";
        case GpuTimingAvailability::Available:
            return "available";
        case GpuTimingAvailability::Unsupported:
            return "unsupported";
        case GpuTimingAvailability::QueryCreationFailed:
            return "query creation failed";
        }
        return "unknown";
    }

    struct GpuTimingSample
    {
        std::uint64_t frame_index = 0;
        RenderTimingScope scope = RenderTimingScope::FrameGraph;
        std::uint64_t microseconds = 0;
    };

    struct CpuPassTimings
    {
        std::array<std::uint64_t, render_timing_scope_count> microseconds{};
        std::array<bool, render_timing_scope_count> executed{};
    };

    struct FrameTimingSummary
    {
        std::size_t sample_count = 0;
        double average_microseconds = 0.0;
        double median_microseconds = 0.0;
        std::uint64_t p95_microseconds = 0;
        std::uint64_t p99_microseconds = 0;
        std::uint64_t max_microseconds = 0;
    };

    class FrameTimingSamples final
    {
    public:
        static constexpr std::size_t capacity = 4096;

        void add(std::uint64_t p_sample)
        {
            if (m_samples.size() < capacity)
            {
                m_samples.push_back(p_sample);
                if (m_samples.size() == capacity)
                    m_next_sample = 0;
                return;
            }

            m_samples[m_next_sample] = p_sample;
            m_next_sample = (m_next_sample + 1) % capacity;
        }

        FrameTimingSummary summarize() const
        {
            FrameTimingSummary summary;
            if (m_samples.empty())
                return summary;

            std::vector<std::uint64_t> sorted_samples = m_samples;
            std::sort(sorted_samples.begin(), sorted_samples.end());

            long double total = 0.0;
            for (const std::uint64_t sample : sorted_samples)
                total += static_cast<long double>(sample);

            summary.sample_count = sorted_samples.size();
            summary.average_microseconds =
                static_cast<double>(total / sorted_samples.size());
            const std::size_t middle = sorted_samples.size() / 2;
            summary.median_microseconds = sorted_samples.size() % 2 == 0
                ? (static_cast<double>(sorted_samples[middle - 1]) +
                   static_cast<double>(sorted_samples[middle])) / 2.0
                : static_cast<double>(sorted_samples[middle]);
            summary.p95_microseconds = percentile(sorted_samples, 95);
            summary.p99_microseconds = percentile(sorted_samples, 99);
            summary.max_microseconds = sorted_samples.back();
            return summary;
        }

    private:
        static std::uint64_t percentile(
            const std::vector<std::uint64_t>& p_sorted_samples,
            std::size_t p_percent)
        {
            const std::size_t rank = static_cast<std::size_t>(
                std::ceil(p_percent * p_sorted_samples.size() / 100.0));
            return p_sorted_samples[rank - 1];
        }

        std::vector<std::uint64_t> m_samples;
        std::size_t m_next_sample = 0;
    };
} // namespace Wesd::rendering
