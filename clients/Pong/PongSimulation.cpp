#include "PongSimulation.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace Wesd
{
    namespace
    {
        constexpr float paddle_min_y =
            -PongSimulation::court_half_height + PongSimulation::paddle_half_height;
        constexpr float paddle_max_y =
            PongSimulation::court_half_height - PongSimulation::paddle_half_height;

        void clamp_paddle(float& r_y)
        {
            r_y = std::clamp(r_y, paddle_min_y, paddle_max_y);
        }
    }

    void PongSimulation::reset_match()
    {
        left_paddle_y = 0.0f;
        right_paddle_y = 0.0f;
        ball_x = 0.0f;
        ball_y = 0.0f;
        ball_vx = 0.0f;
        ball_vy = 0.0f;
        left_score = 0;
        right_score = 0;
        ball_in_play = false;
        match_over = false;
    }

    void PongSimulation::serve()
    {
        if (match_over)
            return;
        ball_x = 0.0f;
        ball_y = 0.0f;
        ball_vx = ((left_score + right_score) % 2 == 0) ? ball_speed : -ball_speed;
        ball_vy = ball_speed * 0.35f;
        ball_in_play = true;
    }

    void PongSimulation::step(
        float p_delta,
        float p_left_direction,
        float p_right_direction)
    {
        if (!std::isfinite(p_delta) || p_delta < 0.0f)
            throw std::invalid_argument("Pong simulation delta must be finite and non-negative");

        left_paddle_y += std::clamp(p_left_direction, -1.0f, 1.0f) *
                         paddle_speed * p_delta;
        right_paddle_y += std::clamp(p_right_direction, -1.0f, 1.0f) *
                          paddle_speed * p_delta;
        clamp_paddle(left_paddle_y);
        clamp_paddle(right_paddle_y);

        if (!ball_in_play || match_over)
            return;

        ball_x += ball_vx * p_delta;
        ball_y += ball_vy * p_delta;

        if (ball_y + ball_radius >= court_half_height)
        {
            ball_y = court_half_height - ball_radius;
            ball_vy = -std::abs(ball_vy);
        }
        else if (ball_y - ball_radius <= -court_half_height)
        {
            ball_y = -court_half_height + ball_radius;
            ball_vy = std::abs(ball_vy);
        }

        constexpr float paddle_x = 7.0f;
        if (ball_vx < 0.0f &&
            ball_x - ball_radius <= -paddle_x + paddle_half_width &&
            ball_x + ball_radius >= -paddle_x - paddle_half_width &&
            ball_y >= left_paddle_y - paddle_half_height &&
            ball_y <= left_paddle_y + paddle_half_height)
        {
            ball_x = -paddle_x + paddle_half_width + ball_radius;
            ball_vx = std::abs(ball_vx);
            ball_vy += (ball_y - left_paddle_y) * 3.0f;
        }
        if (ball_vx > 0.0f &&
            ball_x + ball_radius >= paddle_x - paddle_half_width &&
            ball_x - ball_radius <= paddle_x + paddle_half_width &&
            ball_y >= right_paddle_y - paddle_half_height &&
            ball_y <= right_paddle_y + paddle_half_height)
        {
            ball_x = paddle_x - paddle_half_width - ball_radius;
            ball_vx = -std::abs(ball_vx);
            ball_vy += (ball_y - right_paddle_y) * 3.0f;
        }

        if (ball_x < -court_half_width)
        {
            ++right_score;
            ball_in_play = false;
            ball_x = 0.0f;
            ball_y = 0.0f;
            ball_vx = 0.0f;
            ball_vy = 0.0f;
            if (right_score >= winning_score)
                match_over = true;
        }
        else if (ball_x > court_half_width)
        {
            ++left_score;
            ball_in_play = false;
            ball_x = 0.0f;
            ball_y = 0.0f;
            ball_vx = 0.0f;
            ball_vy = 0.0f;
            if (left_score >= winning_score)
                match_over = true;
        }
    }
}
