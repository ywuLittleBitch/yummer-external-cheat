#pragma once
#include "math.hpp"
#include <cstdint>
#include <string>
#include <vector>
#include <array>
#include <mutex>
#include <unordered_map>

namespace rbx
{
    enum BoneId : int
    {
        Bone_Head = 0,
        Bone_UpperTorso,
        Bone_LowerTorso,
        Bone_LeftUpperArm,
        Bone_LeftLowerArm,
        Bone_LeftHand,
        Bone_RightUpperArm,
        Bone_RightLowerArm,
        Bone_RightHand,
        Bone_LeftUpperLeg,
        Bone_LeftLowerLeg,
        Bone_LeftFoot,
        Bone_RightUpperLeg,
        Bone_RightLowerLeg,
        Bone_RightFoot,
        Bone_Count
    };

    struct BoneSample
    {
        Vec3 world_pos{};
        bool valid = false;
    };

    struct PlayerData
    {
        uintptr_t instance = 0;
        uintptr_t character = 0;
        uintptr_t humanoid = 0;
        uintptr_t root_part = 0;
        uintptr_t root_primitive = 0;
        uintptr_t head_part = 0;
        uintptr_t head_primitive = 0;
        uintptr_t team_ptr = 0;

        std::string name;
        std::string display_name;
        std::string team_name;
        std::string current_tool;
        ImVec4 team_color{ 0.69f, 0.71f, 1.0f, 1.0f };

        int64_t user_id = 0;
        int32_t account_age = 0;
        int32_t rig_type = 0; // 0 = R6, 1 = R15
        bool is_local = false;
        bool is_simulated = false;

        float health = 100.f;
        float max_health = 100.f;
        float walkspeed = 16.f;
        float jump_power = 50.f;

        Vec3 root_pos{};
        Vec3 head_pos{};
        Vec3 velocity{};
        Vec3 root_size{ 2.f, 5.f, 1.f };
        Mat3 root_rot{};
        float distance_to_local = 0.f;

        std::array<BoneSample, Bone_Count> bones{};
        std::vector<uintptr_t> char_primitives;
    };

    struct WorldSnapshot
    {
        bool valid = false;
        bool preview_mode = false;
        uintptr_t visual_engine = 0;
        uintptr_t data_model = 0;
        uintptr_t workspace = 0;
        uintptr_t players_service = 0;
        uintptr_t lighting = 0;
        uintptr_t camera = 0;
        uintptr_t world = 0;
        uintptr_t task_scheduler = 0;
        uintptr_t local_player = 0;

        // Lighting child instances
        uintptr_t atmosphere = 0;
        uintptr_t sky = 0;
        std::vector<uintptr_t> bloom_effects;
        std::vector<uintptr_t> blur_effects;
        std::vector<uintptr_t> color_correction_effects;
        std::vector<uintptr_t> dof_effects;
        std::vector<uintptr_t> sunrays_effects;

        // Server / DataModel metadata
        std::string job_id;
        std::string server_ip;
        int32_t place_version = 0;
        bool game_loaded = false;
        double distributed_time = 0.0;
        float gravity = 196.2f;
        float camera_fov = 70.f;
        float clock_time = 14.f;
        float max_fps = 60.f;

        Mat4 view_matrix{};
        Vec2 dimensions{ 1920.f, 1080.f };
        Vec3 camera_pos{};
        Vec3 camera_right{ 1.f, 0.f, 0.f };
        Vec3 camera_up{ 0.f, 1.f, 0.f };
        Vec3 camera_forward{ 0.f, 0.f, -1.f };

        PlayerData local;
        std::vector<PlayerData> players;
    };

    class Sdk
    {
    public:
        void update(bool preview_if_disconnected, float time_sec);
        WorldSnapshot snapshot() const;

        // Instance helpers
        std::string get_instance_name(uintptr_t inst) const;
        std::string get_instance_class(uintptr_t inst) const;
        std::vector<uintptr_t> get_children(uintptr_t inst) const;
        uintptr_t find_first_child(uintptr_t parent, const std::string& name) const;
        uintptr_t find_first_child_of_class(uintptr_t parent, const std::string& class_name) const;
        uintptr_t find_descendant_named(uintptr_t root, const std::string& name, int max_depth) const;

        // Write helpers for features
        bool set_walkspeed(float val);
        bool set_jumppower(float val);
        bool set_gravity(float val);
        bool set_clock_time(float val);
        bool set_camera_fov(float fov);
        bool set_camera_offset(const Vec3& offset);
        bool set_camera_zoom(float min_zoom, float max_zoom);
        bool set_camera_mode(int mode);
        bool set_camera_subject(uintptr_t subject);

        // ---- Camera override (silent aim / freecam / wallpeek) ------------------
        // Camera.CFrame = rot 3x3 row-major em Camera_CFrame, posicao em Camera_CFrame+36.
        // Escreve os 48 bytes numa tacada para nao deixar frame com rotacao nova e posicao velha.
        bool read_camera_cframe(Vec3& eye, Vec3& forward) const;
        bool write_camera_cframe(const Vec3& eye, const Vec3& forward);
        bool set_camera_type(int type);          // 0..7, Roblox CameraType; 6 = Scriptable
        bool get_camera_type(int& type) const;
        bool set_near_plane(float value);        // Camera.NearPlaneZ
        bool get_near_plane(float& value) const;

