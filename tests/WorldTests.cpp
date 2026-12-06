#include "TestAssertions.hpp"
#include "TestRunner.hpp"

#include "wednesday/scene/World.hpp"

#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace Wesd::tests
{
    namespace
    {
        using scene::Node;
        using scene::NodeHandle;
        using scene::World;

        void handles_are_world_scoped_and_generational(const TestOptions&)
        {
            World first;
            World second;
            const NodeHandle original = first.add_child(
                first.root(), std::make_unique<Node>("original"));
            require(first.is_valid(original), "new node handle was invalid");
            require(!second.is_valid(original), "another world accepted a foreign handle");

            first.remove_subtree(original);
            require(!first.is_valid(original), "removed node handle remained valid");

            bool stale_removal_rejected = false;
            try
            {
                first.remove_subtree(original);
            }
            catch (const std::invalid_argument&)
            {
                stale_removal_rejected = true;
            }
            require(stale_removal_rejected, "stale node removal was not reported");

            const NodeHandle replacement = first.add_child(
                first.root(), std::make_unique<Node>("replacement"));
            require(first.is_valid(replacement), "replacement node handle was invalid");
            require(original != replacement, "recycled slot reused the stale handle");
        }

        void global_position_includes_all_ancestors(const TestOptions&)
        {
            World world;
            const NodeHandle parent = world.add_child(
                world.root(), std::make_unique<Node>("parent"));
            const NodeHandle child = world.add_child(
                parent, std::make_unique<Node>("child"));
            const NodeHandle grandchild = world.add_child(
                child, std::make_unique<Node>("grandchild"));

            world.try_get(parent)->set_local_position({ 3.0f, 0.0f, 0.0f });
            world.try_get(child)->set_local_position({ 0.0f, 4.0f, 0.0f });
            world.try_get(grandchild)->set_local_position({ 0.0f, 0.0f, 5.0f });

            require(world.global_position(grandchild) == math::Vector3(3.0f, 4.0f, 5.0f),
                "grandchild position did not compose through every ancestor");
        }

        void traversal_order_is_deterministic(const TestOptions&)
        {
            World world;
            const NodeHandle first = world.add_child(
                world.root(), std::make_unique<Node>("first"));
            const NodeHandle second = world.add_child(
                world.root(), std::make_unique<Node>("second"));
            world.add_child(first, std::make_unique<Node>("grandchild"));

            std::vector<std::string> order;
            world.visit_parent_first([&order](NodeHandle, Node& node)
            {
                order.push_back(node.name());
            });
            require(order == std::vector<std::string>({
                "root", "first", "grandchild", "second"
            }), "parent-first traversal order was not stable");

            order.clear();
            world.visit_children_first([&order](NodeHandle, Node& node)
            {
                order.push_back(node.name());
            });
            require(order == std::vector<std::string>({
                "grandchild", "first", "second", "root"
            }), "children-first traversal order was not stable");
        }

        void traversal_mutations_commit_at_safe_points(const TestOptions&)
        {
            World world;
            const NodeHandle removed = world.add_child(
                world.root(), std::make_unique<Node>("remove-me"));
            NodeHandle added;
            std::vector<std::string> visited;

            world.visit_parent_first([&](NodeHandle handle, Node& node)
            {
                visited.push_back(node.name());
                if (handle == world.root())
                    added = world.add_child(handle, std::make_unique<Node>("added-later"));
                if (handle == removed)
                    world.remove_subtree(handle);
            });

            require(visited == std::vector<std::string>({ "root", "remove-me" }),
                "deferred insertion changed the active traversal");
            require(world.is_valid(added), "deferred insertion was not committed");
            require(!world.is_valid(removed), "deferred subtree removal was not committed");

            visited.clear();
            world.visit_parent_first([&visited](NodeHandle, Node& node)
            {
                visited.push_back(node.name());
            });
            require(visited == std::vector<std::string>({ "root", "added-later" }),
                "committed tree did not match the next traversal");
        }

        void world_and_node_access_stay_on_the_owner_thread(const TestOptions&)
        {
            World world;
            const NodeHandle node_handle = world.add_child(
                world.root(), std::make_unique<Node>("thread-check"));
            Node* node = world.try_get(node_handle);
            bool world_rejected = false;
            bool node_rejected = false;

            std::thread worker([&]()
            {
                try
                {
                    world.try_get(node_handle);
                }
                catch (const std::logic_error&)
                {
                    world_rejected = true;
                }

                try
                {
                    node->local_position();
                }
                catch (const std::logic_error&)
                {
                    node_rejected = true;
                }
            });
            worker.join();

            require(world_rejected, "world accepted access from a non-owner thread");
            require(node_rejected, "node accepted access from a non-owner thread");
        }
    }

    void register_world_tests(std::vector<TestCase>& r_tests)
    {
        r_tests.push_back({ "world", "generational-handles", handles_are_world_scoped_and_generational });
        r_tests.push_back({ "world", "global-position", global_position_includes_all_ancestors });
        r_tests.push_back({ "world", "traversal-order", traversal_order_is_deterministic });
        r_tests.push_back({ "world", "safe-point-mutations", traversal_mutations_commit_at_safe_points });
        r_tests.push_back({ "world", "owner-thread", world_and_node_access_stay_on_the_owner_thread });
    }
}
