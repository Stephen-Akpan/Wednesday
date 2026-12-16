#include "TestAssertions.hpp"
#include "TestRunner.hpp"

#include "wednesday/application/ApplicationHost.hpp"
#include "wednesday/physics/PhysicsWorld.hpp"
#include "wednesday/scene/PhysicsNodes.hpp"
#include "wednesday/scene/World.hpp"
#include "wednesday/serialization/SceneSerializer.hpp"

#include <chrono>
#include <cmath>
#include <limits>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <vector>

namespace Wesd::tests
{
    namespace
    {
        using physics::BodyDescription;
        using physics::BodyHandle;
        using physics::BoxShape;
        using physics::MotionType;
        using physics::PhysicsWorld;
        using physics::Pose;
        using physics::RaycastHit;
        using physics::SphereShape;

        void physics_body_nodes_round_trip_through_scene_serialization(
            const TestOptions&)
        {
            scene::World world;
            auto body = std::make_unique<scene::PhysicsBodyNode>("serialized-body");
            body->set_motion_type(MotionType::Dynamic);
            body->set_shape(physics::CapsuleShape{ 0.75f, 0.3f });
            body->set_mass(2.5f);
            const scene::NodeHandle body_handle =
                world.add_child(world.root(), std::move(body));

            const std::string serialized =
                serialization::serialize_scene(world);
            std::unique_ptr<scene::World> restored =
                serialization::deserialize_scene(serialized);
            const auto* restored_body =
                dynamic_cast<const scene::PhysicsBodyNode*>(
                    restored->try_get(
                        restored->find_by_persistent_id(
                            world.try_get(body_handle)->persistent_id())));
            require(restored_body != nullptr,
                "scene deserialization did not restore the physics body node");
            require(restored_body->motion_type() == MotionType::Dynamic,
                "physics motion type was not preserved");
            require(restored_body->shape() ==
                    physics::Shape{ physics::CapsuleShape{ 0.75f, 0.3f } },
                "physics shape was not preserved");
            require(std::abs(restored_body->mass() - 2.5f) < 1.0e-6f,
                "physics mass was not preserved");
        }

        struct PhysicsProjectObservation
        {
            bool fixed_callback_saw_live_body = false;
            bool old_body_released_after_scene_replacement = false;
            math::Real final_body_height = 0.0f;
        };

        class PhysicsProject final : public Project
        {
        public:
            explicit PhysicsProject(PhysicsProjectObservation& r_observation)
                : Project(ProjectConfig{}), m_observation(r_observation)
            {
                auto world = std::make_unique<scene::World>();
                auto floor = std::make_unique<scene::PhysicsBodyNode>("floor");
                floor->set_shape(BoxShape{ { 5.0f, 0.5f, 5.0f } });
                floor->set_local_position({ 0.0f, -0.5f, 0.0f });
                world->add_child(world->root(), std::move(floor));

                auto dynamic_body =
                    std::make_unique<scene::PhysicsBodyNode>("dynamic");
                dynamic_body->set_motion_type(MotionType::Dynamic);
                dynamic_body->set_local_position({ 0.0f, 3.0f, 0.0f });
                m_dynamic_body = world->add_child(
                    world->root(), std::move(dynamic_body));
                set_initial_world(std::move(world));
            }

            bool begin_frame(float p_delta) override
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
                return Project::begin_frame(p_delta);
            }

            bool physics_process(float p_fixed_delta) override
            {
                ++m_physics_ticks;
                const auto* body =
                    dynamic_cast<const scene::PhysicsBodyNode*>(
                        scene_host().active_world().try_get(m_dynamic_body));
                m_observation.fixed_callback_saw_live_body =
                    body != nullptr &&
                    physics_world().is_valid(body->physics_handle());
                return Project::physics_process(p_fixed_delta);
            }

            bool end_frame(float p_delta) override
            {
                if (!m_replacement_requested && m_physics_ticks >= 2)
                {
                    const auto* body =
                        dynamic_cast<const scene::PhysicsBodyNode*>(
                            scene_host().active_world().try_get(m_dynamic_body));
                    if (body)
                    {
                        m_observation.final_body_height =
                            body->local_position().y;
                        m_replaced_body = body->physics_handle();
                        scene_host().request_replace(
                            std::make_unique<scene::World>());
                        m_replacement_requested = true;
                    }
                }
                else if (m_replacement_requested &&
                         !m_observation.old_body_released_after_scene_replacement)
                {
                    m_observation.old_body_released_after_scene_replacement =
                        !physics_world().is_valid(m_replaced_body);
                    if (m_observation.old_body_released_after_scene_replacement)
                        request_quit();
                }
                return Project::end_frame(p_delta);
            }

