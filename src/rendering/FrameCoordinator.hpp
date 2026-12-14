#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace Wesd::rendering
{
    struct FrameResourceHandle
    {
        std::uint32_t index = UINT32_MAX;

        bool is_valid() const noexcept { return index != UINT32_MAX; }
    };

    class FrameCoordinator final
    {
    public:
        using PassCallback = std::function<bool(std::string&)>;

        void reset();
        FrameResourceHandle import_resource(std::string p_name);
        FrameResourceHandle create_resource(std::string p_name);
        bool add_pass(
            std::string p_name,
            std::vector<FrameResourceHandle> p_reads,
            std::vector<FrameResourceHandle> p_writes,
            PassCallback p_execute,
            std::string& r_diagnostic);
        bool execute(std::string& r_diagnostic) const;

    private:
        struct Resource
        {
            std::string name;
            bool imported = false;
        };

        struct Pass
        {
            std::string name;
            std::vector<FrameResourceHandle> reads;
            std::vector<FrameResourceHandle> writes;
            PassCallback execute;
        };

        FrameResourceHandle add_resource(std::string p_name, bool p_imported);
        bool is_valid(FrameResourceHandle p_handle) const noexcept;

        std::vector<Resource> m_resources;
        std::vector<Pass> m_passes;
    };
} // namespace Wesd::rendering
