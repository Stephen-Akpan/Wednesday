#include "TestAssertions.hpp"
#include "TestRunner.hpp"

#include "../clients/Pong/PongSimulation.hpp"

#include <cmath>
#include <stdexcept>

namespace Wesd::tests
{
    namespace
    {
        void paddle_movement_clamps_at_court(const TestOptions&)
        {
            PongSimulation simulation;
            simulation.reset_match();
            simulation.step(1.0f, 1.0f, -1.0f);
            require(std::abs(simulation.left_paddle_y -
                             (PongSimulation::court_half_height -
                              PongSimulation::paddle_half_height)) < 0.0001f,
                "left paddle did not clamp");
            require(std::abs(simulation.right_paddle_y +
                             (PongSimulation::court_half_height -
                              PongSimulation::paddle_half_height)) < 0.0001f,
                "right paddle did not clamp");
        }

        void ball_bounces_off_top_and_bottom(const TestOptions&)
        {
            PongSimulation simulation;
            simulation.ball_in_play = true;
            simulation.ball_x = 0.0f;
            simulation.ball_y =
                PongSimulation::court_half_height - PongSimulation::ball_radius;
            simulation.ball_vx = 0.0f;
            simulation.ball_vy = 7.0f;
            simulation.step(0.01f, 0.0f, 0.0f);
            require(simulation.ball_vy < 0.0f, "ball did not bounce from top");

            simulation.ball_y =
                -PongSimulation::court_half_height + PongSimulation::ball_radius;
            simulation.ball_vy = -7.0f;
            simulation.step(0.01f, 0.0f, 0.0f);
            require(simulation.ball_vy > 0.0f, "ball did not bounce from bottom");
        }

        void paddle_collision_reverses_ball(const TestOptions&)
        {
            PongSimulation simulation;
            simulation.reset_match();
            simulation.left_paddle_y = 0.0f;
            simulation.ball_in_play = true;
            simulation.ball_x = -6.65f;
            simulation.ball_y = 0.0f;
            simulation.ball_vx = -7.0f;
            simulation.ball_vy = 0.0f;
            simulation.step(0.01f, 0.0f, 0.0f);
            require(simulation.ball_vx > 0.0f, "left paddle did not rebound ball");

            simulation.right_paddle_y = 0.0f;
            simulation.ball_x = 6.65f;
            simulation.ball_vx = 7.0f;
            simulation.ball_vy = 0.0f;
            simulation.step(0.01f, 0.0f, 0.0f);
            require(simulation.ball_vx < 0.0f, "right paddle did not rebound ball");
        }

        void scoring_and_match_reset(const TestOptions&)
        {
            PongSimulation simulation;
            simulation.reset_match();
            simulation.ball_in_play = true;
            simulation.ball_x = -PongSimulation::court_half_width - 1.0f;
            simulation.ball_vx = -7.0f;
            simulation.step(0.01f, 0.0f, 0.0f);
            require(simulation.right_score == 1, "right score was not incremented");
            require(!simulation.ball_in_play, "ball was not reset after point");

            simulation.reset_match();
            simulation.left_score = PongSimulation::winning_score - 1;
            simulation.ball_in_play = true;
            simulation.ball_x = PongSimulation::court_half_width + 1.0f;
            simulation.ball_vx = 7.0f;
            simulation.step(0.01f, 0.0f, 0.0f);
            require(simulation.match_over, "match did not complete");
            simulation.reset_match();
            require(simulation.left_score == 0 && simulation.right_score == 0,
                "match reset did not clear scores");
        }

        void zero_and_invalid_deltas(const TestOptions&)
        {
            PongSimulation simulation;
            simulation.reset_match();
            simulation.serve();
            const float start_x = simulation.ball_x;
            simulation.step(0.0f, 0.0f, 0.0f);
            require(simulation.ball_x == start_x, "zero delta moved the ball");

            bool rejected = false;
            try
            {
                simulation.step(-1.0f, 0.0f, 0.0f);
            }
            catch (const std::invalid_argument&)
            {
                rejected = true;
            }
            require(rejected, "negative delta was accepted");
        }
    }

    void register_pong_tests(std::vector<TestCase>& r_tests)
    {
        r_tests.push_back({"pong", "paddle-clamping", paddle_movement_clamps_at_court});
        r_tests.push_back({"pong", "wall-bounce", ball_bounces_off_top_and_bottom});
        r_tests.push_back({"pong", "paddle-collision", paddle_collision_reverses_ball});
        r_tests.push_back({"pong", "score-match-reset", scoring_and_match_reset});
        r_tests.push_back({"pong", "delta-validation", zero_and_invalid_deltas});
    }
}
