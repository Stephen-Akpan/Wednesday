#pragma once

#include "wednesday/math/Quaternion.hpp"

#include <stdexcept>

namespace Wesd::math
{
    struct Basis
    {
        Vector3 x_axis{ 1.0f, 0.0f, 0.0f };
        Vector3 y_axis{ 0.0f, 1.0f, 0.0f };
        Vector3 z_axis{ 0.0f, 0.0f, 1.0f };

        constexpr Basis() noexcept = default;
        constexpr Basis(Vector3 p_x_axis, Vector3 p_y_axis, Vector3 p_z_axis) noexcept
            : x_axis(p_x_axis), y_axis(p_y_axis), z_axis(p_z_axis)
        {
        }

        static Basis from_quaternion(const Quaternion& p_rotation) noexcept
        {
            const Quaternion q = p_rotation.normalized();
            const Real xx = q.x * q.x;
            const Real yy = q.y * q.y;
            const Real zz = q.z * q.z;
            const Real xy = q.x * q.y;
            const Real xz = q.x * q.z;
            const Real yz = q.y * q.z;
            const Real wx = q.w * q.x;
            const Real wy = q.w * q.y;
            const Real wz = q.w * q.z;

            return {
                { 1.0f - 2.0f * (yy + zz), 2.0f * (xy + wz), 2.0f * (xz - wy) },
                { 2.0f * (xy - wz), 1.0f - 2.0f * (xx + zz), 2.0f * (yz + wx) },
                { 2.0f * (xz + wy), 2.0f * (yz - wx), 1.0f - 2.0f * (xx + yy) }
            };
        }

        static Basis from_scale(const Vector3& p_scale) noexcept
        {
            return {
                { p_scale.x, 0.0f, 0.0f },
                { 0.0f, p_scale.y, 0.0f },
                { 0.0f, 0.0f, p_scale.z }
            };
        }

        constexpr Vector3 xform(const Vector3& p_vector) const noexcept
        {
            return x_axis * p_vector.x + y_axis * p_vector.y + z_axis * p_vector.z;
        }

        constexpr Real determinant() const noexcept
        {
            return x_axis.dot(y_axis.cross(z_axis));
        }

        constexpr Basis transposed() const noexcept
        {
            return {
                { x_axis.x, y_axis.x, z_axis.x },
                { x_axis.y, y_axis.y, z_axis.y },
                { x_axis.z, y_axis.z, z_axis.z }
            };
        }

        Basis inverse() const
        {
            const Real det = determinant();
            if (!Wesd::math::is_finite(det) || std::abs(det) <= epsilon)
                throw std::domain_error("cannot invert a singular or non-finite basis");

            const Vector3 row0 = y_axis.cross(z_axis) / det;
            const Vector3 row1 = z_axis.cross(x_axis) / det;
            const Vector3 row2 = x_axis.cross(y_axis) / det;
            return {
                { row0.x, row1.x, row2.x },
                { row0.y, row1.y, row2.y },
                { row0.z, row1.z, row2.z }
            };
        }

        constexpr Basis operator*(const Basis& p_other) const noexcept
        {
            return {
                xform(p_other.x_axis),
                xform(p_other.y_axis),
                xform(p_other.z_axis)
            };
        }

        bool is_finite() const noexcept
        {
            return x_axis.is_finite() && y_axis.is_finite() && z_axis.is_finite();
        }
    };
}