            void finalise() override
            {
                if (is_initialised())
                {
                    const auto* body =
                        dynamic_cast<const scene::PhysicsBodyNode*>(
                            scene_host().active_world().try_get(m_dynamic_body));
                    if (body)
                        m_observation.final_body_height =
                            body->local_position().y;
                }
                Project::finalise();
            }

        private:
            PhysicsProjectObservation& m_observation;
            scene::NodeHandle m_dynamic_body;
            physics::BodyHandle m_replaced_body;
            std::size_t m_physics_ticks = 0;
            bool m_replacement_requested = false;
        };

        void application_host_steps_and_synchronizes_scene_bodies(
            const TestOptions&)
        {
            PhysicsProjectObservation observation;
            ApplicationHostOptions options;
            options.frame_limit = 10;
            options.physics_fixed_step = 1.0e-3f;
            options.max_physics_steps = 1;
            std::ostringstream log;
            ApplicationHost host(options, log);

            const int exit_code = host.run(
                [&observation](ProjectContext&)
                {
                    return std::make_unique<PhysicsProject>(observation);
                });
            require(exit_code == 0,
                "headless physics project did not exit successfully");
            require(observation.fixed_callback_saw_live_body,
                "physics body was not bound before the fixed callback");
            require(observation.final_body_height < 3.0f,
                "dynamic Jolt pose was not synchronized back to its scene node");
            require(observation.old_body_released_after_scene_replacement,
                "replaced scene left a live body in the physics world");
        }

        void dynamic_body_settles_on_static_box(const TestOptions&)
        {
            PhysicsWorld world;
            BodyDescription floor;
            floor.shape = BoxShape{ { 5.0f, 0.5f, 5.0f } };
            floor.pose.position = { 0.0f, -0.5f, 0.0f };
            world.create_body(floor);

            BodyDescription falling;
            falling.motion_type = MotionType::Dynamic;
            falling.shape = BoxShape{};
            falling.pose.position = { 0.0f, 4.0f, 0.0f };
            const BodyHandle body = world.create_body(falling);
            for (int step = 0; step < 240; ++step)
                world.step(1.0f / 60.0f);

            const Pose result = world.pose(body);
            require(std::abs(result.position.y - 0.5f) < 0.08f,
                "dynamic body did not settle on the static floor");
        }

        void raycast_reports_hit_body_distance_and_normal(const TestOptions&)
        {
            PhysicsWorld world;
            BodyDescription target;
            target.shape = SphereShape{ 1.0f };
            target.pose.position = { 0.0f, 0.0f, 0.0f };
            const BodyHandle body = world.create_body(target);

            RaycastHit hit;
            require(world.raycast(
                    { -3.0f, 0.0f, 0.0f },
                    { 4.0f, 0.0f, 0.0f },
                    5.0f,
                    hit),
                "raycast did not hit the sphere");
            require(hit.body == body, "raycast returned the wrong body handle");
            require(std::abs(hit.distance - 2.0f) < 0.01f,
                "raycast returned an incorrect hit distance");
            require(hit.normal.is_equal_approx({ -1.0f, 0.0f, 0.0f }),
                "raycast returned an incorrect surface normal");
            require(world.raycast(
                    { -3.0f, 0.0f, 0.0f },
                    { std::numeric_limits<float>::max(), 0.0f, 0.0f },
                    5.0f,
                    hit),
                "raycast rejected a large finite direction");
            require(std::abs(hit.distance - 2.0f) < 0.01f,
                "raycast did not safely normalize a large direction");
        }

        void all_supported_shape_types_create_bodies(const TestOptions&)
        {
            PhysicsWorld world;
            BodyDescription box;
            BodyDescription sphere;
            sphere.shape = SphereShape{ 0.75f };
            BodyDescription capsule;
            capsule.shape = physics::CapsuleShape{ 0.8f, 0.25f };

            require(world.is_valid(world.create_body(box)),
                "box body was not created");
            require(world.is_valid(world.create_body(sphere)),
                "sphere body was not created");
            require(world.is_valid(world.create_body(capsule)),
                "capsule body was not created");
        }

