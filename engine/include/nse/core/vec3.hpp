#pragma once

// Vec3: the engine's own 3-vector value type (double3). Trivially copyable,
// header-only, inline-thin — it lives in the hot path (particle position and
// direction move every flight step), so it is a plain struct with free-ish
// member math and NO virtual dispatch, NO allocation. The legacy
// cpp/Vector3D is NOT extended (CLAUDE.md: legacy code is reference-only).
//
// Units are caller-defined (cm for positions, dimensionless unit vectors for
// directions); Vec3 is pure geometry and carries none.

#include <cmath>

namespace nse::core {

struct Vec3 {
    double x = 0.0, y = 0.0, z = 0.0;

    // --- arithmetic (component-wise) ------------------------------------
    constexpr Vec3 operator+(const Vec3& o) const {
        return {x + o.x, y + o.y, z + o.z};
    }
    constexpr Vec3 operator-(const Vec3& o) const {
        return {x - o.x, y - o.y, z - o.z};
    }
    constexpr Vec3 operator-() const { return {-x, -y, -z}; }
    constexpr Vec3 operator*(double s) const { return {x * s, y * s, z * s}; }
    constexpr Vec3 operator/(double s) const { return {x / s, y / s, z / s}; }

    constexpr Vec3& operator+=(const Vec3& o) {
        x += o.x;
        y += o.y;
        z += o.z;
        return *this;
    }

    constexpr bool operator==(const Vec3& o) const {
        return x == o.x && y == o.y && z == o.z;
    }

    // --- products / norms -----------------------------------------------
    constexpr double dot(const Vec3& o) const {
        return x * o.x + y * o.y + z * o.z;
    }
    constexpr Vec3 cross(const Vec3& o) const {
        return {y * o.z - z * o.y, z * o.x - x * o.z, x * o.y - y * o.x};
    }
    constexpr double norm2() const { return dot(*this); }
    double norm() const { return std::sqrt(norm2()); }

    // Unit vector along *this. Undefined for the zero vector (caller must
    // not normalise a zero direction — asserted at call sites in Debug).
    Vec3 normalised() const {
        const double n = norm();
        return {x / n, y / n, z / n};
    }
};

constexpr Vec3 operator*(double s, const Vec3& v) { return v * s; }

}  // namespace nse::core
