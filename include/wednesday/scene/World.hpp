#pragma once

#include "wednesday/math/Transform3D.hpp"

#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace Wesd::scene
{
    class World;
    using PersistentId = std::uint64_t;

    class NodeHandle
    {
    public:
        constexpr NodeHandle() noexcept = default;

        constexpr bool is_valid() const noexcept
        {
            return m_world_id != 0 && m_generation != 0;
        }

        constexpr bool operator==(const NodeHandle& p_other) const noexcept
        {
            return m_world_id == p_other.m_world_id &&
                m_slot == p_other.m_slot &&
                m_generation == p_other.m_generation;
        }

        constexpr bool operator!=(const NodeHandle& p_other) const noexcept
        {
            return !(*this == p_other);
        }

    private:
        friend class World;

        constexpr NodeHandle(
            std::uint64_t p_world_id,
            std::uint32_t p_slot,
            std::uint32_t p_generation) noexcept
            : m_world_id(p_world_id), m_slot(p_slot), m_generation(p_generation)
        {
        }

        std::uint64_t m_world_id = 0;
        std::uint32_t m_slot = 0;
        std::uint32_t m_generation = 0;
    };

    class Node
    {
    public:
        explicit Node(std::string p_name);
        virtual ~Node() = default;

        Node(const Node&) = delete;
        Node& operator=(const Node&) = delete;

        std::string name() const;
        NodeHandle handle() const;
        PersistentId persistent_id() const;
        NodeHandle parent() const;
        std::vector<NodeHandle> children() const;

        math::Vector3 local_position() const;
        void set_local_position(const math::Vector3& p_position);
        math::Transform3D local_transform() const;
        void set_local_transform(const math::Transform3D& p_transform);

    protected:
        void verify_owner_thread() const;
        virtual void on_enter_tree();
        virtual void on_process(float p_delta);
        virtual void on_exit_tree();

    private:
        friend class World;

        std::string m_name;
        std::thread::id m_owner_thread;
        NodeHandle m_handle;
        PersistentId m_persistent_id = 0;
        NodeHandle m_parent;
        std::vector<NodeHandle> m_children;
        math::Transform3D m_local_transform;
        bool m_entered = false;
    };

    class World
    {
    public:
        using Visitor = std::function<void(NodeHandle, Node&)>;

        World();
        ~World() = default;

        World(const World&) = delete;
        World& operator=(const World&) = delete;

        NodeHandle root() const;
        std::uint64_t structure_revision() const;
        NodeHandle add_child(
            NodeHandle p_parent,
            std::unique_ptr<Node> p_node,
            PersistentId p_persistent_id = 0);
        void remove_subtree(NodeHandle p_node);
        void reparent(NodeHandle p_node, NodeHandle p_new_parent);

        bool is_valid(NodeHandle p_handle) const;
        Node* try_get(NodeHandle p_handle);
        const Node* try_get(NodeHandle p_handle) const;
        NodeHandle find_by_persistent_id(PersistentId p_id) const;
        math::Vector3 global_position(NodeHandle p_node) const;
        math::Transform3D global_transform(NodeHandle p_node) const;

        void enter_tree();
        void process_tree(float p_delta);
        void exit_tree();
        bool is_entered() const;

        void visit_parent_first(const Visitor& p_visitor);
        void visit_children_first(const Visitor& p_visitor);
        void apply_deferred_mutations();

    private:
        struct Slot
        {
            std::uint32_t generation = 1;
            bool retired = false;
            std::unique_ptr<Node> node;
        };

        enum class MutationKind
        {
            AddChild,
            RemoveSubtree,
            Reparent
        };

        struct Mutation
        {
            MutationKind kind;
            NodeHandle node;
            NodeHandle parent;
        };

        void verify_owner_thread() const;
        void verify_structure_revision_available() const;
        NodeHandle allocate_node(std::unique_ptr<Node> p_node, PersistentId p_id);
        Node* resolve(NodeHandle p_handle);
        const Node* resolve(NodeHandle p_handle) const;
        math::Transform3D global_transform_impl(NodeHandle p_node) const;
        NodeHandle projected_parent(NodeHandle p_node) const;
        bool would_create_cycle(NodeHandle p_node, NodeHandle p_new_parent) const;
        bool would_create_projected_cycle(NodeHandle p_node, NodeHandle p_new_parent) const;
        bool has_pending_removal(NodeHandle p_node) const;
        void discard_pending_subtree_mutations(NodeHandle p_node);
        void attach(NodeHandle p_parent, NodeHandle p_child);
        void reparent_now(NodeHandle p_node, NodeHandle p_new_parent);
        void destroy_subtree(NodeHandle p_node);
        void enter_subtree(NodeHandle p_node);
        void process_subtree(NodeHandle p_node, float p_delta);
        void exit_subtree(NodeHandle p_node);
        void visit_parent_first_impl(NodeHandle p_node, const Visitor& p_visitor);
        void visit_children_first_impl(NodeHandle p_node, const Visitor& p_visitor);

        static std::uint64_t next_world_id();

        const std::uint64_t m_world_id;
        const std::thread::id m_owner_thread;
        std::vector<Slot> m_slots;
        std::deque<Mutation> m_pending_mutations;
        std::unordered_map<PersistentId, NodeHandle> m_persistent_ids;
        NodeHandle m_root;
        PersistentId m_next_persistent_id = 2;
        std::uint64_t m_structure_revision = 0;
        bool m_persistent_id_exhausted = false;
        bool m_entered = false;
        bool m_traversing = false;
    };
}
