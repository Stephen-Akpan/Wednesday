#include "TestAssertions.hpp"
#include "TestRunner.hpp"

#include "wednesday/math/Scalar.hpp"
#include "wednesday/math/Vector2.hpp"
#include "wednesday/math/Vector3.hpp"
#include "wednesday/math/Transform3D.hpp"

#include <limits>
#include <type_traits>

namespace Wesd::tests
{
    namespace
    {
        using namespace Wesd::math;

        void scalar_policy_is_fixed_float(const TestOptions&)
        {
            static_assert(std::is_same_v<Real, float>);
            require(is_equal_approx(radians(180.0f), pi),
                "degree-to-radian conversion did not use the fixed float scalar");
            require(is_equal_approx(degrees(pi), 180.0f),
                "radian-to-degree conversion was incorrect");
        }

        void vector2_operations_match_expected_results(const TestOptions&)
        {
            const Vector2 a(3.0f, 4.0f);
            const Vector2 b(-4.0f, 3.0f);
            require(a.length() == 5.0f, "Vector2 length was incorrect");
            require(a.dot(b) == 0.0f, "Vector2 dot product was incorrect");
            require(a.cross(b) == 25.0f, "Vector2 signed cross product was incorrect");
            require(a.normalized().is_equal_approx(Vector2(0.6f, 0.8f)),
                "Vector2 normalization was incorrect");
            require(Vector2(1.0f, 0.0f).rotated(radians(90.0f)).is_equal_approx(
                Vector2(0.0f, 1.0f)), "Vector2 rotation was incorrect");
            require(Vector2{}.normalized() == Vector2{},
                "normalizing a zero Vector2 did not remain zero");
        }

        void vector3_operations_match_expected_results(const TestOptions&)
        {
            const Vector3 x_axis(1.0f, 0.0f, 0.0f);
            const Vector3 y_axis(0.0f, 1.0f, 0.0f);
            require(x_axis.cross(y_axis) == Vector3(0.0f, 0.0f, 1.0f),
                "Vector3 cross product did not follow the right-handed convention");
            require(x_axis.dot(y_axis) == 0.0f, "Vector3 dot product was incorrect");
            require(Vector3(2.0f, 0.0f, 0.0f).normalized() == x_axis,
                "Vector3 normalization was incorrect");
            require(Vector3{}.normalized() == Vector3{},
                "normalizing a zero Vector3 did not remain zero");
            require(!Vector3(std::numeric_limits<Real>::infinity(), 0.0f, 0.0f).is_finite(),
                "Vector3 accepted a non-finite component");
        }

        void quaternion_and_transform_operations_round_trip(const TestOptions&)
        {
            const Quaternion rotation = Quaternion::from_axis_angle(
                { 0.0f, 0.0f, 1.0f }, radians(90.0f));
            const Vector3 rotated = rotation.rotate({ 1.0f, 0.0f, 0.0f });
            require(rotated.is_equal_approx({ 0.0f, 1.0f, 0.0f }),
                "quaternion rotation was incorrect");

            const Basis scaled_rotation = Basis::from_quaternion(rotation) *
                Basis::from_scale({ 2.0f, 3.0f, 4.0f });
            const Transform3D transform(scaled_rotation, { 5.0f, -2.0f, 1.0f });
            const Vector3 point(1.0f, 2.0f, -1.0f);
            require(transform.inverse().xform(transform.xform(point)).is_equal_approx(point),
                "affine transform inverse did not round-trip a point");
        }

        void singular_transforms_fail_explicitly(const TestOptions&)
        {
            bool rejected = false;
            try
            {
                (void)Basis::from_scale({ 1.0f, 0.0f, 1.0f }).inverse();
            }
            catch (const std::domain_error&)
            {
                rejected = true;
            }
            require(rejected, "singular basis inverse was not rejected");
        }

        void small_uniform_scales_remain_invertible(const TestOptions&)
        {
            const Basis basis = Basis::from_scale({ 0.008f, 0.008f, 0.008f });
            const Vector3 point(1.0f, -2.0f, 3.0f);
            require(basis.inverse().xform(basis.xform(point)).is_equal_approx(point),
                "small uniform scale was incorrectly treated as singular");
        }
    }

    void register_math_tests(std::vector<TestCase>& r_tests)
    {
        r_tests.push_back({ "math", "float-scalar-policy", scalar_policy_is_fixed_float });
        r_tests.push_back({ "math", "vector2", vector2_operations_match_expected_results });
        r_tests.push_back({ "math", "vector3", vector3_operations_match_expected_results });
        r_tests.push_back({ "math", "quaternion-transform", quaternion_and_transform_operations_round_trip });
        r_tests.push_back({ "math", "singular-transform", singular_transforms_fail_explicitly });
        r_tests.push_back({ "math", "small-uniform-scale",
            small_uniform_scales_remain_invertible });
    }
}
