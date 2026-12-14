#include "TestAssertions.hpp"
#include "TestRunner.hpp"

#include "../src/rendering/FrameCoordinator.hpp"

#include <string>
#include <vector>

namespace Wesd::tests
{
    namespace
    {
        void frame_graph_orders_producer_before_reader(const TestOptions&)
        {
            rendering::FrameCoordinator graph;
            const auto shadow_map = graph.create_resource("shadow map");
            std::vector<std::string> executed;
            std::string diagnostic;

            require(graph.add_pass(
                        "opaque", {shadow_map}, {},
                        [&executed](std::string&)
                        {
                            executed.push_back("opaque");
                            return true;
                        },
                        diagnostic),
                    "frame graph rejected a valid reader pass");
            require(graph.add_pass(
                        "shadow", {}, {shadow_map},
                        [&executed](std::string&)
                        {
                            executed.push_back("shadow");
                            return true;
                        },
                        diagnostic),
                    "frame graph rejected a valid producer pass");
            require(graph.execute(diagnostic),
                    "frame graph failed to execute dependent passes");
            require(executed == std::vector<std::string>{"shadow", "opaque"},
                    "frame graph did not order a producer before its reader");
        }

        void frame_graph_rejects_reads_without_a_producer(const TestOptions&)
        {
            rendering::FrameCoordinator graph;
            const auto transient = graph.create_resource("transient");
            std::string diagnostic;
            require(graph.add_pass(
                        "consumer", {transient}, {},
                        [](std::string&) { return true; }, diagnostic),
                    "frame graph rejected a pass before compilation");
            require(!graph.execute(diagnostic) &&
                        diagnostic.find("before it is written") != std::string::npos,
                    "frame graph accepted an uninitialized transient read");
        }

        void frame_graph_surfaces_pass_failures(const TestOptions&)
        {
            rendering::FrameCoordinator graph;
            std::string diagnostic;
            require(graph.add_pass(
                        "failing pass", {}, {},
                        [](std::string& r_diagnostic)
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
    } // namespace

    void register_frame_coordinator_tests(std::vector<TestCase>& r_tests)
    {
        r_tests.push_back(
            {"renderer", "frame-graph-dependencies",
             frame_graph_orders_producer_before_reader});
        r_tests.push_back(
            {"renderer", "frame-graph-uninitialized-read",
             frame_graph_rejects_reads_without_a_producer});
        r_tests.push_back(
            {"renderer", "frame-graph-pass-failure",
             frame_graph_surfaces_pass_failures});
    }
} // namespace Wesd::tests
