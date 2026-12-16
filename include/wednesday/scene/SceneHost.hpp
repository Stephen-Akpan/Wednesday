#pragma once

#include "wednesday/scene/World.hpp"

#include <cstdint>
#include <memory>
#include <thread>

namespace Wesd::scene
{
    struct SceneEpoch
    {
        std::uint64_t generation = 0;
        std::uint64_t structure_revision = 0;

        constexpr bool operator==(const SceneEpoch& p_other) const noexcept
        {
            return generation == p_other.generation &&
                structure_revision == p_other.structure_revision;
        }
    };

    class SceneHost
    {
    public:
        explicit SceneHost(std::unique_ptr<World> p_initial_world);

        SceneHost(const SceneHost&) = delete;
        SceneHost& operator=(const SceneHost&) = delete;

        World& active_world();
        const World& active_world() const;
        SceneEpoch epoch() const;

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
        std::uint64_t m_generation = 1;
        bool m_started = false;
        bool m_transitioning = false;
        bool m_in_lifecycle = false;
    };
}
