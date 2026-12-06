#include "wednesday/scene/World.hpp"

#include <algorithm>
#include <atomic>
#include <limits>
#include <stdexcept>
#include <utility>

namespace Wesd::scene
{
    namespace
    {
        std::atomic<std::uint64_t> world_id_source = 1;
    }

    Node::Node(std::string p_name)
        : m_name(std::move(p_name)),
          m_owner_thread(std::this_thread::get_id())
    {
    }

    std::string Node::name() const
    {
        verify_owner_thread();
        return m_name;
    }

    NodeHandle Node::handle() const noexcept
    {
        return m_handle;
    }

    NodeHandle Node::parent() const
    {
        verify_owner_thread();
        return m_parent;
    }

    std::vector<NodeHandle> Node::children() const
    {
        verify_owner_thread();
        return m_children;
    }

    math::Vector3 Node::local_position() const
    {
        verify_owner_thread();
        return m_local_position;
    }

    void Node::set_local_position(const math::Vector3& p_position)
    {
        verify_owner_thread();
        m_local_position = p_position;
    }

    void Node::verify_owner_thread() const
    {
        if (std::this_thread::get_id() != m_owner_thread)
            throw std::logic_error("node access must occur on its owning thread");
    }

    World::World()
        : m_world_id(next_world_id()),
          m_owner_thread(std::this_thread::get_id())
    {
        m_slots.emplace_back();
        m_slots.back().node = std::make_unique<Node>("root");
        m_root = NodeHandle(m_world_id, 0, m_slots.back().generation);
        m_slots.back().node->m_handle = m_root;
    }

    NodeHandle World::root() const noexcept
    {
        return m_root;
    }

    NodeHandle World::add_child(NodeHandle p_parent, std::unique_ptr<Node> p_node)
    {
        verify_owner_thread();
        if (!p_node)
            throw std::invalid_argument("cannot add a null node");
        p_node->verify_owner_thread();
        if (!resolve(p_parent))
            throw std::invalid_argument("parent handle is stale or belongs to another world");
        if (has_pending_removal(p_parent))
            throw std::logic_error("cannot add a child beneath a node pending removal");

        const NodeHandle child = allocate_node(std::move(p_node));
        if (m_traversing)
        {
            try
            {
                m_pending_mutations.push_back({ MutationKind::AddChild, child, p_parent });
            }
            catch (...)
            {
                destroy_subtree(child);
                throw;
            }
        }
        else
        {
            try
            {
                attach(p_parent, child);
            }
            catch (...)
            {
                destroy_subtree(child);
                throw;
            }
        }
        return child;
    }

    void World::remove_subtree(NodeHandle p_node)
    {
        verify_owner_thread();
        if (p_node == m_root)
            throw std::invalid_argument("cannot remove the world root");
        if (!resolve(p_node))
            throw std::invalid_argument("node handle is stale or belongs to another world");
        if (has_pending_removal(p_node))
            throw std::logic_error("node is already covered by a pending removal");

        m_pending_mutations.push_back({ MutationKind::RemoveSubtree, p_node, {} });
        if (!m_traversing)
            apply_deferred_mutations();
    }

    bool World::is_valid(NodeHandle p_handle) const
    {
        verify_owner_thread();
        return resolve(p_handle) != nullptr;
    }

    Node* World::try_get(NodeHandle p_handle)
    {
        verify_owner_thread();
        return resolve(p_handle);
    }

    const Node* World::try_get(NodeHandle p_handle) const
    {
        verify_owner_thread();
        return resolve(p_handle);
    }

    math::Vector3 World::global_position(NodeHandle p_node) const
    {
        verify_owner_thread();
        const Node* node = resolve(p_node);
        if (!node)
            throw std::invalid_argument("node handle is stale or belongs to another world");

        math::Vector3 position;
        while (node)
        {
            position = position + node->local_position();
            node = resolve(node->parent());
        }
        return position;
    }

    void World::visit_parent_first(const Visitor& p_visitor)
    {
        verify_owner_thread();
        if (!p_visitor)
            throw std::invalid_argument("visitor must be callable");
        if (m_traversing)
            throw std::logic_error("world traversal cannot be nested");
        apply_deferred_mutations();

        m_traversing = true;
        try
        {
            visit_parent_first_impl(m_root, p_visitor);
        }
        catch (...)
        {
            m_traversing = false;
            throw;
        }
        m_traversing = false;
        apply_deferred_mutations();
    }

    void World::visit_children_first(const Visitor& p_visitor)
    {
        verify_owner_thread();
        if (!p_visitor)
            throw std::invalid_argument("visitor must be callable");
        if (m_traversing)
            throw std::logic_error("world traversal cannot be nested");
        apply_deferred_mutations();

        m_traversing = true;
        try
        {
            visit_children_first_impl(m_root, p_visitor);
        }
        catch (...)
        {
            m_traversing = false;
            throw;
        }
        m_traversing = false;
        apply_deferred_mutations();
    }

