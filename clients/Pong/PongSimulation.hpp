#pragma once

#include <cstdint>

namespace Wesd
{
    struct PongSimulation
    {
        static constexpr float court_half_width = 8.0f;
        static constexpr float court_half_height = 4.5f;
        static constexpr float paddle_half_width = 0.15f;
        static constexpr float paddle_half_height = 1.0f;
        static constexpr float ball_radius = 0.22f;
        static constexpr float paddle_speed = 5.5f;
        static constexpr float ball_speed = 7.0f;
        static constexpr int winning_score = 5;

        float left_paddle_y = 0.0f;
        float right_paddle_y = 0.0f;
        float ball_x = 0.0f;
        float ball_y = 0.0f;
        float ball_vx = 0.0f;
        float ball_vy = 0.0f;
        int left_score = 0;
        int right_score = 0;
        bool ball_in_play = false;
        bool match_over = false;

        void reset_match();
        void serve();
        void step(float p_delta, float p_left_direction, float p_right_direction);
    };
}
