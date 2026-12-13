#include "GlfwInputAdapter.hpp"

#include <GLFW/glfw3.h>

namespace Wesd::platform
{
    namespace
    {
        InputBus* input_bus(GLFWwindow* p_window)
        {
            return static_cast<InputBus*>(glfwGetWindowUserPointer(p_window));
        }

        void input_key_callback(GLFWwindow* p_window, int p_key, int, int p_action, int)
        {
            auto* input = input_bus(p_window);
            if (input == nullptr || p_key == GLFW_KEY_UNKNOWN)
                return;

            InputAction action;
            switch (p_action)
            {
            case GLFW_PRESS:
            case GLFW_REPEAT:
                action = InputAction::Press;
                break;
            case GLFW_RELEASE:
                action = InputAction::Release;
                break;
            default:
                return;
            }
            input->post(KeyInputEvent{
                static_cast<KeyCode>(p_key), action, p_action == GLFW_REPEAT});
        }

        void input_mouse_button_callback(
            GLFWwindow* p_window, int p_button, int p_action, int)
        {
            auto* input = input_bus(p_window);
            if (input == nullptr || p_button < GLFW_MOUSE_BUTTON_1 ||
                p_button > GLFW_MOUSE_BUTTON_LAST)
                return;

            if (p_action == GLFW_PRESS || p_action == GLFW_RELEASE)
            {
                input->post(MouseButtonInputEvent{
                    static_cast<MouseButton>(p_button),
                    p_action == GLFW_PRESS ? InputAction::Press : InputAction::Release});
            }
        }

        void input_cursor_position_callback(GLFWwindow* p_window, double p_x, double p_y)
        {
            if (auto* input = input_bus(p_window))
                input->post(MouseMoveInputEvent{{p_x, p_y}});
        }

        void input_scroll_callback(
            GLFWwindow* p_window, double p_x_offset, double p_y_offset)
        {
            if (auto* input = input_bus(p_window))
                input->post(MouseScrollInputEvent{{p_x_offset, p_y_offset}});
        }

        void input_focus_callback(GLFWwindow* p_window, int p_focused)
        {
            if (auto* input = input_bus(p_window))
                input->post(FocusInputEvent{p_focused == GLFW_TRUE});
        }
    } // namespace

    GlfwInputAdapter::~GlfwInputAdapter()
    {
        auto* window = static_cast<GLFWwindow*>(m_glfw_window);
        if (window != nullptr)
        {
            glfwSetKeyCallback(window, nullptr);
            glfwSetMouseButtonCallback(window, nullptr);
            glfwSetCursorPosCallback(window, nullptr);
            glfwSetScrollCallback(window, nullptr);
            glfwSetWindowFocusCallback(window, nullptr);
            glfwSetWindowUserPointer(window, nullptr);
        }
    }

    bool GlfwInputAdapter::attach(void* p_glfw_window, InputBus& r_input_bus)
    {
        if (m_glfw_window != nullptr || p_glfw_window == nullptr)
            return false;

        auto* window = static_cast<GLFWwindow*>(p_glfw_window);
        m_glfw_window = window;
        glfwSetWindowUserPointer(window, &r_input_bus);
        glfwSetKeyCallback(window, input_key_callback);
        glfwSetMouseButtonCallback(window, input_mouse_button_callback);
        glfwSetCursorPosCallback(window, input_cursor_position_callback);
        glfwSetScrollCallback(window, input_scroll_callback);
        glfwSetWindowFocusCallback(window, input_focus_callback);
        return true;
    }
} // namespace Wesd::platform
