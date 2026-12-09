#include "wednesday/core/input/InputBus.hpp"

#include <algorithm>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace Wesd
{
    namespace
    {
        class DispatchGuard
        {
        public:
            explicit DispatchGuard(bool& r_dispatching) : m_dispatching(r_dispatching)
            {
                if (m_dispatching)
                    throw std::logic_error("InputBus dispatch cannot be re-entered.");
                m_dispatching = true;
            }

            ~DispatchGuard()
            {
                m_dispatching = false;
            }

        private:
            bool& m_dispatching;
        };
    } // namespace

    InputBus::InputBus() : m_owner_thread(std::this_thread::get_id())
    {
    }

    void InputBus::post(InputEvent p_event)
    {
        std::lock_guard lock(m_pending_mutex);
        m_pending_events.push_back(std::move(p_event));
    }

    std::size_t InputBus::dispatch_pending()
    {
        require_owner_thread();
        DispatchGuard dispatch_guard(m_dispatching);

        m_pressed_keys.clear();
        m_released_keys.clear();
        m_pressed_mouse_buttons.clear();
        m_released_mouse_buttons.clear();
        m_mouse_delta = {};
        m_scroll_delta = {};

        std::size_t event_count = 0;
        {
            std::lock_guard lock(m_pending_mutex);
            event_count = m_pending_events.size();
        }

        for (std::size_t event_index = 0; event_index < event_count; ++event_index)
        {
            InputEvent event;
            {
                std::lock_guard lock(m_pending_mutex);
                event = std::move(m_pending_events.front());
                m_pending_events.pop_front();
            }

            apply_event(event);

            std::vector<Handler> handlers;
            handlers.reserve(m_subscriptions.size());
            for (const Subscription& subscription : m_subscriptions)
                handlers.push_back(subscription.handler);

            for (const Handler& handler : handlers)
                handler(event);
        }

        return event_count;
    }

    InputBus::SubscriptionId InputBus::subscribe(Handler p_handler)
    {
        require_owner_thread();
        if (!p_handler)
            throw std::invalid_argument("InputBus handler must be callable.");
        if (m_next_subscription == 0)
            throw std::overflow_error("InputBus subscription identifiers are exhausted.");

        const SubscriptionId id = m_next_subscription++;
        m_subscriptions.push_back({id, std::move(p_handler)});
        return id;
    }

    bool InputBus::unsubscribe(SubscriptionId p_subscription)
    {
        require_owner_thread();
        const auto subscription = std::find_if(
            m_subscriptions.begin(), m_subscriptions.end(),
            [p_subscription](const Subscription& p_item) { return p_item.id == p_subscription; });
        if (subscription == m_subscriptions.end())
            return false;

        m_subscriptions.erase(subscription);
        return true;
    }

    bool InputBus::is_key_down(KeyCode p_key) const
    {
        require_owner_thread();
        return m_down_keys.contains(p_key);
    }

    bool InputBus::was_key_pressed(KeyCode p_key) const
    {
        require_owner_thread();
        return m_pressed_keys.contains(p_key);
    }

    bool InputBus::was_key_released(KeyCode p_key) const
    {
        require_owner_thread();
        return m_released_keys.contains(p_key);
    }

    bool InputBus::is_mouse_button_down(MouseButton p_button) const
    {
        require_owner_thread();
        return m_down_mouse_buttons.contains(p_button);
    }

    bool InputBus::was_mouse_button_pressed(MouseButton p_button) const
    {
        require_owner_thread();
        return m_pressed_mouse_buttons.contains(p_button);
    }

    bool InputBus::was_mouse_button_released(MouseButton p_button) const
    {
        require_owner_thread();
        return m_released_mouse_buttons.contains(p_button);
    }

    InputPoint InputBus::mouse_position() const
    {
        require_owner_thread();
        return m_mouse_position;
    }

    InputPoint InputBus::mouse_delta() const
    {
        require_owner_thread();
        return m_mouse_delta;
    }

    InputPoint InputBus::scroll_delta() const
    {
        require_owner_thread();
        return m_scroll_delta;
    }

    bool InputBus::has_mouse_position() const
    {
        require_owner_thread();
        return m_has_mouse_position;
    }

    bool InputBus::is_focused() const
    {
        require_owner_thread();
        return m_focused;
    }

    void InputBus::require_owner_thread() const
    {
        if (std::this_thread::get_id() != m_owner_thread)
            throw std::logic_error("InputBus state and subscriptions are owner-thread-only.");
    }

    void InputBus::apply_event(const InputEvent& p_event)
    {
        std::visit(
            [this](const auto& event)
            {
                using Event = std::decay_t<decltype(event)>;
                if constexpr (std::is_same_v<Event, KeyInputEvent>)
                {
                    if (event.key == KeyCode::Unknown)
                        return;
                    if (event.action == InputAction::Press)
                    {
                        const bool inserted = m_down_keys.insert(event.key).second;
                        if (inserted && !event.repeat)
                            m_pressed_keys.insert(event.key);
                    }
                    else if (m_down_keys.erase(event.key) != 0)
                    {
                        m_released_keys.insert(event.key);
                    }
                }
                else if constexpr (std::is_same_v<Event, MouseButtonInputEvent>)
                {
                    if (event.button == MouseButton::Unknown)
                        return;
                    if (event.action == InputAction::Press)
                    {
                        if (m_down_mouse_buttons.insert(event.button).second)
                            m_pressed_mouse_buttons.insert(event.button);
                    }
                    else if (m_down_mouse_buttons.erase(event.button) != 0)
                    {
                        m_released_mouse_buttons.insert(event.button);
                    }
                }
                else if constexpr (std::is_same_v<Event, MouseMoveInputEvent>)
                {
                    if (m_has_mouse_position)
                    {
                        m_mouse_delta.x += event.position.x - m_mouse_position.x;
                        m_mouse_delta.y += event.position.y - m_mouse_position.y;
                    }
                    m_mouse_position = event.position;
                    m_has_mouse_position = true;
                }
                else if constexpr (std::is_same_v<Event, MouseScrollInputEvent>)
                {
                    m_scroll_delta.x += event.offset.x;
                    m_scroll_delta.y += event.offset.y;
                }
                else if constexpr (std::is_same_v<Event, FocusInputEvent>)
                {
                    m_focused = event.focused;
                    if (!event.focused)
                    {
                        m_released_keys.insert(m_down_keys.begin(), m_down_keys.end());
                        m_released_mouse_buttons.insert(m_down_mouse_buttons.begin(),
                                                        m_down_mouse_buttons.end());
                        m_down_keys.clear();
                        m_down_mouse_buttons.clear();
                        m_has_mouse_position = false;
                    }
                }
            },
            p_event);
    }
} // namespace Wesd
