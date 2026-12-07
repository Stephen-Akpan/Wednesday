#pragma once

#include "wednesday/scene/World.hpp"

#include <memory>
#include <thread>

namespace Wesd::scene
{
    class SceneHost
    {
    public:
        explicit SceneHost(std::unique_ptr<World> p_initial_world);

        SceneHost(const SceneHost&) = delete;
        SceneHost& operator=(const SceneHost&) = delete;

        World& active_world();
        const World& active_world() const;

        void start();
        void process(float p_delta);
        void stop();
        void request_replace(std::unique_ptr<World> p_world);

    private:
        void verify_owner_thread() const;
        void apply_pending_replacement();

        const std::thread::id m_owner_thread;
        std::unique_ptr<World> m_active_world;
        std::unique_ptr<World> m_pending_world;
        bool m_started = false;
        bool m_transitioning = false;
        bool m_in_lifecycle = false;
    };
}
