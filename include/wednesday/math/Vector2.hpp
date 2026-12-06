// Adapted from the legacy Wednesday Vector2 implementation.
// Copyright (c) Stephen Akpan 2024-2025
#pragma once

#include "wednesday/math/Scalar.hpp"

#include <cmath>

namespace wednesday::math
{
    struct Vector2
    {
        Real x = 0.0f;
        Real y = 0.0f;

        constexpr Vector2() noexcept = default;
        constexpr Vector2(Real p_x, Real p_y) noexcept : x(p_x), y(p_y) {}

        constexpr Real length_squared() const noexcept
        {
            return x * x + y * y;
        }

        Real length() const noexcept
        {
            return std::sqrt(length_squared());
        }

        constexpr Real dot(const Vector2& p_other) const noexcept
        {
            return x * p_other.x + y * p_other.y;
        }

        constexpr Real cross(const Vector2& p_other) const noexcept
        {
            return x * p_other.y - y * p_other.x;
        }

        Vector2 normalized() const noexcept
        {
            const Real magnitude = length();
            return magnitude == 0.0f ? Vector2{} : *this / magnitude;
        }

        Vector2 rotated(Real p_radians) const noexcept
        {
            const Real cosine = std::cos(p_radians);
            const Real sine = std::sin(p_radians);
            return { x * cosine - y * sine, x * sine + y * cosine };
        }

        bool is_finite() const noexcept
        {
            return wednesday::math::is_finite(x) && wednesday::math::is_finite(y);
        }

        bool is_equal_approx(const Vector2& p_other) const noexcept
        {
            return wednesday::math::is_equal_approx(x, p_other.x) &&
                wednesday::math::is_equal_approx(y, p_other.y);
        }

        constexpr Vector2 operator+(const Vector2& p_other) const noexcept
        {
            return { x + p_other.x, y + p_other.y };
        }

        constexpr Vector2 operator-(const Vector2& p_other) const noexcept
        {
            return { x - p_other.x, y - p_other.y };
        }

        constexpr Vector2 operator*(Real p_scalar) const noexcept
        {
            return { x * p_scalar, y * p_scalar };
        }

        constexpr Vector2 operator/(Real p_scalar) const noexcept
        {
            return { x / p_scalar, y / p_scalar };
        }

        constexpr bool operator==(const Vector2& p_other) const noexcept
        {
            return x == p_other.x && y == p_other.y;
        }

        constexpr bool operator!=(const Vector2& p_other) const noexcept
        {
            return !(*this == p_other);
        }
    };

    constexpr Vector2 operator*(Real p_scalar, const Vector2& p_vector) noexcept
    {
        return p_vector * p_scalar;
    }
}
