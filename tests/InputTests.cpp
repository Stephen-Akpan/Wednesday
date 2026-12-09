#include "TestAssertions.hpp"
#include "TestRunner.hpp"

#include "wednesday/core/EngineContext.hpp"
#include "wednesday/core/input/InputBus.hpp"

#include <sstream>
#include <stdexcept>
#include <thread>
#include <vector>

namespace Wesd::tests
{
    namespace
    {
        void queued_events_update_input_state_and_edges(const TestOptions&)
        {
            InputBus input;
            std::vector<InputEvent> received;
            input.subscribe([&received](const InputEvent& p_event) { received.push_back(p_event); });

            input.post(KeyInputEvent{KeyCode::A, InputAction::Press, false});
            input.post(KeyInputEvent{KeyCode::A, InputAction::Press, true});
            input.post(MouseButtonInputEvent{MouseButton::Left, InputAction::Press});
            input.post(MouseMoveInputEvent{{4.0, 10.0}});
            input.post(MouseMoveInputEvent{{9.0, 7.0}});
            input.post(MouseScrollInputEvent{{1.5, -2.0}});
            input.post(MouseScrollInputEvent{{0.5, 1.0}});

            require(input.dispatch_pending() == 7, "InputBus dispatched the wrong event count");
            require(input.is_key_down(KeyCode::A) && input.was_key_pressed(KeyCode::A),
                    "key press did not set down and pressed state");
            require(input.is_mouse_button_down(MouseButton::Left) &&
                        input.was_mouse_button_pressed(MouseButton::Left),
                    "mouse press did not set down and pressed state");
            require(input.mouse_position().x == 9.0 && input.mouse_position().y == 7.0,
                    "mouse position did not track the latest cursor event");
            require(input.mouse_delta().x == 5.0 && input.mouse_delta().y == -3.0,
                    "mouse motion was not accumulated relative to the prior position");
            require(input.scroll_delta().x == 2.0 && input.scroll_delta().y == -1.0,
                    "scroll offsets were not accumulated");
            require(received.size() == 7, "subscribers did not receive every queued event");

            input.post(KeyInputEvent{KeyCode::A, InputAction::Release, false});
            input.post(MouseButtonInputEvent{MouseButton::Left, InputAction::Release});
            require(input.dispatch_pending() == 2, "InputBus did not dispatch release events");
            require(!input.is_key_down(KeyCode::A) && !input.was_key_pressed(KeyCode::A) &&
                        input.was_key_released(KeyCode::A),
                    "key release did not update held and transient state");
            require(!input.is_mouse_button_down(MouseButton::Left) &&
                        input.was_mouse_button_released(MouseButton::Left),
                    "mouse release did not update held and transient state");

            require(input.dispatch_pending() == 0, "empty dispatch reported queued events");
            require(!input.was_key_released(KeyCode::A) &&
                        !input.was_mouse_button_released(MouseButton::Left) &&
                        input.mouse_delta().x == 0.0 && input.mouse_delta().y == 0.0 &&
                        input.scroll_delta().x == 0.0 && input.scroll_delta().y == 0.0,
                    "transient input state was not cleared by the next dispatch");
        }

        void callbacks_are_ordered_and_mutations_take_effect_next_event(const TestOptions&)
        {
            InputBus input;
            std::size_t second_calls = 0;
            InputBus::SubscriptionId second_subscription = 0;
            input.subscribe([&](const InputEvent& p_event)
            {
                if (const auto* key = std::get_if<KeyInputEvent>(&p_event);
                    key != nullptr && key->key == KeyCode::A)
                {
                    input.unsubscribe(second_subscription);
                    input.post(KeyInputEvent{KeyCode::B, InputAction::Press, false});
                }
            });
            second_subscription = input.subscribe(
                [&second_calls](const InputEvent&) { ++second_calls; });

            input.post(KeyInputEvent{KeyCode::A, InputAction::Press, false});
            require(input.dispatch_pending() == 1, "callback-posted event was dispatched too soon");
            require(second_calls == 1,
                    "subscription removal changed the active event's callback snapshot");
            require(!input.is_key_down(KeyCode::B),
                    "event posted during dispatch was not deferred to the next dispatch");
            require(input.dispatch_pending() == 1 && input.is_key_down(KeyCode::B),
                    "callback-posted event was not dispatched on the next call");
            require(!input.unsubscribe(second_subscription),
                    "removed subscription was reported as active");
        }

