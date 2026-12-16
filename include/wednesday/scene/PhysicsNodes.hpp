#pragma once

#include "wednesday/physics/PhysicsWorld.hpp"
#include "wednesday/scene/World.hpp"

#include <cstdint>
#include <string>

namespace Wesd
{
    class Project;
}

namespace Wesd::scene
{
    class PhysicsBodyNode final : public Node
    {
    public:
        explicit PhysicsBodyNode(std::string p_name);

        physics::MotionType motion_type() const;
        const physics::Shape& shape() const;
        math::Real mass() const;
        physics::BodyDescription body_description() const;
        physics::BodyHandle physics_handle() const;
        std::uint64_t settings_revision() const;

        void set_motion_type(physics::MotionType p_motion_type);
        void set_shape(physics::Shape p_shape);
        void set_mass(math::Real p_mass);

    private:
        friend class ::Wesd::Project;

        void update_physics_handle(physics::BodyHandle p_handle) noexcept;
        void update_settings_revision();

        physics::MotionType m_motion_type = physics::MotionType::Static;
        physics::Shape m_shape = physics::BoxShape{};
        math::Real m_mass = 1.0f;
        physics::BodyHandle m_physics_handle;
        std::uint64_t m_settings_revision = 1;
    };
} // namespace Wesd::scene
