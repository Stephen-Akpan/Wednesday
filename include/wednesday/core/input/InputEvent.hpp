#pragma once

#include "wednesday/core/input/KeyCodes.hpp"
#include "wednesday/core/input/MouseCodes.hpp"

#include <variant>

namespace Wesd
{
    enum class InputAction
    {
        Press,
        Release
    };

    struct InputPoint
    {
        double x = 0.0;
        double y = 0.0;
    };

    struct KeyInputEvent
    {
        KeyCode key = KeyCode::Unknown;
        InputAction action = InputAction::Press;
        bool repeat = false;
    };

    struct MouseButtonInputEvent
    {
        MouseButton button = MouseButton::Unknown;
        InputAction action = InputAction::Press;
    };

    struct MouseMoveInputEvent
    {
        InputPoint position;
    };

    struct MouseScrollInputEvent
    {
        InputPoint offset;
    };

    struct FocusInputEvent
    {
        bool focused = true;
    };

    using InputEvent = std::variant<KeyInputEvent, MouseButtonInputEvent,
                                    MouseMoveInputEvent, MouseScrollInputEvent,
                                    FocusInputEvent>;
} // namespace Wesd