    void World::apply_deferred_mutations()
    {
        verify_owner_thread();
        if (m_traversing)
            throw std::logic_error("cannot apply world mutations during traversal");

        while (!m_pending_mutations.empty())
        {
            const Mutation mutation = m_pending_mutations.front();
            if (mutation.kind == MutationKind::AddChild)
            {
                if (!resolve(mutation.node) || !resolve(mutation.parent))
                    throw std::logic_error("queued node insertion references a stale handle");
                attach(mutation.parent, mutation.node);
            }
            else
            {
                if (!resolve(mutation.node) || mutation.node == m_root)
                    throw std::logic_error("queued node removal references an invalid handle");
                destroy_subtree(mutation.node);
            }
            m_pending_mutations.pop_front();
        }
    }

    void World::verify_owner_thread() const
    {
        if (std::this_thread::get_id() != m_owner_thread)
            throw std::logic_error("world access must occur on its owning thread");
    }

    NodeHandle World::allocate_node(std::unique_ptr<Node> p_node)
    {
        for (std::size_t index = 1; index < m_slots.size(); ++index)
        {
            Slot& slot = m_slots[index];
            if (!slot.node && !slot.retired)
            {
                NodeHandle handle(m_world_id, static_cast<std::uint32_t>(index), slot.generation);
                slot.node = std::move(p_node);
                slot.node->m_handle = handle;
                return handle;
            }
        }

        if (m_slots.size() >= std::numeric_limits<std::uint32_t>::max())
            throw std::length_error("world exhausted its node handle slots");

        m_slots.emplace_back();
        Slot& slot = m_slots.back();
        NodeHandle handle(
            m_world_id,
            static_cast<std::uint32_t>(m_slots.size() - 1),
            slot.generation);
        slot.node = std::move(p_node);
        slot.node->m_handle = handle;
        return handle;
    }

    Node* World::resolve(NodeHandle p_handle)
    {
        if (p_handle.m_world_id != m_world_id ||
            p_handle.m_slot >= m_slots.size())
        {
            return nullptr;
        }

        Slot& slot = m_slots[p_handle.m_slot];
        if (slot.generation != p_handle.m_generation || !slot.node)
            return nullptr;
        return slot.node.get();
    }

    const Node* World::resolve(NodeHandle p_handle) const
    {
        if (p_handle.m_world_id != m_world_id ||
            p_handle.m_slot >= m_slots.size())
        {
            return nullptr;
        }

        const Slot& slot = m_slots[p_handle.m_slot];
        if (slot.generation != p_handle.m_generation || !slot.node)
            return nullptr;
        return slot.node.get();
    }

    bool World::has_pending_removal(NodeHandle p_node) const
    {
        NodeHandle current = p_node;
        while (current.is_valid())
        {
            for (const Mutation& mutation : m_pending_mutations)
            {
                if (mutation.kind == MutationKind::RemoveSubtree &&
                    mutation.node == current)
                {
                    return true;
                }
            }

            const Node* node = resolve(current);
            if (!node)
                return false;
            current = node->parent();
        }
        return false;
    }

    void World::attach(NodeHandle p_parent, NodeHandle p_child)
    {
        Node* parent = resolve(p_parent);
        Node* child = resolve(p_child);
        if (!parent || !child || child->m_parent.is_valid())
            throw std::logic_error("cannot attach stale or already-parented node");

        parent->m_children.push_back(p_child);
        child->m_parent = p_parent;
    }

    void World::destroy_subtree(NodeHandle p_node)
    {
        Node* node = resolve(p_node);
        if (!node || p_node == m_root)
            throw std::logic_error("cannot destroy an invalid node or the world root");

        while (!node->m_children.empty())
            destroy_subtree(node->m_children.back());

        if (Node* parent = resolve(node->m_parent))
        {
            const auto child = std::find(
                parent->m_children.begin(), parent->m_children.end(), p_node);
            if (child != parent->m_children.end())
                parent->m_children.erase(child);
        }

        Slot& slot = m_slots[p_node.m_slot];
        slot.node.reset();
        if (slot.generation == std::numeric_limits<std::uint32_t>::max())
            slot.retired = true;
        else
            ++slot.generation;
    }

    void World::visit_parent_first_impl(NodeHandle p_node, const Visitor& p_visitor)
    {
        Node* node = resolve(p_node);
        if (!node)
            throw std::logic_error("world traversal encountered a stale node");

        p_visitor(p_node, *node);
        for (std::size_t index = 0; index < node->m_children.size(); ++index)
            visit_parent_first_impl(node->m_children[index], p_visitor);
    }

    void World::visit_children_first_impl(NodeHandle p_node, const Visitor& p_visitor)
    {
        Node* node = resolve(p_node);
        if (!node)
            throw std::logic_error("world traversal encountered a stale node");

        for (std::size_t index = 0; index < node->m_children.size(); ++index)
            visit_children_first_impl(node->m_children[index], p_visitor);
        p_visitor(p_node, *node);
    }

    std::uint64_t World::next_world_id()
    {
        std::uint64_t id = world_id_source.load(std::memory_order_relaxed);
        for (;;)
        {
            if (id == 0 || id == std::numeric_limits<std::uint64_t>::max())
                throw std::overflow_error("world identifier space exhausted");
            if (world_id_source.compare_exchange_weak(
                    id, id + 1, std::memory_order_relaxed, std::memory_order_relaxed))
            {
                return id;
            }
        }
    }
}
