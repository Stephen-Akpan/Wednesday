#pragma once

#include "wednesday/math/Vector3.hpp"

namespace Wesd::rendering
{
    class Camera
    {
    public:
        Camera() noexcept = default;
        Camera(math::Vector3 p_position, float p_yaw_radians, float p_pitch_radians,
               float p_vertical_fov_radians = 1.22173048f,
               float p_near_clip = 0.05f, float p_far_clip = 1000.0f);

        const math::Vector3& position() const noexcept { return m_position; }
        float yaw_radians() const noexcept { return m_yaw_radians; }
        float pitch_radians() const noexcept { return m_pitch_radians; }
        float vertical_fov_radians() const noexcept { return m_vertical_fov_radians; }
        float near_clip() const noexcept { return m_near_clip; }
        float far_clip() const noexcept { return m_far_clip; }

        math::Vector3 forward() const noexcept;
        math::Vector3 right() const noexcept;
        math::Vector3 up() const noexcept;
        bool is_valid() const noexcept;

        void set_position(math::Vector3 p_position);
        void set_rotation(float p_yaw_radians, float p_pitch_radians);
        void set_perspective(float p_vertical_fov_radians,
                             float p_near_clip, float p_far_clip);
        void rotate(float p_yaw_delta, float p_pitch_delta);
        void translate_local(math::Vector3 p_offset);

    private:
        math::Vector3 m_position;
        float m_yaw_radians = 0.0f;
        float m_pitch_radians = 0.0f;
        float m_vertical_fov_radians = 1.22173048f;
        float m_near_clip = 0.05f;
        float m_far_clip = 1000.0f;
    };

} // namespace Wesd::rendering
