// language: C++, file: roblox/camera_tools.cpp, target: RobloxPlayerBeta.exe (offsets 70bb796)
// Camera override: aim por CFrame, freecam e wallpeek.
//
// Por que CameraType = Scriptable: enquanto o tipo nao e Scriptable (6), o CameraModule
// do cliente reescreve Camera.CFrame todo frame a partir do subject e do mouse. Escrever
// sem trocar o tipo produz um pisca-pisca de um frame. Scriptable = o engine para de
// dirigir a camera e o CFrame escrito por nos permanece.
#include "camera_tools.h"
#include "offsets.hpp"

#include "features.hpp"
#include "memory.hpp"

#include <cmath>

namespace rbx::camera_tools
{
    namespace
    {
        constexpr int   k_camera_type_scriptable = 6;
        constexpr float k_mouse_sensitivity = 0.14f; // graus por pixel
        constexpr float k_pitch_limit = 1.5533f;     // 89 graus

        // 0x C0 = rotacao 3x3 + posicao, 48 bytes. Espelha o layout do CFrame do Roblox.
        struct CameraFrame
        {
            float r[9];
            float p[3];
        };
        static_assert(sizeof(CameraFrame) == 48, "Camera CFrame deve ter 48 bytes");

        struct State
        {
            bool  owned = false;
            Owner owner = Owner::None;

            int   saved_type = -1;
            bool  saved_near_ok = false;
            float saved_near = 0.f;

            bool  freecam_on = false;
            bool  freecam_pose = false;
            Vec3  eye{};
            float yaw = 0.f;
            float pitch = 0.f;
            POINT last_mouse{};
            bool  mouse_tracking = false;

            bool  wallpeek_on = false;
            Vec3  wallpeek_eye{};
            Vec3  wallpeek_fwd{};
        };

        State g_state;

        float& clampf(float& v, float lo, float hi)
        {
            if (v < lo) v = lo;
            if (v > hi) v = hi;
            return v;
        }

        Vec3 direction_from_angles(float yaw, float pitch)
        {
            const float cp = std::cos(pitch);
            return { std::sin(yaw) * cp, std::sin(pitch), -std::cos(yaw) * cp };
        }

        void angles_from_direction(const Vec3& fwd, float& yaw, float& pitch)
        {
            const Vec3 f = fwd.normalized();
            yaw = std::atan2(f.x, -f.z);
            float y = f.y;
            clampf(y, -1.f, 1.f);
            pitch = std::asin(y);
        }

        bool key_down(int vk)
        {
            return (::GetAsyncKeyState(vk) & 0x8000) != 0;
        }
    }

    void init()
    {
        g_state = State{};
    }

    void shutdown()
    {
        if (g_state.owned)
            release(g_state.owner);
        g_state = State{};
    }

    bool acquire(Owner who)
    {
        if (who == Owner::None)
            return false;
        if (g_state.owned)
            return g_state.owner == who;

        int type = -1;
        if (!g_sdk.get_camera_type(type))
            return false;

        g_state.saved_type = type;
        g_state.saved_near_ok = g_sdk.get_near_plane(g_state.saved_near);

        if (!g_sdk.set_camera_type(k_camera_type_scriptable))
        {
            g_state.saved_type = -1;
            return false;
        }

        g_state.owned = true;
        g_state.owner = who;
        return true;
    }

    void release(Owner who)
    {
        if (!g_state.owned || g_state.owner != who)
            return;

        if (g_state.saved_near_ok)
            g_sdk.set_near_plane(g_state.saved_near);
        if (g_state.saved_type >= 0)
            g_sdk.set_camera_type(g_state.saved_type);

        g_state.owned = false;
        g_state.owner = Owner::None;
        g_state.saved_type = -1;
        g_state.saved_near_ok = false;
        g_state.mouse_tracking = false;
    }

    bool aim_at(Owner who, const Vec3& eye, const Vec3& target)
    {
        if (!acquire(who))
            return false;
        return g_sdk.write_camera_cframe(eye, target - eye);
    }

