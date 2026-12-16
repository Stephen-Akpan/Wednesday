#include "wednesday/scene/World.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <exception>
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

    void Node::on_enter_tree()
    {
    }

    void Node::on_process(float)
    {
    }

    void Node::on_exit_tree()
    {
    }

    std::string Node::name() const
    {
        verify_owner_thread();
        return m_name;
    }

    NodeHandle Node::handle() const
    {
        verify_owner_thread();
        return m_handle;
    }

    PersistentId Node::persistent_id() const
    {
        verify_owner_thread();
        return m_persistent_id;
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
        return m_local_transform.origin;
    }

    void Node::set_local_position(const math::Vector3& p_position)
    {
        verify_owner_thread();
        if (!p_position.is_finite())
            throw std::invalid_argument("node position must be finite");
        m_local_transform.origin = p_position;
    }

    math::Transform3D Node::local_transform() const
    {
        verify_owner_thread();
        return m_local_transform;
    }

    void Node::set_local_transform(const math::Transform3D& p_transform)
    {
        verify_owner_thread();
        if (!p_transform.is_finite())
            throw std::invalid_argument("node transform must be finite");
        m_local_transform = p_transform;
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
        m_slots.back().node->m_persistent_id = 1;
        m_persistent_ids.emplace(1, m_root);
    }

    NodeHandle World::root() const
    {
        verify_owner_thread();
        return m_root;
    }

    std::uint64_t World::structure_revision() const
    {
        verify_owner_thread();
        return m_structure_revision;
    }

    NodeHandle World::add_child(
        NodeHandle p_parent,
        std::unique_ptr<Node> p_node,
        PersistentId p_persistent_id)
    {
        verify_owner_thread();
        if (!p_node)
            throw std::invalid_argument("cannot add a null node");
        p_node->verify_owner_thread();
        if (!resolve(p_parent))
            throw std::invalid_argument("parent handle is stale or belongs to another world");
        if (has_pending_removal(p_parent))
            throw std::logic_error("cannot add a child beneath a node pending removal");

        const NodeHandle child = allocate_node(std::move(p_node), p_persistent_id);
        try
        {
            m_pending_mutations.push_back({ MutationKind::AddChild, child, p_parent });
        }
        catch (...)
        {
            destroy_subtree(child);
            throw;
        }
        if (!m_traversing)
            apply_deferred_mutations();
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

    void World::reparent(NodeHandle p_node, NodeHandle p_new_parent)
    {
        verify_owner_thread();
        if (p_node == m_root)
            throw std::invalid_argument("cannot reparent the world root");
        if (!resolve(p_node) || !resolve(p_new_parent))
            throw std::invalid_argument("reparent requires live nodes from this world");
        if (has_pending_removal(p_node) || has_pending_removal(p_new_parent))
            throw std::logic_error("cannot reparent a node pending removal");
        if (p_node == p_new_parent || would_create_projected_cycle(p_node, p_new_parent))
            throw std::invalid_argument("reparent would create a hierarchy cycle");

        if (resolve(p_node)->m_parent == p_new_parent)
            return;

        m_pending_mutations.push_back({ MutationKind::Reparent, p_node, p_new_parent });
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

    NodeHandle World::find_by_persistent_id(PersistentId p_id) const
    {
        verify_owner_thread();
        const auto found = m_persistent_ids.find(p_id);
        return found == m_persistent_ids.end() ? NodeHandle{} : found->second;
    }

    math::Vector3 World::global_position(NodeHandle p_node) const
    {
        return global_transform(p_node).origin;
    }

    math::Transform3D World::global_transform(NodeHandle p_node) const
    {
        verify_owner_thread();
        if (!resolve(p_node))
            throw std::invalid_argument("node handle is stale or belongs to another world");
        return global_transform_impl(p_node);
    }

    void World::enter_tree()
    {
        verify_owner_thread();
        if (m_traversing)
            throw std::logic_error("world lifecycle cannot be nested during traversal");
        if (m_entered)
            throw std::logic_error("world is already entered");

        m_entered = true;
        m_traversing = true;
        try
        {
            enter_subtree(m_root);
            m_traversing = false;
            apply_deferred_mutations();
        }
        catch (...)
        {
            const std::exception_ptr entry_error = std::current_exception();
            m_traversing = false;
            m_entered = false;
            exit_subtree(m_root);
            apply_deferred_mutations();
            std::rethrow_exception(entry_error);
        }
    }

    void World::process_tree(float p_delta)
    {
        verify_owner_thread();
        if (m_traversing)
            throw std::logic_error("world lifecycle cannot be nested during traversal");
        if (!m_entered)
            throw std::logic_error("cannot process a world that has not been entered");
        if (!std::isfinite(p_delta) || p_delta < 0.0f)
            throw std::invalid_argument("process delta must be finite and non-negative");

        apply_deferred_mutations();
        m_traversing = true;
        try
        {
            process_subtree(m_root, p_delta);
        }
        catch (...)
        {
            const std::exception_ptr process_error = std::current_exception();
            m_traversing = false;
            apply_deferred_mutations();
            std::rethrow_exception(process_error);
        }
        m_traversing = false;
        apply_deferred_mutations();
    }

    void World::exit_tree()
    {
        verify_owner_thread();
        if (m_traversing)
            throw std::logic_error("world lifecycle cannot be nested during traversal");
        if (!m_entered)
            return;

        m_entered = false;
        m_traversing = true;
        std::exception_ptr exit_error;
        try
        {
            exit_subtree(m_root);
        }
        catch (...)
        {
            exit_error = std::current_exception();
        }
        m_traversing = false;
        apply_deferred_mutations();
        if (exit_error)
            std::rethrow_exception(exit_error);
    }

    bool World::is_entered() const
    {
        verify_owner_thread();
        return m_entered;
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
            const std::exception_ptr traversal_error = std::current_exception();
            m_traversing = false;
            apply_deferred_mutations();
            std::rethrow_exception(traversal_error);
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
            const std::exception_ptr traversal_error = std::current_exception();
            m_traversing = false;
            apply_deferred_mutations();
            std::rethrow_exception(traversal_error);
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
                {
                    if (resolve(mutation.node))
                        destroy_subtree(mutation.node);
                    m_pending_mutations.pop_front();
                    throw std::logic_error("queued node insertion references a stale handle");
                }
                try
                {
                    verify_structure_revision_available();
                    attach(mutation.parent, mutation.node);
                    if (m_entered)
                    {
                        m_traversing = true;
                        enter_subtree(mutation.node);
                        m_traversing = false;
                    }
                    ++m_structure_revision;
                }
                catch (...)
                {
                    const std::exception_ptr insertion_error = std::current_exception();
                    m_traversing = false;
                    std::exception_ptr cleanup_error;
                    if (m_entered)
                    {
                        try
                        {
                            exit_subtree(mutation.node);
                        }
                        catch (...)
                        {
                            cleanup_error = std::current_exception();
                        }
                    }
                    discard_pending_subtree_mutations(mutation.node);
                    if (resolve(mutation.node))
                        destroy_subtree(mutation.node);
                    m_pending_mutations.pop_front();
                    if (cleanup_error)
                        std::rethrow_exception(cleanup_error);
                    std::rethrow_exception(insertion_error);
                }
                m_pending_mutations.pop_front();
                continue;
            }
            else if (mutation.kind == MutationKind::RemoveSubtree)
            {
                if (!resolve(mutation.node) || mutation.node == m_root)
                {
                    m_pending_mutations.pop_front();
                    throw std::logic_error("queued node removal references an invalid handle");
                }
                verify_structure_revision_available();
                std::exception_ptr exit_error;
                if (m_entered)
                {
                    m_traversing = true;
                    try
                    {
                        exit_subtree(mutation.node);
                    }
                    catch (...)
                    {
                        exit_error = std::current_exception();
                    }
                    m_traversing = false;
                }
                destroy_subtree(mutation.node);
                ++m_structure_revision;
                m_pending_mutations.pop_front();
                if (exit_error)
                    std::rethrow_exception(exit_error);
                continue;
            }
            else
            {
                if (!resolve(mutation.node) || !resolve(mutation.parent))
                {
                    m_pending_mutations.pop_front();
                    throw std::logic_error("queued reparent references a stale handle");
                }
                try
                {
                    verify_structure_revision_available();
                    reparent_now(mutation.node, mutation.parent);
                    ++m_structure_revision;
                }
                catch (...)
                {
                    const std::exception_ptr reparent_error = std::current_exception();
                    m_pending_mutations.pop_front();
                    std::rethrow_exception(reparent_error);
                }
            }
            m_pending_mutations.pop_front();
        }
    }

    void World::verify_owner_thread() const
    {
        if (std::this_thread::get_id() != m_owner_thread)
            throw std::logic_error("world access must occur on its owning thread");
    }

    void World::verify_structure_revision_available() const
    {
        if (m_structure_revision == std::numeric_limits<std::uint64_t>::max())
            throw std::overflow_error("world structure revision space exhausted");
    }

    NodeHandle World::allocate_node(std::unique_ptr<Node> p_node, PersistentId p_id)
    {
        if (p_id == 0)
        {
            if (m_persistent_id_exhausted)
                throw std::overflow_error("persistent node identifier space exhausted");
            p_id = m_next_persistent_id;
        }
        if (m_persistent_ids.find(p_id) != m_persistent_ids.end())
            throw std::invalid_argument("persistent node identifier is already in use");

        const auto register_id = [this, p_id](NodeHandle p_handle)
        {
            m_persistent_ids.emplace(p_id, p_handle);
            if (p_id >= m_next_persistent_id)
            {
                if (p_id == std::numeric_limits<PersistentId>::max())
                    m_persistent_id_exhausted = true;
                else
                    m_next_persistent_id = p_id + 1;
            }
        };

        for (std::size_t index = 1; index < m_slots.size(); ++index)
        {
            Slot& slot = m_slots[index];
            if (!slot.node && !slot.retired)
            {
                NodeHandle handle(m_world_id, static_cast<std::uint32_t>(index), slot.generation);
                slot.node = std::move(p_node);
                slot.node->m_handle = handle;
                slot.node->m_persistent_id = p_id;
                try
                {
                    register_id(handle);
                }
                catch (...)
                {
                    slot.node.reset();
                    throw;
                }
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
        slot.node->m_persistent_id = p_id;
        try
        {
            register_id(handle);
        }
        catch (...)
        {
            slot.node.reset();
            m_slots.pop_back();
            throw;
        }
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

    math::Transform3D World::global_transform_impl(NodeHandle p_node) const
    {
        const Node* node = resolve(p_node);
        if (!node)
            throw std::logic_error("transform hierarchy contains a stale node");
        if (!node->m_parent.is_valid())
            return node->m_local_transform;
        return global_transform_impl(node->m_parent) * node->m_local_transform;
    }

    NodeHandle World::projected_parent(NodeHandle p_node) const
    {
        for (auto mutation = m_pending_mutations.rbegin();
            mutation != m_pending_mutations.rend(); ++mutation)
        {
            if (mutation->node != p_node)
                continue;
            if (mutation->kind == MutationKind::Reparent)
                return mutation->parent;
            if (mutation->kind == MutationKind::AddChild)
                return mutation->parent;
            if (mutation->kind == MutationKind::RemoveSubtree)
                return {};
        }

        const Node* node = resolve(p_node);
        return node ? node->m_parent : NodeHandle{};
    }

    bool World::would_create_cycle(
        NodeHandle p_node,
        NodeHandle p_new_parent) const
    {
        NodeHandle current = p_new_parent;
        while (current.is_valid())
        {
            if (current == p_node)
                return true;
            const Node* node = resolve(current);
            if (!node)
                return true;
            current = node->m_parent;
        }
        return false;
    }

    bool World::would_create_projected_cycle(
        NodeHandle p_node,
        NodeHandle p_new_parent) const
    {
        NodeHandle current = p_new_parent;
        std::size_t visited = 0;
        while (current.is_valid())
        {
            if (current == p_node)
                return true;
            if (++visited > m_slots.size())
                return true;
            current = projected_parent(current);
        }
        return false;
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

    void World::discard_pending_subtree_mutations(NodeHandle p_node)
    {
        std::vector<NodeHandle> doomed{ p_node };
        const auto is_doomed = [&doomed](NodeHandle p_handle)
        {
            return std::find(doomed.begin(), doomed.end(), p_handle) != doomed.end();
        };

        bool changed = true;
        while (changed)
        {
            changed = false;
            bool skip_front = true;
            for (const Mutation& mutation : m_pending_mutations)
            {
                if (skip_front)
                {
                    skip_front = false;
                    continue;
                }
                if (mutation.kind == MutationKind::AddChild &&
                    is_doomed(mutation.parent) && !is_doomed(mutation.node))
                {
                    doomed.push_back(mutation.node);
                    changed = true;
                }
            }
        }

        bool skip_front = true;
        for (auto mutation = m_pending_mutations.begin();
            mutation != m_pending_mutations.end();)
        {
            if (skip_front)
            {
                skip_front = false;
                ++mutation;
                continue;
            }

            const bool node_doomed = is_doomed(mutation->node);
            const bool parent_doomed = is_doomed(mutation->parent);
            if (!node_doomed && !parent_doomed)
            {
                ++mutation;
                continue;
            }

            if (mutation->kind == MutationKind::AddChild &&
                resolve(mutation->node))
            {
                destroy_subtree(mutation->node);
            }
            mutation = m_pending_mutations.erase(mutation);
        }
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

    void World::reparent_now(NodeHandle p_node, NodeHandle p_new_parent)
    {
        Node* node = resolve(p_node);
        Node* new_parent = resolve(p_new_parent);
        if (!node || !new_parent || p_node == m_root ||
            would_create_cycle(p_node, p_new_parent))
        {
            throw std::logic_error("cannot apply invalid or cyclic reparent");
        }

        Node* old_parent = resolve(node->m_parent);
        if (!old_parent)
            throw std::logic_error("cannot reparent a detached node");

        new_parent->m_children.reserve(new_parent->m_children.size() + 1);
        new_parent->m_children.push_back(p_node);
        const auto old_child = std::find(
            old_parent->m_children.begin(), old_parent->m_children.end(), p_node);
        if (old_child == old_parent->m_children.end())
        {
            new_parent->m_children.pop_back();
            throw std::logic_error("parent-child links are inconsistent");
        }
        old_parent->m_children.erase(old_child);
        node->m_parent = p_new_parent;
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
        m_persistent_ids.erase(node->m_persistent_id);
        slot.node.reset();
        if (slot.generation == std::numeric_limits<std::uint32_t>::max())
            slot.retired = true;
        else
            ++slot.generation;
    }

    void World::enter_subtree(NodeHandle p_node)
    {
        Node* node = resolve(p_node);
        if (!node)
            throw std::logic_error("lifecycle entry encountered a stale node");
        if (node->m_entered)
            return;

        node->on_enter_tree();
        node->m_entered = true;
        for (const NodeHandle child : node->m_children)
            enter_subtree(child);
    }

    void World::process_subtree(NodeHandle p_node, float p_delta)
    {
        Node* node = resolve(p_node);
        if (!node)
            throw std::logic_error("lifecycle processing encountered a stale node");
        if (node->m_entered)
            node->on_process(p_delta);
        for (const NodeHandle child : node->m_children)
            process_subtree(child, p_delta);
    }

    void World::exit_subtree(NodeHandle p_node)
    {
        Node* node = resolve(p_node);
        if (!node)
            throw std::logic_error("lifecycle exit encountered a stale node");

        std::exception_ptr exit_error;
        for (const NodeHandle child : node->m_children)
        {
            try
            {
                exit_subtree(child);
            }
            catch (...)
            {
                if (!exit_error)
                    exit_error = std::current_exception();
            }
        }
        if (node->m_entered)
        {
            node->m_entered = false;
            try
            {
                node->on_exit_tree();
            }
            catch (...)
            {
                if (!exit_error)
                    exit_error = std::current_exception();
            }
        }
        if (exit_error)
            std::rethrow_exception(exit_error);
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
