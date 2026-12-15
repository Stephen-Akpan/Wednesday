#pragma once

#include "wednesday/rendering/PerformanceMetrics.hpp"

#include "Common/interface/RefCntAutoPtr.hpp"
#include "Graphics/GraphicsEngine/interface/DeviceContext.h"
#include "Graphics/GraphicsEngine/interface/Query.h"
#include "Graphics/GraphicsEngine/interface/RenderDevice.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace Wesd::rendering
{
    struct GpuFrameToken
    {
        std::uint32_t slot = UINT32_MAX;
        std::uint64_t generation = 0;

        bool is_valid() const noexcept { return slot != UINT32_MAX; }
    };

    class GpuTimestampProfiler final
    {
    public:
        static constexpr std::size_t frame_slot_count = 8;

        void initialize(Diligent::IRenderDevice* p_device);
        GpuFrameToken begin_frame(
            Diligent::IDeviceContext* p_context,
            std::uint64_t p_frame_index);
        void begin_scope(
            Diligent::IDeviceContext* p_context,
            GpuFrameToken p_frame,
            RenderTimingScope p_scope);
        void end_scope(
            Diligent::IDeviceContext* p_context,
            GpuFrameToken p_frame,
            RenderTimingScope p_scope);
        void finish_frame(
            Diligent::IDeviceContext* p_context,
            GpuFrameToken p_frame);
        void poll_ready();
        std::vector<GpuTimingSample> take_completed_samples();
        void reset() noexcept;

        GpuTimingAvailability availability() const noexcept;
        const std::string& diagnostic() const noexcept;
        std::size_t pending_sample_count() const noexcept;
        std::size_t dropped_frame_count() const noexcept;
        std::size_t invalid_sample_count() const noexcept;

    private:
        struct ScopeQueries
        {
            Diligent::RefCntAutoPtr<Diligent::IQuery> start;
            Diligent::RefCntAutoPtr<Diligent::IQuery> end;
            bool started = false;
            bool ended = false;
            bool completed = true;
        };

        struct FrameSlot
        {
            std::array<ScopeQueries, render_timing_scope_count> scopes;
            std::uint64_t frame_index = 0;
            std::uint64_t generation = 0;
            bool active = false;
            bool pending = false;
        };

        FrameSlot* resolve(GpuFrameToken p_frame) noexcept;
        const FrameSlot* resolve(GpuFrameToken p_frame) const noexcept;
        void poll_slot(FrameSlot& r_slot);

        std::array<FrameSlot, frame_slot_count> m_slots;
        std::vector<GpuTimingSample> m_completed_samples;
        std::string m_diagnostic;
        GpuTimingAvailability m_availability =
            GpuTimingAvailability::NotRequested;
        std::size_t m_next_slot = 0;
        std::size_t m_pending_sample_count = 0;
        std::size_t m_dropped_frame_count = 0;
        std::size_t m_invalid_sample_count = 0;
        std::uint64_t m_next_generation = 1;
    };
} // namespace Wesd::rendering