        // ---- Environment (Sky / Atmosphere / Terrain) --------------------------
        bool set_atmosphere(float density, float haze, float glare, float decay,
                            float start_distance, const Color3& color);
        bool set_sky(float sun_size, float moon_size, int star_count, float orientation,
                     bool celestial_bodies);
        bool set_terrain_water(bool enabled, const Color3& color, float transparency,
                               float wave_size, float wave_speed);
        bool read_terrain_water(float& transparency, float& wave_size, float& wave_speed,
                                Color3& color) const;
        bool set_max_fps(float fps);
        bool teleport_local_to(const Vec3& pos);
        bool set_local_velocity(const Vec3& vel);
        bool set_local_rotation(const Mat3& rot);
        bool set_local_noclip(bool enabled);

        // Lighting / Fullbright / No Fog state management
        bool apply_fullbright(bool enabled, float brightness, float exposure, bool no_shadows);
        bool apply_no_fog(bool enabled);
        bool apply_postfx_disable(bool no_blur, bool no_dof, bool no_bloom, bool no_cc, bool no_sunrays);
        bool apply_custom_lighting(bool enabled, const Color3& ambient, const Color3& outdoor, const Color3& fog_color, float lat, int star_count);

    private:
        void update_live();
        void update_preview(float time_sec);
        void hydrate_character(PlayerData& p) const;
        void cache_original_lighting(const WorldSnapshot& snap);
        void restore_original_lighting(const WorldSnapshot& snap);
        void reset_caches();

        struct CachedCharParts
        {
            uintptr_t humanoid = 0;
            uintptr_t root_part = 0;
            uintptr_t root_primitive = 0;
            uintptr_t head_part = 0;
            uintptr_t head_primitive = 0;
            int32_t rig_type = 0;
            std::string current_tool;
            std::array<uintptr_t, Bone_Count> bone_primitives{};
            std::vector<uintptr_t> char_primitives;
            double last_char_scan_sec = -10.0;
        };

        struct CachedPlayerEntry
        {
            uintptr_t character = 0;
            uintptr_t team_ptr = 0;
            std::string name;
            std::string display_name;
            std::string team_name;
            ImVec4 team_color{ 0.69f, 0.71f, 1.0f, 1.0f };
            int64_t user_id = 0;
            int32_t account_age = 0;
            bool meta_loaded = false;
            double last_ws_search_sec = -10.0;
            CachedCharParts parts;
        };

        struct CachedOrphanEntry
        {
            uintptr_t model = 0;
            uintptr_t humanoid = 0;
            std::string name;
            std::string display_name;
            CachedCharParts parts;
        };

        struct LightingBackup
        {
            bool captured = false;
            uintptr_t lighting_ptr = 0;
            float brightness = 2.f;
            float exposure = 0.f;
            float fog_start = 0.f;
            float fog_end = 100000.f;
            float clock_time = 14.f;
            float geo_lat = 41.73f;
            uint8_t global_shadows = 1;
            Color3 ambient{ 0.5f, 0.5f, 0.5f };
            Color3 outdoor{ 0.5f, 0.5f, 0.5f };
            Color3 fog_color{ 0.75f, 0.75f, 0.75f };

            uintptr_t atmo_ptr = 0;
            float atmo_density = 0.3f;
            float atmo_haze = 0.f;
            float atmo_glare = 0.f;
            float atmo_offset = 0.f;

            uintptr_t sky_ptr = 0;
            int32_t star_count = 3000;
        };

        mutable std::mutex mutex_;
        WorldSnapshot snap_;
        LightingBackup backup_;
        bool fullbright_was_active_ = false;
        bool no_fog_was_active_ = false;
        bool custom_light_was_active_ = false;
        bool noclip_was_active_ = false;
        std::unordered_map<uintptr_t, uint8_t> original_flags_;

        uintptr_t cached_dm_ = 0;
        uintptr_t cached_workspace_ = 0;
        uintptr_t cached_players_service_ = 0;
        uintptr_t cached_lighting_ = 0;
        std::string cached_job_id_;
        std::string cached_server_ip_;
        int32_t cached_place_version_ = 0;

        uintptr_t cached_atmo_ = 0;
        uintptr_t cached_sky_ = 0;
        std::vector<uintptr_t> cached_bloom_;
        std::vector<uintptr_t> cached_blur_;
        std::vector<uintptr_t> cached_cc_;
        std::vector<uintptr_t> cached_dof_;
        std::vector<uintptr_t> cached_sunrays_;
        double last_lighting_scan_sec_ = -10.0;

        std::unordered_map<uintptr_t, CachedPlayerEntry> player_cache_;
        std::vector<CachedOrphanEntry> orphan_cache_;
        double last_orphan_scan_sec_ = -10.0;
    };

    inline Sdk g_sdk;
}
