#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include "sdk.hpp"
#include "../framework/headers/widgets.h"
#include <unordered_set>
#include <vector>
#include <string>
#include <thread>
#include <atomic>
#include <mutex>

namespace rbx
{
    struct Waypoint
    {
        std::string name;
        Vec3 pos;
    };

    struct CheatConfig
    {
        // Menu & Stealth / Stream Spoofer
        bool menu_open = true; // start visible so the user sees the overlay on first launch
        keybind_t menu_key{ ImGuiKey_Insert, false, false, false, false, keybind_mode_toggle };
        keybind_t panic_key{ ImGuiKey_End, false, false, false, false, keybind_mode_toggle };
        int streamproof_mode = 1; // 0 = Off, 1 = Exclude From Capture (OBS/Discord invisible), 2 = Blackout Monitor
        bool hide_from_taskbar = false;
        bool preview_simulation = false; // Shows simulated entities when Roblox is not attached
        bool auto_attach = false;
        bool match_roblox_window = false;
        bool vsync = false;

        // ESP Preview window (standalone, opened from the hub)
        bool  preview_window = false;  // window visible
        bool  preview_follow = false;   // mirror the player selected in the Players tab
        float preview_health = 82.f;   // sandbox health when nothing is selected
        float preview_distance = 42.f;

        // Watermark / Info HUD
        bool show_watermark = false;
        bool hud_server_info = false;
        bool hud_local_stats = false;
        float hud_opacity = 85.f;

        // HUD customization (movable overlay stats)
        float hud_x = 16.f;
        float hud_y = 16.f;
        float hud_scale = 100.f;
        ImVec4 hud_color{ 1.0f, 0.45f, 0.75f, 1.0f }; // pink default

        // Aimbot
        bool aim_enabled = false;
        keybind_t aim_key{ ImGuiKey_MouseRight, false, false, false, false, keybind_mode_hold };
        int aim_mode = 0; // 0 = Mouse SendInput, 1 = Camera CFrame (segue o alvo), 2 = Camera CFrame em janela de tiro
        int aim_bone = 0; // 0 = Head, 1 = UpperTorso, 2 = RootPart, 3 = Closest Bone
        int aim_priority = 0; // 0 = Crosshair FOV, 1 = Distance, 2 = Lowest HP
        float aim_fov = 140.f;
        float aim_smooth = 4.5f;
        float aim_max_distance = 500.f;
        float aim_shot_window_ms = 70.f; // modo 2: quanto tempo a camera fica no alvo antes de voltar
        bool aim_team_check = false;
        bool aim_alive_check = false;
        bool aim_prediction = false;
        float aim_prediction_scale = 0.12f;
        bool aim_sticky = false;
        bool aim_draw_fov = false;
        bool aim_draw_target_line = false;
        ImVec4 aim_fov_color{ 0.69f, 0.71f, 1.0f, 0.85f };

        // Aim Assist (mouse-magnet helper, independent of the Aimbot engine)
        bool aim_assist_enabled = false;
        keybind_t aim_assist_key{ ImGuiKey_None, false, false, false, false, keybind_mode_toggle }; // unbound = always on; once bound, toggles
        int aim_assist_bone = 1; // 0 = Head, 1 = UpperTorso, 2 = RootPart, 3 = Closest Bone
        float aim_assist_fov = 90.f;
        float aim_assist_strength = 4.f; // percent of the remaining error corrected per 60 Hz frame
        float aim_assist_deadzone = 3.f;
        float aim_assist_max_distance = 250.f;
        bool aim_assist_team_check = false;
        bool aim_assist_alive_check = false;
        bool aim_assist_draw_fov = false;

        // Triggerbot & Crosshair
        bool trigger_enabled = false;
        keybind_t trigger_key{ ImGuiKey_MouseX1, false, false, false, false, keybind_mode_hold };
        float trigger_delay_ms = 35.f;
        bool crosshair_enabled = false;
        float crosshair_size = 7.f;
        float crosshair_gap = 3.f;
        float crosshair_thickness = 1.5f;
        bool crosshair_dot = false;
        ImVec4 crosshair_color{ 0.45f, 0.92f, 0.72f, 1.0f };

        // ESP
        bool esp_enabled = false;
        bool esp_team_check = false;
        bool esp_alive_check = false;
        float esp_max_distance = 750.f;

