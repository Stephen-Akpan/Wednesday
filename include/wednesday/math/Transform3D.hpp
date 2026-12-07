#pragma once

#include "wednesday/math/Basis.hpp"

namespace Wesd::math
{
    struct Transform3D
    {
        Basis basis;
        Vector3 origin;

        constexpr Transform3D() noexcept = default;
        constexpr Transform3D(Basis p_basis, Vector3 p_origin = {}) noexcept
            : basis(p_basis), origin(p_origin)
        {
        }

        constexpr Vector3 xform(const Vector3& p_vector) const noexcept
        {
            return basis.xform(p_vector) + origin;
        }

        Transform3D inverse() const
        {
            const Basis inverse_basis = basis.inverse();
            return { inverse_basis, -inverse_basis.xform(origin) };
        }

        bool is_finite() const noexcept
        {
            return basis.is_finite() && origin.is_finite();
        }

        constexpr Transform3D operator*(const Transform3D& p_other) const noexcept
        {
            return {
                basis * p_other.basis,
                xform(p_other.origin)
            };
        }

        bool is_equal_approx(const Transform3D& p_other) const noexcept
        {
            return basis.x_axis.is_equal_approx(p_other.basis.x_axis) &&
                basis.y_axis.is_equal_approx(p_other.basis.y_axis) &&
                basis.z_axis.is_equal_approx(p_other.basis.z_axis) &&
                origin.is_equal_approx(p_other.origin);
        }
    };
}
