#pragma once

#include "wednesday/math/Quaternion.hpp"
#include "wednesday/math/Vector3.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <variant>

namespace Wesd::physics
{
    enum class MotionType
    {
        Static,
        Kinematic,
        Dynamic
    };

    struct BoxShape
    {
        math::Vector3 half_extents{ 0.5f, 0.5f, 0.5f };
        constexpr bool operator==(const BoxShape&) const noexcept = default;
    };

    struct SphereShape
    {
        math::Real radius = 0.5f;
        constexpr bool operator==(const SphereShape&) const noexcept = default;
    };

    struct CapsuleShape
    {
        math::Real half_height = 0.5f;
        math::Real radius = 0.5f;
        constexpr bool operator==(const CapsuleShape&) const noexcept = default;
    };

    using Shape = std::variant<BoxShape, SphereShape, CapsuleShape>;

    void validate_shape(const Shape& p_shape);

    struct Pose
    {
        math::Vector3 position;
        math::Quaternion rotation;
    };

    struct BodyDescription
    {
        MotionType motion_type = MotionType::Static;
        Shape shape = BoxShape{};
        Pose pose;
        math::Real mass = 1.0f;
    };

    struct PhysicsWorldConfig
    {
        math::Vector3 gravity{ 0.0f, -9.81f, 0.0f };
        std::size_t max_bodies = 1024;
        std::size_t worker_threads = 1;
        std::size_t max_body_pairs = 4096;
        std::size_t max_contact_constraints = 1024;
        std::size_t temporary_allocator_bytes = 10 * 1024 * 1024;
    };

    class BodyHandle
    {
    public:
        constexpr BodyHandle() noexcept = default;

        constexpr bool is_valid() const noexcept
        {
            return m_world_id != 0 && m_generation != 0;
        }

        constexpr bool operator==(const BodyHandle& p_other) const noexcept
        {
            return m_world_id == p_other.m_world_id &&
                m_slot == p_other.m_slot &&
                m_generation == p_other.m_generation;
        }

        constexpr bool operator!=(const BodyHandle& p_other) const noexcept
        {
            return !(*this == p_other);
        }

    private:
        friend class PhysicsWorld;

        constexpr BodyHandle(
            std::uint64_t p_world_id,
            std::uint32_t p_slot,
            std::uint32_t p_generation) noexcept
            : m_world_id(p_world_id),
              m_slot(p_slot),
              m_generation(p_generation)
        {
        }

        std::uint64_t m_world_id = 0;
        std::uint32_t m_slot = 0;
        std::uint32_t m_generation = 0;
    };

    struct RaycastHit
    {
        BodyHandle body;
        math::Real distance = 0.0f;
        math::Vector3 position;
        math::Vector3 normal;
    };

    class PhysicsWorld
    {
    public:
        explicit PhysicsWorld(PhysicsWorldConfig p_config = {});
        ~PhysicsWorld();

        PhysicsWorld(const PhysicsWorld&) = delete;
        PhysicsWorld& operator=(const PhysicsWorld&) = delete;

        BodyHandle create_body(const BodyDescription& p_description);
        void destroy_body(BodyHandle p_body);
        bool is_valid(BodyHandle p_body) const;

        Pose pose(BodyHandle p_body) const;
        void set_pose(BodyHandle p_body, const Pose& p_pose);
        void move_kinematic(BodyHandle p_body, const Pose& p_pose, math::Real p_delta);
        void add_impulse(BodyHandle p_body, const math::Vector3& p_impulse);

        void set_gravity(const math::Vector3& p_gravity);
        math::Vector3 gravity() const;
        void step(math::Real p_delta);

        bool raycast(
            const math::Vector3& p_origin,
            const math::Vector3& p_direction,
            math::Real p_max_distance,
            RaycastHit& r_hit) const;

    private:
        class Impl;
        std::unique_ptr<Impl> m_impl;
    };
} // namespace Wesd::physics
