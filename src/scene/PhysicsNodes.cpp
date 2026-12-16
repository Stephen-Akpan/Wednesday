#include "wednesday/scene/PhysicsNodes.hpp"

#include <limits>
#include <stdexcept>
#include <utility>

namespace Wesd::scene
{
    namespace
    {
        void validate_motion_type(physics::MotionType p_motion_type)
        {
            switch (p_motion_type)
            {
            case physics::MotionType::Static:
            case physics::MotionType::Kinematic:
            case physics::MotionType::Dynamic:
                return;
            }
            throw std::invalid_argument("invalid physics body motion type");
        }
    } // namespace

    PhysicsBodyNode::PhysicsBodyNode(std::string p_name)
        : Node(std::move(p_name))
    {
    }

    physics::MotionType PhysicsBodyNode::motion_type() const
    {
        verify_owner_thread();
        return m_motion_type;
    }

    const physics::Shape& PhysicsBodyNode::shape() const
    {
        verify_owner_thread();
        return m_shape;
    }

    math::Real PhysicsBodyNode::mass() const
    {
        verify_owner_thread();
        return m_mass;
    }

    physics::BodyDescription PhysicsBodyNode::body_description() const
    {
        verify_owner_thread();
        return { m_motion_type, m_shape, {}, m_mass };
    }

    physics::BodyHandle PhysicsBodyNode::physics_handle() const
    {
        verify_owner_thread();
        return m_physics_handle;
    }

    std::uint64_t PhysicsBodyNode::settings_revision() const
    {
        verify_owner_thread();
        return m_settings_revision;
    }

    void PhysicsBodyNode::set_motion_type(physics::MotionType p_motion_type)
    {
        verify_owner_thread();
        validate_motion_type(p_motion_type);
        if (m_motion_type == p_motion_type)
            return;
        update_settings_revision();
        m_motion_type = p_motion_type;
    }

    void PhysicsBodyNode::set_shape(physics::Shape p_shape)
    {
        verify_owner_thread();
        physics::validate_shape(p_shape);
        if (m_shape == p_shape)
            return;
        update_settings_revision();
        m_shape = std::move(p_shape);
    }

    void PhysicsBodyNode::set_mass(math::Real p_mass)
    {
        verify_owner_thread();
        if (!math::is_finite(p_mass) || p_mass <= 0.0f)
            throw std::invalid_argument(
                "physics body mass must be finite and positive");
        if (m_mass == p_mass)
            return;
        update_settings_revision();
        m_mass = p_mass;
    }

    void PhysicsBodyNode::update_physics_handle(
        physics::BodyHandle p_handle) noexcept
    {
        m_physics_handle = p_handle;
    }

    void PhysicsBodyNode::update_settings_revision()
    {
        if (m_settings_revision == std::numeric_limits<std::uint64_t>::max())
            throw std::overflow_error(
                "physics body settings revision space exhausted");
        ++m_settings_revision;
    }
} // namespace Wesd::scene
