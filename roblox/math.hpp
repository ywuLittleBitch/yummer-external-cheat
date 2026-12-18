#pragma once
#ifndef IMGUI_DEFINE_MATH_OPERATORS
#define IMGUI_DEFINE_MATH_OPERATORS
#endif
#include <cmath>
#include <algorithm>
#include "imgui.h"

namespace rbx
{
    struct Vec2
    {
        float x = 0.f;
        float y = 0.f;

        constexpr Vec2() = default;
        constexpr Vec2(float x_, float y_) : x(x_), y(y_) {}

        constexpr Vec2 operator+(const Vec2& o) const { return { x + o.x, y + o.y }; }
        constexpr Vec2 operator-(const Vec2& o) const { return { x - o.x, y - o.y }; }
        constexpr Vec2 operator*(float s) const { return { x * s, y * s }; }
        float length() const { return std::sqrt(x * x + y * y); }
        float dist_to(const Vec2& o) const { return (*this - o).length(); }
    };

    struct Vec3
    {
        float x = 0.f;
        float y = 0.f;
        float z = 0.f;

        constexpr Vec3() = default;
        constexpr Vec3(float x_, float y_, float z_) : x(x_), y(y_), z(z_) {}

        Vec3 operator+(const Vec3& o) const { return { x + o.x, y + o.y, z + o.z }; }
        Vec3 operator-(const Vec3& o) const { return { x - o.x, y - o.y, z - o.z }; }
        Vec3 operator*(float s) const { return { x * s, y * s, z * s }; }
        Vec3 operator/(float s) const { return s != 0.f ? Vec3{ x / s, y / s, z / s } : Vec3{}; }

        float dot(const Vec3& o) const { return x * o.x + y * o.y + z * o.z; }
        Vec3 cross(const Vec3& o) const
        {
            return {
                y * o.z - z * o.y,
                z * o.x - x * o.z,
                x * o.y - y * o.x
            };
        }
        float length_sq() const { return x * x + y * y + z * z; }
        float length() const { return std::sqrt(length_sq()); }
        float dist_to(const Vec3& o) const { return (*this - o).length(); }
        Vec3 normalized() const
        {
            const float len = length();
            return len > 1e-6f ? (*this / len) : Vec3{ 0.f, 0.f, 0.f };
        }
    };

    struct Vec4
    {
        float x = 0.f;
        float y = 0.f;
        float z = 0.f;
        float w = 0.f;
    };

    struct Color3
    {
        float r = 1.f;
        float g = 1.f;
        float b = 1.f;
    };

    struct Mat3
    {
        float m[9] = {
            1.f, 0.f, 0.f,
            0.f, 1.f, 0.f,
            0.f, 0.f, 1.f
        };

        Vec3 right() const { return { m[0], m[3], m[6] }; }
        Vec3 up() const { return { m[1], m[4], m[7] }; }
        Vec3 back() const { return { m[2], m[5], m[8] }; }

        Vec3 transform(const Vec3& v) const
        {
            return {
                m[0] * v.x + m[1] * v.y + m[2] * v.z,
                m[3] * v.x + m[4] * v.y + m[5] * v.z,
                m[6] * v.x + m[7] * v.y + m[8] * v.z
            };
        }

        static Mat3 from_yaw(float yaw_rad)
        {
            const float c = std::cos(yaw_rad);
            const float s = std::sin(yaw_rad);
            Mat3 r;
            r.m[0] = c;   r.m[1] = 0.f; r.m[2] = s;
            r.m[3] = 0.f; r.m[4] = 1.f; r.m[5] = 0.f;
            r.m[6] = -s;  r.m[7] = 0.f; r.m[8] = c;
            return r;
        }
    };

    struct Mat4
    {
        float m[16] = {};
    };

    // Row-major projection * view matrix in the convention world_to_screen expects.
    // right/up/forward are the camera basis, eye its world position.
    inline Mat4 build_view_projection(const Vec3& right, const Vec3& up, const Vec3& forward,
                                      const Vec3& eye, float fov_deg, float aspect)
    {
        constexpr float kPiLocal = 3.14159265358979323846f;
        const float sy = 1.f / std::tan((fov_deg * 0.5f) * kPiLocal / 180.f);
        const float sx = sy / (aspect > 0.01f ? aspect : 1.777f);
        constexpr float znear = 0.5f;
        constexpr float zfar = 1000.f;
        const float a = zfar / (zfar - znear);
        const float b = (-znear * zfar) / (zfar - znear);

        Mat4 out{};
        out.m[0] = right.x * sx;   out.m[1] = right.y * sx;   out.m[2] = right.z * sx;   out.m[3] = -right.dot(eye) * sx;
        out.m[4] = up.x * sy;      out.m[5] = up.y * sy;      out.m[6] = up.z * sy;      out.m[7] = -up.dot(eye) * sy;
        out.m[8] = forward.x * a;  out.m[9] = forward.y * a;  out.m[10] = forward.z * a; out.m[11] = -forward.dot(eye) * a + b;
        out.m[12] = forward.x;     out.m[13] = forward.y;     out.m[14] = forward.z;     out.m[15] = -forward.dot(eye);
        return out;
    }

    inline bool world_to_screen(const Vec3& world, const Mat4& vm, float screen_w, float screen_h, Vec2& out_screen)
    {
        if (screen_w <= 1.f || screen_h <= 1.f)
            return false;

        // Roblox VisualEngine ViewMatrix is row-major 4x4 (DirectX/D3D clip projection)
        const float qx = world.x * vm.m[0] + world.y * vm.m[1] + world.z * vm.m[2] + vm.m[3];
        const float qy = world.x * vm.m[4] + world.y * vm.m[5] + world.z * vm.m[6] + vm.m[7];
        const float qw = world.x * vm.m[12] + world.y * vm.m[13] + world.z * vm.m[14] + vm.m[15];

        if (qw < 0.1f)
            return false;

        const float inv_w = 1.0f / qw;
        const float ndc_x = qx * inv_w;
        const float ndc_y = qy * inv_w;

        out_screen.x = (screen_w * 0.5f) * (1.0f + ndc_x);
        out_screen.y = (screen_h * 0.5f) * (1.0f - ndc_y);
        return true;
    }

    // Extract camera right, up, forward vectors from row-major projection*view matrix
    inline void extract_camera_basis(const Mat4& vm, Vec3& out_right, Vec3& out_up, Vec3& out_forward)
    {
        out_right = Vec3{ vm.m[0], vm.m[1], vm.m[2] }.normalized();
        out_up = Vec3{ vm.m[4], vm.m[5], vm.m[6] }.normalized();
        out_forward = Vec3{ vm.m[12], vm.m[13], vm.m[14] }.normalized();
        if (out_forward.length_sq() < 1e-5f)
            out_forward = out_up.cross(out_right).normalized();
    }

    inline ImVec2 to_imvec2(const Vec2& v) { return ImVec2(v.x, v.y); }
}