        void dynamic_body_responds_to_impulse(const TestOptions&)
        {
            PhysicsWorld world;
            BodyDescription description;
            description.motion_type = MotionType::Dynamic;
            const BodyHandle body = world.create_body(description);
            world.add_impulse(body, { 4.0f, 0.0f, 0.0f });
            world.step(0.1f);

            require(world.pose(body).position.x > 0.1f,
                "dynamic body did not respond to an impulse");
        }

        void handles_are_world_scoped_and_generational(const TestOptions&)
        {
            PhysicsWorld first;
            PhysicsWorld second;
            const BodyHandle original = first.create_body(BodyDescription{});
            require(first.is_valid(original), "new physics body handle was invalid");
            require(!second.is_valid(original),
                "another physics world accepted a foreign handle");

            first.destroy_body(original);
            require(!first.is_valid(original),
                "destroyed physics body handle remained valid");

            const BodyHandle replacement = first.create_body(BodyDescription{});
            require(replacement != original,
                "reused physics body slot retained its stale handle");
        }

        void invalid_physics_inputs_are_rejected(const TestOptions&)
        {
            PhysicsWorld world;
            BodyDescription invalid_mass;
            invalid_mass.motion_type = MotionType::Dynamic;
            invalid_mass.mass = 0.0f;
            bool mass_rejected = false;
            try
            {
                world.create_body(invalid_mass);
            }
            catch (const std::invalid_argument&)
            {
                mass_rejected = true;
            }
            require(mass_rejected, "zero dynamic body mass was accepted");

            BodyDescription invalid_shape;
            invalid_shape.shape = SphereShape{ 0.0f };
            bool shape_rejected = false;
            try
            {
                world.create_body(invalid_shape);
            }
            catch (const std::invalid_argument&)
            {
                shape_rejected = true;
            }
            require(shape_rejected, "zero-radius sphere was accepted");

            BodyDescription invalid_pose;
            invalid_pose.pose.rotation = {
                std::numeric_limits<float>::max(),
                std::numeric_limits<float>::max(),
                std::numeric_limits<float>::max(),
                std::numeric_limits<float>::max()
            };
            bool pose_rejected = false;
            try
            {
                world.create_body(invalid_pose);
            }
            catch (const std::invalid_argument&)
            {
                pose_rejected = true;
            }
            require(pose_rejected, "overflowing physics rotation was accepted");

            RaycastHit hit;
            bool ray_rejected = false;
            try
            {
                world.raycast({ 0.0f, 0.0f, 0.0f }, {}, 1.0f, hit);
            }
            catch (const std::invalid_argument&)
            {
                ray_rejected = true;
            }
            require(ray_rejected, "raycast accepted a zero direction");
        }

        void kinematic_body_moves_to_requested_pose(const TestOptions&)
        {
            PhysicsWorld world;
            BodyDescription description;
            description.motion_type = MotionType::Kinematic;
            const BodyHandle body = world.create_body(description);
            const Pose target{ { 3.0f, 2.0f, 1.0f }, {} };

            world.move_kinematic(body, target, 1.0f / 60.0f);
            world.step(1.0f / 60.0f);

            require(world.pose(body).position.is_equal_approx(target.position),
                "kinematic body did not reach its requested pose");
        }
    }

    void register_physics_tests(std::vector<TestCase>& r_tests)
    {
        r_tests.push_back({
            "physics", "dynamic-settles", dynamic_body_settles_on_static_box });
        r_tests.push_back({
            "physics", "raycast-hit-data", raycast_reports_hit_body_distance_and_normal });
        r_tests.push_back({
            "physics", "supported-shapes", all_supported_shape_types_create_bodies });
        r_tests.push_back({
            "physics", "dynamic-impulse", dynamic_body_responds_to_impulse });
        r_tests.push_back({
            "physics", "generational-handles", handles_are_world_scoped_and_generational });
        r_tests.push_back({
            "physics", "input-validation", invalid_physics_inputs_are_rejected });
        r_tests.push_back({
            "physics", "kinematic-movement", kinematic_body_moves_to_requested_pose });
        r_tests.push_back({
            "physics", "scene-serialization",
            physics_body_nodes_round_trip_through_scene_serialization });
        r_tests.push_back({
            "physics", "project-fixed-step",
            application_host_steps_and_synchronizes_scene_bodies });
    }
} // namespace Wesd::tests
