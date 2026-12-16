#include "wednesday/application/Project.hpp"

#include "wednesday/scene/PhysicsNodes.hpp"
#include "wednesday/serialization/SceneSerializer.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace Wesd
{
    namespace
    {
        constexpr math::Real rigid_basis_tolerance = 1.0e-3f;

        math::Quaternion rotation_from_basis(const math::Basis& p_basis)
        {
            const math::Vector3 x = p_basis.x_axis;
            const math::Vector3 y = p_basis.y_axis;
            const math::Vector3 z = p_basis.z_axis;
            if (!x.is_finite() || !y.is_finite() || !z.is_finite() ||
                std::abs(x.length() - 1.0f) > rigid_basis_tolerance ||
                std::abs(y.length() - 1.0f) > rigid_basis_tolerance ||
                std::abs(z.length() - 1.0f) > rigid_basis_tolerance ||
                std::abs(x.dot(y)) > rigid_basis_tolerance ||
                std::abs(y.dot(z)) > rigid_basis_tolerance ||
                std::abs(z.dot(x)) > rigid_basis_tolerance ||
                std::abs(p_basis.determinant() - 1.0f) >
                    rigid_basis_tolerance * 3.0f)
            {
                throw std::invalid_argument(
                    "physics body transforms must have unit scale and no shear or reflection");
            }

            const math::Real m00 = x.x;
            const math::Real m01 = y.x;
            const math::Real m02 = z.x;
            const math::Real m10 = x.y;
            const math::Real m11 = y.y;
            const math::Real m12 = z.y;
            const math::Real m20 = x.z;
            const math::Real m21 = y.z;
            const math::Real m22 = z.z;
            math::Quaternion rotation;
            const math::Real trace = m00 + m11 + m22;
            if (trace > 0.0f)
            {
                const math::Real s = std::sqrt(trace + 1.0f) * 2.0f;
                rotation = {
                    (m21 - m12) / s,
                    (m02 - m20) / s,
                    (m10 - m01) / s,
                    0.25f * s
                };
            }
            else if (m00 > m11 && m00 > m22)
            {
                const math::Real s = std::sqrt(1.0f + m00 - m11 - m22) * 2.0f;
                rotation = {
                    0.25f * s,
                    (m01 + m10) / s,
                    (m02 + m20) / s,
                    (m21 - m12) / s
                };
            }
            else if (m11 > m22)
            {
                const math::Real s = std::sqrt(1.0f + m11 - m00 - m22) * 2.0f;
                rotation = {
                    (m01 + m10) / s,
                    0.25f * s,
                    (m12 + m21) / s,
                    (m02 - m20) / s
                };
            }
            else
            {
                const math::Real s = std::sqrt(1.0f + m22 - m00 - m11) * 2.0f;
                rotation = {
                    (m02 + m20) / s,
                    (m12 + m21) / s,
                    0.25f * s,
                    (m10 - m01) / s
                };
            }
            return rotation.normalized();
        }

        physics::Pose to_physics_pose(const math::Transform3D& p_transform)
        {
            return {
                p_transform.origin,
                rotation_from_basis(p_transform.basis)
            };
        }

        math::Transform3D from_physics_pose(const physics::Pose& p_pose)
        {
            return {
                math::Basis::from_quaternion(p_pose.rotation),
                p_pose.position
            };
        }
    } // namespace

    Project::Project(ProjectConfig p_config)
        : m_config(std::move(p_config))
    {
        if (m_config.window_width == 0 || m_config.window_height == 0)
            throw std::invalid_argument("project window dimensions must be positive");
    }

    void Project::initialise()
    {
        if (m_initialised)
            throw std::logic_error("project is already initialised");

        if (!m_config.scene_path.empty() && m_initial_world)
            throw std::logic_error(
                "project cannot use both a configured scene and a programmatic initial world");
        m_physics_accumulator = 0.0;

        std::unique_ptr<scene::World> world = std::move(m_initial_world);
        if (!world && !m_config.scene_path.empty())
            world = serialization::load_scene_file(
                m_config.scene_path,
                [this](const std::filesystem::path& p_asset_path)
                {
                    if (!m_static_scene_loader)
                        throw std::runtime_error(
                            "scene contains a static mesh but no asset loader is configured");
                    if (m_config.asset_root.empty())
                        throw std::logic_error(
                            "project asset root is required to load static mesh nodes");
                    return m_static_scene_loader(
                        std::filesystem::absolute(m_config.asset_root) / p_asset_path);
                });

        if (world)
        {
            m_scene_host = std::make_unique<scene::SceneHost>(std::move(world));
            m_initialised = true;
            try
            {
                m_scene_host->start();
            }
            catch (...)
            {
                m_scene_host.reset();
                m_initialised = false;
                throw;
            }
        }
        else
        {
            m_initialised = true;
        }
    }

    bool Project::process(float p_delta)
    {
        if (!m_initialised)
            throw std::logic_error("project must be initialised before processing");
        if (!std::isfinite(p_delta) || p_delta < 0.0f)
            throw std::invalid_argument("project process delta must be finite and non-negative");
        return m_running;
    }

    bool Project::begin_frame(float p_delta)
    {
        (void)p_delta;
        return m_running;
    }

    bool Project::end_frame(float p_delta)
    {
        (void)p_delta;
        return m_running;
    }

    bool Project::physics_process(float p_fixed_delta)
    {
        (void)p_fixed_delta;
        return m_running;
    }

    bool Project::run_frame(
        float p_delta,
        float p_physics_fixed_step,
        std::uint32_t p_max_physics_steps)
    {
        if (!std::isfinite(p_delta) || p_delta < 0.0f)
            throw std::invalid_argument("project process delta must be finite and non-negative");
        if (!std::isfinite(p_physics_fixed_step) || p_physics_fixed_step <= 0.0f)
            throw std::invalid_argument("physics fixed step must be finite and positive");
        if (p_max_physics_steps == 0)
            throw std::invalid_argument("maximum physics steps must be positive");

        if (!begin_frame(p_delta) || !process(p_delta))
            return false;

        synchronize_physics_bodies(0.0f);
        const double fixed_step = p_physics_fixed_step;
        m_physics_accumulator += static_cast<double>(p_delta);
        std::uint32_t physics_steps = 0;
        while (m_physics_accumulator >= fixed_step &&
               physics_steps < p_max_physics_steps)
        {
            if (!physics_process(static_cast<float>(fixed_step)))
                return false;
            synchronize_physics_bodies(static_cast<float>(fixed_step));
            if (m_physics_world)
                m_physics_world->step(static_cast<float>(fixed_step));
            synchronize_dynamic_body_transforms();
            m_physics_accumulator -= fixed_step;
            ++physics_steps;
        }
        if (physics_steps == p_max_physics_steps &&
            m_physics_accumulator >= fixed_step)
        {
            m_physics_accumulator = std::fmod(m_physics_accumulator, fixed_step);
        }

        if (m_scene_host)
        {
            m_scene_host->process(p_delta);
            synchronize_physics_bodies(0.0f);
            synchronize_dynamic_body_transforms();
        }
        if (!end_frame(p_delta))
            return false;
        synchronize_physics_bodies(0.0f);
        synchronize_dynamic_body_transforms();
        return is_running();
    }

    void Project::finalise()
    {
        if (!m_initialised)
            return;
        clear_physics_bodies();
        if (m_scene_host)
        {
            m_scene_host->stop();
            m_scene_host.reset();
        }
        m_physics_world.reset();
        m_physics_accumulator = 0.0;
        m_initialised = false;
    }

    const ProjectConfig& Project::configuration() const noexcept
    {
        return m_config;
    }

    InputBus& Project::input()
    {
        if (m_input == nullptr)
            throw std::logic_error("project input is not attached to an application host");
        return *m_input;
    }

    DisplayManager& Project::display()
    {
        if (m_display == nullptr)
            throw std::logic_error("project does not have an application display");
        return *m_display;
    }

    physics::PhysicsWorld& Project::physics_world()
    {
        if (!m_initialised)
            throw std::logic_error(
                "project must be initialized before accessing physics");
        if (!m_physics_world)
            m_physics_world = std::make_unique<physics::PhysicsWorld>(
                m_config.physics_world);
        return *m_physics_world;
    }

    void Project::request_cursor_capture(bool p_captured) noexcept
    {
        m_cursor_capture_request = p_captured;
    }

    void Project::set_input(InputBus* p_input) noexcept
    {
        m_input = p_input;
    }

    void Project::set_display(DisplayManager* p_display) noexcept
    {
        m_display = p_display;
    }

    std::optional<bool> Project::take_cursor_capture_request() noexcept
    {
        std::optional<bool> request = m_cursor_capture_request;
        m_cursor_capture_request.reset();
        return request;
    }

    void Project::set_static_scene_loader(
        serialization::StaticSceneAssetLoader p_loader)
    {
        if (m_initialised)
            throw std::logic_error(
                "static scene loader must be set before project initialization");
        if (!p_loader)
            throw std::invalid_argument("static scene loader cannot be empty");
        m_static_scene_loader = std::move(p_loader);
    }

    void Project::set_initial_world(std::unique_ptr<scene::World> p_world)
    {
        if (m_initialised)
            throw std::logic_error(
                "project initial world must be set before initialization");
        if (!p_world)
            throw std::invalid_argument("project initial world cannot be null");
        if (m_initial_world)
            throw std::logic_error("project initial world is already set");
        m_initial_world = std::move(p_world);
    }

    scene::SceneHost& Project::scene_host()
    {
        if (!m_scene_host)
            throw std::logic_error("project does not have an active scene");
        return *m_scene_host;
    }

    const scene::SceneHost& Project::scene_host() const
    {
        if (!m_scene_host)
            throw std::logic_error("project does not have an active scene");
        return *m_scene_host;
    }

    void Project::synchronize_physics_bodies(float p_delta)
    {
        if (!m_scene_host)
            return;

        scene::World& world = m_scene_host->active_world();
        std::vector<std::pair<scene::NodeHandle, scene::PhysicsBodyNode*>> nodes;
        world.visit_parent_first([&nodes](scene::NodeHandle p_handle, scene::Node& p_node)
        {
            if (auto* body = dynamic_cast<scene::PhysicsBodyNode*>(&p_node))
                nodes.emplace_back(p_handle, body);
        });
        if (nodes.empty() && m_physics_bodies.empty())
            return;
        if (!m_physics_world)
            m_physics_world = std::make_unique<physics::PhysicsWorld>(
                m_config.physics_world);

        for (auto binding = m_physics_bodies.begin();
             binding != m_physics_bodies.end();)
        {
            const auto node = std::find_if(
                nodes.begin(), nodes.end(),
                [binding](const auto& p_entry)
                {
                    return p_entry.first == binding->node;
                });
            const bool stale = node == nodes.end() ||
                node->second->settings_revision() != binding->settings_revision ||
                !m_physics_world->is_valid(binding->body);
            if (!stale)
            {
                ++binding;
                continue;
            }

            if (node != nodes.end())
                node->second->update_physics_handle({});
            if (m_physics_world->is_valid(binding->body))
                m_physics_world->destroy_body(binding->body);
            binding = m_physics_bodies.erase(binding);
        }

        for (const auto& [handle, node] : nodes)
        {
            const auto binding = std::find_if(
                m_physics_bodies.begin(), m_physics_bodies.end(),
                [handle](const PhysicsBodyBinding& p_binding)
                {
                    return p_binding.node == handle;
                });
            if (binding != m_physics_bodies.end())
                continue;

            physics::BodyDescription description = node->body_description();
            description.pose = to_physics_pose(world.global_transform(handle));
            const physics::BodyHandle body =
                m_physics_world->create_body(description);
            try
            {
                m_physics_bodies.push_back({
                    handle, body, node->settings_revision()
                });
            }
            catch (...)
            {
                m_physics_world->destroy_body(body);
                throw;
            }
            node->update_physics_handle(body);
        }

        if (p_delta <= 0.0f)
            return;
        for (const PhysicsBodyBinding& binding : m_physics_bodies)
        {
            auto* node = dynamic_cast<scene::PhysicsBodyNode*>(
                world.try_get(binding.node));
            if (node == nullptr)
                continue;
            const physics::Pose pose =
                to_physics_pose(world.global_transform(binding.node));
            if (node->motion_type() == physics::MotionType::Kinematic)
                m_physics_world->move_kinematic(binding.body, pose, p_delta);
            else if (node->motion_type() == physics::MotionType::Static)
                m_physics_world->set_pose(binding.body, pose);
        }
    }

    void Project::synchronize_dynamic_body_transforms()
    {
        if (!m_scene_host || !m_physics_world)
            return;

        scene::World& world = m_scene_host->active_world();
        for (const PhysicsBodyBinding& binding : m_physics_bodies)
        {
            auto* node = dynamic_cast<scene::PhysicsBodyNode*>(
                world.try_get(binding.node));
            if (node == nullptr ||
                node->motion_type() != physics::MotionType::Dynamic ||
                !m_physics_world->is_valid(binding.body))
            {
                continue;
            }

            const math::Transform3D global_pose =
                from_physics_pose(m_physics_world->pose(binding.body));
            const scene::NodeHandle parent = node->parent();
            const math::Transform3D local_pose = parent.is_valid()
                ? world.global_transform(parent).inverse() * global_pose
                : global_pose;
            node->set_local_transform(local_pose);
        }
    }

    void Project::clear_physics_bodies()
    {
        if (m_scene_host)
        {
            scene::World& world = m_scene_host->active_world();
            for (const PhysicsBodyBinding& binding : m_physics_bodies)
            {
                if (auto* node = dynamic_cast<scene::PhysicsBodyNode*>(
                        world.try_get(binding.node)))
                {
                    node->update_physics_handle({});
                }
                if (m_physics_world &&
                    m_physics_world->is_valid(binding.body))
                {
                    m_physics_world->destroy_body(binding.body);
                }
            }
        }
        m_physics_bodies.clear();
    }

    void Project::request_scene_change(const std::filesystem::path& p_scene_path)
    {
        if (!m_initialised || !m_scene_host)
            throw std::logic_error(
                "scene changes require an initialized project with an active scene");
        if (p_scene_path.empty() || p_scene_path.is_absolute() ||
            p_scene_path.has_root_path())
        {
            throw std::invalid_argument(
                "scene change path must be relative to the project manifest");
        }
        for (const auto& component : p_scene_path)
        {
            if (component == "..")
                throw std::invalid_argument(
                    "scene change path cannot escape the project directory");
        }

        std::filesystem::path project_directory =
            std::filesystem::current_path();
        if (!m_config.project_path.empty())
        {
            project_directory =
                std::filesystem::absolute(m_config.project_path).parent_path();
        }
        std::unique_ptr<scene::World> world =
            serialization::load_scene_file(
                project_directory / p_scene_path,
                [this](const std::filesystem::path& p_asset_path)
                {
                    if (!m_static_scene_loader)
                        throw std::runtime_error(
                            "scene contains a static mesh but no asset loader is configured");
                    if (m_config.asset_root.empty())
                        throw std::logic_error(
                            "project asset root is required to load static mesh nodes");
                    return m_static_scene_loader(
                        std::filesystem::absolute(m_config.asset_root) / p_asset_path);
                });
        m_scene_host->request_replace(std::move(world));
    }

    bool Project::is_running() const noexcept
    {
        return m_running;
    }

    bool Project::is_initialised() const noexcept
    {
        return m_initialised;
    }

    void Project::request_quit() noexcept
    {
        m_running = false;
    }
} // namespace Wesd
