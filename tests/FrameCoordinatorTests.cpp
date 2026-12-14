#include "TestAssertions.hpp"
#include "TestRunner.hpp"

#include "../src/rendering/FrameCoordinator.hpp"

#include <string>
#include <vector>

namespace Wesd::tests
{
    namespace
    {
        void frame_graph_compiles_producer_before_reader(const TestOptions&)
        {
            rendering::FrameCoordinator graph;
            Diligent::TextureDesc description;
            description.Type = Diligent::RESOURCE_DIM_TEX_2D_ARRAY;
            description.Width = 16;
            description.Height = 16;
            description.ArraySize = 3;
            description.Format = Diligent::TEX_FORMAT_D32_FLOAT;
            description.BindFlags =
                Diligent::BIND_DEPTH_STENCIL | Diligent::BIND_SHADER_RESOURCE;
            const auto shadow_map =
                graph.create_transient_texture("shadow map", description);
            std::string diagnostic;

            require(graph.add_pass(
                        "opaque",
                        {{shadow_map, rendering::FrameResourceAccess::ShaderRead}},
                        [](const rendering::PassExecutionContext&, std::string&)
                        { return true; },
                        diagnostic),
                    "frame graph rejected a valid reader pass");
            require(graph.add_pass(
                        "shadow",
                        {{shadow_map, rendering::FrameResourceAccess::DepthWrite}},
                        [](const rendering::PassExecutionContext&, std::string&)
                        { return true; },
                        diagnostic),
                    "frame graph rejected a valid producer pass");
            std::vector<std::uint32_t> order;
            require(graph.compile(order, diagnostic),
                    "frame graph failed to compile dependent passes");
            require(order == std::vector<std::uint32_t>{1, 0},
                    "frame graph did not order the producer before its reader");
        }

        void frame_graph_rejects_reads_without_a_producer(const TestOptions&)
        {
            rendering::FrameCoordinator graph;
            Diligent::TextureDesc description;
            description.Type = Diligent::RESOURCE_DIM_TEX_2D;
            description.Width = 16;
            description.Height = 16;
            description.Format = Diligent::TEX_FORMAT_RGBA8_UNORM;
            description.BindFlags = Diligent::BIND_SHADER_RESOURCE;
            const auto transient =
                graph.create_transient_texture("transient", description);
            std::string diagnostic;
            require(graph.add_pass(
                        "consumer",
                        {{transient, rendering::FrameResourceAccess::ShaderRead}},
                        [](const rendering::PassExecutionContext&, std::string&)
                        { return true; },
                        diagnostic),
                    "frame graph rejected a pass before compilation");
            std::vector<std::uint32_t> order;
            require(!graph.compile(order, diagnostic) &&
                        diagnostic.find("before it is written") != std::string::npos,
                    "frame graph accepted an uninitialized transient read");
        }

        void frame_graph_surfaces_pass_failures(const TestOptions&)
        {
            rendering::FrameCoordinator graph;
            std::string diagnostic;
            require(graph.add_pass(
                        "failing pass", {},
                        [](const rendering::PassExecutionContext&, std::string& r_diagnostic)
                        {
                            r_diagnostic = "recording failed";
                            return false;
                        },
                        diagnostic),
                    "frame graph rejected a valid pass callback");
            require(!graph.execute(diagnostic) &&
                        diagnostic == "recording failed",
                    "frame graph hid a pass execution failure");
        }

        void frame_graph_rejects_duplicate_accesses(const TestOptions&)
        {
            rendering::FrameCoordinator graph;
            Diligent::TextureDesc description;
            description.Type = Diligent::RESOURCE_DIM_TEX_2D;
            description.Width = 16;
            description.Height = 16;
            description.Format = Diligent::TEX_FORMAT_RGBA8_UNORM;
            description.BindFlags =
                Diligent::BIND_RENDER_TARGET | Diligent::BIND_DEPTH_STENCIL;
            const auto target =
                graph.create_transient_texture("target", description);
            std::string diagnostic;
            require(!graph.add_pass(
                        "invalid pass",
                        {{target, rendering::FrameResourceAccess::RenderTarget},
                         {target, rendering::FrameResourceAccess::DepthWrite}},
                        [](const rendering::PassExecutionContext&, std::string&)
                        { return true; },
                        diagnostic) &&
                        diagnostic.find("multiple accesses") != std::string::npos,
                    "frame graph accepted conflicting declarations for one resource");
        }
    } // namespace

    void register_frame_coordinator_tests(std::vector<TestCase>& r_tests)
    {
        r_tests.push_back(
            {"renderer", "frame-graph-dependencies",
             frame_graph_compiles_producer_before_reader});
        r_tests.push_back(
            {"renderer", "frame-graph-uninitialized-read",
             frame_graph_rejects_reads_without_a_producer});
        r_tests.push_back(
            {"renderer", "frame-graph-pass-failure",
             frame_graph_surfaces_pass_failures});
        r_tests.push_back(
            {"renderer", "frame-graph-duplicate-access",
             frame_graph_rejects_duplicate_accesses});
    }
} // namespace Wesd::tests