        bool esp_boxes = false;
        int esp_box_style = 1; // 0 = Full, 1 = Corner, 2 = 3D OBB
        bool esp_box_filled = false;
        bool esp_box_outline = false;
        float esp_box_thickness = 1.5f;
        float esp_box_fill_alpha = 20.f;
        ImVec4 esp_box_color{ 0.69f, 0.71f, 1.0f, 1.0f };
        ImVec4 esp_team_color{ 0.37f, 0.82f, 0.72f, 1.0f };
        ImVec4 esp_friend_color{ 0.35f, 0.90f, 0.50f, 1.0f };
        ImVec4 esp_priority_color{ 1.0f, 0.32f, 0.38f, 1.0f };

        bool esp_skeleton = false;
        bool esp_head_circle = false;
        bool esp_skeleton_joints = false;
        bool esp_skeleton_health_color = false;
        float esp_skeleton_thickness = 1.4f;
        ImVec4 esp_skeleton_color{ 0.94f, 0.94f, 1.0f, 0.92f };

        bool esp_health_bar = false;
        bool esp_health_text = false;
        bool esp_name = false;
        bool esp_display_name = false;
        bool esp_user_id = false;
        bool esp_team_tag = false;
        bool esp_distance = false;
        bool esp_tool = false;
        bool esp_velocity = false;
        bool esp_snaplines = false;
        int esp_snapline_origin = 0; // 0 = Bottom, 1 = Center, 2 = Top
        float esp_snapline_thickness = 1.2f;
        ImVec4 esp_snapline_color{ 1.0f, 1.0f, 1.0f, 0.65f };

        // 2D Radar
        bool radar_enabled = false;
        int radar_shape = 0; // 0 = Circle, 1 = Square
        bool radar_rotate = false;
        bool radar_fov_cone = false;
        bool radar_names = false;
        float radar_x = 24.f;
        float radar_y = 92.f;
        float radar_radius = 95.f;
        float radar_range = 160.f;
        float radar_dot_size = 4.5f;
        float radar_opacity = 82.f;
        ImVec4 radar_bg_color{ 0.08f, 0.08f, 0.11f, 0.85f };
        ImVec4 radar_border_color{ 0.69f, 0.71f, 1.0f, 0.85f };
        ImVec4 radar_enemy_color{ 1.0f, 0.35f, 0.38f, 1.0f };
        ImVec4 radar_ally_color{ 0.37f, 0.82f, 0.72f, 1.0f };

        // World / Lighting
        bool world_fullbright = false;
        float world_brightness = 3.0f;
        float world_exposure = 0.25f;
        bool world_no_shadows = false;

        bool world_no_fog = false;
        bool world_no_blur = false;
        bool world_no_dof = false;
        bool world_no_bloom = false;
        bool world_no_cc = false;
        bool world_no_sunrays = false;

        bool world_time_override = false;
        float world_clock_time = 12.0f;
        bool world_time_cycle = false;
        float world_time_cycle_speed = 1.5f;

        bool world_custom_lighting = false;
        ImVec4 world_ambient{ 0.65f, 0.68f, 0.85f, 1.0f };
        ImVec4 world_outdoor_ambient{ 0.75f, 0.78f, 0.90f, 1.0f };
        ImVec4 world_fog_color{ 0.60f, 0.65f, 0.80f, 1.0f };
        float world_geo_latitude = 41.73f;
        float world_star_count = 3000.f;

        bool world_gravity_override = false;
        float world_gravity = 196.2f;

        // Movement
        bool move_fly = false;
        keybind_t move_fly_key{ ImGuiKey_F, false, false, false, false, keybind_mode_toggle };
        int move_fly_mode = 0; // 0 = Velocity Fly, 1 = CFrame/Position Fly
        float move_fly_speed = 65.f;

        bool move_walkspeed_enabled = false;
        float move_walkspeed = 32.f;
        bool move_jumppower_enabled = false;
        float move_jumppower = 80.f;
        bool move_noclip = false;
        bool move_inf_jump = false;
        bool move_bunny_hop = false;
        keybind_t move_bunny_hop_key{ ImGuiKey_None, false, false, false, false, keybind_mode_toggle };
        float move_bunny_hop_interval = 0.05f; // seconds between hops (0 = every grounded frame)
        bool move_spinbot = false;
        float move_spin_speed = 12.f;
        bool move_click_tp = false;
        keybind_t move_click_tp_key{ ImGuiKey_T, false, false, false, false, keybind_mode_hold };

