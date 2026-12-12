#include "wednesday/rendering/Camera.hpp"

#include "wednesday/rendering/FreeLookCameraController.hpp"

#include "wednesday/core/input/KeyCodes.hpp"
#include "wednesday/core/input/MouseCodes.hpp"
#include "wednesday/math/Scalar.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace Wesd::rendering
{
    namespace
    {
        constexpr float full_turn = 6.2831853072f;
        constexpr float max_pitch = 1.5533430343f;
    }

    Camera::Camera(math::Vector3 p_position, float p_yaw_radians, float p_pitch_radians,
                   float p_vertical_fov_radians, float p_near_clip, float p_far_clip)
    {
        set_position(p_position);
        set_rotation(p_yaw_radians, p_pitch_radians);
        set_perspective(p_vertical_fov_radians, p_near_clip, p_far_clip);
    }

    math::Vector3 Camera::forward() const noexcept
    {
        const float cos_pitch = std::cos(m_pitch_radians);
        return {-cos_pitch * std::sin(m_yaw_radians),
                -std::sin(m_pitch_radians),
                -cos_pitch * std::cos(m_yaw_radians)};
    }

    math::Vector3 Camera::right() const noexcept
    {
        return {std::cos(m_yaw_radians), 0.0f, -std::sin(m_yaw_radians)};
    }

    math::Vector3 Camera::up() const noexcept
    {
        return right().cross(forward()).normalized();
    }

    bool Camera::is_valid() const noexcept
    {
        return m_position.is_finite() && std::isfinite(m_yaw_radians) &&
               std::isfinite(m_pitch_radians) &&
               std::isfinite(m_vertical_fov_radians) &&
               std::isfinite(m_near_clip) && std::isfinite(m_far_clip) &&
               std::abs(m_pitch_radians) <= max_pitch &&
               m_vertical_fov_radians > 0.0f &&
               m_vertical_fov_radians < math::pi &&
               m_near_clip > 0.0f && m_far_clip > m_near_clip;
    }

    void Camera::set_position(math::Vector3 p_position)
    {
        if (!p_position.is_finite())
            throw std::invalid_argument("Camera position must be finite.");
        m_position = p_position;
    }

    void Camera::set_rotation(float p_yaw_radians, float p_pitch_radians)
    {
        if (!std::isfinite(p_yaw_radians) || !std::isfinite(p_pitch_radians))
            throw std::invalid_argument("Camera rotation must be finite.");
        m_yaw_radians = std::remainder(p_yaw_radians, full_turn);
        m_pitch_radians = std::clamp(p_pitch_radians, -max_pitch, max_pitch);
    }

    void Camera::set_perspective(float p_vertical_fov_radians,
                                float p_near_clip, float p_far_clip)
    {
        if (!std::isfinite(p_vertical_fov_radians) ||
            !std::isfinite(p_near_clip) || !std::isfinite(p_far_clip) ||
            p_vertical_fov_radians <= 0.0f ||
            p_vertical_fov_radians >= math::pi ||
            p_near_clip <= 0.0f || p_far_clip <= p_near_clip)
        {
            throw std::invalid_argument("Camera perspective parameters are invalid.");
        }
        m_vertical_fov_radians = p_vertical_fov_radians;
        m_near_clip = p_near_clip;
        m_far_clip = p_far_clip;
    }

    void Camera::rotate(float p_yaw_delta, float p_pitch_delta)
    {
        if (!std::isfinite(p_yaw_delta) || !std::isfinite(p_pitch_delta))
            throw std::invalid_argument("Camera rotation delta must be finite.");
        set_rotation(m_yaw_radians + p_yaw_delta, m_pitch_radians + p_pitch_delta);
    }

    void Camera::translate_local(math::Vector3 p_offset)
    {
        if (!p_offset.is_finite())
            throw std::invalid_argument("Camera movement must be finite.");
        set_position(m_position + right() * p_offset.x +
                     math::Vector3{0.0f, 1.0f, 0.0f} * p_offset.y +
                     forward() * p_offset.z);
    }

    FreeLookCameraController::FreeLookCameraController(
        float p_move_speed, float p_fast_multiplier, float p_mouse_sensitivity)
        : m_move_speed(p_move_speed),
          m_fast_multiplier(p_fast_multiplier),
          m_mouse_sensitivity(p_mouse_sensitivity)
    {
        if (!std::isfinite(m_move_speed) || m_move_speed <= 0.0f ||
            !std::isfinite(m_fast_multiplier) || m_fast_multiplier < 1.0f ||
            !std::isfinite(m_mouse_sensitivity) || m_mouse_sensitivity <= 0.0f)
        {
            throw std::invalid_argument("Free-look camera controller settings are invalid.");
        }
    }

    bool FreeLookCameraController::update(
        Camera& r_camera, const InputBus& p_input, float p_delta_seconds) const
    {
        if (!std::isfinite(p_delta_seconds) || p_delta_seconds < 0.0f)
            throw std::invalid_argument("Camera update delta must be finite and non-negative.");
        if (!p_input.is_focused())
            return false;

        bool changed = false;
        if (p_input.is_mouse_button_down(MouseButton::Right) &&
            !p_input.was_mouse_button_pressed(MouseButton::Right))
        {
            const InputPoint mouse_delta = p_input.mouse_delta();
            if (mouse_delta.x != 0.0 || mouse_delta.y != 0.0)
            {
                r_camera.rotate(
                    static_cast<float>(-mouse_delta.x) * m_mouse_sensitivity,
                    static_cast<float>(mouse_delta.y) * m_mouse_sensitivity);
                changed = true;
            }
        }

        math::Vector3 movement{
            (p_input.is_key_down(KeyCode::D) ? 1.0f : 0.0f) -
                (p_input.is_key_down(KeyCode::A) ? 1.0f : 0.0f),
            (p_input.is_key_down(KeyCode::Space) ? 1.0f : 0.0f) -
                (p_input.is_key_down(KeyCode::LeftControl) ? 1.0f : 0.0f),
            (p_input.is_key_down(KeyCode::W) ? 1.0f : 0.0f) -
                (p_input.is_key_down(KeyCode::S) ? 1.0f : 0.0f)};
        const float movement_length_squared = movement.length_squared();
        if (movement_length_squared > 0.0f && p_delta_seconds > 0.0f)
        {
            if (movement_length_squared > 1.0f)
                movement = movement.normalized();
            const bool move_fast =
                p_input.is_key_down(KeyCode::LeftShift) ||
                p_input.is_key_down(KeyCode::RightShift);
            const float speed = m_move_speed * (move_fast ? m_fast_multiplier : 1.0f);
            r_camera.translate_local(movement * (speed * p_delta_seconds));
            changed = true;
        }
        return changed;
    }
} // namespace Wesd::rendering
