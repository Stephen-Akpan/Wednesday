// Adapted from the legacy Wednesday Vector3 implementation.
// Copyright (c) Stephen Akpan 2024-2025
#pragma once

#include "wednesday/math/Scalar.hpp"

#include <cmath>

namespace Wesd::math
{
    struct Vector3
    {
        Real x = 0.0f;
        Real y = 0.0f;
        Real z = 0.0f;

        constexpr Vector3() noexcept = default;
        constexpr Vector3(Real p_x, Real p_y, Real p_z) noexcept
            : x(p_x), y(p_y), z(p_z)
        {
        }

        constexpr Real length_squared() const noexcept
        {
            return x * x + y * y + z * z;
        }

        Real length() const noexcept
        {
            return std::sqrt(length_squared());
        }

        constexpr Real dot(const Vector3& p_other) const noexcept
        {
            return x * p_other.x + y * p_other.y + z * p_other.z;
        }

        constexpr Vector3 cross(const Vector3& p_other) const noexcept
        {
            return {
                y * p_other.z - z * p_other.y,
                z * p_other.x - x * p_other.z,
                x * p_other.y - y * p_other.x
            };
        }

        Vector3 normalized() const noexcept
        {
            const Real magnitude = length();
            return magnitude == 0.0f ? Vector3{} : *this / magnitude;
        }

        bool is_finite() const noexcept
        {
            return Wesd::math::is_finite(x) && Wesd::math::is_finite(y) &&
                Wesd::math::is_finite(z);
        }

        bool is_equal_approx(const Vector3& p_other) const noexcept
        {
            return Wesd::math::is_equal_approx(x, p_other.x) &&
                Wesd::math::is_equal_approx(y, p_other.y) &&
                Wesd::math::is_equal_approx(z, p_other.z);
        }

        constexpr Vector3 operator+(const Vector3& p_other) const noexcept
        {
            return { x + p_other.x, y + p_other.y, z + p_other.z };
        }

        constexpr Vector3 operator-(const Vector3& p_other) const noexcept
        {
            return { x - p_other.x, y - p_other.y, z - p_other.z };
        }

        constexpr Vector3& operator+=(const Vector3& p_other) noexcept
        {
            x += p_other.x;
            y += p_other.y;
            z += p_other.z;
            return *this;
        }

        constexpr Vector3& operator-=(const Vector3& p_other) noexcept
        {
            x -= p_other.x;
            y -= p_other.y;
            z -= p_other.z;
            return *this;
        }

        constexpr Vector3 operator-() const noexcept
        {
            return { -x, -y, -z };
        }

        constexpr Vector3 operator*(Real p_scalar) const noexcept
        {
            return { x * p_scalar, y * p_scalar, z * p_scalar };
        }

        constexpr Vector3 operator*(const Vector3& p_other) const noexcept
        {
            return { x * p_other.x, y * p_other.y, z * p_other.z };
        }

        constexpr Vector3 operator/(Real p_scalar) const noexcept
        {
            return { x / p_scalar, y / p_scalar, z / p_scalar };
        }

        constexpr bool operator==(const Vector3& p_other) const noexcept
        {
            return x == p_other.x && y == p_other.y && z == p_other.z;
        }

        constexpr bool operator!=(const Vector3& p_other) const noexcept
        {
            return !(*this == p_other);
        }
    };

    constexpr Vector3 operator*(Real p_scalar, const Vector3& p_vector) noexcept
    {
        return p_vector * p_scalar;
    }
}