        // Anti-AFK (idle input pulse; Roblox must be foreground and the system idle timer drives it)
        bool anti_afk_enabled = false;
        float anti_afk_interval = 60.f; // seconds of system-wide idle before each pulse
        int anti_afk_mode = 0; // 0 = Mouse Jiggle, 1 = Key Tap, 2 = Both
        keybind_t anti_afk_key{ ImGuiKey_RightShift, false, false, false, false, keybind_mode_hold };

        // Camera
        bool cam_fov_enabled = false;
        float cam_fov = 90.f;
        bool cam_zoom_unlock = false;
        float cam_min_zoom = 0.f;
        float cam_max_zoom = 1000.f;
        bool cam_offset_enabled = false;
        float cam_offset_x = 0.f;
        float cam_offset_y = 0.f;
        float cam_offset_z = 0.f;
        int cam_mode = 0; // 0 = Classic, 1 = LockFirstPerson, 2 = Orbital
        bool cam_mode_override = false;
        bool fps_unlock_enabled = false;
        float fps_cap = 240.f;

        // Camera takeover: freecam e wallpeek (precisam de Camera.CFrame resolvido)
        bool freecam_enabled = false;
        keybind_t freecam_key{ ImGuiKey_V, false, false, false, false, keybind_mode_toggle };
        float freecam_speed = 40.f;

        bool wallpeek_enabled = false;
        keybind_t wallpeek_key{ ImGuiKey_C, false, false, false, false, keybind_mode_hold };
        float wallpeek_distance = 6.f;
        float wallpeek_near_plane = 0.01f;

        // Sky / Atmosphere / Terrain
        bool env_enabled = false;
        float env_atmo_density = 0.30f;
        float env_atmo_haze = 0.f;
        float env_atmo_glare = 0.20f;
        float env_atmo_decay = 0.35f;
        float env_atmo_start = 0.f;
        bool env_global_shadows = false;
        ImVec4 env_atmo_color{ 0.75f, 0.80f, 0.92f, 1.f };
        float env_sun_size = 11.f;
        float env_moon_size = 11.f;
        float env_star_count = 3000.f;
        float env_sky_orientation = 0.f;
        bool env_water_enabled = false;
        ImVec4 env_water_color{ 0.15f, 0.42f, 0.60f, 1.f };
        float env_water_transparency = 0.15f;
        float env_water_wave_size = 0.10f;
        float env_water_wave_speed = 8.f;

        // ============ CUSTOMIZAÃ‡ÃƒO DO HUB ============
        bool cust_enabled = false;
        ImVec4 cust_accent{ 1.00f, 0.45f, 0.75f, 1.00f };
        ImVec4 cust_line{ 0.69f, 0.71f, 1.00f, 1.00f };
        ImVec4 cust_btn{ 0.18f, 0.18f, 0.22f, 1.00f };
        ImVec4 cust_btn_hov{ 0.28f, 0.28f, 0.32f, 1.00f };
        ImVec4 cust_text{ 0.92f, 0.92f, 0.97f, 1.00f };
        ImVec4 cust_title{ 1.00f, 0.50f, 0.80f, 1.00f };
        ImVec4 cust_window{ 0.08f, 0.08f, 0.10f, 0.95f };
        float cust_panel_opacity = 100.f; // Opacidade do fundo das opÃ§Ãµes do hub (%)

        // ============ FUNDO PERSONALIZADO (IMG / GIF) ============
        bool bg_img_enabled = false;
        char bg_img_path[512] = "";
        float bg_img_opacity = 50.f;
        float bg_img_speed = 1.0f;
        float bg_img_gamma = 1.0f;
        float bg_img_bright = 1.0f;
        float bg_img_tint[3] = { 1.f, 1.f, 1.f }; // multiplicador da imagem (branco = sem tingir)
        float bg_img_scrim = 35.f;                // escurecimento por cima, mantem a UI legivel
        bool bg_img_pick_requested = false; // pede seletor de arquivo no loop principal

