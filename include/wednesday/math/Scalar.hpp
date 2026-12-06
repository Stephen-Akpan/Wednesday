// Adapted from the legacy Wednesday math conventions.
// Copyright (c) Stephen Akpan 2024-2025
#pragma once

#include <cmath>

namespace wednesday::math
{
    using Real = float;

    inline constexpr Real epsilon = 1.0e-5f;
    inline constexpr Real pi = 3.14159265358979323846f;

    constexpr Real radians(Real p_degrees) noexcept
    {
        return p_degrees * (pi / 180.0f);
    }

    constexpr Real degrees(Real p_radians) noexcept
    {
        return p_radians * (180.0f / pi);
    }

    inline bool is_finite(Real p_value) noexcept
    {
        return std::isfinite(p_value);
    }

    inline bool is_equal_approx(Real p_a, Real p_b) noexcept
    {
        if (p_a == p_b)
            return true;

        const Real tolerance = epsilon * (std::abs(p_a) < 1.0f ? 1.0f : std::abs(p_a));
        return std::abs(p_a - p_b) < tolerance;
    }
}
