#include "features.hpp"
#include "camera_tools.h"
#include "memory.hpp"
#include "offsets.hpp"
#include "../framework/background/background.h"
#include <commdlg.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <optional>
#include <sstream>

#ifndef WDA_NONE
#define WDA_NONE 0x00000000
#endif
#ifndef WDA_MONITOR
#define WDA_MONITOR 0x00000001
#endif
#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif

namespace rbx
{
    namespace
    {
        constexpr float kPi = 3.14159265358979323846f;

        ImU32 to_u32(const ImVec4& c, float alpha_mul = 1.f)
        {
            const float a = std::clamp(c.w * alpha_mul, 0.f, 1.f);
            return ImGui::ColorConvertFloat4ToU32(ImVec4(c.x, c.y, c.z, a));
        }

        void draw_outlined_text(ImDrawList* dl, ImFont* font, float size, ImVec2 pos, ImU32 col, const char* text)
        {
            const ImU32 shadow = IM_COL32(0, 0, 0, 210);
            dl->AddText(font, size, ImVec2(pos.x + 1.f, pos.y + 1.f), shadow, text);
            dl->AddText(font, size, ImVec2(pos.x - 1.f, pos.y), shadow, text);
            dl->AddText(font, size, ImVec2(pos.x + 1.f, pos.y), shadow, text);
            dl->AddText(font, size, ImVec2(pos.x, pos.y - 1.f), shadow, text);
            dl->AddText(font, size, pos, col, text);
        }

        bool is_same_team(const WorldSnapshot& snap, const PlayerData& p)
        {
            if (snap.local.team_ptr != 0 && p.team_ptr != 0)
                return snap.local.team_ptr == p.team_ptr;
            if (!snap.local.team_name.empty() && !p.team_name.empty())
                return snap.local.team_name == p.team_name;
            return false;
        }

        Vec3 pick_aim_world_pos(const PlayerData& p, const WorldSnapshot& snap, const Vec2& overlay_offset, int bone)
        {
            if (bone == 0)
            {
                if (p.bones[Bone_Head].valid) return p.bones[Bone_Head].world_pos;
                return p.head_pos;
            }
            if (bone == 1)
            {
                if (p.bones[Bone_UpperTorso].valid) return p.bones[Bone_UpperTorso].world_pos;
                return p.root_pos + Vec3{ 0.f, 0.8f, 0.f };
            }
            if (bone == 2)
                return p.root_pos;

            // Closest bone to crosshair
            const Vec2 center{ snap.dimensions.x * 0.5f + overlay_offset.x, snap.dimensions.y * 0.5f + overlay_offset.y };
            float best_d = 1e9f;
            Vec3 best_pos = p.head_pos;
            for (const auto& b : p.bones)
            {
                if (!b.valid) continue;
                Vec2 sp{};
                if (world_to_screen(b.world_pos, snap.view_matrix, snap.dimensions.x, snap.dimensions.y, sp))
                {
                    sp = sp + overlay_offset;
                    const float d = sp.dist_to(center);
                    if (d < best_d)
                    {
                        best_d = d;
                        best_pos = b.world_pos;
                    }
                }
            }
            return best_pos;
        }

        // Keyboard injection helper used by anti-AFK key tap: scan code when the layout
        // maps one (games read scan codes), extended flag for the E0 keys.
        bool send_key_state(int vk, bool key_up)
        {
            if (vk == 0)
                return false;
            const UINT scan = ::MapVirtualKeyW(static_cast<UINT>(vk), MAPVK_VK_TO_VSC);
            INPUT in{};
            in.type = INPUT_KEYBOARD;
            in.ki.wVk = static_cast<WORD>(vk);
            in.ki.wScan = static_cast<WORD>(scan);
            in.ki.dwFlags = key_up ? KEYEVENTF_KEYUP : 0;
            if (scan != 0)
            {
                in.ki.dwFlags |= KEYEVENTF_SCANCODE;
                switch (vk)
                {
                case VK_INSERT: case VK_DELETE: case VK_HOME: case VK_END:
                case VK_PRIOR: case VK_NEXT: case VK_LEFT: case VK_RIGHT:
                case VK_UP: case VK_DOWN: case VK_NUMLOCK: case VK_DIVIDE:
                case VK_RCONTROL: case VK_RMENU: case VK_LWIN: case VK_RWIN:
                case VK_APPS:
                    in.ki.dwFlags |= KEYEVENTF_EXTENDEDKEY;
                    break;
                default:
                    break;
                }
            }
            return ::SendInput(1, &in, sizeof(INPUT)) == 1;
        }

        void draw_corner_box(ImDrawList* dl, float x1, float y1, float x2, float y2, ImU32 col, ImU32 outline_col, float thickness, bool outline)
        {
            const float w = x2 - x1;
            const float h = y2 - y1;
            const float len_w = std::max(4.f, w * 0.24f);
            const float len_h = std::max(4.f, h * 0.22f);

            auto seg = [&](ImVec2 a, ImVec2 b) {
                if (outline)
                    dl->AddLine(a, b, outline_col, thickness + 2.f);
                dl->AddLine(a, b, col, thickness);
            };

            // Top-left
            seg({ x1, y1 }, { x1 + len_w, y1 });
            seg({ x1, y1 }, { x1, y1 + len_h });
            // Top-right
            seg({ x2, y1 }, { x2 - len_w, y1 });
            seg({ x2, y1 }, { x2, y1 + len_h });
            // Bottom-left
            seg({ x1, y2 }, { x1 + len_w, y2 });
            seg({ x1, y2 }, { x1, y2 - len_h });
            // Bottom-right
            seg({ x2, y2 }, { x2 - len_w, y2 });
            seg({ x2, y2 }, { x2, y2 - len_h });
        }

        Vec2 get_roblox_overlay_offset()
        {
            if (g_cfg.match_roblox_window || !g_memory.is_attached())
                return { 0.f, 0.f };
            RECT rbx_rc{};
            if (!g_memory.get_roblox_client_rect(rbx_rc))
                return { 0.f, 0.f };
            return { static_cast<float>(rbx_rc.left), static_cast<float>(rbx_rc.top) };
        }
    }

    int imgui_key_to_vk(ImGuiKey key)
    {
        if (key >= ImGuiKey_0 && key <= ImGuiKey_9)
            return '0' + static_cast<int>(key - ImGuiKey_0);
        if (key >= ImGuiKey_A && key <= ImGuiKey_Z)
            return 'A' + static_cast<int>(key - ImGuiKey_A);
        if (key >= ImGuiKey_F1 && key <= ImGuiKey_F24)
            return VK_F1 + static_cast<int>(key - ImGuiKey_F1);
        if (key >= ImGuiKey_Keypad0 && key <= ImGuiKey_Keypad9)
            return VK_NUMPAD0 + static_cast<int>(key - ImGuiKey_Keypad0);

        switch (key)
        {
        case ImGuiKey_Tab: return VK_TAB;
        case ImGuiKey_LeftArrow: return VK_LEFT;
        case ImGuiKey_RightArrow: return VK_RIGHT;
        case ImGuiKey_UpArrow: return VK_UP;
        case ImGuiKey_DownArrow: return VK_DOWN;
        case ImGuiKey_PageUp: return VK_PRIOR;
        case ImGuiKey_PageDown: return VK_NEXT;
        case ImGuiKey_Home: return VK_HOME;
        case ImGuiKey_End: return VK_END;
        case ImGuiKey_Insert: return VK_INSERT;
        case ImGuiKey_Delete: return VK_DELETE;
        case ImGuiKey_Backspace: return VK_BACK;
        case ImGuiKey_Space: return VK_SPACE;
        case ImGuiKey_Enter: return VK_RETURN;
        case ImGuiKey_Escape: return VK_ESCAPE;
        case ImGuiKey_LeftCtrl: return VK_LCONTROL;
        case ImGuiKey_LeftShift: return VK_LSHIFT;
        case ImGuiKey_LeftAlt: return VK_LMENU;
        case ImGuiKey_RightCtrl: return VK_RCONTROL;
        case ImGuiKey_RightShift: return VK_RSHIFT;
        case ImGuiKey_RightAlt: return VK_RMENU;
        case ImGuiKey_MouseLeft: return VK_LBUTTON;
        case ImGuiKey_MouseRight: return VK_RBUTTON;
        case ImGuiKey_MouseMiddle: return VK_MBUTTON;
        case ImGuiKey_MouseX1: return VK_XBUTTON1;
        case ImGuiKey_MouseX2: return VK_XBUTTON2;
        default: return 0;
        }
    }

    bool is_keybind_active(const keybind_t& bind, bool& prev_down_state)
    {
        if (bind.mode == keybind_mode_always)
            return true;
        if (bind.key == ImGuiKey_None || bind.capturing)
            return false;

        const int vk = imgui_key_to_vk(static_cast<ImGuiKey>(bind.key));
        if (vk == 0)
            return false;

        const bool down = (::GetAsyncKeyState(vk) & 0x8000) != 0;
        if (bind.mode == keybind_mode_hold)
        {
            prev_down_state = down;
            return down;
        }

        // Toggle mode: edge trigger
        const bool edge = down && !prev_down_state;
        prev_down_state = down;
        return edge;
    }

    void FeatureEngine::toggle_whitelist(const std::string& name)
    {
        if (name.empty()) return;
        if (whitelist_names.count(name))
            whitelist_names.erase(name);
        else
            whitelist_names.insert(name);
    }

    void FeatureEngine::toggle_priority(const std::string& name)
    {
        if (name.empty()) return;
        if (priority_names.count(name))
            priority_names.erase(name);
        else
            priority_names.insert(name);
    }

    void FeatureEngine::add_waypoint(const std::string& name, const Vec3& pos)
    {
        waypoints.push_back({ name.empty() ? ("Waypoint " + std::to_string(waypoints.size() + 1)) : name, pos });
    }

    void FeatureEngine::apply_window_stealth(HWND hwnd)
    {
        if (!hwnd || !::IsWindow(hwnd))
            return;

        if (last_affinity_mode != g_cfg.streamproof_mode)
        {
            DWORD affinity = WDA_NONE;
            if (g_cfg.streamproof_mode == 1) affinity = WDA_EXCLUDEFROMCAPTURE;
            else if (g_cfg.streamproof_mode == 2) affinity = WDA_MONITOR;

            ::SetLastError(0);
            const BOOL ok = ::SetWindowDisplayAffinity(hwnd, affinity);
            streamproof_ok = (ok != FALSE);
            streamproof_err = ok ? 0 : ::GetLastError();
            last_affinity_mode = g_cfg.streamproof_mode;
        }

        const bool want_transparent = !g_cfg.menu_open;
        if (last_taskbar_hidden != g_cfg.hide_from_taskbar || last_transparent_state != want_transparent)
        {
            LONG_PTR ex = ::GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
            ex |= WS_EX_TOPMOST | WS_EX_LAYERED;
            if (g_cfg.hide_from_taskbar)
            {
                ex |= WS_EX_TOOLWINDOW;
                ex &= ~WS_EX_APPWINDOW;
            }
            else
            {
                ex &= ~WS_EX_TOOLWINDOW;
            }

            if (want_transparent)
                ex |= WS_EX_TRANSPARENT;
            else
                ex &= ~WS_EX_TRANSPARENT;

            ::SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex);
            ::SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);

