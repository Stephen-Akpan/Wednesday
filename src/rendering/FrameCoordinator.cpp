#include "FrameCoordinator.hpp"

#include <algorithm>
#include <limits>
#include <queue>
#include <utility>

namespace Wesd::rendering
{
    void FrameCoordinator::reset()
    {
        m_resources.clear();
        m_passes.clear();
    }

    FrameResourceHandle FrameCoordinator::import_resource(std::string p_name)
    {
        return add_resource(std::move(p_name), true);
    }

    FrameResourceHandle FrameCoordinator::create_resource(std::string p_name)
    {
        return add_resource(std::move(p_name), false);
    }

    bool FrameCoordinator::add_pass(
        std::string p_name,
        std::vector<FrameResourceHandle> p_reads,
        std::vector<FrameResourceHandle> p_writes,
        PassCallback p_execute,
        std::string& r_diagnostic)
    {
        if (p_name.empty() || !p_execute)
        {
            r_diagnostic = "Frame graph passes require a name and execute callback.";
            return false;
        }
        for (const FrameResourceHandle handle : p_reads)
        {
            if (!is_valid(handle))
            {
                r_diagnostic = "Frame graph pass references an invalid read resource.";
                return false;
            }
        }
        for (const FrameResourceHandle handle : p_writes)
        {
            if (!is_valid(handle))
            {
                r_diagnostic = "Frame graph pass references an invalid write resource.";
                return false;
            }
        }
        m_passes.push_back(
            {std::move(p_name), std::move(p_reads), std::move(p_writes),
             std::move(p_execute)});
        return true;
    }

    bool FrameCoordinator::execute(std::string& r_diagnostic) const
    {
        const std::size_t pass_count = m_passes.size();
        std::vector<std::vector<std::size_t>> edges(pass_count);
        std::vector<std::size_t> incoming_edges(pass_count, 0);
        std::vector<std::vector<std::size_t>> writers(m_resources.size());
        std::vector<std::vector<std::size_t>> readers(m_resources.size());

        const auto add_edge = [&](std::size_t p_from, std::size_t p_to)
        {
            if (p_from == p_to ||
                std::find(edges[p_from].begin(), edges[p_from].end(), p_to) !=
                    edges[p_from].end())
                return;
            edges[p_from].push_back(p_to);
            ++incoming_edges[p_to];
        };

        for (std::size_t pass_index = 0; pass_index < pass_count; ++pass_index)
        {
            const Pass& pass = m_passes[pass_index];
            for (const FrameResourceHandle handle : pass.reads)
            {
                if (!is_valid(handle))
                {
                    r_diagnostic = "Frame graph contains an invalid read resource.";
                    return false;
                }
                readers[handle.index].push_back(pass_index);
            }
            for (const FrameResourceHandle handle : pass.writes)
            {
                if (!is_valid(handle))
                {
                    r_diagnostic = "Frame graph contains an invalid write resource.";
                    return false;
                }
                writers[handle.index].push_back(pass_index);
            }
        }

        for (std::size_t resource_index = 0;
             resource_index < m_resources.size(); ++resource_index)
        {
            const std::vector<std::size_t>& resource_writers =
                writers[resource_index];
            const std::vector<std::size_t>& resource_readers =
                readers[resource_index];
            if (!m_resources[resource_index].imported &&
                resource_writers.empty() && !resource_readers.empty())
            {
                r_diagnostic =
                    "Frame graph pass '" +
                    m_passes[resource_readers.front()].name +
                    "' reads resource '" + m_resources[resource_index].name +
                    "' before it is written.";
                return false;
            }

            for (std::size_t index = 1; index < resource_writers.size(); ++index)
                add_edge(resource_writers[index - 1], resource_writers[index]);

            for (const std::size_t reader : resource_readers)
            {
                const auto next_writer = std::lower_bound(
                    resource_writers.begin(), resource_writers.end(), reader);
                if (next_writer != resource_writers.begin())
                {
                    const std::size_t producer = *(next_writer - 1);
                    add_edge(producer, reader);
                    if (next_writer != resource_writers.end())
                        add_edge(reader, *next_writer);
                }
                else if (next_writer != resource_writers.end())
                {
                    add_edge(*next_writer, reader);
                }
            }
        }

        std::priority_queue<std::size_t, std::vector<std::size_t>,
                            std::greater<std::size_t>> ready;
        for (std::size_t index = 0; index < pass_count; ++index)
        {
            if (incoming_edges[index] == 0)
                ready.push(index);
        }

        std::size_t executed_count = 0;
        while (!ready.empty())
        {
            const std::size_t pass_index = ready.top();
            ready.pop();
            const Pass& pass = m_passes[pass_index];
            if (!pass.execute(r_diagnostic))
            {
                if (r_diagnostic.empty())
                    r_diagnostic = "Frame graph pass '" + pass.name + "' failed.";
                return false;
            }
            ++executed_count;
            for (const std::size_t next : edges[pass_index])
            {
                if (--incoming_edges[next] == 0)
                    ready.push(next);
            }
        }
        if (executed_count != pass_count)
        {
            r_diagnostic = "Frame graph contains a pass dependency cycle.";
            return false;
        }
        return true;
    }

    FrameResourceHandle FrameCoordinator::add_resource(
        std::string p_name,
        bool p_imported)
    {
        if (p_name.empty() ||
            m_resources.size() >= std::numeric_limits<std::uint32_t>::max())
            return {};
        const FrameResourceHandle handle{
            static_cast<std::uint32_t>(m_resources.size())};
        m_resources.push_back({std::move(p_name), p_imported});
        return handle;
    }

    bool FrameCoordinator::is_valid(FrameResourceHandle p_handle) const noexcept
    {
        return p_handle.is_valid() && p_handle.index < m_resources.size();
    }
} // namespace Wesd::rendering
