#include "wednesday/physics/PhysicsWorld.hpp"

#include <Jolt/Jolt.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/RegisterTypes.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace Wesd::physics
{
    namespace
    {
        constexpr JPH::ObjectLayer non_moving_layer = 0;
        constexpr JPH::ObjectLayer moving_layer = 1;

        std::atomic<std::uint64_t> world_id_source{ 1 };

        struct RuntimeState
        {
            std::mutex mutex;
            std::size_t references = 0;
        };

        RuntimeState& runtime_state()
        {
            static RuntimeState state;
            return state;
        }

        class JoltRuntimeLease
        {
        public:
            JoltRuntimeLease()
            {
                RuntimeState& state = runtime_state();
                std::lock_guard<std::mutex> lock(state.mutex);
                if (state.references == 0)
                {
                    JPH::RegisterDefaultAllocator();
                    JPH::Factory::sInstance = new JPH::Factory();
                    JPH::RegisterTypes();
                }
                ++state.references;
            }

            ~JoltRuntimeLease()
            {
                RuntimeState& state = runtime_state();
                std::lock_guard<std::mutex> lock(state.mutex);
                if (--state.references == 0)
                {
                    JPH::UnregisterTypes();
                    delete JPH::Factory::sInstance;
                    JPH::Factory::sInstance = nullptr;
                }
            }

            JoltRuntimeLease(const JoltRuntimeLease&) = delete;
            JoltRuntimeLease& operator=(const JoltRuntimeLease&) = delete;
        };

        class BroadPhaseLayerInterface final : public JPH::BroadPhaseLayerInterface
        {
        public:
            JPH::uint GetNumBroadPhaseLayers() const override
            {
                return 2;
            }

            JPH::BroadPhaseLayer GetBroadPhaseLayer(
                JPH::ObjectLayer p_layer) const override
            {
                if (p_layer >= 2)
                    throw std::invalid_argument("invalid physics object layer");
                return JPH::BroadPhaseLayer(
                    static_cast<JPH::BroadPhaseLayer::Type>(p_layer));
            }
        };

        class ObjectVsBroadPhaseLayerFilter final
            : public JPH::ObjectVsBroadPhaseLayerFilter
        {
        public:
            bool ShouldCollide(
                JPH::ObjectLayer p_layer,
                JPH::BroadPhaseLayer p_broad_phase_layer) const override
            {
                if (p_layer == non_moving_layer)
                    return p_broad_phase_layer == JPH::BroadPhaseLayer(1);
                return p_layer == moving_layer;
            }
        };

        class ObjectLayerPairFilter final : public JPH::ObjectLayerPairFilter
        {
        public:
            bool ShouldCollide(
                JPH::ObjectLayer p_first,
                JPH::ObjectLayer p_second) const override
            {
                return p_first == moving_layer || p_second == moving_layer;
            }
        };

        void validate_pose(const Pose& p_pose)
        {
            const math::Real rotation_length_squared =
                p_pose.rotation.length_squared();
            if (!p_pose.position.is_finite() ||
                !math::is_finite(p_pose.rotation.x) ||
                !math::is_finite(p_pose.rotation.y) ||
                !math::is_finite(p_pose.rotation.z) ||
                !math::is_finite(p_pose.rotation.w) ||
                !math::is_finite(rotation_length_squared) ||
                rotation_length_squared <= math::epsilon)
            {
                throw std::invalid_argument(
                    "physics pose must have a finite position and non-zero rotation");
            }
        }

        JPH::Quat to_jolt(const math::Quaternion& p_rotation)
        {
            const math::Quaternion rotation = p_rotation.normalized();
            return { rotation.x, rotation.y, rotation.z, rotation.w };
        }

        JPH::RVec3 to_jolt(const math::Vector3& p_vector)
        {
            return { p_vector.x, p_vector.y, p_vector.z };
        }

        math::Vector3 from_jolt(JPH::Vec3Arg p_vector)
        {
            return { p_vector.GetX(), p_vector.GetY(), p_vector.GetZ() };
        }

        JPH::EMotionType to_jolt(MotionType p_motion_type)
        {
            switch (p_motion_type)
            {
            case MotionType::Static:
                return JPH::EMotionType::Static;
            case MotionType::Kinematic:
                return JPH::EMotionType::Kinematic;
            case MotionType::Dynamic:
                return JPH::EMotionType::Dynamic;
            }
            throw std::invalid_argument("invalid physics motion type");
        }

        template <typename TShapeSettings>
        JPH::RefConst<JPH::Shape> create_shape(TShapeSettings p_settings)
        {
            JPH::ShapeSettings::ShapeResult result = p_settings.Create();
            if (result.HasError())
                throw std::invalid_argument(
                    std::string("Jolt could not create collision shape: ") +
                    result.GetError().c_str());
            return result.Get();
        }

        JPH::RefConst<JPH::Shape> create_shape(const Shape& p_shape)
        {
            return std::visit([](const auto& shape) -> JPH::RefConst<JPH::Shape>
            {
                using T = std::decay_t<decltype(shape)>;
                if constexpr (std::is_same_v<T, BoxShape>)
                {
                    return create_shape(JPH::BoxShapeSettings(
                        { shape.half_extents.x, shape.half_extents.y,
                          shape.half_extents.z }));
                }
                else if constexpr (std::is_same_v<T, SphereShape>)
                {
                    return create_shape(JPH::SphereShapeSettings(shape.radius));
                }
                else
                {
                    return create_shape(JPH::CapsuleShapeSettings(
                        shape.half_height, shape.radius));
                }
            }, p_shape);
        }

    } // namespace

    void validate_shape(const Shape& p_shape)
    {
        std::visit([](const auto& shape)
        {
            using T = std::decay_t<decltype(shape)>;
            if constexpr (std::is_same_v<T, BoxShape>)
            {
                const math::Vector3 extents = shape.half_extents;
                if (!extents.is_finite() || extents.x <= 0.0f ||
                    extents.y <= 0.0f || extents.z <= 0.0f)
                {
                    throw std::invalid_argument(
                        "box half extents must be finite and positive");
                }
            }
            else if constexpr (std::is_same_v<T, SphereShape>)
            {
                if (!math::is_finite(shape.radius) || shape.radius <= 0.0f)
                    throw std::invalid_argument(
                        "sphere radius must be finite and positive");
            }
            else
            {
                if (!math::is_finite(shape.half_height) ||
                    !math::is_finite(shape.radius) ||
                    shape.half_height <= 0.0f || shape.radius <= 0.0f)
                {
                    throw std::invalid_argument(
                        "capsule dimensions must be finite and positive");
                }
            }
        }, p_shape);
    }

    class PhysicsWorld::Impl
    {
    public:
        explicit Impl(PhysicsWorldConfig p_config)
            : m_runtime_lease(),
              m_config(std::move(p_config)),
              m_world_id(world_id_source.fetch_add(1, std::memory_order_relaxed)),
              m_owner_thread(std::this_thread::get_id())
        {
            if (!m_config.gravity.is_finite())
                throw std::invalid_argument("physics gravity must be finite");
            if (m_config.max_bodies == 0 ||
                m_config.max_bodies > std::numeric_limits<JPH::uint>::max())
            {
                throw std::invalid_argument(
                    "physics maximum body count must fit Jolt's unsigned range");
            }
            if (m_config.worker_threads == 0 ||
                m_config.worker_threads > static_cast<std::size_t>(
                    std::numeric_limits<int>::max()))
            {
                throw std::invalid_argument(
                    "physics worker thread count must be positive and fit int");
            }
            if (m_config.max_body_pairs == 0 ||
                m_config.max_body_pairs > std::numeric_limits<JPH::uint>::max() ||
                m_config.max_contact_constraints == 0 ||
                m_config.max_contact_constraints >
                    std::numeric_limits<JPH::uint>::max())
            {
                throw std::invalid_argument(
                    "physics pair and contact capacities must be positive Jolt counts");
            }
            if (m_config.temporary_allocator_bytes == 0)
                throw std::invalid_argument(
                    "physics temporary allocator size must be positive");
            if (m_world_id == 0)
                throw std::overflow_error("physics world ID space exhausted");

            m_system.Init(
                static_cast<JPH::uint>(m_config.max_bodies),
                0,
                static_cast<JPH::uint>(m_config.max_body_pairs),
                static_cast<JPH::uint>(m_config.max_contact_constraints),
                m_broad_phase_layers,
                m_object_vs_broad_phase_filter,
                m_object_layer_pair_filter);
            m_system.SetGravity(to_jolt(m_config.gravity));
            m_job_system = std::make_unique<JPH::JobSystemThreadPool>(
                JPH::cMaxPhysicsJobs,
                JPH::cMaxPhysicsBarriers,
                static_cast<int>(m_config.worker_threads));
            m_temp_allocator = std::make_unique<JPH::TempAllocatorImpl>(
                m_config.temporary_allocator_bytes);
        }

        ~Impl()
        {
            for (BodySlot& slot : m_body_slots)
            {
                if (slot.occupied)
                {
                    m_system.GetBodyInterface().RemoveBody(slot.body_id);
                    m_system.GetBodyInterface().DestroyBody(slot.body_id);
                    slot.occupied = false;
                }
            }
        }

        BodyHandle create_body(const BodyDescription& p_description)
        {
            verify_owner_thread();
            validate_shape(p_description.shape);
            validate_pose(p_description.pose);
            if (p_description.motion_type == MotionType::Dynamic &&
                (!math::is_finite(p_description.mass) ||
                 p_description.mass <= 0.0f))
            {
                throw std::invalid_argument(
                    "dynamic physics body mass must be finite and positive");
            }

            JPH::RefConst<JPH::Shape> shape = create_shape(p_description.shape);
            const JPH::ObjectLayer layer =
                p_description.motion_type == MotionType::Static
                ? non_moving_layer
                : moving_layer;
            JPH::BodyCreationSettings settings(
                shape,
                to_jolt(p_description.pose.position),
                to_jolt(p_description.pose.rotation),
                to_jolt(p_description.motion_type),
                layer);
            if (p_description.motion_type == MotionType::Dynamic)
            {
                settings.mOverrideMassProperties =
                    JPH::EOverrideMassProperties::CalculateInertia;
                settings.mMassPropertiesOverride.mMass = p_description.mass;
            }

            JPH::BodyInterface& body_interface = m_system.GetBodyInterface();
            const std::uint32_t slot_index = allocate_slot();
            BodySlot& slot = m_body_slots[slot_index];
            JPH::Body* body = body_interface.CreateBody(settings);
            if (body == nullptr)
            {
                m_free_slots.push_back(slot_index);
                throw std::runtime_error(
                    "Jolt could not create the body; configured body capacity may be exhausted");
            }
            slot.body_id = body->GetID();
            slot.occupied = true;
            body_interface.AddBody(
                slot.body_id,
                p_description.motion_type == MotionType::Static
                    ? JPH::EActivation::DontActivate
                    : JPH::EActivation::Activate);
            return BodyHandle(m_world_id, slot_index, slot.generation);
        }

        void destroy_body(BodyHandle p_body)
        {
            verify_owner_thread();
            BodySlot& slot = require_slot(p_body);
            JPH::BodyInterface& body_interface = m_system.GetBodyInterface();
            body_interface.RemoveBody(slot.body_id);
            body_interface.DestroyBody(slot.body_id);
            slot.occupied = false;
            if (slot.generation == std::numeric_limits<std::uint32_t>::max())
            {
                slot.retired = true;
            }
            else
            {
                ++slot.generation;
                m_free_slots.push_back(p_body.m_slot);
            }
        }

        bool is_valid(BodyHandle p_body) const
        {
            verify_owner_thread();
            return find_slot(p_body) != nullptr;
        }

        Pose pose(BodyHandle p_body) const
        {
            verify_owner_thread();
            const BodySlot& slot = require_slot(p_body);
            JPH::RVec3 position;
            JPH::Quat rotation;
            m_system.GetBodyInterface().GetPositionAndRotation(
                slot.body_id, position, rotation);
            return {
                from_jolt(position),
                { rotation.GetX(), rotation.GetY(), rotation.GetZ(), rotation.GetW() }
            };
        }

        void set_pose(BodyHandle p_body, const Pose& p_pose)
        {
            verify_owner_thread();
            validate_pose(p_pose);
            const BodySlot& slot = require_slot(p_body);
            m_system.GetBodyInterface().SetPositionAndRotationWhenChanged(
                slot.body_id,
                to_jolt(p_pose.position),
                to_jolt(p_pose.rotation),
                JPH::EActivation::Activate);
        }

        void move_kinematic(
            BodyHandle p_body,
            const Pose& p_pose,
            math::Real p_delta)
        {
            verify_owner_thread();
            validate_pose(p_pose);
            if (!math::is_finite(p_delta) || p_delta <= 0.0f)
                throw std::invalid_argument(
                    "kinematic movement delta must be finite and positive");
            const BodySlot& slot = require_slot(p_body);
            if (m_system.GetBodyInterface().GetMotionType(slot.body_id) !=
                JPH::EMotionType::Kinematic)
            {
                throw std::logic_error(
                    "kinematic movement requires a kinematic body");
            }
            m_system.GetBodyInterface().MoveKinematic(
                slot.body_id,
                to_jolt(p_pose.position),
                to_jolt(p_pose.rotation),
                p_delta);
        }

        void add_impulse(BodyHandle p_body, const math::Vector3& p_impulse)
        {
            verify_owner_thread();
            if (!p_impulse.is_finite())
                throw std::invalid_argument("physics impulse must be finite");
            const BodySlot& slot = require_slot(p_body);
            if (m_system.GetBodyInterface().GetMotionType(slot.body_id) !=
                JPH::EMotionType::Dynamic)
            {
                throw std::logic_error("impulses require a dynamic body");
            }
            m_system.GetBodyInterface().AddImpulse(
                slot.body_id,
                { p_impulse.x, p_impulse.y, p_impulse.z });
        }

        void set_gravity(const math::Vector3& p_gravity)
        {
            verify_owner_thread();
            if (!p_gravity.is_finite())
                throw std::invalid_argument("physics gravity must be finite");
            m_config.gravity = p_gravity;
            m_system.SetGravity(to_jolt(p_gravity));
        }

        math::Vector3 gravity() const
        {
            verify_owner_thread();
            return m_config.gravity;
        }

        void step(math::Real p_delta)
        {
            verify_owner_thread();
            if (!math::is_finite(p_delta) || p_delta <= 0.0f)
                throw std::invalid_argument(
                    "physics step delta must be finite and positive");
            const JPH::EPhysicsUpdateError result = m_system.Update(
                p_delta, 1, m_temp_allocator.get(), m_job_system.get());
            if (result != JPH::EPhysicsUpdateError::None)
                throw std::runtime_error(
                    "Jolt physics step failed with update error " +
                    std::to_string(static_cast<unsigned int>(result)));
        }

        bool raycast(
            const math::Vector3& p_origin,
            const math::Vector3& p_direction,
            math::Real p_max_distance,
            RaycastHit& r_hit) const
        {
            verify_owner_thread();
            if (!p_origin.is_finite() || !p_direction.is_finite() ||
                !math::is_finite(p_max_distance) || p_max_distance <= 0.0f)
            {
                throw std::invalid_argument(
                    "raycast requires a finite origin, non-zero direction, and positive distance");
            }

            const double direction_x = p_direction.x;
            const double direction_y = p_direction.y;
            const double direction_z = p_direction.z;
            const double direction_scale = std::max(
                std::max(std::abs(direction_x), std::abs(direction_y)),
                std::abs(direction_z));
            if (direction_scale == 0.0)
                throw std::invalid_argument(
                    "raycast requires a finite origin, non-zero direction, and positive distance");
            const double scaled_x = direction_x / direction_scale;
            const double scaled_y = direction_y / direction_scale;
            const double scaled_z = direction_z / direction_scale;
            const double scaled_length = std::sqrt(
                scaled_x * scaled_x +
                scaled_y * scaled_y +
                scaled_z * scaled_z);
            if (direction_scale <=
                std::sqrt(static_cast<double>(math::epsilon)) / scaled_length)
            {
                throw std::invalid_argument(
                    "raycast requires a finite origin, non-zero direction, and positive distance");
            }
            const math::Vector3 direction{
                static_cast<math::Real>(scaled_x / scaled_length),
                static_cast<math::Real>(scaled_y / scaled_length),
                static_cast<math::Real>(scaled_z / scaled_length)
            };
            r_hit = {};
            const JPH::RRayCast ray(
                to_jolt(p_origin),
                JPH::Vec3(
                    direction.x * p_max_distance,
                    direction.y * p_max_distance,
                    direction.z * p_max_distance));
            JPH::RayCastResult result;
            if (!m_system.GetNarrowPhaseQuery().CastRay(ray, result))
                return false;

            const BodyHandle handle = find_handle(result.mBodyID);
            if (!handle.is_valid())
                return false;
            const math::Real distance = result.mFraction * p_max_distance;
            const math::Vector3 position = p_origin + direction * distance;
            JPH::Vec3 normal;
            {
                JPH::BodyLockRead lock(
                    m_system.GetBodyLockInterface(), result.mBodyID);
                if (!lock.Succeeded())
                    return false;
                normal = lock.GetBody().GetWorldSpaceSurfaceNormal(
                    result.mSubShapeID2, to_jolt(position));
            }
            r_hit = { handle, distance, position, from_jolt(normal) };
            return true;
        }

    private:
        struct BodySlot
        {
            JPH::BodyID body_id;
            std::uint32_t generation = 1;
            bool occupied = false;
            bool retired = false;
        };

        JPH::uint allocate_slot()
        {
            if (!m_free_slots.empty())
            {
                const std::uint32_t slot = m_free_slots.back();
                m_free_slots.pop_back();
                return slot;
            }
            if (m_body_slots.size() >= m_config.max_bodies ||
                m_body_slots.size() >
                    std::numeric_limits<std::uint32_t>::max())
            {
                throw std::runtime_error(
                    "physics body handle capacity has been exhausted");
            }
            m_body_slots.emplace_back();
            return static_cast<std::uint32_t>(m_body_slots.size() - 1);
        }

        BodySlot* find_slot(BodyHandle p_body)
        {
            if (p_body.m_world_id != m_world_id ||
                p_body.m_slot >= m_body_slots.size())
                return nullptr;
            BodySlot& slot = m_body_slots[p_body.m_slot];
            if (!slot.occupied || slot.generation != p_body.m_generation)
                return nullptr;
            return &slot;
        }

        const BodySlot* find_slot(BodyHandle p_body) const
        {
            if (p_body.m_world_id != m_world_id ||
                p_body.m_slot >= m_body_slots.size())
                return nullptr;
            const BodySlot& slot = m_body_slots[p_body.m_slot];
            if (!slot.occupied || slot.generation != p_body.m_generation)
                return nullptr;
            return &slot;
        }

        BodySlot& require_slot(BodyHandle p_body)
        {
            BodySlot* slot = find_slot(p_body);
            if (!slot)
                throw std::invalid_argument(
                    "physics body handle is stale or belongs to another world");
            return *slot;
        }

        const BodySlot& require_slot(BodyHandle p_body) const
        {
            const BodySlot* slot = find_slot(p_body);
            if (!slot)
                throw std::invalid_argument(
                    "physics body handle is stale or belongs to another world");
            return *slot;
        }

        BodyHandle find_handle(JPH::BodyID p_body_id) const
        {
            for (std::size_t index = 0; index < m_body_slots.size(); ++index)
            {
                const BodySlot& slot = m_body_slots[index];
                if (slot.occupied && slot.body_id == p_body_id)
                {
                    return BodyHandle(
                        m_world_id,
                        static_cast<std::uint32_t>(index),
                        slot.generation);
                }
            }
            return {};
        }

        void verify_owner_thread() const
        {
            if (std::this_thread::get_id() != m_owner_thread)
                throw std::logic_error(
                    "physics world access must occur on its owning thread");
        }

        JoltRuntimeLease m_runtime_lease;
        PhysicsWorldConfig m_config;
        const std::uint64_t m_world_id;
        const std::thread::id m_owner_thread;
        BroadPhaseLayerInterface m_broad_phase_layers;
        ObjectVsBroadPhaseLayerFilter m_object_vs_broad_phase_filter;
        ObjectLayerPairFilter m_object_layer_pair_filter;
        JPH::PhysicsSystem m_system;
        std::unique_ptr<JPH::JobSystemThreadPool> m_job_system;
        std::unique_ptr<JPH::TempAllocatorImpl> m_temp_allocator;
        std::vector<BodySlot> m_body_slots;
        std::vector<std::uint32_t> m_free_slots;
    };

    PhysicsWorld::PhysicsWorld(PhysicsWorldConfig p_config)
        : m_impl(std::make_unique<Impl>(std::move(p_config)))
    {
    }

    PhysicsWorld::~PhysicsWorld() = default;

    BodyHandle PhysicsWorld::create_body(const BodyDescription& p_description)
    {
        return m_impl->create_body(p_description);
    }

    void PhysicsWorld::destroy_body(BodyHandle p_body)
    {
        m_impl->destroy_body(p_body);
    }

    bool PhysicsWorld::is_valid(BodyHandle p_body) const
    {
        return m_impl->is_valid(p_body);
    }

    Pose PhysicsWorld::pose(BodyHandle p_body) const
    {
        return m_impl->pose(p_body);
    }

    void PhysicsWorld::set_pose(BodyHandle p_body, const Pose& p_pose)
    {
        m_impl->set_pose(p_body, p_pose);
    }

    void PhysicsWorld::move_kinematic(
        BodyHandle p_body,
        const Pose& p_pose,
        math::Real p_delta)
    {
        m_impl->move_kinematic(p_body, p_pose, p_delta);
    }

    void PhysicsWorld::add_impulse(
        BodyHandle p_body,
        const math::Vector3& p_impulse)
    {
        m_impl->add_impulse(p_body, p_impulse);
    }

    void PhysicsWorld::set_gravity(const math::Vector3& p_gravity)
    {
        m_impl->set_gravity(p_gravity);
    }

    math::Vector3 PhysicsWorld::gravity() const
    {
        return m_impl->gravity();
    }

    void PhysicsWorld::step(math::Real p_delta)
    {
        m_impl->step(p_delta);
    }

    bool PhysicsWorld::raycast(
        const math::Vector3& p_origin,
        const math::Vector3& p_direction,
        math::Real p_max_distance,
        RaycastHit& r_hit) const
    {
        return m_impl->raycast(
            p_origin, p_direction, p_max_distance, r_hit);
    }
} // namespace Wesd::physics
