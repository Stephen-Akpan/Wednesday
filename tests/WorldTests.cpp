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

        void global_transform_composes_rotation_and_scale(const TestOptions&)
        {
            World world;
            const NodeHandle parent = world.add_child(
                world.root(), std::make_unique<Node>("rotated-parent"));
            const NodeHandle child = world.add_child(
                parent, std::make_unique<Node>("offset-child"));

            const math::Quaternion rotation = math::Quaternion::from_axis_angle(
                { 0.0f, 0.0f, 1.0f }, math::radians(90.0f));
            const math::Basis basis = math::Basis::from_quaternion(rotation) *
                math::Basis::from_scale({ 2.0f, 2.0f, 2.0f });
            world.try_get(parent)->set_local_transform(
                { basis, { 10.0f, 0.0f, 0.0f } });
            world.try_get(child)->set_local_position({ 1.0f, 0.0f, 0.0f });

            const math::Transform3D global = world.global_transform(child);
            require(global.origin.is_equal_approx({ 10.0f, 2.0f, 0.0f }),
                "global transform did not compose parent rotation and scale");
            require(global.basis.x_axis.is_equal_approx({ 0.0f, 2.0f, 0.0f }),
                "global basis did not compose parent rotation and scale");
        }

        void persistent_ids_are_unique_and_resolvable(const TestOptions&)
        {
            World world;
            const NodeHandle first = world.add_child(
                world.root(), std::make_unique<Node>("first"), 44);
            require(world.find_by_persistent_id(44) == first,
                "persistent ID did not resolve to its runtime handle");

            bool duplicate_rejected = false;
            try
            {
                world.add_child(world.root(), std::make_unique<Node>("duplicate"), 44);
            }
            catch (const std::invalid_argument&)
            {
                duplicate_rejected = true;
            }
            require(duplicate_rejected, "duplicate persistent ID was accepted");
        }

        void reparent_preserves_local_transform_and_rejects_cycles(const TestOptions&)
        {
            World world;
            const NodeHandle first_parent = world.add_child(
                world.root(), std::make_unique<Node>("first-parent"));
            const NodeHandle second_parent = world.add_child(
                world.root(), std::make_unique<Node>("second-parent"));
            const NodeHandle child = world.add_child(
                first_parent, std::make_unique<Node>("child"));

            world.try_get(first_parent)->set_local_position({ 10.0f, 0.0f, 0.0f });
            world.try_get(second_parent)->set_local_position({ 20.0f, 0.0f, 0.0f });
            world.try_get(child)->set_local_position({ 3.0f, 0.0f, 0.0f });
            world.reparent(child, second_parent);

            require(world.try_get(child)->parent() == second_parent,
                "reparent did not update the parent handle");
            require(world.try_get(child)->local_position() == math::Vector3(3.0f, 0.0f, 0.0f),
                "reparent changed the local transform");
            require(world.global_position(child) == math::Vector3(23.0f, 0.0f, 0.0f),
                "reparent did not use the new ancestor transform");

            bool cycle_rejected = false;
            try
            {
                world.reparent(second_parent, child);
            }
            catch (const std::invalid_argument&)
            {
                cycle_rejected = true;
            }
            require(cycle_rejected, "cyclic reparent was accepted");
        }

        void reparent_during_traversal_is_deferred(const TestOptions&)
        {
            World world;
            const NodeHandle first_parent = world.add_child(
                world.root(), std::make_unique<Node>("first"));
            const NodeHandle second_parent = world.add_child(
                world.root(), std::make_unique<Node>("second"));
            const NodeHandle child = world.add_child(
                first_parent, std::make_unique<Node>("child"));
            std::vector<std::string> visited;

            world.visit_parent_first([&](NodeHandle handle, Node& node)
            {
                visited.push_back(node.name());
                if (handle == child)
                    world.reparent(child, second_parent);
            });

            require(visited == std::vector<std::string>({
                "root", "first", "child", "second"
            }), "reparent changed the active traversal");
            require(world.try_get(child)->parent() == second_parent,
                "queued reparent was not committed at the safe point");

            visited.clear();
            world.visit_parent_first([&visited](NodeHandle, Node& node)
            {
                visited.push_back(node.name());
            });
            require(visited == std::vector<std::string>({
                "root", "first", "second", "child"
            }), "next traversal did not reflect the committed reparent");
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
            bool node_identity_rejected = false;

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

                try
                {
                    node->handle();
                }
                catch (const std::logic_error&)
                {
                    node_identity_rejected = true;
                }
            });
            worker.join();

            require(world_rejected, "world accepted access from a non-owner thread");
            require(node_rejected, "node accepted access from a non-owner thread");
            require(node_identity_rejected, "node identity access bypassed thread confinement");
        }
    }

    void register_world_tests(std::vector<TestCase>& r_tests)
    {
        r_tests.push_back({ "world", "generational-handles", handles_are_world_scoped_and_generational });
        r_tests.push_back({ "world", "global-position", global_position_includes_all_ancestors });
        r_tests.push_back({ "world", "global-transform", global_transform_composes_rotation_and_scale });
        r_tests.push_back({ "world", "persistent-ids", persistent_ids_are_unique_and_resolvable });
        r_tests.push_back({ "world", "reparent-and-cycle", reparent_preserves_local_transform_and_rejects_cycles });
        r_tests.push_back({ "world", "deferred-reparent", reparent_during_traversal_is_deferred });
        r_tests.push_back({ "world", "traversal-order", traversal_order_is_deterministic });
        r_tests.push_back({ "world", "safe-point-mutations", traversal_mutations_commit_at_safe_points });
        r_tests.push_back({ "world", "owner-thread", world_and_node_access_stay_on_the_owner_thread });
    }
}