        // ============ SALVAMENTO AUTOMÃTICO ============
        bool autosave_enabled = false;
        float autosave_every = 30.0f;
        float autosave_accum = 0.0f;
    };

    class FeatureEngine
    {
    public:
        void start_lock_thread_();
        void stop_lock_thread_();
        void tick(float dt, float total_time, HWND overlay_hwnd);
        void render_overlay(ImDrawList* draw_list);
        void draw_customize_tab();
        void apply_window_stealth(HWND hwnd);

        // Player Explorer state
        std::unordered_set<std::string> whitelist_names;
        std::unordered_set<std::string> priority_names;
        std::vector<Waypoint> waypoints;
        std::string spectating_player_name;

        bool is_whitelisted(const std::string& name) const { return whitelist_names.count(name) > 0; }
        bool is_priority(const std::string& name) const { return priority_names.count(name) > 0; }
        void toggle_whitelist(const std::string& name);
        void toggle_priority(const std::string& name);

        void add_waypoint(const std::string& name, const Vec3& pos);
        bool save_config(const std::string& path) const;
        bool load_config(const std::string& path);

        // Profile / Preset system
        std::string active_profile = "Default";
        std::vector<std::string> profile_names;

        bool save_profile(const std::string& name);
        bool load_profile(const std::string& name);
        bool delete_profile(const std::string& name);
        bool refresh_profiles();

        // Runtime diagnostics
        bool streamproof_ok = false;
        DWORD streamproof_err = 0;
        int last_affinity_mode = -1;
        bool last_taskbar_hidden = false;
        bool last_transparent_state = false;
        std::string current_aim_target;
        int visible_esp_count = 0;
        bool panic_triggered = false;
        float anti_afk_idle = 0.f;
        int anti_afk_pulses = 0;

    private:
        void tick_aimbot(const WorldSnapshot& snap, float dt);
        void tick_aim_assist(const WorldSnapshot& snap, float dt);
        void tick_anti_afk(const WorldSnapshot& snap, float total_time);
        void tick_triggerbot(const WorldSnapshot& snap, float dt);
        void tick_movement(const WorldSnapshot& snap, float dt, float total_time);
        void tick_world(const WorldSnapshot& snap, float dt);
        void tick_camera(const WorldSnapshot& snap, float dt);
        void tick_environment(const WorldSnapshot& snap);
        void lock_thread_main_();

        void draw_esp(ImDrawList* dl, const WorldSnapshot& snap);
        void draw_radar(ImDrawList* dl, const WorldSnapshot& snap);
        void draw_aim_visuals(ImDrawList* dl, const WorldSnapshot& snap);
        void draw_crosshair(ImDrawList* dl, const WorldSnapshot& snap);
        void draw_watermark(ImDrawList* dl, const WorldSnapshot& snap);

        std::string sticky_target_name_;
        Vec2 current_target_screen_{};
        bool has_aim_target_ = false;
        Vec2 aim_assist_accum_{};
        Vec2 current_assist_screen_{};
        std::string assist_sticky_name_;
        bool aim_assist_has_target_ = false;
        int anti_afk_pending_ = 0; // 0 = none, 1 = mouse return pending, 2 = key up pending
        float anti_afk_return_at_ = 0.f;
        int anti_afk_key_vk_ = 0;
        float trigger_timer_ = 0.f;
        bool inf_jump_prev_space_ = false;
        float bunny_hop_next_time_ = 0.f;
        bool click_tp_prev_ = false;
        Vec3 fly_anchor_pos_{};
        bool fly_has_anchor_ = false;
        WorldSnapshot cached_snap_{};
        bool has_cached_snap_ = false;
        float world_write_accum_ = 1.f;
        float camera_write_accum_ = 1.f;

        std::atomic<bool> lock_thread_running_{ false };
        std::atomic<bool> lock_thread_stop_{ false };
        std::thread lock_thread_;
        std::mutex lock_mutex_;
        bool lock_fov_active_ = false;
        float lock_fov_desired_ = 70.f;
    };

    inline CheatConfig g_cfg;
    inline FeatureEngine g_features;

    // Shared helper to check custom keybinds outside gui.cpp
    int imgui_key_to_vk(ImGuiKey key);
    bool is_keybind_active(const keybind_t& bind, bool& prev_down_state);
}

