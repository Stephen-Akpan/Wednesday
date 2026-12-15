#include "GpuTimestampProfiler.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace Wesd::rendering
{
    namespace
    {
        constexpr std::size_t scope_index(RenderTimingScope p_scope)
        {
            return static_cast<std::size_t>(p_scope);
        }

        bool convert_timestamp_pair(
            const Diligent::QueryDataTimestamp& p_start,
            const Diligent::QueryDataTimestamp& p_end,
            std::uint64_t& r_microseconds)
        {
            if (p_start.Frequency == 0 ||
                p_start.Frequency != p_end.Frequency ||
                p_end.Counter < p_start.Counter)
                return false;

            const long double ticks =
                static_cast<long double>(p_end.Counter - p_start.Counter);
            const long double microseconds =
                ticks * 1000000.0L /
                static_cast<long double>(p_start.Frequency);
            if (!std::isfinite(microseconds) || microseconds < 0.0L ||
                microseconds >=
                    static_cast<long double>(
                        std::numeric_limits<std::uint64_t>::max()))
                return false;

            r_microseconds =
                static_cast<std::uint64_t>(std::round(microseconds));
            return true;
        }
    } // namespace

    void GpuTimestampProfiler::initialize(Diligent::IRenderDevice* p_device)
    {
        reset();
        if (p_device == nullptr)
        {
            m_availability = GpuTimingAvailability::QueryCreationFailed;
            m_diagnostic = "GPU timestamp profiling has no render device.";
            return;
        }
        if (p_device->GetDeviceInfo().Features.TimestampQueries !=
            Diligent::DEVICE_FEATURE_STATE_ENABLED)
        {
            m_availability = GpuTimingAvailability::Unsupported;
            m_diagnostic =
                "The selected graphics device does not have timestamp queries enabled.";
            return;
        }

        for (std::size_t slot_index = 0; slot_index < m_slots.size(); ++slot_index)
        {
            for (std::size_t scope = 0; scope < render_timing_scope_count; ++scope)
            {
                Diligent::QueryDesc description{Diligent::QUERY_TYPE_TIMESTAMP};
                p_device->CreateQuery(description, &m_slots[slot_index].scopes[scope].start);
                p_device->CreateQuery(description, &m_slots[slot_index].scopes[scope].end);
                if (!m_slots[slot_index].scopes[scope].start ||
                    !m_slots[slot_index].scopes[scope].end)
                {
                    reset();
                    m_availability = GpuTimingAvailability::QueryCreationFailed;
                    m_diagnostic =
                        "DiligentCore failed to create GPU timestamp queries.";
                    return;
                }
            }
        }

        m_availability = GpuTimingAvailability::Available;
    }

    GpuFrameToken GpuTimestampProfiler::begin_frame(
        Diligent::IDeviceContext* p_context,
        std::uint64_t p_frame_index)
    {
        poll_ready();
        if (m_availability != GpuTimingAvailability::Available ||
            p_context == nullptr)
            return {};

        for (std::size_t offset = 0; offset < m_slots.size(); ++offset)
        {
            const std::size_t index = (m_next_slot + offset) % m_slots.size();
            FrameSlot& slot = m_slots[index];
            if (slot.active || slot.pending)
                continue;

            slot.frame_index = p_frame_index;
            slot.generation = m_next_generation++;
            slot.active = true;
            slot.pending = false;
            for (ScopeQueries& scope : slot.scopes)
            {
                scope.started = false;
                scope.ended = false;
                scope.completed = true;
            }
            m_next_slot = (index + 1) % m_slots.size();
            return {static_cast<std::uint32_t>(index), slot.generation};
        }

        ++m_dropped_frame_count;
        return {};
    }

    void GpuTimestampProfiler::begin_scope(
        Diligent::IDeviceContext* p_context,
        GpuFrameToken p_frame,
        RenderTimingScope p_scope)
    {
        FrameSlot* const slot = resolve(p_frame);
        if (slot == nullptr || p_context == nullptr ||
            p_scope == RenderTimingScope::Count)
            return;

        ScopeQueries& queries = slot->scopes[scope_index(p_scope)];
        if (queries.started)
            return;
        queries.started = true;
        queries.completed = false;
        p_context->EndQuery(queries.start);
    }

    void GpuTimestampProfiler::end_scope(
        Diligent::IDeviceContext* p_context,
        GpuFrameToken p_frame,
        RenderTimingScope p_scope)
    {
        FrameSlot* const slot = resolve(p_frame);
        if (slot == nullptr || p_context == nullptr ||
            p_scope == RenderTimingScope::Count)
            return;

        ScopeQueries& queries = slot->scopes[scope_index(p_scope)];
        if (!queries.started || queries.ended)
            return;
        p_context->EndQuery(queries.end);
        queries.ended = true;
    }

    void GpuTimestampProfiler::finish_frame(
        Diligent::IDeviceContext* p_context,
        GpuFrameToken p_frame)
    {
        FrameSlot* const slot = resolve(p_frame);
        if (slot == nullptr)
            return;

        bool has_queries = false;
        for (ScopeQueries& queries : slot->scopes)
        {
            if (queries.started && !queries.ended && p_context != nullptr)
            {
                p_context->EndQuery(queries.end);
                queries.ended = true;
            }
            has_queries = has_queries || queries.started;
        }
        slot->active = false;
        slot->pending = has_queries;
        if (!has_queries)
            slot->generation = 0;
    }

    void GpuTimestampProfiler::poll_ready()
    {
        if (m_availability != GpuTimingAvailability::Available)
            return;
        for (FrameSlot& slot : m_slots)
        {
            if (slot.pending)
                poll_slot(slot);
        }
    }

    std::vector<GpuTimingSample> GpuTimestampProfiler::take_completed_samples()
    {
        std::vector<GpuTimingSample> samples;
        samples.swap(m_completed_samples);
        return samples;
    }

    void GpuTimestampProfiler::reset() noexcept
    {
        m_slots = {};
        m_completed_samples.clear();
        m_diagnostic.clear();
        m_availability = GpuTimingAvailability::NotRequested;
        m_next_slot = 0;
        m_pending_sample_count = 0;
        m_dropped_frame_count = 0;
        m_invalid_sample_count = 0;
        m_next_generation = 1;
    }

    GpuTimingAvailability GpuTimestampProfiler::availability() const noexcept
    {
        return m_availability;
    }

    const std::string& GpuTimestampProfiler::diagnostic() const noexcept
    {
        return m_diagnostic;
    }

    std::size_t GpuTimestampProfiler::pending_sample_count() const noexcept
    {
        return m_pending_sample_count;
    }

    std::size_t GpuTimestampProfiler::dropped_frame_count() const noexcept
    {
        return m_dropped_frame_count;
    }

    std::size_t GpuTimestampProfiler::invalid_sample_count() const noexcept
    {
        return m_invalid_sample_count;
    }

    GpuTimestampProfiler::FrameSlot* GpuTimestampProfiler::resolve(
        GpuFrameToken p_frame) noexcept
    {
        if (!p_frame.is_valid() || p_frame.slot >= m_slots.size())
            return nullptr;
        FrameSlot& slot = m_slots[p_frame.slot];
        return slot.active && slot.generation == p_frame.generation
            ? &slot
            : nullptr;
    }

    const GpuTimestampProfiler::FrameSlot* GpuTimestampProfiler::resolve(
        GpuFrameToken p_frame) const noexcept
    {
        if (!p_frame.is_valid() || p_frame.slot >= m_slots.size())
            return nullptr;
        const FrameSlot& slot = m_slots[p_frame.slot];
        return slot.active && slot.generation == p_frame.generation
            ? &slot
            : nullptr;
    }

    void GpuTimestampProfiler::poll_slot(FrameSlot& r_slot)
    {
        for (std::size_t index = 0; index < r_slot.scopes.size(); ++index)
        {
            ScopeQueries& queries = r_slot.scopes[index];
            if (!queries.started || !queries.ended || queries.completed)
                continue;

            Diligent::QueryDataTimestamp start_data;
            Diligent::QueryDataTimestamp end_data;
            const bool start_ready = queries.start->GetData(
                &start_data, sizeof(start_data), false);
            const bool end_ready = queries.end->GetData(
                &end_data, sizeof(end_data), false);
            if (!start_ready || !end_ready)
                continue;

            queries.start->Invalidate();
            queries.end->Invalidate();
            queries.completed = true;
            std::uint64_t microseconds = 0;
            if (!convert_timestamp_pair(start_data, end_data, microseconds))
            {
                ++m_invalid_sample_count;
                continue;
            }

            m_completed_samples.push_back({
                r_slot.frame_index,
                static_cast<RenderTimingScope>(index),
                microseconds});
        }

        const bool all_complete = std::all_of(
            r_slot.scopes.begin(), r_slot.scopes.end(),
            [](const ScopeQueries& p_queries)
            {
                return !p_queries.started || p_queries.completed;
            });
        if (all_complete)
        {
            r_slot.pending = false;
            r_slot.generation = 0;
        }

        m_pending_sample_count = 0;
        for (const FrameSlot& slot : m_slots)
        {
            if (!slot.pending)
                continue;
            for (const ScopeQueries& queries : slot.scopes)
            {
                if (queries.started && !queries.completed)
                    ++m_pending_sample_count;
            }
        }
    }
} // namespace Wesd::rendering
