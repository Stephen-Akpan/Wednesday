#include "TestAssertions.hpp"
#include "TestRunner.hpp"

#include "wednesday/scene/SceneHost.hpp"

#include <functional>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace Wesd::tests
{
    namespace
    {
        using scene::Node;
        using scene::NodeHandle;
        using scene::SceneHost;
        using scene::World;

        class LifecycleNode final : public Node
        {
        public:
            LifecycleNode(std::string p_name, std::vector<std::string>& r_events)
                : Node(std::move(p_name)), m_events(r_events)
            {
            }

            std::function<void()> enter;
            std::function<void(float)> process;
            std::function<void()> exit;

        protected:
            void on_enter_tree() override
            {
                m_events.push_back(name() + ":enter");
                if (enter)
                    enter();
            }

            void on_process(float p_delta) override
            {
                m_events.push_back(name() + ":process");
                if (process)
                    process(p_delta);
            }

            void on_exit_tree() override
            {
                m_events.push_back(name() + ":exit");
                if (exit)
                    exit();
            }

        private:
            std::vector<std::string>& m_events;
        };

        void world_lifecycle_is_ordered_and_variable_step(const TestOptions&)
        {
            std::vector<std::string> events;
            World world;
            const NodeHandle parent = world.add_child(
                world.root(), std::make_unique<LifecycleNode>("parent", events));
            const NodeHandle child = world.add_child(
                parent, std::make_unique<LifecycleNode>("child", events));

            world.enter_tree();
            require(events == std::vector<std::string>({
                "parent:enter", "child:enter"
            }), "enter callbacks were not parent-first");
            require(world.is_entered(), "world did not record entered state");

            world.process_tree(0.25f);
            require(events == std::vector<std::string>({
                "parent:enter", "child:enter",
                "parent:process", "child:process"
            }), "process callbacks were not parent-first");

            world.exit_tree();
            require(events == std::vector<std::string>({
                "parent:enter", "child:enter",
                "parent:process", "child:process",
                "child:exit", "parent:exit"
            }), "exit callbacks were not child-first");
            require(!world.is_entered(), "world remained entered after exit");
        }

        void lifecycle_validates_delta_and_state(const TestOptions&)
        {
            World world;
            bool not_entered_rejected = false;
            try
            {
                world.process_tree(0.0f);
            }
            catch (const std::logic_error&)
            {
                not_entered_rejected = true;
            }
            require(not_entered_rejected, "processing an inactive world was accepted");

            world.enter_tree();
            for (float delta : { -1.0f, std::numeric_limits<float>::infinity() })
            {
                bool invalid_delta_rejected = false;
                try
                {
                    world.process_tree(delta);
                }
                catch (const std::invalid_argument&)
                {
                    invalid_delta_rejected = true;
                }
                require(invalid_delta_rejected, "invalid process delta was accepted");
            }
            world.exit_tree();
        }

        void active_world_applies_node_changes_at_safe_points(const TestOptions&)
        {
            std::vector<std::string> events;
            World world;
            const NodeHandle source = world.add_child(
                world.root(), std::make_unique<LifecycleNode>("source", events));
            NodeHandle inserted;
            static_cast<LifecycleNode*>(world.try_get(source))->process =
                [&world, &events, &inserted](float)
            {
                if (inserted.is_valid())
                    return;
                inserted = world.add_child(
                    world.root(), std::make_unique<LifecycleNode>("inserted", events));
            };

            world.enter_tree();
            world.process_tree(0.1f);
            require(world.is_valid(inserted), "active-world insertion was not committed");
            require(events.back() == "inserted:enter",
                "inserted node did not enter after the active process pass");

            world.remove_subtree(inserted);
            require(!world.is_valid(inserted), "active-world removal did not invalidate its handle");
            require(events.back() == "inserted:exit",
                "removed active node did not exit before destruction");
            world.exit_tree();
        }

        void failed_entry_rolls_back_entered_nodes(const TestOptions&)
        {
            std::vector<std::string> events;
            World world;
            const NodeHandle first = world.add_child(
                world.root(), std::make_unique<LifecycleNode>("first", events));
            auto failing = std::make_unique<LifecycleNode>("failing", events);
            failing->enter = []() { throw std::runtime_error("entry failure"); };
            world.add_child(world.root(), std::move(failing));

            bool failure_reported = false;
            try
            {
                world.enter_tree();
            }
            catch (const std::runtime_error&)
            {
                failure_reported = true;
            }
            require(failure_reported, "node entry failure was hidden");
            require(!world.is_entered(), "failed world entry left the world active");
            require(events == std::vector<std::string>({
                "first:enter", "failing:enter", "first:exit"
            }), "failed entry did not roll back successfully entered nodes");
            require(world.is_valid(first), "entry rollback unexpectedly destroyed nodes");
        }

        void failed_active_insertion_discards_queued_descendants(const TestOptions&)
        {
            std::vector<std::string> events;
            World world;
            world.enter_tree();

            auto failing = std::make_unique<LifecycleNode>("failing", events);
            failing->enter = [&world]()
            {
                const NodeHandle parent = world.find_by_persistent_id(50);
                world.add_child(parent, std::make_unique<Node>("queued-child"), 51);
                throw std::runtime_error("entry failure");
            };

            bool failure_reported = false;
            try
            {
                world.add_child(world.root(), std::move(failing), 50);
            }
            catch (const std::runtime_error&)
            {
                failure_reported = true;
            }
            require(failure_reported, "failed active insertion hid the entry error");
            require(!world.find_by_persistent_id(50).is_valid() &&
                !world.find_by_persistent_id(51).is_valid(),
                "failed active insertion left orphaned nodes or IDs");
            world.exit_tree();
        }

        void process_failure_still_commits_requested_mutations(const TestOptions&)
        {
            std::vector<std::string> events;
            World world;
            const NodeHandle source = world.add_child(
                world.root(), std::make_unique<LifecycleNode>("source", events));
            auto* source_node = static_cast<LifecycleNode*>(world.try_get(source));
            NodeHandle inserted;
            source_node->process = [&world, &inserted, source_node](float)
            {
                if (!inserted.is_valid())
                    inserted = world.add_child(
                        source_node->handle(),
                        std::make_unique<Node>("inserted"));
                throw std::runtime_error("process failure");
            };
            world.enter_tree();

            bool failure_reported = false;
            try
            {
                world.process_tree(0.1f);
            }
            catch (const std::runtime_error&)
            {
                failure_reported = true;
            }
            require(failure_reported, "process callback failure was hidden");
            require(world.is_valid(inserted),
                "safe-point mutations were dropped after process callback failure");
            world.exit_tree();
        }

        void scene_replacement_waits_for_process_to_return(const TestOptions&)
        {
            std::vector<std::string> events;
            auto old_world = std::make_unique<World>();
            auto old_node = std::make_unique<LifecycleNode>("old", events);
            LifecycleNode* old_node_ptr = old_node.get();
            old_world->add_child(old_world->root(), std::move(old_node));
            auto new_world = std::make_unique<World>();
            new_world->add_child(
                new_world->root(), std::make_unique<LifecycleNode>("new", events));

            SceneHost host(std::move(old_world));
            old_node_ptr->process = [&host, &events, &new_world](float)
            {
                events.push_back("callback:start");
                host.request_replace(std::move(new_world));
                events.push_back("callback:end");
            };
            host.start();
            host.process(1.0f);

            require(events == std::vector<std::string>({
                "old:enter", "old:process", "callback:start", "callback:end",
                "old:exit", "new:enter"
            }), "scene replacement invalidated or interrupted the old callback stack");
            host.stop();
        }
    }

    void register_scene_host_tests(std::vector<TestCase>& r_tests)
    {
        r_tests.push_back({ "world", "lifecycle-order", world_lifecycle_is_ordered_and_variable_step });
        r_tests.push_back({ "world", "lifecycle-validation", lifecycle_validates_delta_and_state });
        r_tests.push_back({ "world", "active-world-mutations", active_world_applies_node_changes_at_safe_points });
        r_tests.push_back({ "world", "entry-rollback", failed_entry_rolls_back_entered_nodes });
        r_tests.push_back({ "world", "active-insertion-rollback", failed_active_insertion_discards_queued_descendants });
        r_tests.push_back({ "world", "process-error-safe-point", process_failure_still_commits_requested_mutations });
        r_tests.push_back({ "world", "deferred-scene-replacement", scene_replacement_waits_for_process_to_return });
    }
}
