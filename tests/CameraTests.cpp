#include "TestAssertions.hpp"
#include "TestRunner.hpp"

#include "wednesday/rendering/Camera.hpp"
#include "wednesday/rendering/FreeLookCameraController.hpp"

#include "wednesday/core/input/InputEvent.hpp"
#include "wednesday/math/Scalar.hpp"

#include <stdexcept>

namespace Wesd::tests
{
    namespace
    {
        void camera_basis_and_rotation_are_consistent(const TestOptions&)
        {
            rendering::Camera camera;
            require(camera.forward().is_equal_approx({0.0f, 0.0f, -1.0f}) &&
                        camera.right().is_equal_approx({1.0f, 0.0f, 0.0f}) &&
                        camera.up().is_equal_approx({0.0f, 1.0f, 0.0f}),
                    "default camera basis is not right-handed and forward-facing");

            camera.rotate(-math::pi * 0.5f, 0.0f);
            require(camera.forward().is_equal_approx({1.0f, 0.0f, 0.0f}),
                    "camera yaw did not rotate its forward direction");
            camera.rotate(0.0f, math::pi);
            require(camera.pitch_radians() < math::pi * 0.5f,
                    "camera pitch was not clamped away from its singularity");
        }

        void free_look_controller_moves_and_turns(const TestOptions&)
        {
            InputBus input;
            rendering::Camera camera;
            rendering::FreeLookCameraController controller(2.0f, 2.0f, 0.01f);

            input.post(KeyInputEvent{KeyCode::W, InputAction::Press, false});
            input.dispatch_pending();
            require(controller.update(camera, input, 1.0f) &&
                        camera.position().is_equal_approx({0.0f, 0.0f, -2.0f}),
                    "forward movement did not follow the camera direction");

            input.post(KeyInputEvent{KeyCode::W, InputAction::Release, false});
            input.post(MouseButtonInputEvent{MouseButton::Right, InputAction::Press});
            input.post(MouseMoveInputEvent{{100.0, 100.0}});
            input.dispatch_pending();
            controller.update(camera, input, 0.0f);
            input.post(MouseMoveInputEvent{{110.0, 100.0}});
            input.dispatch_pending();
            require(controller.update(camera, input, 0.0f) &&
                        camera.yaw_radians() < 0.0f,
                    "right-mouse look did not rotate the camera without an initial cursor jump");
        }

        void invalid_camera_projection_is_rejected(const TestOptions&)
        {
            bool rejected = false;
            try
            {
                rendering::Camera camera(
                    {}, 0.0f, 0.0f, 0.0f, 0.1f, 100.0f);
                (void)camera;
            }
            catch (const std::invalid_argument&)
            {
                rejected = true;
            }
            require(rejected, "invalid camera perspective parameters were accepted");
        }
    }

    void register_camera_tests(std::vector<TestCase>& r_tests)
    {
        r_tests.push_back({"camera", "basis-and-rotation",
                           camera_basis_and_rotation_are_consistent});
        r_tests.push_back({"camera", "free-look-controller",
                           free_look_controller_moves_and_turns});
        r_tests.push_back({"camera", "invalid-perspective",
                           invalid_camera_projection_is_rejected});
    }
} // namespace Wesd::tests
