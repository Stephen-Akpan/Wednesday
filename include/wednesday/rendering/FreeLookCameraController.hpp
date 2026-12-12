#pragma once

#include "wednesday/core/input/InputBus.hpp"
#include "wednesday/rendering/Camera.hpp"

namespace Wesd::rendering
{
    class FreeLookCameraController
    {
    public:
        explicit FreeLookCameraController(float p_move_speed = 3.0f,
                                          float p_fast_multiplier = 3.0f,
                                          float p_mouse_sensitivity = 0.0025f);

        bool update(Camera& r_camera, const InputBus& p_input, float p_delta_seconds) const;

    private:
        float m_move_speed;
        float m_fast_multiplier;
        float m_mouse_sensitivity;
    };
} // namespace Wesd::rendering