    void tick(const WorldSnapshot& snap, float dt, bool menu_open)
    {
        if (snap.preview_mode || !snap.game_loaded || !g_memory.can_write())
        {
            if (g_state.owned)
                release(g_state.owner);
            g_state.freecam_on = false;
            g_state.wallpeek_on = false;
            return;
        }

        // ---------------- freecam ----------------
        static bool prev_freecam = false;
        const bool freecam_want = g_cfg.freecam_enabled &&
            is_keybind_active(g_cfg.freecam_key, prev_freecam);

        if (freecam_want && !g_state.freecam_on)
        {
            Vec3 eye{}, fwd{};
            if (g_sdk.read_camera_cframe(eye, fwd) && acquire(Owner::Freecam))
            {
                g_state.eye = eye;
                angles_from_direction(fwd, g_state.yaw, g_state.pitch);
                g_state.freecam_pose = true;
                g_state.freecam_on = true;
                g_state.mouse_tracking = false;
            }
        }
        else if (!freecam_want && g_state.freecam_on)
        {
            g_state.freecam_on = false;
            release(Owner::Freecam);
        }

        if (g_state.freecam_on)
        {
            // Mouse look: delta do cursor com recentralizacao. So quando o Roblox esta na
            // frente e o menu fechado - com o menu aberto o cursor pertence ao ImGui.
            if (!menu_open && g_memory.is_roblox_foreground())
            {
                RECT rc{};
                if (g_memory.get_roblox_client_rect(rc))
                {
                    POINT center{ (rc.left + rc.right) / 2, (rc.top + rc.bottom) / 2 };
                    POINT cur{};
                    if (::GetCursorPos(&cur))
                    {
                        if (g_state.mouse_tracking)
                        {
                            constexpr float k_pi = 3.14159265f;
                            const float dx = static_cast<float>(cur.x - center.x);
                            const float dy = static_cast<float>(cur.y - center.y);
                            g_state.yaw += dx * k_mouse_sensitivity * (k_pi / 180.f);
                            g_state.pitch -= dy * k_mouse_sensitivity * (k_pi / 180.f);
                            clampf(g_state.pitch, -k_pitch_limit, k_pitch_limit);
                        }
                        ::SetCursorPos(center.x, center.y);
                    }
                    g_state.mouse_tracking = true;
                }
            }
            else
            {
                g_state.mouse_tracking = false;
            }

            const Vec3 fwd = direction_from_angles(g_state.yaw, g_state.pitch);
            const Vec3 flat{ std::cos(g_state.yaw), 0.f, std::sin(g_state.yaw) };

            Vec3 move{};
            if (key_down('W')) move = move + fwd;
            if (key_down('S')) move = move - fwd;
            if (key_down('D')) move = move + flat;
            if (key_down('A')) move = move - flat;
            if (key_down(VK_SPACE)) move.y += 1.f;
            if (key_down(VK_CONTROL)) move.y -= 1.f;

            float speed = g_cfg.freecam_speed;
            if (key_down(VK_SHIFT)) speed *= 3.f;

            const float len = move.length();
            if (len > 1e-4f)
                g_state.eye = g_state.eye + move * (speed * dt / len);

            g_sdk.write_camera_cframe(g_state.eye, fwd);
        }

        // ---------------- wallpeek ----------------
        // Usa o sistema de keybind real (toggle/hold/always) - sem edge-trigger manual.
        static bool prev_wallpeek = false;
        const bool wallpeek_active = is_keybind_active(g_cfg.wallpeek_key, prev_wallpeek);
        const bool wallpeek_want = g_cfg.wallpeek_enabled && !g_state.freecam_on && wallpeek_active;

        if (wallpeek_want)
        {
            if (acquire(Owner::Wallpeek))
            {
                Vec3 eye{}, fwd{};
                if (g_sdk.read_camera_cframe(eye, fwd))
                {
                    g_state.wallpeek_eye = eye + fwd.normalized() * g_cfg.wallpeek_distance;
                    g_state.wallpeek_fwd = fwd;
                    if (g_cfg.wallpeek_near_plane > 0.f)
                        g_sdk.set_near_plane(g_cfg.wallpeek_near_plane);
                    g_sdk.write_camera_cframe(g_state.wallpeek_eye, g_state.wallpeek_fwd);
                }
            }
            g_state.wallpeek_on = true;
        }
        else if (g_state.wallpeek_on)
        {
            g_state.wallpeek_on = false;
            release(Owner::Wallpeek);
        }
    }

    bool active()
    {
        return g_state.owned;
    }

    Owner owner()
    {
        return g_state.owner;
    }

    Status status()
    {
        Status s{};
        s.supported = rbx::g_offsets.Camera_CFrame != 0 && rbx::g_offsets.Camera_Position != 0 &&
                      rbx::g_offsets.Camera_CameraType != 0;
        s.owned = g_state.owned;
        s.owner = g_state.owner;
        s.eye_x = g_state.freecam_pose ? g_state.eye.x : 0.f;
        s.eye_y = g_state.freecam_pose ? g_state.eye.y : 0.f;
        s.eye_z = g_state.freecam_pose ? g_state.eye.z : 0.f;
        s.speed = g_cfg.freecam_speed;
        if (g_state.saved_near_ok)
            s.near_plane = g_state.saved_near;
        int type = -1;
        if (g_sdk.get_camera_type(type))
            s.camera_type = type;
        return s;
    }
}
