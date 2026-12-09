#pragma once

#include "wednesday/core/input/InputEvent.hpp"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <unordered_set>
#include <vector>

namespace Wesd
{
    class InputBus
    {
    public:
        using SubscriptionId = std::uint64_t;
        using Handler = std::function<void(const InputEvent&)>;

        InputBus();

        InputBus(const InputBus&) = delete;
        InputBus& operator=(const InputBus&) = delete;

        void post(InputEvent p_event);
        std::size_t dispatch_pending();

        SubscriptionId subscribe(Handler p_handler);
        bool unsubscribe(SubscriptionId p_subscription);

        bool is_key_down(KeyCode p_key) const;
        bool was_key_pressed(KeyCode p_key) const;
        bool was_key_released(KeyCode p_key) const;
        bool is_mouse_button_down(MouseButton p_button) const;
        bool was_mouse_button_pressed(MouseButton p_button) const;
        bool was_mouse_button_released(MouseButton p_button) const;

        InputPoint mouse_position() const;
        InputPoint mouse_delta() const;
        InputPoint scroll_delta() const;
        bool has_mouse_position() const;
        bool is_focused() const;

    private:
        struct Subscription
        {
            SubscriptionId id;
            Handler handler;
        };

        void require_owner_thread() const;
        void apply_event(const InputEvent& p_event);

        const std::thread::id m_owner_thread;
        std::mutex m_pending_mutex;
        std::deque<InputEvent> m_pending_events;
        std::vector<Subscription> m_subscriptions;
        SubscriptionId m_next_subscription = 1;
        std::unordered_set<KeyCode> m_down_keys;
        std::unordered_set<KeyCode> m_pressed_keys;
        std::unordered_set<KeyCode> m_released_keys;
        std::unordered_set<MouseButton> m_down_mouse_buttons;
        std::unordered_set<MouseButton> m_pressed_mouse_buttons;
        std::unordered_set<MouseButton> m_released_mouse_buttons;
        InputPoint m_mouse_position;
        InputPoint m_mouse_delta;
        InputPoint m_scroll_delta;
        bool m_has_mouse_position = false;
        bool m_focused = true;
        bool m_dispatching = false;
    };
} // namespace Wesd
