#include "wednesday/scene/SceneHost.hpp"

#include <limits>
#include <stdexcept>
#include <utility>

namespace Wesd::scene
{
    SceneHost::SceneHost(std::unique_ptr<World> p_initial_world)
        : m_owner_thread(std::this_thread::get_id()),
          m_active_world(std::move(p_initial_world))
    {
        if (!m_active_world)
            throw std::invalid_argument("scene host requires an initial world");
        (void)m_active_world->root();
    }

    World& SceneHost::active_world()
    {
        verify_owner_thread();
        return *m_active_world;
    }

    const World& SceneHost::active_world() const
    {
        verify_owner_thread();
        return *m_active_world;
    }

    SceneEpoch SceneHost::epoch() const
    {
        verify_owner_thread();
        return { m_generation, m_active_world->structure_revision() };
    }

    void SceneHost::start()
    {
        verify_owner_thread();
        if (m_started || m_transitioning)
            throw std::logic_error("scene host cannot be started in its current state");

        m_started = true;
        m_in_lifecycle = true;
        try
        {
            m_active_world->enter_tree();
        }
        catch (...)
        {
            m_in_lifecycle = false;
            m_started = false;
            throw;
        }
        m_in_lifecycle = false;
        apply_pending_replacement();
    }

    void SceneHost::process(float p_delta)
    {
        verify_owner_thread();
        if (!m_started || m_transitioning)
            throw std::logic_error("scene host is not ready to process");

        m_in_lifecycle = true;
        try
        {
            m_active_world->process_tree(p_delta);
        }
        catch (...)
        {
            m_in_lifecycle = false;
            apply_pending_replacement();
            throw;
        }
        m_in_lifecycle = false;
        apply_pending_replacement();
    }

    void SceneHost::stop()
    {
        verify_owner_thread();
        if (m_transitioning || m_in_lifecycle)
            throw std::logic_error("scene host is already changing scenes");
        if (!m_started)
            return;

        m_transitioning = true;
        m_in_lifecycle = true;
        m_started = false;
        try
        {
            m_active_world->exit_tree();
        }
        catch (...)
        {
            m_in_lifecycle = false;
            m_transitioning = false;
            throw;
        }
        m_in_lifecycle = false;
        m_transitioning = false;
    }

    void SceneHost::request_replace(std::unique_ptr<World> p_world)
    {
        verify_owner_thread();
        if (!p_world)
            throw std::invalid_argument("replacement world cannot be null");
        if (m_transitioning)
            throw std::logic_error("scene replacement cannot be requested during a transition");
        if (m_pending_world)
            throw std::logic_error("a scene replacement is already pending");
        if (p_world.get() == m_active_world.get())
            throw std::invalid_argument("replacement world is already active");
        (void)p_world->root();

        m_pending_world = std::move(p_world);
    }

    void SceneHost::verify_owner_thread() const
    {
        if (std::this_thread::get_id() != m_owner_thread)
            throw std::logic_error("scene host access must occur on its owning thread");
    }

    void SceneHost::apply_pending_replacement()
    {
        if (!m_pending_world || !m_started)
            return;
        if (m_generation == std::numeric_limits<std::uint64_t>::max())
            throw std::overflow_error("scene generation space exhausted");

        m_transitioning = true;
        m_in_lifecycle = true;
        try
        {
            m_active_world->exit_tree();
        }
        catch (...)
        {
            m_in_lifecycle = false;
            m_transitioning = false;
            m_started = false;
            throw;
        }

        m_active_world = std::move(m_pending_world);
        ++m_generation;
        try
        {
            m_active_world->enter_tree();
        }
        catch (...)
        {
            m_in_lifecycle = false;
            m_transitioning = false;
            m_started = false;
            throw;
        }
        m_in_lifecycle = false;
        m_transitioning = false;
    }
}
