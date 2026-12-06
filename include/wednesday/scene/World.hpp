#pragma once

#include "wednesday/math/Vector3.hpp"

#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace Wesd::scene
{
    class World;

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
        NodeHandle handle() const noexcept;
        NodeHandle parent() const;
        std::vector<NodeHandle> children() const;

        math::Vector3 local_position() const;
        void set_local_position(const math::Vector3& p_position);

    private:
        friend class World;

        void verify_owner_thread() const;

        std::string m_name;
        std::thread::id m_owner_thread;
        NodeHandle m_handle;
        NodeHandle m_parent;
        std::vector<NodeHandle> m_children;
        math::Vector3 m_local_position;
    };

    class World
    {
    public:
        using Visitor = std::function<void(NodeHandle, Node&)>;

        World();
        ~World() = default;

        World(const World&) = delete;
        World& operator=(const World&) = delete;

        NodeHandle root() const noexcept;
        NodeHandle add_child(NodeHandle p_parent, std::unique_ptr<Node> p_node);
        void remove_subtree(NodeHandle p_node);

        bool is_valid(NodeHandle p_handle) const;
        Node* try_get(NodeHandle p_handle);
        const Node* try_get(NodeHandle p_handle) const;
        math::Vector3 global_position(NodeHandle p_node) const;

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
            RemoveSubtree
        };

        struct Mutation
        {
            MutationKind kind;
            NodeHandle node;
            NodeHandle parent;
        };

        void verify_owner_thread() const;
        NodeHandle allocate_node(std::unique_ptr<Node> p_node);
        Node* resolve(NodeHandle p_handle);
        const Node* resolve(NodeHandle p_handle) const;
        bool has_pending_removal(NodeHandle p_node) const;
        void attach(NodeHandle p_parent, NodeHandle p_child);
        void destroy_subtree(NodeHandle p_node);
        void visit_parent_first_impl(NodeHandle p_node, const Visitor& p_visitor);
        void visit_children_first_impl(NodeHandle p_node, const Visitor& p_visitor);

        static std::uint64_t next_world_id();

        const std::uint64_t m_world_id;
        const std::thread::id m_owner_thread;
        std::vector<Slot> m_slots;
        std::deque<Mutation> m_pending_mutations;
        NodeHandle m_root;
        bool m_traversing = false;
    };
}