            last_taskbar_hidden = g_cfg.hide_from_taskbar;
            last_transparent_state = want_transparent;
        }
    }

    void FeatureEngine::start_lock_thread_()
    {
        bool expected = false;
        if (lock_thread_running_.compare_exchange_strong(expected, true))
        {
            lock_thread_stop_.store(false, std::memory_order_release);
            lock_thread_ = std::thread(&FeatureEngine::lock_thread_main_, this);
        }
    }

    void FeatureEngine::stop_lock_thread_()
    {
        if (lock_thread_running_.exchange(false))
        {
            lock_thread_stop_.store(true, std::memory_order_release);
            if (lock_thread_.joinable())
                lock_thread_.join();
        }
    }

    void FeatureEngine::lock_thread_main_()
    {
        using clock = std::chrono::steady_clock;
        auto next = clock::now();
        while (!lock_thread_stop_.load(std::memory_order_acquire))
        {
            bool active = false;
            float desired = 70.f;
            {
                std::lock_guard<std::mutex> lk(lock_mutex_);
                active = lock_fov_active_;
                desired = lock_fov_desired_;
            }
            if (active)
            {
                g_sdk.set_camera_fov(desired);
                next += std::chrono::milliseconds(2); // ~500Hz enquanto ativo: vence a briga contra o engine
            }
            else
            {
                next += std::chrono::milliseconds(50); // idle: custo baixo
            }
            std::this_thread::sleep_until(next);
            if (next < clock::now() - std::chrono::milliseconds(100))
                next = clock::now(); // evita drift após stall
        }
    }

    void FeatureEngine::tick(float dt, float total_time, HWND overlay_hwnd)
    {
        static bool prev_menu_key = false;
        static bool prev_panic_key = false;
        static bool prev_fly_key = false;
        static bool prev_bunny_hop_key = false;
        static float attach_timer = 0.f;

        if (g_cfg.menu_key.key != ImGuiKey_None && !g_cfg.menu_key.capturing)
        {
            const int vk = imgui_key_to_vk(static_cast<ImGuiKey>(g_cfg.menu_key.key));
            const bool down = vk != 0 && (::GetAsyncKeyState(vk) & 0x8000) != 0;
            if (down && !prev_menu_key)
            {
                g_cfg.menu_open = !g_cfg.menu_open;
                if (!g_cfg.menu_open)
                    g_features.save_config("lumin_roblox.cfg");
            }
            prev_menu_key = down;
        }

        if (g_cfg.panic_key.key != ImGuiKey_None && !g_cfg.panic_key.capturing)
        {
            const int vk = imgui_key_to_vk(static_cast<ImGuiKey>(g_cfg.panic_key.key));
            const bool down = vk != 0 && (::GetAsyncKeyState(vk) & 0x8000) != 0;
            if (down && !prev_panic_key)
                panic_triggered = true;
            prev_panic_key = down;
        }

        if (g_cfg.move_fly_key.key != ImGuiKey_None && !g_cfg.move_fly_key.capturing)
        {
            if (g_cfg.move_fly_key.mode == keybind_mode_toggle)
            {
                if (is_keybind_active(g_cfg.move_fly_key, prev_fly_key))
                    g_cfg.move_fly = !g_cfg.move_fly;
            }
        }

        if (g_cfg.move_bunny_hop_key.key != ImGuiKey_None && !g_cfg.move_bunny_hop_key.capturing)
        {
            if (g_cfg.move_bunny_hop_key.mode == keybind_mode_toggle)
            {
                if (is_keybind_active(g_cfg.move_bunny_hop_key, prev_bunny_hop_key))
                    g_cfg.move_bunny_hop = !g_cfg.move_bunny_hop;
            }
            else if (g_cfg.move_bunny_hop_key.mode == keybind_mode_hold)
            {
                g_cfg.move_bunny_hop = is_keybind_active(g_cfg.move_bunny_hop_key, prev_bunny_hop_key);
            }
            else if (g_cfg.move_bunny_hop_key.mode == keybind_mode_always)
            {
                g_cfg.move_bunny_hop = true;
            }
        }

        apply_window_stealth(overlay_hwnd);

        if (g_cfg.auto_attach && !g_memory.is_attached())
        {
            attach_timer += dt;
            if (attach_timer >= 1.5f)
            {
                attach_timer = 0.f;
                g_memory.attach();
            }
        }

        g_sdk.update(g_cfg.preview_simulation, total_time);
        cached_snap_ = g_sdk.snapshot();
        has_cached_snap_ = true;
        const WorldSnapshot& snap = cached_snap_;

        // Input-only feature: runs before the validity gate so a pending release always
        // completes even if the target detaches mid-pulse.
        tick_anti_afk(snap, total_time);

        if (!snap.valid)
        {
            has_aim_target_ = false;
            current_aim_target.clear();
            aim_assist_has_target_ = false;
            aim_assist_accum_ = {};
            world_write_accum_ = 1.f;
            camera_write_accum_ = 1.f;
            return;
        }

        tick_aimbot(snap, dt);
        tick_aim_assist(snap, dt);
        tick_triggerbot(snap, dt);
        tick_movement(snap, dt, total_time);
        tick_world(snap, dt);
        tick_camera(snap, dt);

        // Auto-save melhorado
        if (g_cfg.autosave_enabled && g_cfg.autosave_every > 0.f)
        {
            g_cfg.autosave_accum += dt;
            if (g_cfg.autosave_accum >= g_cfg.autosave_every)
            {
                g_cfg.autosave_accum = 0.f;
                if (g_features.save_config("lumin_roblox.cfg"))
                    notify->add_notify("Auto-save", "lumin_roblox.cfg salvo", success);
            }
        }
    }

    void FeatureEngine::tick_aimbot(const WorldSnapshot& snap, float dt)
    {
        static bool prev_aim_down = false;
        static bool toggled_aim = false;

        has_aim_target_ = false;
        current_aim_target.clear();

        if (!g_cfg.aim_enabled)
        {
            sticky_target_name_.clear();
            return;
        }

        bool aim_active = false;
        if (g_cfg.aim_key.mode == keybind_mode_always)
            aim_active = true;
        else if (g_cfg.aim_key.mode == keybind_mode_toggle)
        {
            if (is_keybind_active(g_cfg.aim_key, prev_aim_down))
                toggled_aim = !toggled_aim;
            aim_active = toggled_aim;
        }
        else
        {
            aim_active = is_keybind_active(g_cfg.aim_key, prev_aim_down);
        }

        const Vec2 offset = get_roblox_overlay_offset();
        const Vec2 center{ snap.dimensions.x * 0.5f + offset.x, snap.dimensions.y * 0.5f + offset.y };

        float best_score = 1e9f;
        const PlayerData* best_player = nullptr;
        Vec2 best_screen{};
        Vec3 best_world{};

        for (const auto& p : snap.players)
        {
            if (p.is_local || is_whitelisted(p.name))
                continue;
            if (g_cfg.aim_alive_check && p.health <= 0.f)
                continue;
            if (g_cfg.aim_team_check && is_same_team(snap, p))
                continue;
            if (p.distance_to_local > g_cfg.aim_max_distance)
                continue;

            Vec3 aim_world = pick_aim_world_pos(p, snap, offset, g_cfg.aim_bone);
            if (g_cfg.aim_prediction)
                aim_world = aim_world + p.velocity * g_cfg.aim_prediction_scale;

            Vec2 sp{};
            if (!world_to_screen(aim_world, snap.view_matrix, snap.dimensions.x, snap.dimensions.y, sp))
                continue;
            sp = sp + offset;

            const float fov_dist = sp.dist_to(center);
            if (fov_dist > g_cfg.aim_fov)
                continue;

            float score = fov_dist;
            if (g_cfg.aim_priority == 1)
                score = p.distance_to_local;
            else if (g_cfg.aim_priority == 2)
                score = p.health;

            if (is_priority(p.name))
                score *= 0.25f;

            if (g_cfg.aim_sticky && !sticky_target_name_.empty() && p.name == sticky_target_name_)
            {
                best_player = &p;
                best_screen = sp;
                best_world = aim_world;
                break;
            }

            if (score < best_score)
            {
                best_score = score;
                best_player = &p;
                best_screen = sp;
                best_world = aim_world;
            }
        }

        if (!best_player)
        {
            sticky_target_name_.clear();
            camera_tools::release(camera_tools::Owner::Aim);
            return;
        }

        has_aim_target_ = true;
        current_target_screen_ = best_screen;
        current_aim_target = best_player->name;
        if (aim_active && g_cfg.aim_sticky)
            sticky_target_name_ = best_player->name;
        else if (!aim_active)
            sticky_target_name_.clear();

        if (!aim_active || g_cfg.menu_open)
        {
            camera_tools::release(camera_tools::Owner::Aim);
            return;
        }

        if (!snap.preview_mode && !g_memory.is_roblox_foreground())
        {
            camera_tools::release(camera_tools::Owner::Aim);
            return;
        }

        // Modo 1/2: escreve Camera.CFrame mirando no osso. Nenhum SendInput, nenhum cursor.
        // Modo 1 fica no alvo enquanto a tecla esta pressionada; modo 2 escreve so durante
        // a janela de tiro (aim_shot_window_ms) e devolve a camera depois - nessa janela o
        // triggerbot ve o crosshair em cima do alvo e clica, entao o tiro sai alinhado.
        if (g_cfg.aim_mode >= 1)
        {
            static float shot_window = 0.f;
            static bool  shot_edge = false;

            if (!shot_edge)
                shot_window = std::max(0.02f, g_cfg.aim_shot_window_ms / 1000.f);
            shot_edge = true;

            if (g_cfg.aim_mode == 1)
                shot_window = 1.f;

            const Vec3 eye = (snap.camera_pos.length() > 1.f) ? snap.camera_pos : snap.local.head_pos;
            if (shot_window > 0.f)
            {
                camera_tools::aim_at(camera_tools::Owner::Aim, eye, best_world);
                if (g_cfg.aim_mode == 2)
                    shot_window -= dt;
            }
            else
            {
                camera_tools::release(camera_tools::Owner::Aim);
            }
            return;
        }

        if (g_cfg.aim_mode == 0)
        {
            static float accum_x = 0.f;
            static float accum_y = 0.f;
            const float smooth = std::max(1.f, g_cfg.aim_smooth);
            const float dx = (best_screen.x - center.x) / smooth;
            const float dy = (best_screen.y - center.y) / smooth;

            accum_x += dx;
            accum_y += dy;
            const int move_x = static_cast<int>(accum_x);
            const int move_y = static_cast<int>(accum_y);
            accum_x -= static_cast<float>(move_x);
            accum_y -= static_cast<float>(move_y);

            if (move_x != 0 || move_y != 0)
            {
                INPUT in{};
                in.type = INPUT_MOUSE;
                in.mi.dx = move_x;
                in.mi.dy = move_y;
                in.mi.dwFlags = MOUSEEVENTF_MOVE;
                ::SendInput(1, &in, sizeof(INPUT));
            }
        }
    }

    // Aim Assist: gentle cursor pull toward the best target inside the assist circle while
    // the keybind is active (unbound or always mode = always on). Independent of the Aimbot
    // engine: never touches Camera.CFrame, never clicks, never takes camera_tools ownership.
    // Strength is the percent of the remaining screen error corrected per 60 Hz tick.
    void FeatureEngine::tick_aim_assist(const WorldSnapshot& snap, float dt)
    {
        static bool prev_assist_down = false;
        static bool toggled_assist = false;

        aim_assist_has_target_ = false;

        if (!g_cfg.aim_assist_enabled)
        {
            assist_sticky_name_.clear();
            aim_assist_accum_ = {};
            return;
        }

        bool assist_active = false;
        if (g_cfg.aim_assist_key.key == ImGuiKey_None || g_cfg.aim_assist_key.mode == keybind_mode_always)
            assist_active = true;
        else if (g_cfg.aim_assist_key.mode == keybind_mode_toggle)
        {
            if (is_keybind_active(g_cfg.aim_assist_key, prev_assist_down))
                toggled_assist = !toggled_assist;
            assist_active = toggled_assist;
        }
        else
        {
            assist_active = is_keybind_active(g_cfg.aim_assist_key, prev_assist_down);
        }

        if (!assist_active || g_cfg.menu_open || snap.preview_mode || !g_memory.is_roblox_foreground())
        {
            assist_sticky_name_.clear();
            aim_assist_accum_ = {};
            return;
        }

        const Vec2 offset = get_roblox_overlay_offset();
        const Vec2 center{ snap.dimensions.x * 0.5f + offset.x, snap.dimensions.y * 0.5f + offset.y };
        const float fov = std::max(1.f, g_cfg.aim_assist_fov);

        const PlayerData* best_player = nullptr;
        Vec2 best_screen{};
        float best_fov = 1e9f;

        for (const auto& p : snap.players)
        {
            if (p.is_local || is_whitelisted(p.name))
                continue;
            if (g_cfg.aim_assist_alive_check && p.health <= 0.f)
                continue;
            if (g_cfg.aim_assist_team_check && is_same_team(snap, p))
                continue;
            if (p.distance_to_local > g_cfg.aim_assist_max_distance)
                continue;

            const Vec3 aim_world = pick_aim_world_pos(p, snap, offset, g_cfg.aim_assist_bone);
            Vec2 sp{};
            if (!world_to_screen(aim_world, snap.view_matrix, snap.dimensions.x, snap.dimensions.y, sp))
                continue;
            sp = sp + offset;

            const float fov_dist = sp.dist_to(center);
            if (fov_dist > fov)
                continue;

            // Keep the current target while it stays inside the circle; avoids flicker
            // between two nearby players.
            if (!assist_sticky_name_.empty() && p.name == assist_sticky_name_)
            {
                best_player = &p;
                best_screen = sp;
                break;
            }

            if (fov_dist < best_fov)
            {
                best_fov = fov_dist;
                best_player = &p;
                best_screen = sp;
            }
        }

        if (!best_player)
        {
            assist_sticky_name_.clear();
            aim_assist_accum_ = {};
            return;
        }

        aim_assist_has_target_ = true;
        current_assist_screen_ = best_screen;
        assist_sticky_name_ = best_player->name;

        const float err_x = best_screen.x - center.x;
        const float err_y = best_screen.y - center.y;
        const float err_len = std::sqrt(err_x * err_x + err_y * err_y);
        const float deadzone = std::max(0.f, g_cfg.aim_assist_deadzone);

        if (err_len <= deadzone)
        {
            aim_assist_accum_ = {};
            return;
        }

        // Fraction of the remaining error per 60 Hz tick; dt-scaled and capped so a
        // frame hitch cannot turn the assist into a snap.
        const float strength = std::clamp(g_cfg.aim_assist_strength, 0.1f, 100.f) / 100.f;
        const float step = strength * std::clamp(dt * 60.f, 0.f, 2.f);
        aim_assist_accum_.x += err_x * step;
        aim_assist_accum_.y += err_y * step;

        const int move_x = static_cast<int>(aim_assist_accum_.x);
        const int move_y = static_cast<int>(aim_assist_accum_.y);
        aim_assist_accum_.x -= static_cast<float>(move_x);
        aim_assist_accum_.y -= static_cast<float>(move_y);

        if (move_x != 0 || move_y != 0)
        {
            INPUT in{};
            in.type = INPUT_MOUSE;
            in.mi.dx = move_x;
            in.mi.dy = move_y;
            in.mi.dwFlags = MOUSEEVENTF_MOVE;
            ::SendInput(1, &in, sizeof(INPUT));
        }
    }

    // Anti-AFK: watches the system-wide idle timer (GetLastInputInfo) and, once the
    // configured interval passes without any input, injects one small synthetic pulse:
    // cursor jiggle (+1 px, returned next frame) and/or a tap of the bound key (released
    // 60 ms later). The return half always completes, even if the feature gets disabled
    // or the target detaches mid-pulse.
    void FeatureEngine::tick_anti_afk(const WorldSnapshot& snap, float total_time)
    {
        if (anti_afk_pending_ != 0 && total_time >= anti_afk_return_at_)
        {
            if ((anti_afk_pending_ & 1) != 0)
            {
                INPUT in{};
                in.type = INPUT_MOUSE;
                in.mi.dx = -1;
                in.mi.dwFlags = MOUSEEVENTF_MOVE;
                ::SendInput(1, &in, sizeof(INPUT));
            }
            if ((anti_afk_pending_ & 2) != 0)
                send_key_state(anti_afk_key_vk_, true);
            anti_afk_pending_ = 0;
            anti_afk_key_vk_ = 0;
        }

        if (!g_cfg.anti_afk_enabled)
        {
            anti_afk_idle = 0.f;
            anti_afk_pulses = 0;
            return;
        }
        if (g_cfg.menu_open || snap.preview_mode || !g_memory.is_roblox_foreground())
            return;

        LASTINPUTINFO lii{};
        lii.cbSize = sizeof(lii);
        if (!::GetLastInputInfo(&lii))
            return;

        // DWORD subtraction stays wrap-safe across the 49.7-day GetTickCount rollover.
        const DWORD idle_ms = ::GetTickCount() - lii.dwTime;
        anti_afk_idle = static_cast<float>(idle_ms) / 1000.f;

        const float interval = std::clamp(g_cfg.anti_afk_interval, 5.f, 600.f);
        if (anti_afk_pending_ != 0 || anti_afk_idle < interval)
            return;

        const bool want_mouse = g_cfg.anti_afk_mode == 0 || g_cfg.anti_afk_mode == 2;
        const int bound_vk = imgui_key_to_vk(static_cast<ImGuiKey>(g_cfg.anti_afk_key.key));
        const int tap_vk = bound_vk != 0 ? bound_vk : VK_SPACE;
        const bool tap_held = (::GetAsyncKeyState(tap_vk) & 0x8000) != 0;
        const bool want_key = (g_cfg.anti_afk_mode == 1 || g_cfg.anti_afk_mode == 2) && !tap_held;

        int pending = 0;
        if (want_mouse)
        {
            INPUT in{};
            in.type = INPUT_MOUSE;
            in.mi.dx = 1;
            in.mi.dwFlags = MOUSEEVENTF_MOVE;
            if (::SendInput(1, &in, sizeof(INPUT)) == 1)
                pending |= 1;
        }
        if (want_key && send_key_state(tap_vk, false))
        {
            anti_afk_key_vk_ = tap_vk;
            pending |= 2;
        }

        if (pending == 0)
            return;

        anti_afk_pending_ = pending;
        anti_afk_return_at_ = total_time + 0.06f;
        anti_afk_pulses++;
    }

    void FeatureEngine::tick_triggerbot(const WorldSnapshot& snap, float dt)
    {
        static bool prev_trig = false;
        if (!g_cfg.trigger_enabled || g_cfg.menu_open || snap.preview_mode)
            return;
        if (!g_memory.is_roblox_foreground())
            return;
        if (!is_keybind_active(g_cfg.trigger_key, prev_trig))
        {
            trigger_timer_ = 0.f;
            return;
        }

        const Vec2 center{ snap.dimensions.x * 0.5f, snap.dimensions.y * 0.5f };
        bool over_target = false;
        for (const auto& p : snap.players)
        {
            if (p.is_local || is_whitelisted(p.name))
                continue;
            if (g_cfg.aim_alive_check && p.health <= 0.f)
                continue;
            if (g_cfg.aim_team_check && is_same_team(snap, p))
                continue;

            Vec2 top{}, bot{};
            if (!world_to_screen(p.head_pos + Vec3{ 0.f, 0.7f, 0.f }, snap.view_matrix, snap.dimensions.x, snap.dimensions.y, top))
                continue;
            if (!world_to_screen(p.root_pos - Vec3{ 0.f, 2.8f, 0.f }, snap.view_matrix, snap.dimensions.x, snap.dimensions.y, bot))
                continue;

            const float h = std::abs(bot.y - top.y);
            const float w = std::max(8.f, h * 0.52f);
            const float cx = (top.x + bot.x) * 0.5f;
            if (center.x >= cx - w * 0.5f && center.x <= cx + w * 0.5f &&
                center.y >= std::min(top.y, bot.y) && center.y <= std::max(top.y, bot.y))
            {
                over_target = true;
                break;
            }
        }

        if (over_target)
        {
            trigger_timer_ += dt * 1000.f;
            if (trigger_timer_ >= g_cfg.trigger_delay_ms)
            {
                trigger_timer_ = 0.f;
                INPUT clicks[2]{};
                clicks[0].type = INPUT_MOUSE;
                clicks[0].mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
                clicks[1].type = INPUT_MOUSE;
                clicks[1].mi.dwFlags = MOUSEEVENTF_LEFTUP;
                ::SendInput(2, clicks, sizeof(INPUT));
            }
        }
        else
        {
            trigger_timer_ = 0.f;
        }
    }

    void FeatureEngine::tick_movement(const WorldSnapshot& snap, float dt, float total_time)
    {
        if (snap.preview_mode || !g_memory.can_write())
            return;

        if (g_cfg.move_walkspeed_enabled)
            g_sdk.set_walkspeed(g_cfg.move_walkspeed);
        if (g_cfg.move_jumppower_enabled)
            g_sdk.set_jumppower(g_cfg.move_jumppower);

        g_sdk.set_local_noclip(g_cfg.move_noclip);

        if (g_cfg.move_fly)
        {
            Vec3 dir{ 0.f, 0.f, 0.f };
            const Vec3 flat_fwd = Vec3{ snap.camera_forward.x, snap.camera_forward.y, snap.camera_forward.z }.normalized();
            const Vec3 flat_right = Vec3{ snap.camera_right.x, snap.camera_right.y, snap.camera_right.z }.normalized();

            if (::GetAsyncKeyState('W') & 0x8000) dir = dir + flat_fwd;
            if (::GetAsyncKeyState('S') & 0x8000) dir = dir - flat_fwd;
            if (::GetAsyncKeyState('D') & 0x8000) dir = dir + flat_right;
            if (::GetAsyncKeyState('A') & 0x8000) dir = dir - flat_right;
            if (::GetAsyncKeyState(VK_SPACE) & 0x8000) dir.y += 1.f;
            if (::GetAsyncKeyState(VK_LSHIFT) & 0x8000 || ::GetAsyncKeyState(VK_LCONTROL) & 0x8000) dir.y -= 1.f;

            if (dir.length_sq() > 1e-5f)
                dir = dir.normalized();

            if (g_cfg.move_fly_mode == 0)
            {
                // Velocity fly: counter gravity slightly when hovering
                Vec3 vel = dir * g_cfg.move_fly_speed;
                if (dir.length_sq() < 1e-5f)
                    vel.y = 0.85f;
                g_sdk.set_local_velocity(vel);
                fly_has_anchor_ = false;
            }
            else
            {
                if (!fly_has_anchor_)
                {
                    fly_anchor_pos_ = snap.local.root_pos;
                    fly_has_anchor_ = true;
                }
                fly_anchor_pos_ = fly_anchor_pos_ + dir * (g_cfg.move_fly_speed * dt);
                g_sdk.teleport_local_to(fly_anchor_pos_);
                g_sdk.set_local_velocity({ 0.f, 0.f, 0.f });
            }
        }
        else
        {
            fly_has_anchor_ = false;
        }

        if (g_cfg.move_inf_jump)
        {
            const bool space_down = (::GetAsyncKeyState(VK_SPACE) & 0x8000) != 0;
            if (space_down && !inf_jump_prev_space_ && g_memory.is_roblox_foreground())
            {
                Vec3 vel = snap.local.velocity;
                vel.y = g_cfg.move_jumppower_enabled ? g_cfg.move_jumppower : 55.f;
                g_sdk.set_local_velocity(vel);
            }
            inf_jump_prev_space_ = space_down;
        }

        // Bunny hop: when Space is held and the local player is on/near the ground,
        // write an upward velocity pulse on a configurable interval.
        if (g_cfg.move_bunny_hop && g_memory.is_roblox_foreground())
        {
            const bool space_down = (::GetAsyncKeyState(VK_SPACE) & 0x8000) != 0;
            if (space_down)
            {
                const bool grounded = std::fabs(snap.local.velocity.y) < 6.f;
                const float interval = (g_cfg.move_bunny_hop_interval < 0.f) ? 0.f : g_cfg.move_bunny_hop_interval;
                if (grounded && total_time >= bunny_hop_next_time_)
                {
                    Vec3 vel = snap.local.velocity;
                    vel.y = g_cfg.move_jumppower_enabled ? g_cfg.move_jumppower : 55.f;
                    g_sdk.set_local_velocity(vel);
                    bunny_hop_next_time_ = total_time + interval;
                }
            }
            else
            {
                bunny_hop_next_time_ = 0.f;
            }
        }
        else if (!g_cfg.move_bunny_hop)
        {
            bunny_hop_next_time_ = 0.f;
        }

        if (g_cfg.move_spinbot)
        {
            const float angle = total_time * g_cfg.move_spin_speed;
            g_sdk.set_local_rotation(Mat3::from_yaw(angle));
        }

        if (g_cfg.move_click_tp)
        {
            bool dummy_prev = click_tp_prev_;
            const bool active = is_keybind_active(g_cfg.move_click_tp_key, dummy_prev);
            if (active && !click_tp_prev_ && g_memory.is_roblox_foreground())
            {
                const Vec3 dest = snap.local.root_pos + snap.camera_forward * 28.f;
                g_sdk.teleport_local_to(dest);
            }
            click_tp_prev_ = active;
        }
    }

    void FeatureEngine::tick_world(const WorldSnapshot& snap, float dt)
    {
        if (g_cfg.world_time_cycle)
        {
            g_cfg.world_time_override = true;
            g_cfg.world_clock_time += g_cfg.world_time_cycle_speed * dt;
            if (g_cfg.world_clock_time >= 24.f)
                g_cfg.world_clock_time -= 24.f;
        }

        if (snap.preview_mode || !snap.game_loaded || !g_memory.can_write())
            return;

        if (g_cfg.world_time_override)
            g_sdk.set_clock_time(g_cfg.world_clock_time);

        world_write_accum_ += dt;
        const bool any_world_mod = g_cfg.world_fullbright || g_cfg.world_no_fog ||
            g_cfg.world_no_blur || g_cfg.world_no_dof || g_cfg.world_no_bloom ||
            g_cfg.world_no_cc || g_cfg.world_no_sunrays ||
            g_cfg.world_custom_lighting || g_cfg.world_gravity_override ||
            g_cfg.env_enabled;
        if (world_write_accum_ < (any_world_mod ? 0.20f : 0.50f))
            return;
        world_write_accum_ = 0.f;

        g_sdk.apply_fullbright(g_cfg.world_fullbright, g_cfg.world_brightness, g_cfg.world_exposure, g_cfg.world_no_shadows);
        g_sdk.apply_no_fog(g_cfg.world_no_fog);
        g_sdk.apply_postfx_disable(g_cfg.world_no_blur, g_cfg.world_no_dof, g_cfg.world_no_bloom, g_cfg.world_no_cc, g_cfg.world_no_sunrays);

        g_sdk.apply_custom_lighting(
            g_cfg.world_custom_lighting,
            { g_cfg.world_ambient.x, g_cfg.world_ambient.y, g_cfg.world_ambient.z },
            { g_cfg.world_outdoor_ambient.x, g_cfg.world_outdoor_ambient.y, g_cfg.world_outdoor_ambient.z },
            { g_cfg.world_fog_color.x, g_cfg.world_fog_color.y, g_cfg.world_fog_color.z },
            g_cfg.world_geo_latitude,
            static_cast<int>(g_cfg.world_star_count)
        );

        if (g_cfg.world_gravity_override)
            g_sdk.set_gravity(g_cfg.world_gravity);

        tick_environment(snap);
    }

    namespace
    {
        // Backup do ambiente: Sky e Atmosphere sao filhos de Lighting (ponteiros no
        // snapshot); Terrain e resolvido pelo sdk. Sem isso, desligar o toggle deixaria
        // o mapa com ceu/agua alterados ate o proximo respawn do servidor.
        struct EnvironmentBackup
        {
            bool valid = false;
            float atmo_density = 0.f, atmo_haze = 0.f, atmo_glare = 0.f, atmo_decay = 0.f, atmo_start = 0.f;
            Color3 atmo_color{};
            float sun = 0.f, moon = 0.f, orient = 0.f;
            int32_t stars = 0;
            uint8_t celestial = 1;
            uint8_t global_shadows = 1;
            float water_transparency = 0.f, water_wave_size = 0.f, water_wave_speed = 0.f;
            Color3 water_color{};
        };
    }

    void FeatureEngine::tick_environment(const WorldSnapshot& snap)
    {
        static EnvironmentBackup backup;

        if (snap.preview_mode || !snap.game_loaded || !g_memory.can_write())
            return;

        if (g_cfg.env_enabled)
        {
            if (!backup.valid)
            {
                if (MemoryManager::is_valid_ptr(snap.atmosphere))
                {
                    if (g_offsets.Atmosphere_Density != 0)       backup.atmo_density = g_memory.read<float>(snap.atmosphere + g_offsets.Atmosphere_Density);
                    if (g_offsets.Atmosphere_Haze != 0)          backup.atmo_haze = g_memory.read<float>(snap.atmosphere + g_offsets.Atmosphere_Haze);
                    if (g_offsets.Atmosphere_Glare != 0)         backup.atmo_glare = g_memory.read<float>(snap.atmosphere + g_offsets.Atmosphere_Glare);
                    if (g_offsets.Atmosphere_Decay != 0)         backup.atmo_decay = g_memory.read<float>(snap.atmosphere + g_offsets.Atmosphere_Decay);
                    if (g_offsets.Atmosphere_StartDistance != 0) backup.atmo_start = g_memory.read<float>(snap.atmosphere + g_offsets.Atmosphere_StartDistance);
                    if (g_offsets.Atmosphere_Color != 0)         backup.atmo_color = g_memory.read<Color3>(snap.atmosphere + g_offsets.Atmosphere_Color);
                }
                if (MemoryManager::is_valid_ptr(snap.sky))
                {
                    if (g_offsets.Sky_SunAngularSize != 0)        backup.sun = g_memory.read<float>(snap.sky + g_offsets.Sky_SunAngularSize);
                    if (g_offsets.Sky_MoonAngularSize != 0)       backup.moon = g_memory.read<float>(snap.sky + g_offsets.Sky_MoonAngularSize);
                    if (g_offsets.Sky_StarCount != 0)             backup.stars = g_memory.read<int32_t>(snap.sky + g_offsets.Sky_StarCount);
                    if (g_offsets.Sky_SkyboxOrientation != 0)     backup.orient = g_memory.read<float>(snap.sky + g_offsets.Sky_SkyboxOrientation);
                    if (g_offsets.Sky_CelestialBodiesShown != 0)  backup.celestial = g_memory.read<uint8_t>(snap.sky + g_offsets.Sky_CelestialBodiesShown);
                }
                g_sdk.read_terrain_water(backup.water_transparency, backup.water_wave_size,
                                         backup.water_wave_speed, backup.water_color);
                backup.valid = true;
            }

            const Color3 atmo_color{ g_cfg.env_atmo_color.x, g_cfg.env_atmo_color.y, g_cfg.env_atmo_color.z };
            g_sdk.set_atmosphere(g_cfg.env_atmo_density, g_cfg.env_atmo_haze, g_cfg.env_atmo_glare,
                                 g_cfg.env_atmo_decay, g_cfg.env_atmo_start, atmo_color);

            g_sdk.set_sky(g_cfg.env_sun_size, g_cfg.env_moon_size,
                          static_cast<int>(g_cfg.env_star_count), g_cfg.env_sky_orientation, true);

            if (g_offsets.Lighting_GlobalShadows != 0 && snap.lighting)
                g_memory.write<uint8_t>(snap.lighting + g_offsets.Lighting_GlobalShadows,
                                        g_cfg.env_global_shadows ? 1 : 0);

            if (g_cfg.env_water_enabled)
            {
                const Color3 water_color{ g_cfg.env_water_color.x, g_cfg.env_water_color.y, g_cfg.env_water_color.z };
                g_sdk.set_terrain_water(true, water_color, g_cfg.env_water_transparency,
                                        g_cfg.env_water_wave_size, g_cfg.env_water_wave_speed);
            }
            else if (backup.valid)
            {
                g_sdk.set_terrain_water(true, backup.water_color, backup.water_transparency,
                                        backup.water_wave_size, backup.water_wave_speed);
            }
        }
        else if (backup.valid)
        {
            g_sdk.set_atmosphere(backup.atmo_density, backup.atmo_haze, backup.atmo_glare,
                                 backup.atmo_decay, backup.atmo_start, backup.atmo_color);
            g_sdk.set_sky(backup.sun, backup.moon, backup.stars, backup.orient, backup.celestial != 0);
            if (g_offsets.Lighting_GlobalShadows != 0 && snap.lighting)
                g_memory.write<uint8_t>(snap.lighting + g_offsets.Lighting_GlobalShadows, backup.global_shadows);
            g_sdk.set_terrain_water(true, backup.water_color, backup.water_transparency,
                                    backup.water_wave_size, backup.water_wave_speed);
            backup.valid = false;
        }
    }

    void FeatureEngine::tick_camera(const WorldSnapshot& snap, float dt)
    {
        if (snap.preview_mode || !snap.game_loaded || !g_memory.can_write())
        {
            camera_tools::tick(snap, dt, g_cfg.menu_open);
            return;
        }

        // Publica o FOV desejado para a lock thread (2ms). A escrita acontece na thread
        // dedicada para vencer o jogo quando ele reescreve o FOV no próprio loop (briga forte).
        {
            std::lock_guard<std::mutex> lk(lock_mutex_);
            lock_fov_active_ = g_cfg.cam_fov_enabled;
            lock_fov_desired_ = g_cfg.cam_fov;
        }
        if (g_cfg.cam_fov_enabled)
            start_lock_thread_();
        else
            stop_lock_thread_();
        if (g_cfg.cam_zoom_unlock)
            g_sdk.set_camera_zoom(g_cfg.cam_min_zoom, g_cfg.cam_max_zoom);
        // Camera settings: evita reescrever todo frame quando o valor ja esta aplicado.
        static bool last_cam_offset_en = false;
        static float last_cam_ox = 0.f, last_cam_oy = 0.f, last_cam_oz = 0.f;
        if (g_cfg.cam_offset_enabled) {
            const bool changed = !last_cam_offset_en ||
                std::fabs(last_cam_ox - g_cfg.cam_offset_x) > 0.01f ||
                std::fabs(last_cam_oy - g_cfg.cam_offset_y) > 0.01f ||
                std::fabs(last_cam_oz - g_cfg.cam_offset_z) > 0.01f;
            if (changed) {
                g_sdk.set_camera_offset({ g_cfg.cam_offset_x, g_cfg.cam_offset_y, g_cfg.cam_offset_z });
                last_cam_ox = g_cfg.cam_offset_x; last_cam_oy = g_cfg.cam_offset_y; last_cam_oz = g_cfg.cam_offset_z;
            }
        } else if (last_cam_offset_en) {
            g_sdk.set_camera_offset({ 0.f, 0.f, 0.f }); // restore default
        }
        last_cam_offset_en = g_cfg.cam_offset_enabled;

        static bool last_cam_mode_override = false;
        static int last_cam_mode = -999;
        static double last_cam_mode_write = 0.0;
        if (g_cfg.cam_mode_override) {
            const double now = ImGui::GetTime();
            // reescreve na mudança e periodicamente (o jogo pode sobrescrever o enum)
            if (!last_cam_mode_override || last_cam_mode != g_cfg.cam_mode || (now - last_cam_mode_write) > 0.5) {
                g_sdk.set_camera_mode(g_cfg.cam_mode);
                last_cam_mode = g_cfg.cam_mode;
                last_cam_mode_write = now;
            }
        } else if (last_cam_mode_override) {
            g_sdk.set_camera_mode(0); // Classic
        }
        last_cam_mode_override = g_cfg.cam_mode_override;

        static bool last_fps_en = false;
        static int last_fps_cap = -1;
        if (g_cfg.fps_unlock_enabled) {
            if (!last_fps_en || last_fps_cap != g_cfg.fps_cap) {
                g_sdk.set_max_fps(g_cfg.fps_cap);
                last_fps_cap = g_cfg.fps_cap;
            }
        } else if (last_fps_en) {
            g_sdk.set_max_fps(60); // restore Roblox default
        }
        last_fps_en = g_cfg.fps_unlock_enabled;

        // Freecam e wallpeek escrevem por ultimo: o dono da camera neste frame e deles.
        camera_tools::tick(snap, dt, g_cfg.menu_open);
    }

    void FeatureEngine::render_overlay(ImDrawList* dl)
    {
        if (!dl)
            return;

        WorldSnapshot snap = has_cached_snap_ ? cached_snap_ : g_sdk.snapshot();
        if (g_cfg.match_roblox_window)
        {
            const ImVec2 disp = ImGui::GetIO().DisplaySize;
            if (disp.x > 10.f && disp.y > 10.f)
                snap.dimensions = { disp.x, disp.y };
        }

        if (snap.valid)
        {
            draw_esp(dl, snap);
            draw_radar(dl, snap);
            draw_aim_visuals(dl, snap);
        }
        draw_crosshair(dl, snap);
        draw_watermark(dl, snap);
    }

    void FeatureEngine::draw_customize_tab()
    {
        if (!ImGui::CollapsingHeader("Hub Colors", ImGuiTreeNodeFlags_DefaultOpen))
            return;

        ImGui::Checkbox("Enable custom colors", &g_cfg.cust_enabled);
        ImGui::SameLine();
        ImGui::TextDisabled("(applies over the current theme)");
        if (!g_cfg.cust_enabled)
            ImGui::BeginDisabled();

        ImGui::ColorEdit4("Accent / Main Line", &g_cfg.cust_accent.x);
        ImGui::ColorEdit4("Lines / Borders", &g_cfg.cust_line.x);
        ImGui::ColorEdit4("Button (filled)", &g_cfg.cust_btn.x);
        ImGui::ColorEdit4("Button (hover)", &g_cfg.cust_btn_hov.x);
        ImGui::ColorEdit4("Body Text", &g_cfg.cust_text.x);
        ImGui::ColorEdit4("Titles", &g_cfg.cust_title.x);
        ImGui::ColorEdit4("Menu Background", &g_cfg.cust_window.x);

        ImGui::SliderFloat("Hub background opacity", &g_cfg.cust_window.w, 0.f, 1.f, "%.2f");
        ImGui::SliderFloat("Option opacity (%)", &g_cfg.cust_panel_opacity, 0.f, 100.f, "%.0f%%");

        if (!g_cfg.cust_enabled)
            ImGui::EndDisabled();
        ImGui::Separator();

        if (ImGui::CollapsingHeader("Custom Background (IMG / GIF)"))
        {
            ImGui::Checkbox("Enable custom background", &g_cfg.bg_img_enabled);
            ImGui::InputText("Image/GIF path", g_cfg.bg_img_path, IM_ARRAYSIZE(g_cfg.bg_img_path));
            ImGui::SameLine();
            if (ImGui::Button("Choose File"))
            {
                g_cfg.bg_img_pick_requested = true;
            }
            ImGui::SliderFloat("Opacity (%)", &g_cfg.bg_img_opacity, 0.f, 100.f, "%.0f%%");
            ImGui::SliderFloat("Animation speed", &g_cfg.bg_img_speed, 0.f, 5.f, "%.1f");
            ImGui::SliderFloat("Darken (%)", &g_cfg.bg_img_scrim, 0.f, 90.f, "%.0f%%");
            ImGui::ColorEdit3("Background color", g_cfg.bg_img_tint);
            ImGui::SliderFloat("Gamma", &g_cfg.bg_img_gamma, 0.1f, 3.f, "%.1f");
            ImGui::SliderFloat("Brightness", &g_cfg.bg_img_bright, 0.1f, 3.f, "%.1f");
            if (ImGui::Button("Restore defaults"))
            {
                g_cfg.bg_img_tint[0] = g_cfg.bg_img_tint[1] = g_cfg.bg_img_tint[2] = 1.f;
                g_cfg.bg_img_gamma = 1.f;
                g_cfg.bg_img_bright = 1.f;
                g_cfg.bg_img_scrim = 35.f;
            }
            ImGui::SameLine();
            ImGui::TextDisabled("%s", bg_image::status());
        }

        ImGui::Separator();

        if (ImGui::CollapsingHeader("Auto-Save"))
        {
            ImGui::Checkbox("Auto-save config", &g_cfg.autosave_enabled);
            ImGui::SliderFloat("Interval (s)", &g_cfg.autosave_every, 5.f, 300.f, "%.0fs");
            if (ImGui::Button("Save now"))
            {
                if (g_features.save_config("lumin_roblox.cfg"))
                    notify->add_notify("Config Saved", "lumin_roblox.cfg", success);
                else
                    notify->add_notify("Error", "Could not save config", error);
            }
        }
    }

    void FeatureEngine::draw_esp(ImDrawList* dl, const WorldSnapshot& snap)
    {
        visible_esp_count = 0;
        if (!g_cfg.esp_enabled)
            return;

        const Vec2 offset = get_roblox_overlay_offset();
        ImFont* font = ImGui::GetFont();
        const float font_sz = 13.f;

        for (const auto& p : snap.players)
        {
            if (p.is_local)
                continue;
            if (g_cfg.esp_alive_check && p.health <= 0.f)
                continue;
            const bool ally = is_same_team(snap, p);
            if (g_cfg.esp_team_check && ally)
                continue;
            if (p.distance_to_local > g_cfg.esp_max_distance)
                continue;

            Vec2 top_s{}, bot_s{};
            const Vec3 head_top = p.head_pos + Vec3{ 0.f, 0.85f, 0.f };
            const Vec3 feet_bot = p.root_pos - Vec3{ 0.f, 2.85f, 0.f };
            if (!world_to_screen(head_top, snap.view_matrix, snap.dimensions.x, snap.dimensions.y, top_s))
                continue;
            if (!world_to_screen(feet_bot, snap.view_matrix, snap.dimensions.x, snap.dimensions.y, bot_s))
                continue;

            top_s = top_s + offset;
            bot_s = bot_s + offset;

            float x1 = 0.f, y1 = 0.f, x2 = 0.f, y2 = 0.f;
            float min_x = 1e9f, min_y = 1e9f, max_x = -1e9f, max_y = -1e9f;
            int valid_bones = 0;
            for (const auto& b : p.bones)
            {
                if (!b.valid) continue;
                Vec2 bs{};
                if (world_to_screen(b.world_pos, snap.view_matrix, snap.dimensions.x, snap.dimensions.y, bs))
                {
                    bs = bs + offset;
                    min_x = std::min(min_x, bs.x);
                    min_y = std::min(min_y, bs.y);
                    max_x = std::max(max_x, bs.x);
                    max_y = std::max(max_y, bs.y);
                    ++valid_bones;
                }
            }

            if (valid_bones >= 4)
            {
                const float pad_x = std::max(6.f, (max_y - min_y) * 0.08f);
                const float pad_y = std::max(6.f, (max_y - min_y) * 0.07f);
                x1 = std::min(min_x - pad_x, top_s.x - (bot_s.y - top_s.y) * 0.22f);
                x2 = std::max(max_x + pad_x, top_s.x + (bot_s.y - top_s.y) * 0.22f);
                y1 = std::min(min_y - pad_y, top_s.y);
                y2 = std::max(max_y + pad_y, bot_s.y);
            }
            else
            {
                const float box_h = std::max(10.f, bot_s.y - top_s.y);
                const float box_w = box_h * 0.56f;
                const float cx = (top_s.x + bot_s.x) * 0.5f;
                x1 = cx - box_w * 0.5f;
                x2 = cx + box_w * 0.5f;
                y1 = top_s.y;
                y2 = bot_s.y;
            }

            if (x2 < 0.f || y2 < 0.f || x1 > snap.dimensions.x || y1 > snap.dimensions.y)
                continue;

            ++visible_esp_count;

            ImVec4 main_col = g_cfg.esp_box_color;
            if (is_priority(p.name)) main_col = g_cfg.esp_priority_color;
            else if (is_whitelisted(p.name)) main_col = g_cfg.esp_friend_color;
            else if (ally) main_col = g_cfg.esp_team_color;

            const ImU32 box_u32 = to_u32(main_col);
            const ImU32 out_u32 = IM_COL32(0, 0, 0, 210);

            // 1. Boxes
            if (g_cfg.esp_boxes)
            {
                if (g_cfg.esp_box_filled && g_cfg.esp_box_style != 2)
                {
                    dl->AddRectFilled({ x1, y1 }, { x2, y2 }, to_u32(main_col, g_cfg.esp_box_fill_alpha * 0.01f), 2.f);
                }

                if (g_cfg.esp_box_style == 0)
                {
                    if (g_cfg.esp_box_outline)
                        dl->AddRect({ x1 - 1.f, y1 - 1.f }, { x2 + 1.f, y2 + 1.f }, out_u32, 0.f, 0, g_cfg.esp_box_thickness);
                    dl->AddRect({ x1, y1 }, { x2, y2 }, box_u32, 0.f, 0, g_cfg.esp_box_thickness);
                }
                else if (g_cfg.esp_box_style == 1)
                {
                    draw_corner_box(dl, x1, y1, x2, y2, box_u32, out_u32, g_cfg.esp_box_thickness, g_cfg.esp_box_outline);
                }
                else if (g_cfg.esp_box_style == 2)
                {
                    // 3D OBB Box
                    const Vec3 half = {
                        std::max(1.2f, p.root_size.x * 0.85f),
                        std::max(2.6f, p.root_size.y * 0.65f),
                        std::max(1.2f, p.root_size.z * 0.95f)
                    };
                    static constexpr Vec3 signs[8] = {
                        {-1,-1,-1}, {1,-1,-1}, {1,1,-1}, {-1,1,-1},
                        {-1,-1, 1}, {1,-1, 1}, {1,1, 1}, {-1,1, 1}
                    };
                    Vec2 c2d[8]{};
                    bool all_ok = true;
                    for (int i = 0; i < 8; ++i)
                    {
                        const Vec3 local_c{ signs[i].x * half.x, signs[i].y * half.y, signs[i].z * half.z };
                        const Vec3 world_c = p.root_pos + p.root_rot.transform(local_c);
                        if (!world_to_screen(world_c, snap.view_matrix, snap.dimensions.x, snap.dimensions.y, c2d[i]))
                        {
                            all_ok = false;
                            break;
                        }
                        c2d[i] = c2d[i] + offset;
                    }
                    if (all_ok)
                    {
                        static constexpr int edges[12][2] = {
                            {0,1},{1,2},{2,3},{3,0},
                            {4,5},{5,6},{6,7},{7,4},
                            {0,4},{1,5},{2,6},{3,7}
                        };
                        for (const auto& e : edges)
                        {
                            dl->AddLine(to_imvec2(c2d[e[0]]), to_imvec2(c2d[e[1]]), box_u32, g_cfg.esp_box_thickness);
                        }
                    }
                }
            }

            // 2. Skeleton
            if (g_cfg.esp_skeleton)
            {
                const float hp_ratio = p.max_health > 0.f ? std::clamp(p.health / p.max_health, 0.f, 1.f) : 1.f;
                const ImVec4 skel_col = g_cfg.esp_skeleton_health_color
                    ? ImVec4(1.f - hp_ratio, hp_ratio, 0.25f, 0.95f)
                    : g_cfg.esp_skeleton_color;
                const ImU32 skel_u32 = to_u32(skel_col);

                static constexpr int links[][2] = {
                    { Bone_Head, Bone_UpperTorso },
                    { Bone_UpperTorso, Bone_LowerTorso },
                    { Bone_UpperTorso, Bone_LeftUpperArm },
                    { Bone_LeftUpperArm, Bone_LeftLowerArm },
                    { Bone_LeftLowerArm, Bone_LeftHand },
                    { Bone_UpperTorso, Bone_RightUpperArm },
                    { Bone_RightUpperArm, Bone_RightLowerArm },
                    { Bone_RightLowerArm, Bone_RightHand },
                    { Bone_LowerTorso, Bone_LeftUpperLeg },
                    { Bone_LeftUpperLeg, Bone_LeftLowerLeg },
                    { Bone_LeftLowerLeg, Bone_LeftFoot },
                    { Bone_LowerTorso, Bone_RightUpperLeg },
                    { Bone_RightUpperLeg, Bone_RightLowerLeg },
                    { Bone_RightLowerLeg, Bone_RightFoot }
                };

                for (const auto& l : links)
                {
                    if (!p.bones[l[0]].valid || !p.bones[l[1]].valid)
                        continue;
                    Vec2 a{}, b{};
                    if (world_to_screen(p.bones[l[0]].world_pos, snap.view_matrix, snap.dimensions.x, snap.dimensions.y, a) &&
                        world_to_screen(p.bones[l[1]].world_pos, snap.view_matrix, snap.dimensions.x, snap.dimensions.y, b))
                    {
                        dl->AddLine(to_imvec2(a + offset), to_imvec2(b + offset), skel_u32, g_cfg.esp_skeleton_thickness);
                    }
                }

                if (g_cfg.esp_head_circle && p.bones[Bone_Head].valid)
                {
                    Vec2 hs{};
                    if (world_to_screen(p.bones[Bone_Head].world_pos, snap.view_matrix, snap.dimensions.x, snap.dimensions.y, hs))
                    {
                        const float hr = std::clamp((y2 - y1) * 0.08f, 3.5f, 16.f);
                        dl->AddCircle(to_imvec2(hs + offset), hr, skel_u32, 20, g_cfg.esp_skeleton_thickness);
                    }
                }

                if (g_cfg.esp_skeleton_joints)
                {
                    for (const auto& b : p.bones)
                    {
                        if (!b.valid) continue;
                        Vec2 js{};
                        if (world_to_screen(b.world_pos, snap.view_matrix, snap.dimensions.x, snap.dimensions.y, js))
                            dl->AddCircleFilled(to_imvec2(js + offset), 2.3f, skel_u32);
                    }
                }
            }

            // 3. Health Bar
            const float hp_pct = p.max_health > 0.f ? std::clamp(p.health / p.max_health, 0.f, 1.f) : 0.f;
            if (g_cfg.esp_health_bar)
            {
                const float bar_w = 3.5f;
                const float bar_x = x1 - 6.f - bar_w;
                const float fill_h = (y2 - y1) * hp_pct;
                dl->AddRectFilled({ bar_x - 1.f, y1 - 1.f }, { bar_x + bar_w + 1.f, y2 + 1.f }, IM_COL32(12, 12, 16, 210), 1.f);
                const ImU32 hp_col = ImGui::ColorConvertFloat4ToU32({ 1.f - hp_pct * 0.85f, hp_pct * 0.92f + 0.08f, 0.28f, 1.f });
                dl->AddRectFilled({ bar_x, y2 - fill_h }, { bar_x + bar_w, y2 }, hp_col, 1.f);

                if (g_cfg.esp_health_text)
                {
                    char hp_buf[16];
                    std::snprintf(hp_buf, sizeof(hp_buf), "%d", static_cast<int>(p.health + 0.5f));
                    draw_outlined_text(dl, font, 11.f, { bar_x - 22.f, y2 - fill_h - 6.f }, IM_COL32(235, 240, 250, 245), hp_buf);
                }
            }

            // 4. Top Labels (Name, DisplayName, UserId, Team)
            float top_cursor_y = y1 - 16.f;
            if (g_cfg.esp_name || g_cfg.esp_display_name || g_cfg.esp_user_id)
            {
                std::string label;
                if (g_cfg.esp_display_name && !p.display_name.empty())
                    label = p.display_name;
                else if (g_cfg.esp_name)
                    label = p.name;

                if (g_cfg.esp_user_id)
                    label += " [" + std::to_string(p.user_id) + "]";

                const ImVec2 ts = font->CalcTextSizeA(font_sz, FLT_MAX, 0.f, label.c_str());
                const float tx = (x1 + x2) * 0.5f - ts.x * 0.5f;
                draw_outlined_text(dl, font, font_sz, { tx, top_cursor_y }, IM_COL32(245, 245, 255, 255), label.c_str());
                top_cursor_y -= 14.f;
            }

            if (g_cfg.esp_team_tag && !p.team_name.empty())
            {
                const ImVec2 ts = font->CalcTextSizeA(11.f, FLT_MAX, 0.f, p.team_name.c_str());
                const float tx = (x1 + x2) * 0.5f - ts.x * 0.5f;
                draw_outlined_text(dl, font, 11.f, { tx, top_cursor_y }, to_u32(p.team_color), p.team_name.c_str());
            }

            // 5. Bottom Labels (Tool, Distance, Velocity)
            float bot_cursor_y = y2 + 3.f;
            if (g_cfg.esp_tool && !p.current_tool.empty())
            {
                const ImVec2 ts = font->CalcTextSizeA(12.f, FLT_MAX, 0.f, p.current_tool.c_str());
                draw_outlined_text(dl, font, 12.f, { (x1 + x2) * 0.5f - ts.x * 0.5f, bot_cursor_y }, IM_COL32(176, 180, 255, 255), p.current_tool.c_str());
                bot_cursor_y += 13.f;
            }

            if (g_cfg.esp_distance)
            {
                char dist_buf[32];
                std::snprintf(dist_buf, sizeof(dist_buf), "%.0fm", p.distance_to_local);
                const ImVec2 ts = font->CalcTextSizeA(11.5f, FLT_MAX, 0.f, dist_buf);
                draw_outlined_text(dl, font, 11.5f, { (x1 + x2) * 0.5f - ts.x * 0.5f, bot_cursor_y }, IM_COL32(210, 215, 230, 245), dist_buf);
                bot_cursor_y += 12.f;
            }

            if (g_cfg.esp_velocity)
            {
                char vel_buf[32];
                std::snprintf(vel_buf, sizeof(vel_buf), "%.1f s/s", p.velocity.length());
                const ImVec2 ts = font->CalcTextSizeA(11.f, FLT_MAX, 0.f, vel_buf);
                draw_outlined_text(dl, font, 11.f, { (x1 + x2) * 0.5f - ts.x * 0.5f, bot_cursor_y }, IM_COL32(255, 205, 95, 240), vel_buf);
            }

            // 6. Snaplines
            if (g_cfg.esp_snaplines)
            {
                ImVec2 origin{ snap.dimensions.x * 0.5f, snap.dimensions.y };
                if (g_cfg.esp_snapline_origin == 1) origin.y = snap.dimensions.y * 0.5f;
                else if (g_cfg.esp_snapline_origin == 2) origin.y = 0.f;

                dl->AddLine(origin, { (x1 + x2) * 0.5f, y2 }, to_u32(g_cfg.esp_snapline_color), g_cfg.esp_snapline_thickness);
            }
        }
    }

    void FeatureEngine::draw_radar(ImDrawList* dl, const WorldSnapshot& snap)
    {
        if (!g_cfg.radar_enabled)
            return;

        const float r = g_cfg.radar_radius;
        const ImVec2 center{ g_cfg.radar_x + r, g_cfg.radar_y + r };
        const float alpha = g_cfg.radar_opacity * 0.01f;

        const ImU32 bg_col = to_u32(g_cfg.radar_bg_color, alpha);
        const ImU32 border_col = to_u32(g_cfg.radar_border_color, alpha);
        const ImU32 grid_col = IM_COL32(255, 255, 255, static_cast<int>(35 * alpha));

        if (g_cfg.radar_shape == 0)
        {
            dl->AddCircleFilled(center, r, bg_col, 48);
            dl->AddCircle(center, r * 0.5f, grid_col, 36, 1.f);
            dl->AddCircle(center, r, border_col, 48, 1.6f);
        }
        else
        {
            const ImVec2 tl{ center.x - r, center.y - r };
            const ImVec2 br{ center.x + r, center.y + r };
            dl->AddRectFilled(tl, br, bg_col, 8.f);
            dl->AddRect(tl, br, border_col, 8.f, 0, 1.6f);
        }

        // Crosshair lines on radar
        dl->AddLine({ center.x - r, center.y }, { center.x + r, center.y }, grid_col, 1.f);
        dl->AddLine({ center.x, center.y - r }, { center.x, center.y + r }, grid_col, 1.f);

        // FOV Cone
        if (g_cfg.radar_fov_cone)
        {
            const float half_fov = (snap.camera_fov * 0.5f) * kPi / 180.f;
            const ImVec2 p1{ center.x - std::sin(half_fov) * r * 0.85f, center.y - std::cos(half_fov) * r * 0.85f };
            const ImVec2 p2{ center.x + std::sin(half_fov) * r * 0.85f, center.y - std::cos(half_fov) * r * 0.85f };
            dl->AddTriangleFilled(center, p1, p2, IM_COL32(176, 180, 255, static_cast<int>(32 * alpha)));
        }

        // Local player center arrow
        dl->AddTriangleFilled(
            { center.x, center.y - 6.f },
            { center.x - 4.5f, center.y + 4.5f },
            { center.x + 4.5f, center.y + 4.5f },
            IM_COL32(255, 255, 255, 240));

        const float cam_yaw = std::atan2(snap.camera_forward.x, snap.camera_forward.z);
        const float cos_y = std::cos(cam_yaw);
        const float sin_y = std::sin(cam_yaw);

        ImFont* font = ImGui::GetFont();
        for (const auto& p : snap.players)
        {
            if (p.is_local)
                continue;
            if (g_cfg.esp_alive_check && p.health <= 0.f)
                continue;

            const float dx = p.root_pos.x - snap.local.root_pos.x;
            const float dz = p.root_pos.z - snap.local.root_pos.z;

            float rx = dx;
            float ry = dz;
            if (g_cfg.radar_rotate)
            {
                // Rotate world offset into camera-up space
                rx = -(dx * cos_y - dz * sin_y);
                ry = -(dx * sin_y + dz * cos_y);
            }

            float px = (rx / g_cfg.radar_range) * r;
            float py = (ry / g_cfg.radar_range) * r;
            const float dist_px = std::sqrt(px * px + py * py);
            const float max_r = r - g_cfg.radar_dot_size - 2.f;
            if (dist_px > max_r && dist_px > 1e-4f)
            {
                px = (px / dist_px) * max_r;
                py = (py / dist_px) * max_r;
            }

            const ImVec2 pt{ center.x + px, center.y + py };
            const bool ally = is_same_team(snap, p);
            ImVec4 dot_col = ally ? g_cfg.radar_ally_color : g_cfg.radar_enemy_color;
            if (is_whitelisted(p.name)) dot_col = g_cfg.esp_friend_color;
            else if (is_priority(p.name)) dot_col = g_cfg.esp_priority_color;

            dl->AddCircleFilled(pt, g_cfg.radar_dot_size + 1.2f, IM_COL32(0, 0, 0, 210));
            dl->AddCircleFilled(pt, g_cfg.radar_dot_size, to_u32(dot_col));

            if (g_cfg.radar_names)
            {
                draw_outlined_text(dl, font, 10.5f, { pt.x + 6.f, pt.y - 5.f }, IM_COL32(235, 235, 245, 220), p.name.c_str());
            }
        }
    }

    void FeatureEngine::draw_aim_visuals(ImDrawList* dl, const WorldSnapshot& snap)
    {
        const ImVec2 center{ snap.dimensions.x * 0.5f, snap.dimensions.y * 0.5f };

        if (g_cfg.aim_enabled && g_cfg.aim_draw_fov)
        {
            dl->AddCircle(center, g_cfg.aim_fov, IM_COL32(0, 0, 0, 140), 64, 2.5f);
            dl->AddCircle(center, g_cfg.aim_fov, to_u32(g_cfg.aim_fov_color), 64, 1.3f);
        }

        if (g_cfg.aim_enabled && g_cfg.aim_draw_target_line && has_aim_target_)
        {
            dl->AddLine(center, to_imvec2(current_target_screen_), IM_COL32(255, 95, 110, 210), 1.4f);
            dl->AddCircleFilled(to_imvec2(current_target_screen_), 4.f, IM_COL32(255, 95, 110, 230));
        }

        if (g_cfg.aim_assist_enabled && g_cfg.aim_assist_draw_fov)
        {
            dl->AddCircle(center, g_cfg.aim_assist_fov, IM_COL32(0, 0, 0, 140), 64, 2.5f);
            dl->AddCircle(center, g_cfg.aim_assist_fov, IM_COL32(120, 220, 255, 200), 64, 1.3f);
        }

        if (g_cfg.aim_assist_enabled && aim_assist_has_target_)
        {
            dl->AddLine(center, to_imvec2(current_assist_screen_), IM_COL32(120, 220, 255, 160), 1.1f);
            dl->AddCircleFilled(to_imvec2(current_assist_screen_), 3.f, IM_COL32(120, 220, 255, 220));
        }
    }

    void FeatureEngine::draw_crosshair(ImDrawList* dl, const WorldSnapshot& snap)
    {
        if (!g_cfg.crosshair_enabled)
            return;

        const float w = snap.valid ? snap.dimensions.x : ImGui::GetIO().DisplaySize.x;
        const float h = snap.valid ? snap.dimensions.y : ImGui::GetIO().DisplaySize.y;
        const ImVec2 c{ w * 0.5f, h * 0.5f };
        const ImU32 col = to_u32(g_cfg.crosshair_color);
        const ImU32 out = IM_COL32(0, 0, 0, 200);
        const float g = g_cfg.crosshair_gap;
        const float s = g_cfg.crosshair_size;
        const float t = g_cfg.crosshair_thickness;

        auto line_o = [&](ImVec2 a, ImVec2 b) {
            dl->AddLine(a, b, out, t + 1.8f);
            dl->AddLine(a, b, col, t);
        };

        line_o({ c.x - g - s, c.y }, { c.x - g, c.y });
        line_o({ c.x + g, c.y }, { c.x + g + s, c.y });
        line_o({ c.x, c.y - g - s }, { c.x, c.y - g });
        line_o({ c.x, c.y + g }, { c.x, c.y + g + s });
        if (g_cfg.crosshair_dot)
        {
            dl->AddCircleFilled(c, 2.2f, out);
            dl->AddCircleFilled(c, 1.5f, col);
        }
    }

    void FeatureEngine::draw_watermark(ImDrawList* dl, const WorldSnapshot& snap)
    {
        if (!g_cfg.show_watermark)
            return;

        const float alpha = g_cfg.hud_opacity * 0.01f;
        const float scale = std::clamp(g_cfg.hud_scale, 50.f, 200.f) * 0.01f;
        const char* sp_label = g_cfg.streamproof_mode == 1 ? "STREAMPROOF" : (g_cfg.streamproof_mode == 2 ? "BLACKOUT" : "VISIBLE");
        const char* attach_label = g_memory.is_attached()
            ? (g_memory.can_write() ? "LIVE R/W" : "LIVE R/O")
            : (snap.preview_mode ? "PREVIEW" : "DETACHED");

        char bar_text[256];
        std::snprintf(
            bar_text, sizeof(bar_text),
            "Yummer^^  |  %s  |  %s  |  %.0f FPS  |  ESP %d  |  [INS] Menu",
            sp_label, attach_label, ImGui::GetIO().Framerate, visible_esp_count);

        ImFont* font = ImGui::GetFont();
        const float text_sz = 13.f * scale;
        const ImVec2 ts = font->CalcTextSizeA(text_sz, FLT_MAX, 0.f, bar_text);
        const ImVec2 pad{ 12.f * scale, 7.f * scale };
        const ImVec2 min{ g_cfg.hud_x, g_cfg.hud_y };
        const ImVec2 max{ min.x + ts.x + pad.x * 2.f, min.y + ts.y + pad.y * 2.f };

        const ImU32 accent = ImGui::ColorConvertFloat4ToU32(g_cfg.hud_color);
        const ImU32 accent_dim = ImGui::ColorConvertFloat4ToU32({ g_cfg.hud_color.x, g_cfg.hud_color.y, g_cfg.hud_color.z, g_cfg.hud_color.w * 0.5f });

        dl->AddRectFilled(min, max, IM_COL32(20, 20, 26, static_cast<int>(215 * alpha)), 8.f * scale);
        dl->AddRect(min, max, accent_dim, 8.f * scale, 0, 1.2f * scale);
        dl->AddRectFilled(min, { min.x + 3.5f * scale, max.y }, accent, 8.f * scale);
        dl->AddText(font, text_sz, { min.x + pad.x, min.y + pad.y }, IM_COL32(242, 243, 252, static_cast<int>(255 * alpha)), bar_text);

        if (g_cfg.hud_local_stats && snap.valid)
        {
            char stat_buf[192];
            std::snprintf(
                stat_buf, sizeof(stat_buf),
                "Pos: %.1f, %.1f, %.1f  |  Vel: %.1f  |  FOV: %.0f  |  Time: %.1fh  |  Players: %zu",
                snap.local.root_pos.x, snap.local.root_pos.y, snap.local.root_pos.z,
                snap.local.velocity.length(), snap.camera_fov, snap.clock_time, snap.players.size());
            const ImVec2 ts2 = font->CalcTextSizeA(12.f * scale, FLT_MAX, 0.f, stat_buf);
            const ImVec2 min2{ g_cfg.hud_x, max.y + 6.f * scale };
            const ImVec2 max2{ min2.x + ts2.x + 20.f * scale, min2.y + ts2.y + 10.f * scale };
            dl->AddRectFilled(min2, max2, IM_COL32(20, 20, 26, static_cast<int>(185 * alpha)), 7.f * scale);
            dl->AddText(font, 12.f * scale, { min2.x + 10.f * scale, min2.y + 5.f * scale }, IM_COL32(195, 200, 220, static_cast<int>(240 * alpha)), stat_buf);
        }
    }


    bool FeatureEngine::save_config(const std::string& path) const
    {
        std::ofstream f(path);
        if (!f.is_open()) return false;

        auto wkey = [&](const char* prefix, const keybind_t& b)
        {
            f << prefix << "_key=" << (int)b.key << "\n";
            f << prefix << "_ctrl=" << (b.ctrl ? 1 : 0) << "\n";
            f << prefix << "_shift=" << (b.shift ? 1 : 0) << "\n";
            f << prefix << "_alt=" << (b.alt ? 1 : 0) << "\n";
            f << prefix << "_super=" << (b.super ? 1 : 0) << "\n";
            f << prefix << "_mode=" << b.mode << "\n";
        };
        auto wvec4 = [&](const char* prefix, const ImVec4& v)
        {
            f << prefix << "_x=" << v.x << "\n";
            f << prefix << "_y=" << v.y << "\n";
            f << prefix << "_z=" << v.z << "\n";
            f << prefix << "_w=" << v.w << "\n";
        };

        // Menu & Stealth / Stream Spoofer
        f << "menu_open=" << (g_cfg.menu_open ? 1 : 0) << "\n";
        wkey("menu_key", g_cfg.menu_key);
        wkey("panic_key", g_cfg.panic_key);
        f << "streamproof_mode=" << g_cfg.streamproof_mode << "\n";
        f << "hide_from_taskbar=" << (g_cfg.hide_from_taskbar ? 1 : 0) << "\n";
        f << "preview_simulation=" << (g_cfg.preview_simulation ? 1 : 0) << "\n";
        f << "preview_window=" << (g_cfg.preview_window ? 1 : 0) << "\n";
        f << "preview_follow=" << (g_cfg.preview_follow ? 1 : 0) << "\n";
        f << "preview_health=" << g_cfg.preview_health << "\n";
        f << "preview_distance=" << g_cfg.preview_distance << "\n";
        f << "auto_attach=" << (g_cfg.auto_attach ? 1 : 0) << "\n";
        f << "match_roblox_window=" << (g_cfg.match_roblox_window ? 1 : 0) << "\n";
        f << "vsync=" << (g_cfg.vsync ? 1 : 0) << "\n";

        // Watermark / Info HUD
        f << "show_watermark=" << (g_cfg.show_watermark ? 1 : 0) << "\n";
        f << "hud_server_info=" << (g_cfg.hud_server_info ? 1 : 0) << "\n";
        f << "hud_local_stats=" << (g_cfg.hud_local_stats ? 1 : 0) << "\n";
        f << "hud_opacity=" << g_cfg.hud_opacity << "\n";
        f << "hud_x=" << g_cfg.hud_x << "\n";
        f << "hud_y=" << g_cfg.hud_y << "\n";
        f << "hud_scale=" << g_cfg.hud_scale << "\n";
        wvec4("hud_color", g_cfg.hud_color);

        // Aimbot
        f << "aim_enabled=" << (g_cfg.aim_enabled ? 1 : 0) << "\n";
        wkey("aim_key", g_cfg.aim_key);
        f << "aim_mode=" << g_cfg.aim_mode << "\n";
        f << "aim_bone=" << g_cfg.aim_bone << "\n";
        f << "aim_priority=" << g_cfg.aim_priority << "\n";
        f << "aim_fov=" << g_cfg.aim_fov << "\n";
        f << "aim_smooth=" << g_cfg.aim_smooth << "\n";
        f << "aim_max_distance=" << g_cfg.aim_max_distance << "\n";
        f << "aim_shot_window_ms=" << g_cfg.aim_shot_window_ms << "\n";
        f << "aim_team_check=" << (g_cfg.aim_team_check ? 1 : 0) << "\n";
        f << "aim_alive_check=" << (g_cfg.aim_alive_check ? 1 : 0) << "\n";
        f << "aim_prediction=" << (g_cfg.aim_prediction ? 1 : 0) << "\n";
        f << "aim_prediction_scale=" << g_cfg.aim_prediction_scale << "\n";
        f << "aim_sticky=" << (g_cfg.aim_sticky ? 1 : 0) << "\n";
        f << "aim_draw_fov=" << (g_cfg.aim_draw_fov ? 1 : 0) << "\n";
        f << "aim_draw_target_line=" << (g_cfg.aim_draw_target_line ? 1 : 0) << "\n";
        wvec4("aim_fov_color", g_cfg.aim_fov_color);

        // Aim Assist
        f << "aim_assist_enabled=" << (g_cfg.aim_assist_enabled ? 1 : 0) << "\n";
        wkey("aim_assist_key", g_cfg.aim_assist_key);
        f << "aim_assist_bone=" << g_cfg.aim_assist_bone << "\n";
        f << "aim_assist_fov=" << g_cfg.aim_assist_fov << "\n";
        f << "aim_assist_strength=" << g_cfg.aim_assist_strength << "\n";
        f << "aim_assist_deadzone=" << g_cfg.aim_assist_deadzone << "\n";
        f << "aim_assist_max_distance=" << g_cfg.aim_assist_max_distance << "\n";
        f << "aim_assist_team_check=" << (g_cfg.aim_assist_team_check ? 1 : 0) << "\n";
        f << "aim_assist_alive_check=" << (g_cfg.aim_assist_alive_check ? 1 : 0) << "\n";
        f << "aim_assist_draw_fov=" << (g_cfg.aim_assist_draw_fov ? 1 : 0) << "\n";

        // Triggerbot & Crosshair
        f << "trigger_enabled=" << (g_cfg.trigger_enabled ? 1 : 0) << "\n";
        wkey("trigger_key", g_cfg.trigger_key);
        f << "trigger_delay_ms=" << g_cfg.trigger_delay_ms << "\n";
        f << "crosshair_enabled=" << (g_cfg.crosshair_enabled ? 1 : 0) << "\n";
        f << "crosshair_size=" << g_cfg.crosshair_size << "\n";
        f << "crosshair_gap=" << g_cfg.crosshair_gap << "\n";
        f << "crosshair_thickness=" << g_cfg.crosshair_thickness << "\n";
        f << "crosshair_dot=" << (g_cfg.crosshair_dot ? 1 : 0) << "\n";
        wvec4("crosshair_color", g_cfg.crosshair_color);

        // ESP
        f << "esp_enabled=" << (g_cfg.esp_enabled ? 1 : 0) << "\n";
        f << "esp_team_check=" << (g_cfg.esp_team_check ? 1 : 0) << "\n";
        f << "esp_alive_check=" << (g_cfg.esp_alive_check ? 1 : 0) << "\n";
        f << "esp_max_distance=" << g_cfg.esp_max_distance << "\n";
        f << "esp_boxes=" << (g_cfg.esp_boxes ? 1 : 0) << "\n";
        f << "esp_box_style=" << g_cfg.esp_box_style << "\n";
        f << "esp_box_filled=" << (g_cfg.esp_box_filled ? 1 : 0) << "\n";
        f << "esp_box_outline=" << (g_cfg.esp_box_outline ? 1 : 0) << "\n";
        f << "esp_box_thickness=" << g_cfg.esp_box_thickness << "\n";
        f << "esp_box_fill_alpha=" << g_cfg.esp_box_fill_alpha << "\n";
        wvec4("esp_box_color", g_cfg.esp_box_color);
        wvec4("esp_team_color", g_cfg.esp_team_color);
        wvec4("esp_friend_color", g_cfg.esp_friend_color);
        wvec4("esp_priority_color", g_cfg.esp_priority_color);
        f << "esp_skeleton=" << (g_cfg.esp_skeleton ? 1 : 0) << "\n";
        f << "esp_head_circle=" << (g_cfg.esp_head_circle ? 1 : 0) << "\n";
        f << "esp_skeleton_joints=" << (g_cfg.esp_skeleton_joints ? 1 : 0) << "\n";
        f << "esp_skeleton_health_color=" << (g_cfg.esp_skeleton_health_color ? 1 : 0) << "\n";
        f << "esp_skeleton_thickness=" << g_cfg.esp_skeleton_thickness << "\n";
        wvec4("esp_skeleton_color", g_cfg.esp_skeleton_color);
        f << "esp_health_bar=" << (g_cfg.esp_health_bar ? 1 : 0) << "\n";
        f << "esp_health_text=" << (g_cfg.esp_health_text ? 1 : 0) << "\n";
        f << "esp_name=" << (g_cfg.esp_name ? 1 : 0) << "\n";
        f << "esp_display_name=" << (g_cfg.esp_display_name ? 1 : 0) << "\n";
        f << "esp_user_id=" << (g_cfg.esp_user_id ? 1 : 0) << "\n";
        f << "esp_team_tag=" << (g_cfg.esp_team_tag ? 1 : 0) << "\n";
        f << "esp_distance=" << (g_cfg.esp_distance ? 1 : 0) << "\n";
        f << "esp_tool=" << (g_cfg.esp_tool ? 1 : 0) << "\n";
        f << "esp_velocity=" << (g_cfg.esp_velocity ? 1 : 0) << "\n";
        f << "esp_snaplines=" << (g_cfg.esp_snaplines ? 1 : 0) << "\n";
        f << "esp_snapline_origin=" << g_cfg.esp_snapline_origin << "\n";
        f << "esp_snapline_thickness=" << g_cfg.esp_snapline_thickness << "\n";
        wvec4("esp_snapline_color", g_cfg.esp_snapline_color);

        // 2D Radar
        f << "radar_enabled=" << (g_cfg.radar_enabled ? 1 : 0) << "\n";
        f << "radar_shape=" << g_cfg.radar_shape << "\n";
        f << "radar_rotate=" << (g_cfg.radar_rotate ? 1 : 0) << "\n";
        f << "radar_fov_cone=" << (g_cfg.radar_fov_cone ? 1 : 0) << "\n";
        f << "radar_names=" << (g_cfg.radar_names ? 1 : 0) << "\n";
        f << "radar_x=" << g_cfg.radar_x << "\n";
        f << "radar_y=" << g_cfg.radar_y << "\n";
        f << "radar_radius=" << g_cfg.radar_radius << "\n";
        f << "radar_range=" << g_cfg.radar_range << "\n";
        f << "radar_dot_size=" << g_cfg.radar_dot_size << "\n";
        f << "radar_opacity=" << g_cfg.radar_opacity << "\n";
        wvec4("radar_bg_color", g_cfg.radar_bg_color);
        wvec4("radar_border_color", g_cfg.radar_border_color);
        wvec4("radar_enemy_color", g_cfg.radar_enemy_color);
        wvec4("radar_ally_color", g_cfg.radar_ally_color);

        // World / Lighting
        f << "world_fullbright=" << (g_cfg.world_fullbright ? 1 : 0) << "\n";
        f << "world_brightness=" << g_cfg.world_brightness << "\n";
        f << "world_exposure=" << g_cfg.world_exposure << "\n";
        f << "world_no_shadows=" << (g_cfg.world_no_shadows ? 1 : 0) << "\n";
        f << "world_no_fog=" << (g_cfg.world_no_fog ? 1 : 0) << "\n";
        f << "world_no_blur=" << (g_cfg.world_no_blur ? 1 : 0) << "\n";
        f << "world_no_dof=" << (g_cfg.world_no_dof ? 1 : 0) << "\n";
        f << "world_no_bloom=" << (g_cfg.world_no_bloom ? 1 : 0) << "\n";
        f << "world_no_cc=" << (g_cfg.world_no_cc ? 1 : 0) << "\n";
        f << "world_no_sunrays=" << (g_cfg.world_no_sunrays ? 1 : 0) << "\n";
        f << "world_time_override=" << (g_cfg.world_time_override ? 1 : 0) << "\n";
        f << "world_clock_time=" << g_cfg.world_clock_time << "\n";
        f << "world_time_cycle=" << (g_cfg.world_time_cycle ? 1 : 0) << "\n";
        f << "world_time_cycle_speed=" << g_cfg.world_time_cycle_speed << "\n";
        f << "world_custom_lighting=" << (g_cfg.world_custom_lighting ? 1 : 0) << "\n";
        wvec4("world_ambient", g_cfg.world_ambient);
        wvec4("world_outdoor_ambient", g_cfg.world_outdoor_ambient);
        wvec4("world_fog_color", g_cfg.world_fog_color);
        f << "world_geo_latitude=" << g_cfg.world_geo_latitude << "\n";
        f << "world_star_count=" << g_cfg.world_star_count << "\n";
        f << "world_gravity_override=" << (g_cfg.world_gravity_override ? 1 : 0) << "\n";
        f << "world_gravity=" << g_cfg.world_gravity << "\n";

        // Movement
        f << "move_fly=" << (g_cfg.move_fly ? 1 : 0) << "\n";
        wkey("move_fly_key", g_cfg.move_fly_key);
        f << "move_fly_mode=" << g_cfg.move_fly_mode << "\n";
        f << "move_fly_speed=" << g_cfg.move_fly_speed << "\n";
        f << "move_walkspeed_enabled=" << (g_cfg.move_walkspeed_enabled ? 1 : 0) << "\n";
        f << "move_walkspeed=" << g_cfg.move_walkspeed << "\n";
        f << "move_jumppower_enabled=" << (g_cfg.move_jumppower_enabled ? 1 : 0) << "\n";
        f << "move_jumppower=" << g_cfg.move_jumppower << "\n";
        f << "move_noclip=" << (g_cfg.move_noclip ? 1 : 0) << "\n";
        f << "move_inf_jump=" << (g_cfg.move_inf_jump ? 1 : 0) << "\n";
        f << "move_bunny_hop=" << (g_cfg.move_bunny_hop ? 1 : 0) << "\n";
        f << "move_bunny_hop_key_key=" << static_cast<int>(g_cfg.move_bunny_hop_key.key) << "\n";
        f << "move_bunny_hop_key_ctrl=" << (g_cfg.move_bunny_hop_key.ctrl ? 1 : 0) << "\n";
        f << "move_bunny_hop_key_shift=" << (g_cfg.move_bunny_hop_key.shift ? 1 : 0) << "\n";
        f << "move_bunny_hop_key_alt=" << (g_cfg.move_bunny_hop_key.alt ? 1 : 0) << "\n";
        f << "move_bunny_hop_key_super=" << (g_cfg.move_bunny_hop_key.super ? 1 : 0) << "\n";
        f << "move_bunny_hop_key_mode=" << static_cast<int>(g_cfg.move_bunny_hop_key.mode) << "\n";
        f << "move_bunny_hop_interval=" << g_cfg.move_bunny_hop_interval << "\n";
        f << "move_spinbot=" << (g_cfg.move_spinbot ? 1 : 0) << "\n";
        f << "move_spin_speed=" << g_cfg.move_spin_speed << "\n";
        f << "move_click_tp=" << (g_cfg.move_click_tp ? 1 : 0) << "\n";
        wkey("move_click_tp_key", g_cfg.move_click_tp_key);

        // Camera
        f << "cam_fov_enabled=" << (g_cfg.cam_fov_enabled ? 1 : 0) << "\n";
        f << "cam_fov=" << g_cfg.cam_fov << "\n";
        f << "cam_zoom_unlock=" << (g_cfg.cam_zoom_unlock ? 1 : 0) << "\n";
        f << "cam_min_zoom=" << g_cfg.cam_min_zoom << "\n";
        f << "cam_max_zoom=" << g_cfg.cam_max_zoom << "\n";
        f << "cam_offset_enabled=" << (g_cfg.cam_offset_enabled ? 1 : 0) << "\n";
        f << "cam_offset_x=" << g_cfg.cam_offset_x << "\n";
        f << "cam_offset_y=" << g_cfg.cam_offset_y << "\n";
        f << "cam_offset_z=" << g_cfg.cam_offset_z << "\n";
        f << "cam_mode=" << g_cfg.cam_mode << "\n";
        f << "cam_mode_override=" << (g_cfg.cam_mode_override ? 1 : 0) << "\n";
        f << "fps_unlock_enabled=" << (g_cfg.fps_unlock_enabled ? 1 : 0) << "\n";
        f << "fps_cap=" << g_cfg.fps_cap << "\n";

        // Camera takeover / ambiente
        f << "freecam_enabled=" << (g_cfg.freecam_enabled ? 1 : 0) << "\n";
        wkey("freecam_key", g_cfg.freecam_key);
        f << "freecam_speed=" << g_cfg.freecam_speed << "\n";
        f << "wallpeek_enabled=" << (g_cfg.wallpeek_enabled ? 1 : 0) << "\n";
        wkey("wallpeek_key", g_cfg.wallpeek_key);
        f << "wallpeek_distance=" << g_cfg.wallpeek_distance << "\n";
        f << "wallpeek_near_plane=" << g_cfg.wallpeek_near_plane << "\n";
        f << "env_enabled=" << (g_cfg.env_enabled ? 1 : 0) << "\n";
        f << "env_atmo_density=" << g_cfg.env_atmo_density << "\n";
        f << "env_atmo_haze=" << g_cfg.env_atmo_haze << "\n";
        f << "env_atmo_glare=" << g_cfg.env_atmo_glare << "\n";
        f << "env_atmo_decay=" << g_cfg.env_atmo_decay << "\n";
        f << "env_atmo_start=" << g_cfg.env_atmo_start << "\n";
        wvec4("env_atmo_color", g_cfg.env_atmo_color);
        f << "env_sun_size=" << g_cfg.env_sun_size << "\n";
        f << "env_moon_size=" << g_cfg.env_moon_size << "\n";
        f << "env_star_count=" << g_cfg.env_star_count << "\n";
        f << "env_sky_orientation=" << g_cfg.env_sky_orientation << "\n";
        f << "env_water_enabled=" << (g_cfg.env_water_enabled ? 1 : 0) << "\n";
        wvec4("env_water_color", g_cfg.env_water_color);
        f << "env_water_transparency=" << g_cfg.env_water_transparency << "\n";
        f << "env_water_wave_size=" << g_cfg.env_water_wave_size << "\n";
        f << "env_water_wave_speed=" << g_cfg.env_water_wave_speed << "\n";

        // Anti-AFK
        f << "anti_afk_enabled=" << (g_cfg.anti_afk_enabled ? 1 : 0) << "\n";
        f << "anti_afk_interval=" << g_cfg.anti_afk_interval << "\n";
        f << "anti_afk_mode=" << g_cfg.anti_afk_mode << "\n";
        wkey("anti_afk_key", g_cfg.anti_afk_key);

        // Customização do Hub
        f << "cust_enabled=" << (g_cfg.cust_enabled ? 1 : 0) << "\n";
        wvec4("cust_accent", g_cfg.cust_accent);
        wvec4("cust_line", g_cfg.cust_line);
        wvec4("cust_btn", g_cfg.cust_btn);
        wvec4("cust_btn_hov", g_cfg.cust_btn_hov);
        wvec4("cust_text", g_cfg.cust_text);
        wvec4("cust_title", g_cfg.cust_title);
        wvec4("cust_window", g_cfg.cust_window);
        f << "cust_panel_opacity=" << g_cfg.cust_panel_opacity << "\n";

        // Fundo Personalizado
        f << "bg_img_enabled=" << (g_cfg.bg_img_enabled ? 1 : 0) << "\n";
        f << "bg_img_path=" << g_cfg.bg_img_path << "\n";
        f << "bg_img_opacity=" << g_cfg.bg_img_opacity << "\n";
        f << "bg_img_speed=" << g_cfg.bg_img_speed << "\n";
        f << "bg_img_gamma=" << g_cfg.bg_img_gamma << "\n";
        f << "bg_img_bright=" << g_cfg.bg_img_bright << "\n";
        f << "bg_img_tint_x=" << g_cfg.bg_img_tint[0] << "\n";
        f << "bg_img_tint_y=" << g_cfg.bg_img_tint[1] << "\n";
        f << "bg_img_tint_z=" << g_cfg.bg_img_tint[2] << "\n";
        f << "bg_img_scrim=" << g_cfg.bg_img_scrim << "\n";

        // Salvamento Automático
        f << "autosave_enabled=" << (g_cfg.autosave_enabled ? 1 : 0) << "\n";
        f << "autosave_every=" << g_cfg.autosave_every << "\n";

        return true;
    }

    bool FeatureEngine::load_config(const std::string& path)
    {
        std::ifstream f(path);
        if (!f.is_open()) return false;
        std::string line;
        while (std::getline(f, line))
        {
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            const size_t eq = line.find('=');
            if (eq == std::string::npos) continue;
            const std::string k = line.substr(0, eq);
            const std::string v = line.substr(eq + 1);
            auto as_bool = [&]() { return v == "1" || v == "true"; };
            auto as_int = [&](int fallback = 0) -> int {
                try { return std::stoi(v); } catch (...) { return fallback; }
            };
            auto as_float = [&](float fallback = 0.f) -> float {
                try { return std::stof(v); } catch (...) { return fallback; }
            };
            auto as_vec4 = [&]() -> std::optional<ImVec4> {
                try
                {
                    std::stringstream ss(v);
                    std::string item;
                    float vals[4] = { 1.f, 1.f, 1.f, 1.f };
                    int n = 0;
                    while (std::getline(ss, item, ',') && n < 4)
                        vals[n++] = std::stof(item);
                    if (n == 4)
                        return ImVec4{ vals[0], vals[1], vals[2], vals[3] };
                }
                catch (...) {}
                return std::nullopt;
            };
            auto read_vec4_key = [&](const char* prefix, ImVec4& target) {
                if (k == prefix)
                {
                    if (auto parsed = as_vec4())
                        target = *parsed;
                }
                else if (k == std::string(prefix) + "_x") target.x = as_float(target.x);
                else if (k == std::string(prefix) + "_y") target.y = as_float(target.y);
                else if (k == std::string(prefix) + "_z") target.z = as_float(target.z);
                else if (k == std::string(prefix) + "_w") target.w = as_float(target.w);
            };

            // Menu & Stealth / Stream Spoofer
            if (k == "menu_open") g_cfg.menu_open = as_bool();
            if (k == "menu_key_key") g_cfg.menu_key.key = as_int(g_cfg.menu_key.key);
            if (k == "menu_key_ctrl") g_cfg.menu_key.ctrl = as_bool();
            if (k == "menu_key_shift") g_cfg.menu_key.shift = as_bool();
            if (k == "menu_key_alt") g_cfg.menu_key.alt = as_bool();
            if (k == "menu_key_super") g_cfg.menu_key.super = as_bool();
            if (k == "menu_key_mode") g_cfg.menu_key.mode = as_int(g_cfg.menu_key.mode);
            if (k == "panic_key_key") g_cfg.panic_key.key = as_int(g_cfg.panic_key.key);
            if (k == "panic_key_ctrl") g_cfg.panic_key.ctrl = as_bool();
            if (k == "panic_key_shift") g_cfg.panic_key.shift = as_bool();
            if (k == "panic_key_alt") g_cfg.panic_key.alt = as_bool();
            if (k == "panic_key_super") g_cfg.panic_key.super = as_bool();
            if (k == "panic_key_mode") g_cfg.panic_key.mode = as_int(g_cfg.panic_key.mode);
            if (k == "streamproof_mode") g_cfg.streamproof_mode = as_int(g_cfg.streamproof_mode);
            if (k == "hide_from_taskbar") g_cfg.hide_from_taskbar = as_bool();
            if (k == "preview_simulation") g_cfg.preview_simulation = as_bool();
            if (k == "preview_window") g_cfg.preview_window = as_bool();
            if (k == "preview_follow") g_cfg.preview_follow = as_bool();
            if (k == "preview_health") g_cfg.preview_health = as_float(g_cfg.preview_health);
            if (k == "preview_distance") g_cfg.preview_distance = as_float(g_cfg.preview_distance);
            if (k == "auto_attach") g_cfg.auto_attach = as_bool();
            if (k == "match_roblox_window") g_cfg.match_roblox_window = as_bool();
            if (k == "vsync") g_cfg.vsync = as_bool();

            // Watermark / Info HUD
            if (k == "show_watermark") g_cfg.show_watermark = as_bool();
            if (k == "hud_server_info") g_cfg.hud_server_info = as_bool();
            if (k == "hud_local_stats") g_cfg.hud_local_stats = as_bool();
            if (k == "hud_opacity") g_cfg.hud_opacity = as_float(g_cfg.hud_opacity);
            if (k == "hud_x") g_cfg.hud_x = as_float(g_cfg.hud_x);
            if (k == "hud_y") g_cfg.hud_y = as_float(g_cfg.hud_y);
            if (k == "hud_scale") g_cfg.hud_scale = as_float(g_cfg.hud_scale);
            read_vec4_key("hud_color", g_cfg.hud_color);

            // Aimbot
            if (k == "aim_enabled") g_cfg.aim_enabled = as_bool();
            if (k == "aim_key_key") g_cfg.aim_key.key = as_int(g_cfg.aim_key.key);
            if (k == "aim_key_ctrl") g_cfg.aim_key.ctrl = as_bool();
            if (k == "aim_key_shift") g_cfg.aim_key.shift = as_bool();
            if (k == "aim_key_alt") g_cfg.aim_key.alt = as_bool();
            if (k == "aim_key_super") g_cfg.aim_key.super = as_bool();
            if (k == "aim_key_mode") g_cfg.aim_key.mode = as_int(g_cfg.aim_key.mode);
            if (k == "aim_mode") g_cfg.aim_mode = as_int(g_cfg.aim_mode);
            if (k == "aim_bone") g_cfg.aim_bone = as_int(g_cfg.aim_bone);
            if (k == "aim_priority") g_cfg.aim_priority = as_int(g_cfg.aim_priority);
            if (k == "aim_fov") g_cfg.aim_fov = as_float(g_cfg.aim_fov);
            if (k == "aim_smooth") g_cfg.aim_smooth = as_float(g_cfg.aim_smooth);
            if (k == "aim_max_distance") g_cfg.aim_max_distance = as_float(g_cfg.aim_max_distance);
            if (k == "aim_shot_window_ms") g_cfg.aim_shot_window_ms = as_float(g_cfg.aim_shot_window_ms);
            if (k == "aim_team_check") g_cfg.aim_team_check = as_bool();
            if (k == "aim_alive_check") g_cfg.aim_alive_check = as_bool();
            if (k == "aim_prediction") g_cfg.aim_prediction = as_bool();
            if (k == "aim_prediction_scale") g_cfg.aim_prediction_scale = as_float(g_cfg.aim_prediction_scale);
            if (k == "aim_sticky") g_cfg.aim_sticky = as_bool();
            if (k == "aim_draw_fov") g_cfg.aim_draw_fov = as_bool();
            if (k == "aim_draw_target_line") g_cfg.aim_draw_target_line = as_bool();
            read_vec4_key("aim_fov_color", g_cfg.aim_fov_color);

            // Aim Assist
            if (k == "aim_assist_enabled") g_cfg.aim_assist_enabled = as_bool();
            if (k == "aim_assist_key_key") g_cfg.aim_assist_key.key = as_int(g_cfg.aim_assist_key.key);
            if (k == "aim_assist_key_ctrl") g_cfg.aim_assist_key.ctrl = as_bool();
            if (k == "aim_assist_key_shift") g_cfg.aim_assist_key.shift = as_bool();
            if (k == "aim_assist_key_alt") g_cfg.aim_assist_key.alt = as_bool();
            if (k == "aim_assist_key_super") g_cfg.aim_assist_key.super = as_bool();
            if (k == "aim_assist_key_mode") g_cfg.aim_assist_key.mode = as_int(g_cfg.aim_assist_key.mode);
            if (k == "aim_assist_bone") g_cfg.aim_assist_bone = as_int(g_cfg.aim_assist_bone);
            if (k == "aim_assist_fov") g_cfg.aim_assist_fov = as_float(g_cfg.aim_assist_fov);
            if (k == "aim_assist_strength") g_cfg.aim_assist_strength = as_float(g_cfg.aim_assist_strength);
            if (k == "aim_assist_deadzone") g_cfg.aim_assist_deadzone = as_float(g_cfg.aim_assist_deadzone);
            if (k == "aim_assist_max_distance") g_cfg.aim_assist_max_distance = as_float(g_cfg.aim_assist_max_distance);
            if (k == "aim_assist_team_check") g_cfg.aim_assist_team_check = as_bool();
            if (k == "aim_assist_alive_check") g_cfg.aim_assist_alive_check = as_bool();
            if (k == "aim_assist_draw_fov") g_cfg.aim_assist_draw_fov = as_bool();

            // Triggerbot & Crosshair
            if (k == "trigger_enabled") g_cfg.trigger_enabled = as_bool();
            if (k == "trigger_key_key") g_cfg.trigger_key.key = as_int(g_cfg.trigger_key.key);
            if (k == "trigger_key_ctrl") g_cfg.trigger_key.ctrl = as_bool();
            if (k == "trigger_key_shift") g_cfg.trigger_key.shift = as_bool();
            if (k == "trigger_key_alt") g_cfg.trigger_key.alt = as_bool();
            if (k == "trigger_key_super") g_cfg.trigger_key.super = as_bool();
            if (k == "trigger_key_mode") g_cfg.trigger_key.mode = as_int(g_cfg.trigger_key.mode);
            if (k == "trigger_delay_ms") g_cfg.trigger_delay_ms = as_float(g_cfg.trigger_delay_ms);
            if (k == "crosshair_enabled") g_cfg.crosshair_enabled = as_bool();
            if (k == "crosshair_size") g_cfg.crosshair_size = as_float(g_cfg.crosshair_size);
            if (k == "crosshair_gap") g_cfg.crosshair_gap = as_float(g_cfg.crosshair_gap);
            if (k == "crosshair_thickness") g_cfg.crosshair_thickness = as_float(g_cfg.crosshair_thickness);
            if (k == "crosshair_dot") g_cfg.crosshair_dot = as_bool();
            read_vec4_key("crosshair_color", g_cfg.crosshair_color);

            // ESP
            if (k == "esp_enabled") g_cfg.esp_enabled = as_bool();
            if (k == "esp_team_check") g_cfg.esp_team_check = as_bool();
            if (k == "esp_alive_check") g_cfg.esp_alive_check = as_bool();
            if (k == "esp_max_distance") g_cfg.esp_max_distance = as_float(g_cfg.esp_max_distance);
            if (k == "esp_boxes") g_cfg.esp_boxes = as_bool();
            if (k == "esp_box_style") g_cfg.esp_box_style = as_int(g_cfg.esp_box_style);
            if (k == "esp_box_filled") g_cfg.esp_box_filled = as_bool();
            if (k == "esp_box_outline") g_cfg.esp_box_outline = as_bool();
            if (k == "esp_box_thickness") g_cfg.esp_box_thickness = as_float(g_cfg.esp_box_thickness);
            if (k == "esp_box_fill_alpha") g_cfg.esp_box_fill_alpha = as_float(g_cfg.esp_box_fill_alpha);
            read_vec4_key("esp_box_color", g_cfg.esp_box_color);
            read_vec4_key("esp_team_color", g_cfg.esp_team_color);
            read_vec4_key("esp_friend_color", g_cfg.esp_friend_color);
            read_vec4_key("esp_priority_color", g_cfg.esp_priority_color);
            if (k == "esp_skeleton") g_cfg.esp_skeleton = as_bool();
            if (k == "esp_head_circle") g_cfg.esp_head_circle = as_bool();
            if (k == "esp_skeleton_joints") g_cfg.esp_skeleton_joints = as_bool();
            if (k == "esp_skeleton_health_color") g_cfg.esp_skeleton_health_color = as_bool();
            if (k == "esp_skeleton_thickness") g_cfg.esp_skeleton_thickness = as_float(g_cfg.esp_skeleton_thickness);
            read_vec4_key("esp_skeleton_color", g_cfg.esp_skeleton_color);
            if (k == "esp_health_bar") g_cfg.esp_health_bar = as_bool();
            if (k == "esp_health_text") g_cfg.esp_health_text = as_bool();
            if (k == "esp_name") g_cfg.esp_name = as_bool();
            if (k == "esp_display_name") g_cfg.esp_display_name = as_bool();
            if (k == "esp_user_id") g_cfg.esp_user_id = as_bool();
            if (k == "esp_team_tag") g_cfg.esp_team_tag = as_bool();
            if (k == "esp_distance") g_cfg.esp_distance = as_bool();
            if (k == "esp_tool") g_cfg.esp_tool = as_bool();
            if (k == "esp_velocity") g_cfg.esp_velocity = as_bool();
            if (k == "esp_snaplines") g_cfg.esp_snaplines = as_bool();
            if (k == "esp_snapline_origin") g_cfg.esp_snapline_origin = as_int(g_cfg.esp_snapline_origin);
            if (k == "esp_snapline_thickness") g_cfg.esp_snapline_thickness = as_float(g_cfg.esp_snapline_thickness);
            read_vec4_key("esp_snapline_color", g_cfg.esp_snapline_color);

            // 2D Radar
            if (k == "radar_enabled") g_cfg.radar_enabled = as_bool();
            if (k == "radar_shape") g_cfg.radar_shape = as_int(g_cfg.radar_shape);
            if (k == "radar_rotate") g_cfg.radar_rotate = as_bool();
            if (k == "radar_fov_cone") g_cfg.radar_fov_cone = as_bool();
            if (k == "radar_names") g_cfg.radar_names = as_bool();
            if (k == "radar_x") g_cfg.radar_x = as_float(g_cfg.radar_x);
            if (k == "radar_y") g_cfg.radar_y = as_float(g_cfg.radar_y);
            if (k == "radar_radius") g_cfg.radar_radius = as_float(g_cfg.radar_radius);
            if (k == "radar_range") g_cfg.radar_range = as_float(g_cfg.radar_range);
            if (k == "radar_dot_size") g_cfg.radar_dot_size = as_float(g_cfg.radar_dot_size);
            if (k == "radar_opacity") g_cfg.radar_opacity = as_float(g_cfg.radar_opacity);
            read_vec4_key("radar_bg_color", g_cfg.radar_bg_color);
            read_vec4_key("radar_border_color", g_cfg.radar_border_color);
            read_vec4_key("radar_enemy_color", g_cfg.radar_enemy_color);
            read_vec4_key("radar_ally_color", g_cfg.radar_ally_color);

            // World / Lighting
            if (k == "world_fullbright") g_cfg.world_fullbright = as_bool();
            if (k == "world_brightness") g_cfg.world_brightness = as_float(g_cfg.world_brightness);
            if (k == "world_exposure") g_cfg.world_exposure = as_float(g_cfg.world_exposure);
            if (k == "world_no_shadows") g_cfg.world_no_shadows = as_bool();
            if (k == "world_no_fog") g_cfg.world_no_fog = as_bool();
            if (k == "world_no_blur") g_cfg.world_no_blur = as_bool();
            if (k == "world_no_dof") g_cfg.world_no_dof = as_bool();
            if (k == "world_no_bloom") g_cfg.world_no_bloom = as_bool();
            if (k == "world_no_cc") g_cfg.world_no_cc = as_bool();
            if (k == "world_no_sunrays") g_cfg.world_no_sunrays = as_bool();
            if (k == "world_time_override") g_cfg.world_time_override = as_bool();
            if (k == "world_clock_time") g_cfg.world_clock_time = as_float(g_cfg.world_clock_time);
            if (k == "world_time_cycle") g_cfg.world_time_cycle = as_bool();
            if (k == "world_time_cycle_speed") g_cfg.world_time_cycle_speed = as_float(g_cfg.world_time_cycle_speed);
            if (k == "world_custom_lighting") g_cfg.world_custom_lighting = as_bool();
            read_vec4_key("world_ambient", g_cfg.world_ambient);
            read_vec4_key("world_outdoor_ambient", g_cfg.world_outdoor_ambient);
            read_vec4_key("world_fog_color", g_cfg.world_fog_color);
            if (k == "world_geo_latitude") g_cfg.world_geo_latitude = as_float(g_cfg.world_geo_latitude);
            if (k == "world_star_count") g_cfg.world_star_count = as_float(g_cfg.world_star_count);
            if (k == "world_gravity_override") g_cfg.world_gravity_override = as_bool();
            if (k == "world_gravity") g_cfg.world_gravity = as_float(g_cfg.world_gravity);

            // Movement
            if (k == "move_fly") g_cfg.move_fly = as_bool();
            if (k == "move_fly_key_key") g_cfg.move_fly_key.key = as_int(g_cfg.move_fly_key.key);
            if (k == "move_fly_key_ctrl") g_cfg.move_fly_key.ctrl = as_bool();
            if (k == "move_fly_key_shift") g_cfg.move_fly_key.shift = as_bool();
            if (k == "move_fly_key_alt") g_cfg.move_fly_key.alt = as_bool();
            if (k == "move_fly_key_super") g_cfg.move_fly_key.super = as_bool();
            if (k == "move_fly_key_mode") g_cfg.move_fly_key.mode = as_int(g_cfg.move_fly_key.mode);
            if (k == "move_fly_mode") g_cfg.move_fly_mode = as_int(g_cfg.move_fly_mode);
            if (k == "move_fly_speed") g_cfg.move_fly_speed = as_float(g_cfg.move_fly_speed);
            if (k == "move_walkspeed_enabled") g_cfg.move_walkspeed_enabled = as_bool();
            if (k == "move_walkspeed") g_cfg.move_walkspeed = as_float(g_cfg.move_walkspeed);
            if (k == "move_jumppower_enabled") g_cfg.move_jumppower_enabled = as_bool();
            if (k == "move_jumppower") g_cfg.move_jumppower = as_float(g_cfg.move_jumppower);
            if (k == "move_noclip") g_cfg.move_noclip = as_bool();
            if (k == "move_inf_jump") g_cfg.move_inf_jump = as_bool();
            if (k == "move_bunny_hop") g_cfg.move_bunny_hop = as_bool();
            if (k == "move_bunny_hop_key_key") g_cfg.move_bunny_hop_key.key = as_int(g_cfg.move_bunny_hop_key.key);
            if (k == "move_bunny_hop_key_ctrl") g_cfg.move_bunny_hop_key.ctrl = as_bool();
            if (k == "move_bunny_hop_key_shift") g_cfg.move_bunny_hop_key.shift = as_bool();
            if (k == "move_bunny_hop_key_alt") g_cfg.move_bunny_hop_key.alt = as_bool();
            if (k == "move_bunny_hop_key_super") g_cfg.move_bunny_hop_key.super = as_bool();
            if (k == "move_bunny_hop_key_mode") g_cfg.move_bunny_hop_key.mode = as_int(g_cfg.move_bunny_hop_key.mode);
            if (k == "move_bunny_hop_interval") g_cfg.move_bunny_hop_interval = as_float(g_cfg.move_bunny_hop_interval);
            if (k == "move_spinbot") g_cfg.move_spinbot = as_bool();
            if (k == "move_spin_speed") g_cfg.move_spin_speed = as_float(g_cfg.move_spin_speed);
            if (k == "move_click_tp") g_cfg.move_click_tp = as_bool();
            if (k == "move_click_tp_key_key") g_cfg.move_click_tp_key.key = as_int(g_cfg.move_click_tp_key.key);
            if (k == "move_click_tp_key_ctrl") g_cfg.move_click_tp_key.ctrl = as_bool();
            if (k == "move_click_tp_key_shift") g_cfg.move_click_tp_key.shift = as_bool();
            if (k == "move_click_tp_key_alt") g_cfg.move_click_tp_key.alt = as_bool();
            if (k == "move_click_tp_key_super") g_cfg.move_click_tp_key.super = as_bool();
            if (k == "move_click_tp_key_mode") g_cfg.move_click_tp_key.mode = as_int(g_cfg.move_click_tp_key.mode);

            // Camera
            if (k == "cam_fov_enabled") g_cfg.cam_fov_enabled = as_bool();
            if (k == "cam_fov") g_cfg.cam_fov = as_float(g_cfg.cam_fov);
            if (k == "cam_zoom_unlock") g_cfg.cam_zoom_unlock = as_bool();
            if (k == "cam_min_zoom") g_cfg.cam_min_zoom = as_float(g_cfg.cam_min_zoom);
            if (k == "cam_max_zoom") g_cfg.cam_max_zoom = as_float(g_cfg.cam_max_zoom);
            if (k == "cam_offset_enabled") g_cfg.cam_offset_enabled = as_bool();
            if (k == "cam_offset_x") g_cfg.cam_offset_x = as_float(g_cfg.cam_offset_x);
            if (k == "cam_offset_y") g_cfg.cam_offset_y = as_float(g_cfg.cam_offset_y);
            if (k == "cam_offset_z") g_cfg.cam_offset_z = as_float(g_cfg.cam_offset_z);
            if (k == "cam_mode") g_cfg.cam_mode = as_int(g_cfg.cam_mode);
            if (k == "cam_mode_override") g_cfg.cam_mode_override = as_bool();
            if (k == "fps_unlock_enabled") g_cfg.fps_unlock_enabled = as_bool();
            if (k == "fps_cap") g_cfg.fps_cap = as_float(g_cfg.fps_cap);
            if (k == "freecam_enabled") g_cfg.freecam_enabled = as_bool();
            if (k == "freecam_key_key") g_cfg.freecam_key.key = as_int(g_cfg.freecam_key.key);
            if (k == "freecam_key_mode") g_cfg.freecam_key.mode = as_int(g_cfg.freecam_key.mode);
            if (k == "freecam_speed") g_cfg.freecam_speed = as_float(g_cfg.freecam_speed);
            if (k == "wallpeek_enabled") g_cfg.wallpeek_enabled = as_bool();
            if (k == "wallpeek_key_key") g_cfg.wallpeek_key.key = as_int(g_cfg.wallpeek_key.key);
            if (k == "wallpeek_key_mode") g_cfg.wallpeek_key.mode = as_int(g_cfg.wallpeek_key.mode);
            if (k == "wallpeek_distance") g_cfg.wallpeek_distance = as_float(g_cfg.wallpeek_distance);
            if (k == "wallpeek_near_plane") g_cfg.wallpeek_near_plane = as_float(g_cfg.wallpeek_near_plane);
            if (k == "env_enabled") g_cfg.env_enabled = as_bool();
            if (k == "env_atmo_density") g_cfg.env_atmo_density = as_float(g_cfg.env_atmo_density);
            if (k == "env_atmo_haze") g_cfg.env_atmo_haze = as_float(g_cfg.env_atmo_haze);
            if (k == "env_atmo_glare") g_cfg.env_atmo_glare = as_float(g_cfg.env_atmo_glare);
            if (k == "env_atmo_decay") g_cfg.env_atmo_decay = as_float(g_cfg.env_atmo_decay);
            if (k == "env_atmo_start") g_cfg.env_atmo_start = as_float(g_cfg.env_atmo_start);
            read_vec4_key("env_atmo_color", g_cfg.env_atmo_color);
            if (k == "env_sun_size") g_cfg.env_sun_size = as_float(g_cfg.env_sun_size);
            if (k == "env_moon_size") g_cfg.env_moon_size = as_float(g_cfg.env_moon_size);
            if (k == "env_star_count") g_cfg.env_star_count = as_float(g_cfg.env_star_count);
            if (k == "env_sky_orientation") g_cfg.env_sky_orientation = as_float(g_cfg.env_sky_orientation);
            if (k == "env_water_enabled") g_cfg.env_water_enabled = as_bool();
            read_vec4_key("env_water_color", g_cfg.env_water_color);
            if (k == "env_water_transparency") g_cfg.env_water_transparency = as_float(g_cfg.env_water_transparency);
            if (k == "env_water_wave_size") g_cfg.env_water_wave_size = as_float(g_cfg.env_water_wave_size);
            if (k == "env_water_wave_speed") g_cfg.env_water_wave_speed = as_float(g_cfg.env_water_wave_speed);

            // Anti-AFK
            if (k == "anti_afk_enabled") g_cfg.anti_afk_enabled = as_bool();
            if (k == "anti_afk_interval") g_cfg.anti_afk_interval = as_float(g_cfg.anti_afk_interval);
            if (k == "anti_afk_mode") g_cfg.anti_afk_mode = as_int(g_cfg.anti_afk_mode);
            if (k == "anti_afk_key_key") g_cfg.anti_afk_key.key = as_int(g_cfg.anti_afk_key.key);
            if (k == "anti_afk_key_ctrl") g_cfg.anti_afk_key.ctrl = as_bool();
            if (k == "anti_afk_key_shift") g_cfg.anti_afk_key.shift = as_bool();
            if (k == "anti_afk_key_alt") g_cfg.anti_afk_key.alt = as_bool();
            if (k == "anti_afk_key_super") g_cfg.anti_afk_key.super = as_bool();
            if (k == "anti_afk_key_mode") g_cfg.anti_afk_key.mode = as_int(g_cfg.anti_afk_key.mode);

            // Customização do Hub
            if (k == "cust_enabled") g_cfg.cust_enabled = as_bool();
            read_vec4_key("cust_accent", g_cfg.cust_accent);
            read_vec4_key("cust_line", g_cfg.cust_line);
            read_vec4_key("cust_btn", g_cfg.cust_btn);
            read_vec4_key("cust_btn_hov", g_cfg.cust_btn_hov);
            read_vec4_key("cust_text", g_cfg.cust_text);
            read_vec4_key("cust_title", g_cfg.cust_title);
            read_vec4_key("cust_window", g_cfg.cust_window);
            if (k == "cust_panel_opacity") g_cfg.cust_panel_opacity = as_float(g_cfg.cust_panel_opacity);

            // Fundo Personalizado
            if (k == "bg_img_enabled") g_cfg.bg_img_enabled = as_bool();
            if (k == "bg_img_path") { strncpy_s(g_cfg.bg_img_path, sizeof(g_cfg.bg_img_path), v.c_str(), _TRUNCATE); }
            if (k == "bg_img_opacity") g_cfg.bg_img_opacity = as_float(g_cfg.bg_img_opacity);
            if (k == "bg_img_speed") g_cfg.bg_img_speed = as_float(g_cfg.bg_img_speed);
            if (k == "bg_img_gamma") g_cfg.bg_img_gamma = as_float(g_cfg.bg_img_gamma);
            if (k == "bg_img_bright") g_cfg.bg_img_bright = as_float(g_cfg.bg_img_bright);
            if (k == "bg_img_tint_x") g_cfg.bg_img_tint[0] = as_float(g_cfg.bg_img_tint[0]);
            if (k == "bg_img_tint_y") g_cfg.bg_img_tint[1] = as_float(g_cfg.bg_img_tint[1]);
            if (k == "bg_img_tint_z") g_cfg.bg_img_tint[2] = as_float(g_cfg.bg_img_tint[2]);
            if (k == "bg_img_scrim") g_cfg.bg_img_scrim = as_float(g_cfg.bg_img_scrim);

            // Salvamento Automático
            if (k == "autosave_enabled") g_cfg.autosave_enabled = as_bool();
            if (k == "autosave_every") g_cfg.autosave_every = as_float(g_cfg.autosave_every);
        }
        last_affinity_mode = -1; // Force re-apply streamproof
        return true;
    }

    // ===================== PROFILE / PRESET SYSTEM =====================

    bool FeatureEngine::save_profile(const std::string& name) {
        if (name.empty()) return false;
        std::string path = "VD_Profile_" + name + ".cfg";
        if (!save_config(path)) return false;

        // Atualiza índice de perfis
        std::vector<std::string> profiles = profile_names;
        bool found = false;
        for (const auto& p : profiles) {
            if (p == name) { found = true; break; }
        }
        if (!found) profiles.push_back(name);

        std::ofstream idx("VD_Profiles_index.cfg");
        if (!idx.is_open()) return false;
        for (const auto& p : profiles) idx << p << "\n";
        idx.close();

        profile_names = profiles;
        active_profile = name;
        return true;
    }

    bool FeatureEngine::load_profile(const std::string& name) {
        if (name.empty()) return false;
        std::string path = "VD_Profile_" + name + ".cfg";
        if (!load_config(path)) return false;
        active_profile = name;
        return true;
    }

    bool FeatureEngine::delete_profile(const std::string& name) {
        if (name == "Default") return false; // Não permite excluir o Default
        std::string path = "VD_Profile_" + name + ".cfg";
        if (std::remove(path.c_str()) != 0) return false;

        std::vector<std::string> profiles;
        for (const auto& p : profile_names) {
            if (p != name) profiles.push_back(p);
        }

        std::ofstream idx("VD_Profiles_index.cfg");
        if (!idx.is_open()) return false;
        for (const auto& p : profiles) idx << p << "\n";
        idx.close();

        profile_names = profiles;
        if (active_profile == name) {
            active_profile = profiles.empty() ? "Default" : profiles[0];
            load_profile(active_profile);
        }
        return true;
    }

    bool FeatureEngine::refresh_profiles() {
        profile_names.clear();
        std::ifstream idx("VD_Profiles_index.cfg");
        if (!idx.is_open()) return false;
        std::string line;
        while (std::getline(idx, line)) {
            if (!line.empty()) profile_names.push_back(line);
        }
        idx.close();
        return true;
    }
}