        void focus_loss_releases_held_inputs(const TestOptions&)
        {
            InputBus input;
            input.post(KeyInputEvent{KeyCode::Escape, InputAction::Press, false});
            input.post(MouseButtonInputEvent{MouseButton::Right, InputAction::Press});
            input.post(MouseMoveInputEvent{{12.0, 8.0}});
            input.dispatch_pending();

            input.post(FocusInputEvent{false});
            input.dispatch_pending();
            require(!input.is_focused(), "focus loss did not update focus state");
            require(!input.is_key_down(KeyCode::Escape) &&
                        input.was_key_released(KeyCode::Escape),
                    "focus loss did not release a held key");
            require(!input.is_mouse_button_down(MouseButton::Right) &&
                        input.was_mouse_button_released(MouseButton::Right),
                    "focus loss did not release a held mouse button");
            require(!input.has_mouse_position(),
                    "focus loss retained a stale mouse-motion anchor");

            input.post(FocusInputEvent{true});
            input.dispatch_pending();
            require(input.is_focused(), "focus gain did not update focus state");
        }

        void callback_failure_preserves_undelivered_events(const TestOptions&)
        {
            InputBus input;
            const auto failing_subscription = input.subscribe(
                [](const InputEvent&) { throw std::runtime_error("input callback failure"); });
            input.post(KeyInputEvent{KeyCode::A, InputAction::Press, false});
            input.post(KeyInputEvent{KeyCode::B, InputAction::Press, false});

            bool failure_propagated = false;
            try
            {
                input.dispatch_pending();
            }
            catch (const std::runtime_error&)
            {
                failure_propagated = true;
            }
            require(failure_propagated, "input callback exception was not propagated");
            require(input.unsubscribe(failing_subscription),
                    "failed callback subscription could not be removed");

            bool received_b = false;
            input.subscribe([&received_b](const InputEvent& p_event)
            {
                const auto* key = std::get_if<KeyInputEvent>(&p_event);
                received_b = key != nullptr && key->key == KeyCode::B;
            });
            require(input.dispatch_pending() == 1 && received_b,
                    "callback failure discarded later events from the dispatch batch");
        }

        void input_bus_accepts_worker_posts_but_guards_state_to_owner(const TestOptions&)
        {
            InputBus input;
            std::thread producer([&input]
            {
                input.post(KeyInputEvent{KeyCode::Left, InputAction::Press, false});
            });
            producer.join();
            require(input.dispatch_pending() == 1 && input.is_key_down(KeyCode::Left),
                    "cross-thread input post was not delivered on the owner thread");

            bool rejected = false;
            std::thread reader([&input, &rejected]
            {
                try
                {
                    (void)input.is_key_down(KeyCode::Left);
                }
                catch (const std::logic_error&)
                {
                    rejected = true;
                }
            });
            reader.join();
            require(rejected, "cross-thread input-state access was not rejected");
        }

        void engine_context_owns_input_bus(const TestOptions&)
        {
            std::ostringstream log_output;
            EngineContext engine({1, 2}, log_output);
            engine.input().post(KeyInputEvent{KeyCode::Space, InputAction::Press, false});
            require(engine.input().dispatch_pending() == 1 &&
                        engine.input().is_key_down(KeyCode::Space),
                    "EngineContext did not expose its owned input bus");
            engine.shutdown();
        }
    } // namespace

    void register_input_tests(std::vector<TestCase>& r_tests)
    {
        r_tests.push_back({"input", "queued-state-and-edges",
                           queued_events_update_input_state_and_edges});
        r_tests.push_back({"input", "ordered-callbacks",
                           callbacks_are_ordered_and_mutations_take_effect_next_event});
        r_tests.push_back({"input", "focus-loss-release",
                           focus_loss_releases_held_inputs});
        r_tests.push_back({"input", "callback-failure-preserves-events",
                           callback_failure_preserves_undelivered_events});
        r_tests.push_back({"input", "thread-ownership",
                           input_bus_accepts_worker_posts_but_guards_state_to_owner});
        r_tests.push_back({"input", "engine-context-ownership",
                           engine_context_owns_input_bus});
    }
} // namespace Wesd::tests
