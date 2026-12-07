#pragma once

#include "wednesday/math/Scalar.hpp"
#include "wednesday/math/Vector3.hpp"

#include <cmath>
#include <stdexcept>

namespace Wesd::math
{
    struct Quaternion
    {
        Real x = 0.0f;
        Real y = 0.0f;
        Real z = 0.0f;
        Real w = 1.0f;

        constexpr Quaternion() noexcept = default;
        constexpr Quaternion(Real p_x, Real p_y, Real p_z, Real p_w) noexcept
            : x(p_x), y(p_y), z(p_z), w(p_w)
        {
        }

        static Quaternion from_axis_angle(const Vector3& p_axis, Real p_angle)
        {
            const Vector3 axis = p_axis.normalized();
            if (axis.length_squared() == 0.0f || !p_axis.is_finite() || !is_finite(p_angle))
                throw std::invalid_argument("axis-angle rotation requires a finite non-zero axis and angle");

            const Real half_angle = p_angle * 0.5f;
            const Real sine = std::sin(half_angle);
            return { axis.x * sine, axis.y * sine, axis.z * sine, std::cos(half_angle) };
        }

        constexpr Real length_squared() const noexcept
        {
            return x * x + y * y + z * z + w * w;
        }

        Real length() const noexcept
        {
            return std::sqrt(length_squared());
        }

        Quaternion normalized() const noexcept
        {
            const Real magnitude = length();
            if (magnitude == 0.0f)
                return {};
            return { x / magnitude, y / magnitude, z / magnitude, w / magnitude };
        }

        constexpr Quaternion conjugate() const noexcept
        {
            return { -x, -y, -z, w };
        }

        Quaternion inverse() const
        {
            const Real norm = length_squared();
            if (norm == 0.0f || !is_finite(norm))
                throw std::domain_error("cannot invert a zero or non-finite quaternion");
            const Quaternion result = conjugate();
            return { result.x / norm, result.y / norm, result.z / norm, result.w / norm };
        }

        Vector3 rotate(const Vector3& p_vector) const noexcept
        {
            const Quaternion q = normalized();
            const Vector3 imaginary(q.x, q.y, q.z);
            const Vector3 twice_cross = imaginary.cross(p_vector) * 2.0f;
            return p_vector + twice_cross * q.w + imaginary.cross(twice_cross);
        }

        constexpr Quaternion operator*(const Quaternion& p_other) const noexcept
        {
            return {
                w * p_other.x + x * p_other.w + y * p_other.z - z * p_other.y,
                w * p_other.y - x * p_other.z + y * p_other.w + z * p_other.x,
                w * p_other.z + x * p_other.y - y * p_other.x + z * p_other.w,
                w * p_other.w - x * p_other.x - y * p_other.y - z * p_other.z
            };
        }

        constexpr bool operator==(const Quaternion& p_other) const noexcept
        {
            return x == p_other.x && y == p_other.y &&
                z == p_other.z && w == p_other.w;
        }
    };
}
