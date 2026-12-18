#include "sdk.hpp"
#include "memory.hpp"
#include "offsets.hpp"
#include <chrono>
#include <cmath>
#include <cstring>
#include <deque>
#include <unordered_set>

namespace rbx
{
    namespace
    {
        constexpr float kPi = 3.14159265358979323846f;

        double monotonic_sec()
        {
            using clock = std::chrono::steady_clock;
            return std::chrono::duration<double>(clock::now().time_since_epoch()).count();
        }

        ImVec4 brick_color_to_rgba(int32_t code)
        {
            switch (code)
            {
            case 21:   return { 0.77f, 0.16f, 0.11f, 1.f }; // Bright red
            case 23:   return { 0.05f, 0.41f, 0.67f, 1.f }; // Bright blue
            case 24:   return { 0.96f, 0.80f, 0.19f, 1.f }; // Bright yellow
            case 28:   return { 0.16f, 0.50f, 0.27f, 1.f }; // Dark green
            case 37:   return { 0.29f, 0.59f, 0.29f, 1.f }; // Bright green
            case 106:  return { 0.85f, 0.52f, 0.25f, 1.f }; // Bright orange
            case 104:  return { 0.42f, 0.20f, 0.55f, 1.f }; // Bright violet
            case 1003: return { 0.12f, 0.12f, 0.14f, 1.f }; // Really black
            case 1001: return { 0.97f, 0.97f, 0.97f, 1.f }; // Institutional white
            case 1004: return { 1.00f, 0.20f, 0.22f, 1.f }; // Really red
            case 1010: return { 0.15f, 0.48f, 1.00f, 1.f }; // Really blue
            case 1020: return { 0.10f, 0.90f, 0.45f, 1.f }; // Lime green
            case 1022: return { 0.20f, 0.78f, 0.85f, 1.f }; // Cyan
            default:   return { 0.69f, 0.71f, 1.00f, 1.f };
            }
        }

        BoneId map_bone_name(const std::string& name)
        {
            if (name == "Head") return Bone_Head;
            if (name == "UpperTorso" || name == "Torso") return Bone_UpperTorso;
            if (name == "LowerTorso") return Bone_LowerTorso;
            if (name == "LeftUpperArm" || name == "Left Arm") return Bone_LeftUpperArm;
            if (name == "LeftLowerArm") return Bone_LeftLowerArm;
            if (name == "LeftHand") return Bone_LeftHand;
            if (name == "RightUpperArm" || name == "Right Arm") return Bone_RightUpperArm;
            if (name == "RightLowerArm") return Bone_RightLowerArm;
            if (name == "RightHand") return Bone_RightHand;
            if (name == "LeftUpperLeg" || name == "Left Leg") return Bone_LeftUpperLeg;
            if (name == "LeftLowerLeg") return Bone_LeftLowerLeg;
            if (name == "LeftFoot") return Bone_LeftFoot;
            if (name == "RightUpperLeg" || name == "Right Leg") return Bone_RightUpperLeg;
            if (name == "RightLowerLeg") return Bone_RightLowerLeg;
            if (name == "RightFoot") return Bone_RightFoot;
            return Bone_Count;
        }

        Mat4 build_perspective_view(const Vec3& eye, const Vec3& target, float fov_deg, float aspect, float znear, float zfar)        {
            const Vec3 f = (target - eye).normalized();
            const Vec3 up_world{ 0.f, 1.f, 0.f };
            const Vec3 r = f.cross(up_world).normalized();
            const Vec3 u = r.cross(f);

            const float tan_half = std::tan((fov_deg * 0.5f) * kPi / 180.f);
            const float sy = 1.f / tan_half;
            const float sx = sy / (aspect > 0.01f ? aspect : 1.777f);
            const float a = zfar / (zfar - znear);
            const float b = (-znear * zfar) / (zfar - znear);

            Mat4 out{};
            out.m[0] = r.x * sx;  out.m[1] = r.y * sx;  out.m[2] = r.z * sx;  out.m[3] = -r.dot(eye) * sx;
            out.m[4] = u.x * sy;  out.m[5] = u.y * sy;  out.m[6] = u.z * sy;  out.m[7] = -u.dot(eye) * sy;
            out.m[8] = f.x * a;   out.m[9] = f.y * a;   out.m[10] = f.z * a;  out.m[11] = -f.dot(eye) * a + b;
            out.m[12] = f.x;      out.m[13] = f.y;      out.m[14] = f.z;      out.m[15] = -f.dot(eye);
            return out;
        }
    }

    std::string Sdk::get_instance_name(uintptr_t inst) const
    {
        if (!MemoryManager::is_valid_ptr(inst))
            return {};
        const uintptr_t off = g_offsets.Instance_Name != 0 ? g_offsets.Instance_Name : g_offsets.Instance_NameContainer;
        if (off == 0)
            return {};
        const uintptr_t name_ptr = g_memory.read<uintptr_t>(inst + off);
        return g_memory.read_rbx_string(name_ptr);
    }

    std::string Sdk::get_instance_class(uintptr_t inst) const
    {
        if (!MemoryManager::is_valid_ptr(inst) || g_offsets.Instance_ClassDescriptor == 0 || g_offsets.Instance_ClassName == 0)
            return {};
        const uintptr_t desc = g_memory.read<uintptr_t>(inst + g_offsets.Instance_ClassDescriptor);
        if (!MemoryManager::is_valid_ptr(desc))
            return {};
        const uintptr_t name_ptr = g_memory.read<uintptr_t>(desc + g_offsets.Instance_ClassName);
        return g_memory.read_rbx_string(name_ptr);
    }

    std::vector<uintptr_t> Sdk::get_children(uintptr_t inst) const
    {
        std::vector<uintptr_t> children;
        if (!MemoryManager::is_valid_ptr(inst) || g_offsets.Instance_ChildrenStart == 0)
            return children;

        auto read_vec = [&](uintptr_t begin_ptr, uintptr_t end_ptr) -> bool {
            if (!MemoryManager::is_valid_ptr(begin_ptr) || !MemoryManager::is_valid_ptr(end_ptr) || end_ptr <= begin_ptr)
                return false;
            const size_t byte_len = static_cast<size_t>(end_ptr - begin_ptr);
            const size_t count = byte_len / 16ULL;
            if (count == 0 || count > 8192)
                return false;
            std::vector<uint8_t> raw(count * 16ULL);
            if (!g_memory.read_bytes(begin_ptr, raw.data(), raw.size()))
                return false;
            children.clear();
            children.reserve(count);
            for (size_t i = 0; i < count; ++i)
            {
                uintptr_t child_ptr = 0;
                std::memcpy(&child_ptr, raw.data() + i * 16ULL, sizeof(uintptr_t));
                if (MemoryManager::is_valid_ptr(child_ptr))
                    children.push_back(child_ptr);
            }
            return !children.empty();
        };

        // Layout A (inline vector): inst+ChildrenStart = begin, inst+ChildrenEnd = end.
        const uintptr_t begin_inline = g_memory.read<uintptr_t>(inst + g_offsets.Instance_ChildrenStart);
        const uintptr_t end_inline = (g_offsets.Instance_ChildrenEnd != 0)
            ? g_memory.read<uintptr_t>(inst + g_offsets.Instance_ChildrenEnd)
            : 0;
        if (read_vec(begin_inline, end_inline))
            return children;

        // Layout B (container indireto): inst+ChildrenStart -> container, container+0 = begin, container+ChildrenEnd = end.
        const uintptr_t container = begin_inline;
        if (MemoryManager::is_valid_ptr(container))
        {
            const uintptr_t begin_ptr = g_memory.read<uintptr_t>(container);
            const uintptr_t end_ptr = (g_offsets.Instance_ChildrenEnd != 0)
                ? g_memory.read<uintptr_t>(container + g_offsets.Instance_ChildrenEnd)
                : 0;
            if (read_vec(begin_ptr, end_ptr))
                return children;
        }

        // Layout C (fallback): container+0=begin, container+8=end.
        if (MemoryManager::is_valid_ptr(container))
        {
            const uintptr_t begin_ptr = g_memory.read<uintptr_t>(container);
            const uintptr_t end_ptr = g_memory.read<uintptr_t>(container + 0x8);
            if (read_vec(begin_ptr, end_ptr))
                return children;
        }
        children.clear();
        return children;
    }

    uintptr_t Sdk::find_first_child(uintptr_t parent, const std::string& name) const
    {
        for (uintptr_t child : get_children(parent))
        {
            if (get_instance_name(child) == name)
                return child;
        }
        return 0;
    }

    uintptr_t Sdk::find_first_child_of_class(uintptr_t parent, const std::string& class_name) const
    {
        for (uintptr_t child : get_children(parent))
        {
            if (get_instance_class(child) == class_name)
                return child;
        }
        return 0;
    }

    // Breadth-first, depth-limited search: characters are not always direct children
    // of Workspace (some games park them under a Folder).
    uintptr_t Sdk::find_descendant_named(uintptr_t root, const std::string& name, int max_depth) const
    {
        if (!MemoryManager::is_valid_ptr(root) || name.empty() || max_depth < 0)
            return 0;

        struct Node
        {
            uintptr_t instance;
            int depth;
        };
        std::deque<Node> queue;
        std::unordered_set<uintptr_t> visited;
        queue.push_back({ root, 0 });

        while (!queue.empty() && visited.size() < 1500)
        {
            const Node node = queue.front();
            queue.pop_front();
            if (!node.instance || !visited.insert(node.instance).second)
                continue;
            if (node.depth > 0 && get_instance_name(node.instance) == name)
                return node.instance;
            if (node.depth >= max_depth)
                continue;
            for (uintptr_t child : get_children(node.instance))
            {
                if (queue.size() >= 4096)
                    break;
                if (visited.find(child) == visited.end())
                    queue.push_back({ child, node.depth + 1 });
            }
        }
        return 0;
    }

    void Sdk::reset_caches()
    {
        cached_dm_ = 0;
        cached_workspace_ = 0;
        cached_players_service_ = 0;
        cached_lighting_ = 0;
        cached_job_id_.clear();
        cached_server_ip_.clear();
        cached_place_version_ = 0;
        cached_atmo_ = 0;
        cached_sky_ = 0;
        cached_bloom_.clear();
        cached_blur_.clear();
        cached_cc_.clear();
        cached_dof_.clear();
        cached_sunrays_.clear();
        last_lighting_scan_sec_ = -10.0;
        player_cache_.clear();
        orphan_cache_.clear();
        last_orphan_scan_sec_ = -10.0;
    }

    void Sdk::hydrate_character(PlayerData& p) const
    {
        if (!MemoryManager::is_valid_ptr(p.character))
            return;

        for (uintptr_t part : get_children(p.character))
        {
            const std::string cls = get_instance_class(part);
            const std::string pname = get_instance_name(part);

            if (cls == "Humanoid")
            {
                p.humanoid = part;
                if (g_offsets.Humanoid_Health != 0)
                    p.health = g_memory.read<float>(part + g_offsets.Humanoid_Health);
                if (g_offsets.Humanoid_MaxHealth != 0)
                    p.max_health = g_memory.read<float>(part + g_offsets.Humanoid_MaxHealth);
                if (g_offsets.Humanoid_Walkspeed != 0)
                    p.walkspeed = g_memory.read<float>(part + g_offsets.Humanoid_Walkspeed);
                if (g_offsets.Humanoid_JumpPower != 0)
                    p.jump_power = g_memory.read<float>(part + g_offsets.Humanoid_JumpPower);
                if (g_offsets.Humanoid_RigType != 0)
                    p.rig_type = g_memory.read<int32_t>(part + g_offsets.Humanoid_RigType);
                if (g_offsets.Humanoid_HumanoidRootPart != 0)
                    p.root_part = g_memory.read<uintptr_t>(part + g_offsets.Humanoid_HumanoidRootPart);
            }
            else if (cls == "Tool")
            {
                p.current_tool = pname;
            }
            else if (cls == "Part" || cls == "MeshPart" || cls == "BasePart")
            {
                const uintptr_t prim = g_memory.read<uintptr_t>(part + g_offsets.BasePart_Primitive);
                if (MemoryManager::is_valid_ptr(prim))
                {
                    p.char_primitives.push_back(prim);
                    const Vec3 pos = g_memory.read<Vec3>(prim + g_offsets.Primitive_Position);

                    if (pname == "HumanoidRootPart")
                    {
                        p.root_part = part;
                        p.root_primitive = prim;
                        p.root_pos = pos;
                        p.velocity = g_memory.read<Vec3>(prim + g_offsets.Primitive_AssemblyLinearVelocity);
                        p.root_size = g_memory.read<Vec3>(prim + g_offsets.Primitive_Size);
                        p.root_rot = g_memory.read<Mat3>(prim + g_offsets.Primitive_Rotation);
                    }
                    else if (pname == "Head")
                    {
                        p.head_part = part;
                        p.head_primitive = prim;
                        p.head_pos = pos;
                    }

                    const BoneId bid = map_bone_name(pname);
                    if (bid != Bone_Count)
                    {
                        p.bones[bid].world_pos = pos;
                        p.bones[bid].valid = true;
                    }
                }
            }
        }

        if (!MemoryManager::is_valid_ptr(p.root_primitive) && MemoryManager::is_valid_ptr(p.root_part))
        {
            p.root_primitive = g_memory.read<uintptr_t>(p.root_part + g_offsets.BasePart_Primitive);
            if (MemoryManager::is_valid_ptr(p.root_primitive))
            {
                p.root_pos = g_memory.read<Vec3>(p.root_primitive + g_offsets.Primitive_Position);
                p.velocity = g_memory.read<Vec3>(p.root_primitive + g_offsets.Primitive_AssemblyLinearVelocity);
                p.root_size = g_memory.read<Vec3>(p.root_primitive + g_offsets.Primitive_Size);
                p.root_rot = g_memory.read<Mat3>(p.root_primitive + g_offsets.Primitive_Rotation);
            }
        }

        if (!p.bones[Bone_Head].valid && MemoryManager::is_valid_ptr(p.root_primitive))
            p.head_pos = p.root_pos + Vec3{ 0.f, 2.2f, 0.f };
    }

    WorldSnapshot Sdk::snapshot() const    {
        std::lock_guard<std::mutex> lock(mutex_);
        return snap_;
    }

    void Sdk::update(bool preview_if_disconnected, float time_sec)
    {
        if (g_memory.refresh_process_status() && g_memory.is_attached())
        {
            update_live();
            return;
        }

        reset_caches();

        if (preview_if_disconnected)
        {
            update_preview(time_sec);
            return;
        }

        std::lock_guard<std::mutex> lock(mutex_);
        snap_ = WorldSnapshot{};
    }

    void Sdk::update_live()
    {
        WorldSnapshot s{};
        const uintptr_t base = g_memory.base_address();
        if (!base)
        {
            reset_caches();
            std::lock_guard<std::mutex> lock(mutex_);
            snap_ = s;
            return;
        }

        if (g_offsets.VisualEngine_Pointer != 0)
            s.visual_engine = g_memory.read<uintptr_t>(base + g_offsets.VisualEngine_Pointer);

        if (MemoryManager::is_valid_ptr(s.visual_engine) && g_offsets.VisualEngine_FakeDataModel != 0)
        {
            const uintptr_t fake_dm = g_memory.read<uintptr_t>(s.visual_engine + g_offsets.VisualEngine_FakeDataModel);
            if (MemoryManager::is_valid_ptr(fake_dm))
                s.data_model = g_memory.read<uintptr_t>(fake_dm + g_offsets.FakeDataModel_RealDataModel);
        }

        if (!MemoryManager::is_valid_ptr(s.data_model) && g_offsets.FakeDataModel_Pointer != 0)
        {
            const uintptr_t fake_dm = g_memory.read<uintptr_t>(base + g_offsets.FakeDataModel_Pointer);
            if (MemoryManager::is_valid_ptr(fake_dm))
                s.data_model = g_memory.read<uintptr_t>(fake_dm + g_offsets.FakeDataModel_RealDataModel);
        }

        if (!MemoryManager::is_valid_ptr(s.data_model))
        {
            reset_caches();
            std::lock_guard<std::mutex> lock(mutex_);
            snap_ = s;
            return;
        }

        const double now = monotonic_sec();
        if (s.data_model != cached_dm_)
        {
            reset_caches();
            cached_dm_ = s.data_model;
        }

        s.valid = true;

        if (!MemoryManager::is_valid_ptr(cached_workspace_))
        {
            if (g_offsets.DataModel_Workspace != 0)
                cached_workspace_ = g_memory.read<uintptr_t>(s.data_model + g_offsets.DataModel_Workspace);
            if (!MemoryManager::is_valid_ptr(cached_workspace_))
                cached_workspace_ = find_first_child_of_class(s.data_model, "Workspace");
        }
        s.workspace = cached_workspace_;

        if (!MemoryManager::is_valid_ptr(cached_players_service_))
            cached_players_service_ = find_first_child_of_class(s.data_model, "Players");
        s.players_service = cached_players_service_;

        if (!MemoryManager::is_valid_ptr(cached_lighting_))
            cached_lighting_ = find_first_child_of_class(s.data_model, "Lighting");
        s.lighting = cached_lighting_;

        if (cached_place_version_ == 0 && g_offsets.DataModel_PlaceVersion != 0)
            cached_place_version_ = g_memory.read<int32_t>(s.data_model + g_offsets.DataModel_PlaceVersion);
        s.place_version = cached_place_version_;

        if (g_offsets.DataModel_GameLoaded != 0)
            s.game_loaded = g_memory.read<uint8_t>(s.data_model + g_offsets.DataModel_GameLoaded) != 0;

        if (cached_job_id_.empty() && g_offsets.DataModel_JobId != 0)
            cached_job_id_ = g_memory.read_rbx_string(s.data_model + g_offsets.DataModel_JobId);
        s.job_id = cached_job_id_;

        if (cached_server_ip_.empty() && g_offsets.DataModel_ServerIP != 0)
            cached_server_ip_ = g_memory.read_rbx_string(s.data_model + g_offsets.DataModel_ServerIP);
        s.server_ip = cached_server_ip_;

        if (MemoryManager::is_valid_ptr(s.workspace))
        {
            if (g_offsets.Workspace_CurrentCamera != 0)
                s.camera = g_memory.read<uintptr_t>(s.workspace + g_offsets.Workspace_CurrentCamera);
            if (g_offsets.Workspace_World != 0)
                s.world = g_memory.read<uintptr_t>(s.workspace + g_offsets.Workspace_World);
            if (g_offsets.Workspace_DistributedGameTime != 0)
                s.distributed_time = g_memory.read<double>(s.workspace + g_offsets.Workspace_DistributedGameTime);
        }

        if (MemoryManager::is_valid_ptr(s.world) && g_offsets.World_Gravity != 0)
            s.gravity = g_memory.read<float>(s.world + g_offsets.World_Gravity);

        if (g_offsets.TaskScheduler_Pointer != 0)
            s.task_scheduler = g_memory.read<uintptr_t>(base + g_offsets.TaskScheduler_Pointer);
        if (MemoryManager::is_valid_ptr(s.task_scheduler) && g_offsets.TaskScheduler_MaxFPS != 0)
        {
            const double raw_fps = g_memory.read<double>(s.task_scheduler + g_offsets.TaskScheduler_MaxFPS);
            if (raw_fps > 1.0 && raw_fps < 10000.0)
                s.max_fps = static_cast<float>(raw_fps);
        }

        bool has_ve_matrix = false;
        if (MemoryManager::is_valid_ptr(s.visual_engine))
        {
            if (g_offsets.VisualEngine_ViewMatrix != 0)
            {
                s.view_matrix = g_memory.read<Mat4>(s.visual_engine + g_offsets.VisualEngine_ViewMatrix);
                const float f_len_sq =
                    s.view_matrix.m[12] * s.view_matrix.m[12] +
                    s.view_matrix.m[13] * s.view_matrix.m[13] +
                    s.view_matrix.m[14] * s.view_matrix.m[14];
                has_ve_matrix = std::isfinite(f_len_sq) && f_len_sq > 1e-4f && f_len_sq < 1e4f;
            }
            if (g_offsets.VisualEngine_Dimensions != 0)
                s.dimensions = g_memory.read<Vec2>(s.visual_engine + g_offsets.VisualEngine_Dimensions);
        }

        if (s.dimensions.x <= 10.f || s.dimensions.y <= 10.f)
        {
            RECT rc{};
            if (g_memory.get_roblox_client_rect(rc))
            {
                s.dimensions.x = static_cast<float>(rc.right - rc.left);
                s.dimensions.y = static_cast<float>(rc.bottom - rc.top);
            }
            else
            {
                s.dimensions.x = static_cast<float>(::GetSystemMetrics(SM_CXSCREEN));
                s.dimensions.y = static_cast<float>(::GetSystemMetrics(SM_CYSCREEN));
            }
        }

        extract_camera_basis(s.view_matrix, s.camera_right, s.camera_up, s.camera_forward);

        if (MemoryManager::is_valid_ptr(s.camera))
        {
            if (g_offsets.Camera_FieldOfView != 0)
            {
                const float raw_fov = g_memory.read<float>(s.camera + g_offsets.Camera_FieldOfView);
                if (raw_fov > 0.05f && raw_fov < 3.2f)
                    s.camera_fov = raw_fov * 180.f / kPi;
                else if (raw_fov >= 10.f && raw_fov <= 160.f)
                    s.camera_fov = raw_fov;
            }
            if (g_offsets.Camera_Position != 0)
                s.camera_pos = g_memory.read<Vec3>(s.camera + g_offsets.Camera_Position);

            // Rebuild ViewMatrix from Camera.Rotation + Camera.Position (or Camera.CFrame)
            // when VisualEngine is unavailable, extracting column basis vectors (right, up, -back).
            const uintptr_t rot_off = g_offsets.Camera_Rotation != 0 ? g_offsets.Camera_Rotation : g_offsets.Camera_CFrame;
            const uintptr_t pos_off = g_offsets.Camera_Position != 0 ? g_offsets.Camera_Position
                                                                     : (g_offsets.Camera_CFrame != 0 ? g_offsets.Camera_CFrame + 36 : 0);
            if (!has_ve_matrix && rot_off != 0 && pos_off != 0)
            {
                Mat3 rot{};
                Vec3 eye{};
                bool cframe_ok = false;
                if (pos_off == rot_off + sizeof(rot.m))
                {
                    float cf[12]{};
                    if (g_memory.read_bytes(s.camera + rot_off, cf, sizeof(cf)))
                    {
                        std::memcpy(rot.m, cf, sizeof(rot.m));
                        eye = { cf[9], cf[10], cf[11] };
                        cframe_ok = true;
                    }
                }
                else
                {
                    cframe_ok = g_memory.read_bytes(s.camera + rot_off, rot.m, sizeof(rot.m)) &&
                                g_memory.read_bytes(s.camera + pos_off, &eye, sizeof(eye));
                }

                if (cframe_ok)
                {
                    const Vec3 right = rot.right();
                    const Vec3 up = rot.up();
                    const Vec3 forward = rot.back() * -1.f;
                    const bool basis_ok =
                        std::fabs(right.length() - 1.f) < 0.02f &&
                        std::fabs(up.length() - 1.f) < 0.02f &&
                        std::fabs(forward.length() - 1.f) < 0.02f &&
                        std::fabs(right.dot(up)) < 0.02f &&
                        std::fabs(right.dot(forward)) < 0.02f &&
                        std::fabs(up.dot(forward)) < 0.02f;
                    if (basis_ok)
                    {
                        const float fov_deg = (s.camera_fov > 1.f && s.camera_fov < 170.f) ? s.camera_fov : 70.f;
                        s.view_matrix = build_view_projection(right, up, forward, eye, fov_deg,
                                                              s.dimensions.x / s.dimensions.y);
                        s.camera_pos = eye;
                        s.camera_right = right;
                        s.camera_up = up;
                        s.camera_forward = forward;
                    }
                }
            }
        }

        if (MemoryManager::is_valid_ptr(s.lighting))
        {
            if (g_offsets.Lighting_ClockTime != 0)
                s.clock_time = g_memory.read<float>(s.lighting + g_offsets.Lighting_ClockTime);

            if (now - last_lighting_scan_sec_ >= 2.0)
            {
                last_lighting_scan_sec_ = now;
                cached_atmo_ = 0;
                cached_sky_ = 0;
                cached_bloom_.clear();
                cached_blur_.clear();
                cached_cc_.clear();
                cached_dof_.clear();
                cached_sunrays_.clear();

                for (uintptr_t child : get_children(s.lighting))
                {
                    const std::string cls = get_instance_class(child);
                    if (cls == "Atmosphere") cached_atmo_ = child;
                    else if (cls == "Sky") cached_sky_ = child;
                    else if (cls == "BloomEffect") cached_bloom_.push_back(child);
                    else if (cls == "BlurEffect") cached_blur_.push_back(child);
                    else if (cls == "ColorCorrectionEffect") cached_cc_.push_back(child);
                    else if (cls == "DepthOfFieldEffect") cached_dof_.push_back(child);
                    else if (cls == "SunRaysEffect") cached_sunrays_.push_back(child);
                }
            }

            s.atmosphere = cached_atmo_;
            s.sky = cached_sky_;
            s.bloom_effects = cached_bloom_;
            s.blur_effects = cached_blur_;
            s.color_correction_effects = cached_cc_;
            s.dof_effects = cached_dof_;
            s.sunrays_effects = cached_sunrays_;
            cache_original_lighting(s);
        }

        auto scan_char_parts = [&](uintptr_t character, CachedCharParts& parts) {
            parts = CachedCharParts{};
            parts.last_char_scan_sec = now;
            if (!MemoryManager::is_valid_ptr(character))
                return;

            for (uintptr_t part : get_children(character))
            {
                const std::string cls = get_instance_class(part);
                if (cls == "Humanoid")
                {
                    parts.humanoid = part;
                    if (g_offsets.Humanoid_RigType != 0)
                        parts.rig_type = g_memory.read<int32_t>(part + g_offsets.Humanoid_RigType);
                    if (g_offsets.Humanoid_HumanoidRootPart != 0)
                        parts.root_part = g_memory.read<uintptr_t>(part + g_offsets.Humanoid_HumanoidRootPart);
                }
                else if (cls == "Tool")
                {
                    parts.current_tool = get_instance_name(part);
                }
                else if (cls == "Part" || cls == "MeshPart" || cls == "BasePart")
                {
                    const uintptr_t prim = g_memory.read<uintptr_t>(part + g_offsets.BasePart_Primitive);
                    if (!MemoryManager::is_valid_ptr(prim))
                        continue;

                    parts.char_primitives.push_back(prim);
                    const std::string pname = get_instance_name(part);

                    if (pname == "HumanoidRootPart")
                    {
                        parts.root_part = part;
                        parts.root_primitive = prim;
                    }
                    else if (pname == "Head")
                    {
                        parts.head_part = part;
                        parts.head_primitive = prim;
                    }

                    const BoneId bid = map_bone_name(pname);
                    if (bid != Bone_Count)
                        parts.bone_primitives[bid] = prim;
                }
            }

            if (!MemoryManager::is_valid_ptr(parts.root_primitive) && MemoryManager::is_valid_ptr(parts.root_part))
                parts.root_primitive = g_memory.read<uintptr_t>(parts.root_part + g_offsets.BasePart_Primitive);
        };

        auto read_dynamic_parts = [&](const CachedCharParts& parts, PlayerData& p, bool read_move_stats) {
            p.humanoid = parts.humanoid;
            p.root_part = parts.root_part;
            p.root_primitive = parts.root_primitive;
            p.head_part = parts.head_part;
            p.head_primitive = parts.head_primitive;
            p.rig_type = parts.rig_type;
            p.current_tool = parts.current_tool;
            p.char_primitives = parts.char_primitives;

            if (MemoryManager::is_valid_ptr(parts.humanoid))
            {
                if (g_offsets.Humanoid_Health != 0)
                    p.health = g_memory.read<float>(parts.humanoid + g_offsets.Humanoid_Health);
                if (g_offsets.Humanoid_MaxHealth != 0)
                    p.max_health = g_memory.read<float>(parts.humanoid + g_offsets.Humanoid_MaxHealth);
                if (read_move_stats)
                {
                    if (g_offsets.Humanoid_Walkspeed != 0)
                        p.walkspeed = g_memory.read<float>(parts.humanoid + g_offsets.Humanoid_Walkspeed);
                    if (g_offsets.Humanoid_JumpPower != 0)
                        p.jump_power = g_memory.read<float>(parts.humanoid + g_offsets.Humanoid_JumpPower);
                }
            }

            if (MemoryManager::is_valid_ptr(parts.root_primitive))
            {
                p.root_pos = g_memory.read<Vec3>(parts.root_primitive + g_offsets.Primitive_Position);
                p.velocity = g_memory.read<Vec3>(parts.root_primitive + g_offsets.Primitive_AssemblyLinearVelocity);
                p.root_size = g_memory.read<Vec3>(parts.root_primitive + g_offsets.Primitive_Size);
                p.root_rot = g_memory.read<Mat3>(parts.root_primitive + g_offsets.Primitive_Rotation);
            }

            for (int b = 0; b < Bone_Count; ++b)
            {
                const uintptr_t prim = parts.bone_primitives[static_cast<size_t>(b)];
                if (!MemoryManager::is_valid_ptr(prim))
                    continue;
                Vec3 pos{};
                if (g_memory.try_read<Vec3>(prim + g_offsets.Primitive_Position, pos))
                {
                    p.bones[static_cast<size_t>(b)].world_pos = pos;
                    p.bones[static_cast<size_t>(b)].valid = true;
                }
            }

            if (p.bones[Bone_Head].valid)
                p.head_pos = p.bones[Bone_Head].world_pos;
            else if (MemoryManager::is_valid_ptr(parts.head_primitive))
                p.head_pos = g_memory.read<Vec3>(parts.head_primitive + g_offsets.Primitive_Position);
            else if (MemoryManager::is_valid_ptr(parts.root_primitive))
                p.head_pos = p.root_pos + Vec3{ 0.f, 2.2f, 0.f };
        };

        if (MemoryManager::is_valid_ptr(s.players_service))
        {
            if (g_offsets.Player_LocalPlayer != 0)
                s.local_player = g_memory.read<uintptr_t>(s.players_service + g_offsets.Player_LocalPlayer);

            // Fallback: resolve LocalPlayer by CameraSubject (CameraSubject -> Humanoid, parent = character model).
            uintptr_t local_char_hint = 0;
            if (!MemoryManager::is_valid_ptr(s.local_player) && MemoryManager::is_valid_ptr(s.camera) && g_offsets.Camera_CameraSubject != 0)
            {
                const uintptr_t subject = g_memory.read<uintptr_t>(s.camera + g_offsets.Camera_CameraSubject);
                if (MemoryManager::is_valid_ptr(subject))
                {
                    const std::string subj_cls = get_instance_class(subject);
                    auto get_parent = [&](uintptr_t inst) -> uintptr_t {
                        if (!MemoryManager::is_valid_ptr(inst) || g_offsets.Instance_Parent == 0) return 0;
                        return g_memory.read<uintptr_t>(inst + g_offsets.Instance_Parent);
                    };
                    if (subj_cls == "Humanoid")
                        local_char_hint = get_parent(subject);
                    else if (subj_cls == "Model")
                        local_char_hint = subject;
                    else
                        local_char_hint = get_parent(subject);
                }
            }

            std::unordered_set<uintptr_t> seen_players;
            for (uintptr_t pl_inst : get_children(s.players_service))
            {
                auto it = player_cache_.find(pl_inst);
                if (it == player_cache_.end())
                {
                    if (get_instance_class(pl_inst) != "Player")
                        continue;
                    CachedPlayerEntry fresh{};
                    fresh.name = get_instance_name(pl_inst);
                    if (g_offsets.Player_DisplayName != 0)
                        fresh.display_name = g_memory.read_rbx_string(pl_inst + g_offsets.Player_DisplayName);
                    if (fresh.display_name.empty())
                        fresh.display_name = fresh.name;
                    if (g_offsets.Player_UserId != 0)
                        fresh.user_id = g_memory.read<int64_t>(pl_inst + g_offsets.Player_UserId);
                    if (g_offsets.Player_AccountAge != 0)
                        fresh.account_age = g_memory.read<int32_t>(pl_inst + g_offsets.Player_AccountAge);
                    fresh.meta_loaded = true;
                    it = player_cache_.emplace(pl_inst, std::move(fresh)).first;
                }

                seen_players.insert(pl_inst);
                CachedPlayerEntry& entry = it->second;

                PlayerData p{};
                p.instance = pl_inst;
                p.name = entry.name;
                p.display_name = entry.display_name;
                p.user_id = entry.user_id;
                p.account_age = entry.account_age;

                if (g_offsets.Player_Team != 0)
                {
                    const uintptr_t cur_team = g_memory.read<uintptr_t>(pl_inst + g_offsets.Player_Team);
                    if (cur_team != entry.team_ptr)
                    {
                        entry.team_ptr = cur_team;
                        entry.team_name.clear();
                        entry.team_color = { 0.69f, 0.71f, 1.0f, 1.0f };
                        if (MemoryManager::is_valid_ptr(cur_team))
                        {
                            entry.team_name = get_instance_name(cur_team);
                            if (g_offsets.Team_BrickColor != 0)
                                entry.team_color = brick_color_to_rgba(g_memory.read<int32_t>(cur_team + g_offsets.Team_BrickColor));
                        }
                        else if (g_offsets.Player_TeamColor != 0)
                        {
                            entry.team_color = brick_color_to_rgba(g_memory.read<int32_t>(pl_inst + g_offsets.Player_TeamColor));
                        }
                    }
                    p.team_ptr = entry.team_ptr;
                    p.team_name = entry.team_name;
                    p.team_color = entry.team_color;
                }
                else if (g_offsets.Player_TeamColor != 0)
                {
                    p.team_color = brick_color_to_rgba(g_memory.read<int32_t>(pl_inst + g_offsets.Player_TeamColor));
                }

                uintptr_t cur_char = 0;
                if (g_offsets.Player_ModelInstance != 0)
                    cur_char = g_memory.read<uintptr_t>(pl_inst + g_offsets.Player_ModelInstance);
                if (!MemoryManager::is_valid_ptr(cur_char) && MemoryManager::is_valid_ptr(s.workspace) && !entry.name.empty())
                {
                    if (MemoryManager::is_valid_ptr(entry.character) && now - entry.last_ws_search_sec < 1.5)
                        cur_char = entry.character;
                    else if (now - entry.last_ws_search_sec >= 1.5)
                    {
                        entry.last_ws_search_sec = now;
                        cur_char = find_first_child(s.workspace, entry.name);
                    }
                }
                // Fallback when Player.Character offset is missing/wrong: find a Model child of Player
                // that looks like a character (has Humanoid or HumanoidRootPart).
                if (!MemoryManager::is_valid_ptr(cur_char))
                {
                    if (MemoryManager::is_valid_ptr(entry.character) && now - entry.last_ws_search_sec < 1.5)
                        cur_char = entry.character;
                    else if (now - entry.last_ws_search_sec >= 1.5)
                    {
                        entry.last_ws_search_sec = now;
                        for (uintptr_t child : get_children(pl_inst))
                        {
                            const std::string ccls = get_instance_class(child);
                            if (ccls != "Model" && ccls != "Folder")
                                continue;
                            bool looks_char = false;
                            for (uintptr_t gp : get_children(child))
                            {
                                const std::string gpcls = get_instance_class(gp);
                                const std::string gpn = get_instance_name(gp);
                                if (gpcls == "Humanoid" || gpn == "HumanoidRootPart" || gpn == "Head")
                                {
                                    looks_char = true;
                                    break;
                                }
                            }
                            if (looks_char) { cur_char = child; break; }
                        }
                    }
                }

                if (cur_char != entry.character)
                {
                    entry.character = cur_char;
                    entry.parts = CachedCharParts{};
                }
                p.character = entry.character;

                p.is_local = (MemoryManager::is_valid_ptr(s.local_player) && pl_inst == s.local_player);
                if (!p.is_local && MemoryManager::is_valid_ptr(local_char_hint))
                {
                    if ((MemoryManager::is_valid_ptr(p.character) && p.character == local_char_hint)
                        || (MemoryManager::is_valid_ptr(entry.character) && entry.character == local_char_hint))
                        p.is_local = true;
                }
                if (p.is_local && !MemoryManager::is_valid_ptr(s.local_player))
                    s.local_player = pl_inst;

                if (MemoryManager::is_valid_ptr(entry.character))
                {
                    const double rescan_interval = MemoryManager::is_valid_ptr(entry.parts.root_primitive) ? 0.75 : 0.25;
                    if (now - entry.parts.last_char_scan_sec >= rescan_interval)
                        scan_char_parts(entry.character, entry.parts);

                    read_dynamic_parts(entry.parts, p, p.is_local);
                }

                if (p.is_local)
                {
                    s.local = p;
                    if (g_offsets.Camera_Position == 0 && MemoryManager::is_valid_ptr(p.head_primitive))
                        s.camera_pos = p.head_pos;
                    else if (g_offsets.Camera_Position == 0 && MemoryManager::is_valid_ptr(p.root_primitive))
                        s.camera_pos = p.root_pos + Vec3{ 0.f, 2.2f, 0.f };
                }
                s.players.push_back(std::move(p));
            }

            for (auto it = player_cache_.begin(); it != player_cache_.end(); )
            {
                if (seen_players.find(it->first) == seen_players.end())
                    it = player_cache_.erase(it);
                else
                    ++it;
            }
        }

        // Periodically discover unlinked Humanoid models (custom character rigs) without
        // blocking every render frame with a 20k-instance Workspace BFS.
        if (MemoryManager::is_valid_ptr(s.workspace))
        {
            std::unordered_set<uintptr_t> known_humanoids;
            for (const auto& p : s.players)
            {
                if (MemoryManager::is_valid_ptr(p.humanoid))
                    known_humanoids.insert(p.humanoid);
            }

            if (now - last_orphan_scan_sec_ >= 2.5)
            {
                last_orphan_scan_sec_ = now;
                orphan_cache_.clear();

                struct Node
                {
                    uintptr_t instance;
                    int depth;
                };
                std::deque<Node> pending;
                std::unordered_set<uintptr_t> walked;
                pending.push_back({ s.workspace, 0 });

                int added = 0;
                while (!pending.empty() && walked.size() < 1500 && added < 64)
                {
                    const Node node = pending.front();
                    pending.pop_front();
                    if (!node.instance || node.instance == s.camera || !walked.insert(node.instance).second)
                        continue;

                    const std::string cls = (node.depth > 0) ? get_instance_class(node.instance) : std::string("Workspace");
                    if (cls == "Terrain" || cls == "Camera")
                        continue;

                    if (cls == "Model")
                    {
                        const uintptr_t humanoid = find_first_child_of_class(node.instance, "Humanoid");
                        if (MemoryManager::is_valid_ptr(humanoid) && !known_humanoids.count(humanoid))
                        {
                            CachedOrphanEntry entry{};
                            entry.model = node.instance;
                            entry.humanoid = humanoid;
                            entry.name = get_instance_name(node.instance);
                            entry.display_name = entry.name;
                            if (g_offsets.Humanoid_DisplayName != 0)
                            {
                                const std::string shown = g_memory.read_rbx_string(humanoid + g_offsets.Humanoid_DisplayName);
                                if (!shown.empty())
                                    entry.display_name = shown;
                            }
                            scan_char_parts(node.instance, entry.parts);
                            orphan_cache_.push_back(std::move(entry));
                            known_humanoids.insert(humanoid);
                            ++added;
                            continue;
                        }
                    }

                    if (node.depth < 3)
                    {
                        for (uintptr_t child : get_children(node.instance))
                        {
                            if (pending.size() >= 4096)
                                break;
                            if (walked.find(child) == walked.end())
                                pending.push_back({ child, node.depth + 1 });
                        }
                    }
                }
            }

            int first_orphan = -1;
            int orphan_added = 0;
            for (auto& entry : orphan_cache_)
            {
                if (known_humanoids.count(entry.humanoid))
                {
                    // Check if it was already added by Players in the meantime
                    bool from_players = false;
                    for (const auto& p : s.players)
                    {
                        if (p.humanoid == entry.humanoid)
                        {
                            from_players = true;
                            break;
                        }
                    }
                    if (from_players)
                        continue;
                }

                if (now - entry.parts.last_char_scan_sec >= 0.75)
                    scan_char_parts(entry.model, entry.parts);

                PlayerData p{};
                p.instance = entry.model;
                p.character = entry.model;
                p.name = entry.name;
                p.display_name = entry.display_name;
                read_dynamic_parts(entry.parts, p, false);

                s.players.push_back(std::move(p));
                if (first_orphan < 0)
                    first_orphan = static_cast<int>(s.players.size()) - 1;
                ++orphan_added;
            }

            // One unlinked character + local player with no character: they are each other.
            if (orphan_added == 1 && first_orphan >= 0 && !MemoryManager::is_valid_ptr(s.local.root_primitive))
            {
                PlayerData& orphan = s.players[static_cast<size_t>(first_orphan)];
                orphan.is_local = true;
                s.local.character = orphan.character;
                s.local.humanoid = orphan.humanoid;
                s.local.root_part = orphan.root_part;
                s.local.root_primitive = orphan.root_primitive;
                s.local.root_pos = orphan.root_pos;
                s.local.head_pos = orphan.head_pos;
                s.local.bones = orphan.bones;
                s.local.char_primitives = orphan.char_primitives;
            }
        }

        for (auto& p : s.players)
        {
            if (MemoryManager::is_valid_ptr(p.root_primitive) && MemoryManager::is_valid_ptr(s.local.root_primitive))
                p.distance_to_local = p.root_pos.dist_to(s.local.root_pos);
        }

        std::lock_guard<std::mutex> lock(mutex_);
        snap_ = std::move(s);
    }

    void Sdk::update_preview(float time_sec)
    {
        WorldSnapshot s{};
        s.valid = true;
        s.preview_mode = true;
        s.place_version = 1482;
        s.game_loaded = true;
        s.job_id = "preview-9c31-48f0-a21b";
        s.server_ip = "128.116.44.12:51420";
        s.distributed_time = static_cast<double>(time_sec);
        s.gravity = 196.2f;
        s.camera_fov = 70.f;
        s.clock_time = 14.5f;
        s.max_fps = 240.f;

        s.dimensions.x = static_cast<float>(::GetSystemMetrics(SM_CXSCREEN));
        s.dimensions.y = static_cast<float>(::GetSystemMetrics(SM_CYSCREEN));
        const float aspect = s.dimensions.x / (s.dimensions.y > 1.f ? s.dimensions.y : 1080.f);

        const Vec3 cam_eye{ 0.f, 5.5f, 28.f };
        const Vec3 cam_target{ 0.f, 3.0f, 0.f };
        s.view_matrix = build_perspective_view(cam_eye, cam_target, s.camera_fov, aspect, 0.5f, 1000.f);
        s.camera_pos = cam_eye;
        extract_camera_basis(s.view_matrix, s.camera_right, s.camera_up, s.camera_forward);

        s.local.name = "LocalOperator";
        s.local.display_name = "LocalOperator";
        s.local.team_name = "Blue";
        s.local.team_color = { 0.35f, 0.72f, 1.0f, 1.f };
        s.local.is_local = true;
        s.local.is_simulated = true;
        s.local.user_id = 1000001;
        s.local.account_age = 1420;
        s.local.health = 100.f;
        s.local.max_health = 100.f;
        s.local.root_pos = cam_eye;
        s.local.head_pos = cam_eye + Vec3{ 0.f, 1.5f, 0.f };
        s.players.push_back(s.local);

        struct SimSpec
        {
            const char* name;
            const char* display;
            const char* team;
            const char* tool;
            ImVec4 col;
            int64_t uid;
            int age;
            float hp;
            float base_x;
            float base_z;
            float amp_x;
            float phase;
        };

        static constexpr SimSpec specs[] = {
            { "VortexKnight", "Vortex", "Red", "ClassicSword", { 1.0f, 0.34f, 0.38f, 1.f }, 41298011, 845, 92.f, -9.f, 4.f, 3.5f, 0.0f },
            { "Kira_Dev", "Kira", "Red", "AK-47", { 1.0f, 0.34f, 0.38f, 1.f }, 78102344, 1920, 64.f, 1.f, -4.f, 4.5f, 1.4f },
            { "ShadowPulse", "Pulse", "Red", "Sniper", { 1.0f, 0.34f, 0.38f, 1.f }, 99201451, 310, 28.f, 10.f, 2.f, 2.8f, 2.7f },
            { "NovaAlly", "Nova", "Blue", "Medkit", { 0.35f, 0.72f, 1.0f, 1.f }, 55102933, 610, 100.f, -4.f, 11.f, 2.0f, 4.1f }
        };

        for (const auto& sp : specs)
        {
            PlayerData p{};
            p.name = sp.name;
            p.display_name = sp.display;
            p.team_name = sp.team;
            p.team_color = sp.col;
            p.current_tool = sp.tool;
            p.user_id = sp.uid;
            p.account_age = sp.age;
            p.health = sp.hp;
            p.max_health = 100.f;
            p.rig_type = 1;
            p.is_simulated = true;

            const float cx = sp.base_x + std::sin(time_sec * 1.1f + sp.phase) * sp.amp_x;
            const float cz = sp.base_z + std::cos(time_sec * 0.8f + sp.phase) * 2.0f;
            const float cy = 3.0f;
            const float vx = std::cos(time_sec * 1.1f + sp.phase) * sp.amp_x * 1.1f;

            p.root_pos = { cx, cy, cz };
            p.head_pos = { cx, cy + 2.2f, cz };
            p.velocity = { vx, 0.f, 0.f };
            p.root_size = { 2.2f, 5.4f, 1.2f };
            p.root_rot = Mat3::from_yaw(time_sec * 0.5f + sp.phase);
            p.distance_to_local = p.root_pos.dist_to(s.local.root_pos);

            auto set_bone = [&](BoneId id, const Vec3& offset) {
                p.bones[id].world_pos = p.root_pos + offset;
                p.bones[id].valid = true;
            };
            const float swing = std::sin(time_sec * 4.5f + sp.phase) * 0.45f;
            set_bone(Bone_Head, { 0.f, 2.2f, 0.f });
            set_bone(Bone_UpperTorso, { 0.f, 1.15f, 0.f });
            set_bone(Bone_LowerTorso, { 0.f, 0.15f, 0.f });
            set_bone(Bone_LeftUpperArm, { -1.25f, 1.25f, 0.f });
            set_bone(Bone_LeftLowerArm, { -1.35f, 0.55f, swing });
            set_bone(Bone_LeftHand, { -1.4f, -0.05f, swing * 1.3f });
            set_bone(Bone_RightUpperArm, { 1.25f, 1.25f, 0.f });
            set_bone(Bone_RightLowerArm, { 1.35f, 0.55f, -swing });
            set_bone(Bone_RightHand, { 1.4f, -0.05f, -swing * 1.3f });
            set_bone(Bone_LeftUpperLeg, { -0.5f, -0.45f, 0.f });
            set_bone(Bone_LeftLowerLeg, { -0.5f, -1.45f, -swing * 0.8f });
            set_bone(Bone_LeftFoot, { -0.5f, -2.35f, -swing });
            set_bone(Bone_RightUpperLeg, { 0.5f, -0.45f, 0.f });
            set_bone(Bone_RightLowerLeg, { 0.5f, -1.45f, swing * 0.8f });
            set_bone(Bone_RightFoot, { 0.5f, -2.35f, swing });

            s.players.push_back(std::move(p));
        }

        std::lock_guard<std::mutex> lock(mutex_);
        snap_ = std::move(s);
    }

    void Sdk::cache_original_lighting(const WorldSnapshot& s)
    {
        if (backup_.captured && backup_.lighting_ptr == s.lighting)
            return;
        if (!MemoryManager::is_valid_ptr(s.lighting))
            return;

        backup_.captured = true;
        backup_.lighting_ptr = s.lighting;
        backup_.brightness = g_memory.read<float>(s.lighting + g_offsets.Lighting_Brightness);
        backup_.exposure = g_memory.read<float>(s.lighting + g_offsets.Lighting_ExposureCompensation);
        backup_.fog_start = g_memory.read<float>(s.lighting + g_offsets.Lighting_FogStart);
        backup_.fog_end = g_memory.read<float>(s.lighting + g_offsets.Lighting_FogEnd);
        backup_.clock_time = g_memory.read<float>(s.lighting + g_offsets.Lighting_ClockTime);
        backup_.geo_lat = g_memory.read<float>(s.lighting + g_offsets.Lighting_GeographicLatitude);
        backup_.global_shadows = g_memory.read<uint8_t>(s.lighting + g_offsets.Lighting_GlobalShadows);
        backup_.ambient = g_memory.read<Color3>(s.lighting + g_offsets.Lighting_Ambient);
        backup_.outdoor = g_memory.read<Color3>(s.lighting + g_offsets.Lighting_OutdoorAmbient);
        backup_.fog_color = g_memory.read<Color3>(s.lighting + g_offsets.Lighting_FogColor);

        backup_.atmo_ptr = s.atmosphere;
        if (MemoryManager::is_valid_ptr(s.atmosphere))
        {
            backup_.atmo_density = g_memory.read<float>(s.atmosphere + g_offsets.Atmosphere_Density);
            backup_.atmo_haze = g_memory.read<float>(s.atmosphere + g_offsets.Atmosphere_Haze);
            backup_.atmo_glare = g_memory.read<float>(s.atmosphere + g_offsets.Atmosphere_Glare);
            backup_.atmo_offset = g_memory.read<float>(s.atmosphere + g_offsets.Atmosphere_Offset);
        }

        backup_.sky_ptr = s.sky;
        if (MemoryManager::is_valid_ptr(s.sky))
            backup_.star_count = g_memory.read<int32_t>(s.sky + g_offsets.Sky_StarCount);
    }

    void Sdk::restore_original_lighting(const WorldSnapshot& s)
    {
        if (!backup_.captured || !MemoryManager::is_valid_ptr(s.lighting) || backup_.lighting_ptr != s.lighting)
            return;
        g_memory.write<float>(s.lighting + g_offsets.Lighting_Brightness, backup_.brightness);
        g_memory.write<float>(s.lighting + g_offsets.Lighting_ExposureCompensation, backup_.exposure);
        g_memory.write<uint8_t>(s.lighting + g_offsets.Lighting_GlobalShadows, backup_.global_shadows);
        g_memory.write<Color3>(s.lighting + g_offsets.Lighting_Ambient, backup_.ambient);
        g_memory.write<Color3>(s.lighting + g_offsets.Lighting_OutdoorAmbient, backup_.outdoor);
    }

    bool Sdk::set_walkspeed(float val)
    {
        if (!g_memory.can_write()) return false;
        uintptr_t humanoid = 0;
        { std::lock_guard<std::mutex> lock(mutex_); humanoid = snap_.local.humanoid; }
        if (!MemoryManager::is_valid_ptr(humanoid))
            return false;
        bool ok = g_memory.write<float>(humanoid + g_offsets.Humanoid_Walkspeed, val);
        if (g_offsets.Humanoid_WalkspeedCheck != 0)
            ok &= g_memory.write<float>(humanoid + g_offsets.Humanoid_WalkspeedCheck, val);
        return ok;
    }

    bool Sdk::set_jumppower(float val)
    {
        if (!g_memory.can_write()) return false;
        uintptr_t humanoid = 0;
        { std::lock_guard<std::mutex> lock(mutex_); humanoid = snap_.local.humanoid; }
        if (!MemoryManager::is_valid_ptr(humanoid))
            return false;
        bool ok = true;
        if (g_offsets.Humanoid_UseJumpPower != 0)
            g_memory.write<uint8_t>(humanoid + g_offsets.Humanoid_UseJumpPower, 1);
        if (g_offsets.Humanoid_JumpPower != 0)
            ok &= g_memory.write<float>(humanoid + g_offsets.Humanoid_JumpPower, val);
        if (g_offsets.Humanoid_JumpHeight != 0)
            g_memory.write<float>(humanoid + g_offsets.Humanoid_JumpHeight, val * 0.144f);
        return ok;
    }

    bool Sdk::set_gravity(float val)
    {
        if (g_offsets.World_Gravity == 0 || !g_memory.can_write()) return false;
        uintptr_t world = 0;
        { std::lock_guard<std::mutex> lock(mutex_); world = snap_.world; }
        if (!MemoryManager::is_valid_ptr(world))
            return false;
        return g_memory.write<float>(world + g_offsets.World_Gravity, val);
    }

    bool Sdk::set_clock_time(float val)
    {
        if (!g_memory.can_write()) return false;
        uintptr_t lighting = 0;
        { std::lock_guard<std::mutex> lock(mutex_); lighting = snap_.lighting; }
        if (!MemoryManager::is_valid_ptr(lighting))
            return false;

        // Primary: dumped member offset. The 70bb79661b974de9 member dump does not
        // include Lighting.ClockTime, so fall back to a live resolve when it is 0.
        uintptr_t off = g_offsets.clock_time_offset();
        if (off == 0)
            off = g_offsets.resolve_clock_time(lighting);
        if (off == 0)
            return false; // Lighting.ClockTime not resolvable from this dump
        return g_memory.write<float>(lighting + off, val);
    }

    bool Sdk::set_camera_fov(float fov_deg)
    {
        if (g_offsets.Camera_FieldOfView == 0 || !g_memory.can_write()) return false;
        uintptr_t camera = 0;
        { std::lock_guard<std::mutex> lock(mutex_); camera = snap_.camera; }
        if (!MemoryManager::is_valid_ptr(camera))
            return false;

        const float cur_main = g_memory.read<float>(camera + g_offsets.Camera_FieldOfView);
        if (cur_main <= 0.f || cur_main > 1000.f) return false;

        // Dialeto: < 4.0 => radianos, senão graus.
        const bool radians = cur_main < 4.0f;
        const float target = radians ? (fov_deg * 3.14159265358979323846f / 180.0f) : fov_deg;
        const float tol = radians ? 0.0025f : 0.15f; // ~0.14deg / 0.15deg

        // Não sobrescreve FOV absurdamente pequeno (jogo em cutscene/menu com FOV próprio).
        if (radians && cur_main < 0.20f) return false;
        if (!radians && cur_main < 10.0f) return false;

        bool ok = true;
        const float drift = std::fabs(cur_main - target);
        // Reescreve sempre que o engine puxou o valor de volta. Sem throttle: throttle de 200ms
        // criava a batalha visível (jogo volta a 70 por 200ms, external reescreve).
        // Deadband (tol) evita write inútil quando já estamos no alvo.
        if (drift > tol)
            ok = g_memory.write<float>(camera + g_offsets.Camera_FieldOfView, target);

        // Mantém MaxAxis em sync (alguns builds usam esse campo). Só toca se o valor atual
        // parece estar no mesmo dialeto e na faixa de FOV de câmera.
        if (g_offsets.Camera_MaxAxisFieldOfView != 0)
        {
            const float cur_max = g_memory.read<float>(camera + g_offsets.Camera_MaxAxisFieldOfView);
            const bool max_looks_like_fov =
                (radians && cur_max > 0.20f && cur_max < 3.2f) ||
                (!radians && cur_max > 10.0f && cur_max < 170.0f);
            if (max_looks_like_fov && std::fabs(cur_max - target) > tol)
                g_memory.write<float>(camera + g_offsets.Camera_MaxAxisFieldOfView, target);
        }
        return ok;
    }

    bool Sdk::set_camera_offset(const Vec3& offset)
    {
        if (g_offsets.Humanoid_CameraOffset == 0 || !g_memory.can_write()) return false;
        uintptr_t humanoid = 0;
        { std::lock_guard<std::mutex> lock(mutex_); humanoid = snap_.local.humanoid; }
        if (!MemoryManager::is_valid_ptr(humanoid))
            return false;
        const Vec3 cur = g_memory.read<Vec3>(humanoid + g_offsets.Humanoid_CameraOffset);
        const float dx = cur.x - offset.x;
        const float dy = cur.y - offset.y;
        const float dz = cur.z - offset.z;
        if ((dx*dx + dy*dy + dz*dz) < 0.0001f)
            return true; // ja igual; evita luta/tremor contra o engine
        return g_memory.write<Vec3>(humanoid + g_offsets.Humanoid_CameraOffset, offset);
    }

    bool Sdk::set_camera_zoom(float min_zoom, float max_zoom)
    {
        if (!g_memory.can_write()) return false;
        uintptr_t local_player = 0;
        { std::lock_guard<std::mutex> lock(mutex_); local_player = snap_.local_player; }
        if (!MemoryManager::is_valid_ptr(local_player))
            return false;
        bool ok = true;
        if (g_offsets.Player_MinZoomDistance != 0)
        {
            const float cur = g_memory.read<float>(local_player + g_offsets.Player_MinZoomDistance);
            if (std::fabs(cur - min_zoom) > 0.05f)
                ok &= g_memory.write<float>(local_player + g_offsets.Player_MinZoomDistance, min_zoom);
        }
        if (g_offsets.Player_MaxZoomDistance != 0)
        {
            const float cur = g_memory.read<float>(local_player + g_offsets.Player_MaxZoomDistance);
            if (std::fabs(cur - max_zoom) > 0.05f)
                ok &= g_memory.write<float>(local_player + g_offsets.Player_MaxZoomDistance, max_zoom);
        }
        return ok;
    }

    bool Sdk::set_camera_mode(int mode)
    {
        if (g_offsets.Player_CameraMode == 0 || !g_memory.can_write()) return false;
        uintptr_t local_player = 0;
        { std::lock_guard<std::mutex> lock(mutex_); local_player = snap_.local_player; }
        if (!MemoryManager::is_valid_ptr(local_player))
            return false;
        const int32_t cur = g_memory.read<int32_t>(local_player + g_offsets.Player_CameraMode);
        if (cur == static_cast<int32_t>(mode))
            return true; // ja no modo pedido; evita fight frame-a-frame
        // Throttle: alguns jogos re-forcam o CameraMode; reescrever todo frame vira "tremida".
        static double last_write = 0.0;
        const double now = std::chrono::duration<double>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        if (now - last_write < 0.20)
            return true;
        const bool ok = g_memory.write<int32_t>(local_player + g_offsets.Player_CameraMode, mode);
        if (ok) last_write = now;
        return ok;
    }

    bool Sdk::set_camera_subject(uintptr_t subject)
    {
        if (g_offsets.Camera_CameraSubject == 0 || !g_memory.can_write() || !MemoryManager::is_valid_ptr(subject))
            return false;
        uintptr_t camera = 0;
        { std::lock_guard<std::mutex> lock(mutex_); camera = snap_.camera; }
        if (!MemoryManager::is_valid_ptr(camera))
            return false;
        return g_memory.write<uintptr_t>(camera + g_offsets.Camera_CameraSubject, subject);
    }

    // ---------------------------------------------------------------------------
    // Camera override. O CFrame da Camera e 12 floats: 3x3 row-major (rotacao) seguido
    // de 3 floats de posicao. Camera.Rotation e Camera.Position sao o mesmo bloco, com
    // Position = Rotation + 36. Ler/escrever 48 bytes mantem o par consistente.
    // ---------------------------------------------------------------------------
    static bool camera_cframe_base(uintptr_t& base, uintptr_t& pos_off)
    {
        const uintptr_t rot = g_offsets.Camera_Rotation != 0 ? g_offsets.Camera_Rotation
                                                             : g_offsets.Camera_CFrame;
        const uintptr_t pos = g_offsets.Camera_Position != 0 ? g_offsets.Camera_Position
                                                             : (rot != 0 ? rot + 36 : 0);
        if (rot == 0 || pos == 0 || pos != rot + 36)
            return false;
        base = rot;
        pos_off = pos;
        return true;
    }

    bool Sdk::read_camera_cframe(Vec3& eye, Vec3& forward) const
    {
        uintptr_t base = 0, pos_off = 0;
        if (!camera_cframe_base(base, pos_off))
            return false;
        uintptr_t camera = 0;
        { std::lock_guard<std::mutex> lock(mutex_); camera = snap_.camera; }
        if (!MemoryManager::is_valid_ptr(camera))
            return false;

        float cf[12]{};
        if (!g_memory.read_bytes(camera + base, cf, sizeof(cf)))
            return false;

        // colunas do CFrame: X = right, Y = up, Z = -forward
        const Vec3 right{ cf[0], cf[3], cf[6] };
        const Vec3 back{ cf[2], cf[5], cf[8] };
        eye = { cf[9], cf[10], cf[11] };
        if (std::fabs(right.length() - 1.f) > 0.05f || std::fabs(back.length() - 1.f) > 0.05f)
            return false; // bloco nao parece um CFrame valido nesta build
        forward = back * -1.f;
        return true;
    }

    bool Sdk::write_camera_cframe(const Vec3& eye, const Vec3& forward)
    {
        uintptr_t base = 0, pos_off = 0;
        if (!camera_cframe_base(base, pos_off) || !g_memory.can_write())
            return false;
        uintptr_t camera = 0;
        { std::lock_guard<std::mutex> lock(mutex_); camera = snap_.camera; }
        if (!MemoryManager::is_valid_ptr(camera))
            return false;

        const float flen = forward.length();
        if (flen < 1e-5f)
            return false;
        const Vec3 f = forward * (1.f / flen);

        Vec3 right = f.cross(Vec3{ 0.f, 1.f, 0.f });
        if (right.length() < 1e-5f)
            right = Vec3{ 1.f, 0.f, 0.f }; // olhando reto pra cima/baixo
        right = right.normalized();
        const Vec3 up = right.cross(f);

        float cf[12] = {
            right.x, up.x, -f.x,
            right.y, up.y, -f.y,
            right.z, up.z, -f.z,
            eye.x,   eye.y,   eye.z
        };
        (void)pos_off;
        return g_memory.write_bytes(camera + base, cf, sizeof(cf));
    }

    bool Sdk::set_camera_type(int type)
    {
        if (g_offsets.Camera_CameraType == 0 || !g_memory.can_write())
            return false;
        uintptr_t camera = 0;
        { std::lock_guard<std::mutex> lock(mutex_); camera = snap_.camera; }
        if (!MemoryManager::is_valid_ptr(camera))
            return false;
        return g_memory.write<int32_t>(camera + g_offsets.Camera_CameraType, type);
    }

    bool Sdk::get_camera_type(int& type) const
    {
        if (g_offsets.Camera_CameraType == 0)
            return false;
        uintptr_t camera = 0;
        { std::lock_guard<std::mutex> lock(mutex_); camera = snap_.camera; }
        if (!MemoryManager::is_valid_ptr(camera))
            return false;
        type = g_memory.read<int32_t>(camera + g_offsets.Camera_CameraType);
        return true;
    }

    bool Sdk::set_near_plane(float value)
    {
        if (g_offsets.Camera_NearPlaneZ == 0 || !g_memory.can_write())
            return false;
        uintptr_t camera = 0;
        { std::lock_guard<std::mutex> lock(mutex_); camera = snap_.camera; }
        if (!MemoryManager::is_valid_ptr(camera))
            return false;
        return g_memory.write<float>(camera + g_offsets.Camera_NearPlaneZ, value);
    }

    bool Sdk::get_near_plane(float& value) const
    {
        if (g_offsets.Camera_NearPlaneZ == 0)
            return false;
        uintptr_t camera = 0;
        { std::lock_guard<std::mutex> lock(mutex_); camera = snap_.camera; }
        if (!MemoryManager::is_valid_ptr(camera))
            return false;
        value = g_memory.read<float>(camera + g_offsets.Camera_NearPlaneZ);
        return true;
    }

    // ---------------------------------------------------------------------------
    // Ambiente: Atmosphere / Sky / Terrain. Todos sao filhos conhecidos de Lighting
    // (Atmosphere, Sky) e Workspace (Terrain) e ja vem no snapshot ou sao cacheados aqui.
    // ---------------------------------------------------------------------------
    bool Sdk::set_atmosphere(float density, float haze, float glare, float decay,
                             float start_distance, const Color3& color)
    {
        if (!g_memory.can_write())
            return false;
        uintptr_t atmo = 0;
        { std::lock_guard<std::mutex> lock(mutex_); atmo = snap_.atmosphere; }
        if (!MemoryManager::is_valid_ptr(atmo))
            return false;

        bool ok = true;
        if (g_offsets.Atmosphere_Density != 0)      ok &= g_memory.write<float>(atmo + g_offsets.Atmosphere_Density, density);
        if (g_offsets.Atmosphere_Haze != 0)         ok &= g_memory.write<float>(atmo + g_offsets.Atmosphere_Haze, haze);
        if (g_offsets.Atmosphere_Glare != 0)        ok &= g_memory.write<float>(atmo + g_offsets.Atmosphere_Glare, glare);
        if (g_offsets.Atmosphere_Decay != 0)        ok &= g_memory.write<float>(atmo + g_offsets.Atmosphere_Decay, decay);
        if (g_offsets.Atmosphere_StartDistance != 0) ok &= g_memory.write<float>(atmo + g_offsets.Atmosphere_StartDistance, start_distance);
        if (g_offsets.Atmosphere_Color != 0)        ok &= g_memory.write<Color3>(atmo + g_offsets.Atmosphere_Color, color);
        return ok;
    }

    bool Sdk::set_sky(float sun_size, float moon_size, int star_count, float orientation,
                      bool celestial_bodies)
    {
        if (!g_memory.can_write())
            return false;
        uintptr_t sky = 0;
        { std::lock_guard<std::mutex> lock(mutex_); sky = snap_.sky; }
        if (!MemoryManager::is_valid_ptr(sky))
            return false;

        bool ok = true;
        if (g_offsets.Sky_SunAngularSize != 0)   ok &= g_memory.write<float>(sky + g_offsets.Sky_SunAngularSize, sun_size);
        if (g_offsets.Sky_MoonAngularSize != 0)  ok &= g_memory.write<float>(sky + g_offsets.Sky_MoonAngularSize, moon_size);
        if (g_offsets.Sky_StarCount != 0)        ok &= g_memory.write<int32_t>(sky + g_offsets.Sky_StarCount, star_count);
        if (g_offsets.Sky_SkyboxOrientation != 0) ok &= g_memory.write<float>(sky + g_offsets.Sky_SkyboxOrientation, orientation);
        if (g_offsets.Sky_CelestialBodiesShown != 0) ok &= g_memory.write<uint8_t>(sky + g_offsets.Sky_CelestialBodiesShown, celestial_bodies ? 1 : 0);
        return ok;
    }

    namespace
    {
        // Cache do Terrain: vive fora do snapshot (o walker ignora Terrain para nao
        // gastar primitivas) e e refrescado a cada 2 s para sobreviver a troca de mapa.
        uintptr_t g_terrain_ptr = 0;
        float     g_terrain_stamp = -1000.f;

        uintptr_t terrain_from(uintptr_t workspace)
        {
            const float now = static_cast<float>(::GetTickCount64() / 1000.0);
            if (!MemoryManager::is_valid_ptr(g_terrain_ptr) || now - g_terrain_stamp > 2.f)
            {
                g_terrain_ptr = MemoryManager::is_valid_ptr(workspace)
                    ? g_sdk.find_first_child_of_class(workspace, "Terrain")
                    : 0;
                g_terrain_stamp = now;
            }
            return g_terrain_ptr;
        }
    }

    bool Sdk::set_terrain_water(bool enabled, const Color3& color, float transparency,
                                float wave_size, float wave_speed)
    {
        if (!g_memory.can_write())
            return false;

        uintptr_t workspace = 0;
        { std::lock_guard<std::mutex> lock(mutex_); workspace = snap_.workspace; }
        const uintptr_t terrain = terrain_from(workspace);
        if (!MemoryManager::is_valid_ptr(terrain))
            return false;

        if (!enabled)
            return true; // nada a escrever; o chamador restaura os valores originais antes

        bool ok = true;
        if (g_offsets.Terrain_WaterTransparency != 0) ok &= g_memory.write<float>(terrain + g_offsets.Terrain_WaterTransparency, transparency);
        if (g_offsets.Terrain_WaterWaveSize != 0)     ok &= g_memory.write<float>(terrain + g_offsets.Terrain_WaterWaveSize, wave_size);
        if (g_offsets.Terrain_WaterWaveSpeed != 0)    ok &= g_memory.write<float>(terrain + g_offsets.Terrain_WaterWaveSpeed, wave_speed);
        if (g_offsets.Terrain_WaterColor != 0)        ok &= g_memory.write<Color3>(terrain + g_offsets.Terrain_WaterColor, color);
        return ok;
    }

    bool Sdk::read_terrain_water(float& transparency, float& wave_size, float& wave_speed,
                                 Color3& color) const
    {
        uintptr_t workspace = 0;
        { std::lock_guard<std::mutex> lock(mutex_); workspace = snap_.workspace; }
        const uintptr_t terrain = terrain_from(workspace);
        if (!MemoryManager::is_valid_ptr(terrain))
            return false;

        bool ok = true;
        if (g_offsets.Terrain_WaterTransparency != 0) { transparency = g_memory.read<float>(terrain + g_offsets.Terrain_WaterTransparency); ok = true; }
        if (g_offsets.Terrain_WaterWaveSize != 0)     wave_size = g_memory.read<float>(terrain + g_offsets.Terrain_WaterWaveSize);
        if (g_offsets.Terrain_WaterWaveSpeed != 0)    wave_speed = g_memory.read<float>(terrain + g_offsets.Terrain_WaterWaveSpeed);
        if (g_offsets.Terrain_WaterColor != 0)        color = g_memory.read<Color3>(terrain + g_offsets.Terrain_WaterColor);
        return ok;
    }

    bool Sdk::set_max_fps(float fps)
    {
        if (g_offsets.TaskScheduler_MaxFPS == 0 || !g_memory.can_write()) return false;
        uintptr_t ts = 0;
        { std::lock_guard<std::mutex> lock(mutex_); ts = snap_.task_scheduler; }
        if (!MemoryManager::is_valid_ptr(ts))
            return false;
        return g_memory.write<double>(ts + g_offsets.TaskScheduler_MaxFPS, static_cast<double>(fps));
    }

    bool Sdk::teleport_local_to(const Vec3& pos)
    {
        if (g_offsets.Primitive_Position == 0 || !g_memory.can_write()) return false;
        uintptr_t prim = 0;
        { std::lock_guard<std::mutex> lock(mutex_); prim = snap_.local.root_primitive; }
        if (!MemoryManager::is_valid_ptr(prim))
            return false;
        return g_memory.write<Vec3>(prim + g_offsets.Primitive_Position, pos);
    }

    bool Sdk::set_local_velocity(const Vec3& vel)
    {
        if (g_offsets.Primitive_AssemblyLinearVelocity == 0 || !g_memory.can_write()) return false;
        uintptr_t prim = 0;
        { std::lock_guard<std::mutex> lock(mutex_); prim = snap_.local.root_primitive; }
        if (!MemoryManager::is_valid_ptr(prim))
            return false;
        return g_memory.write<Vec3>(prim + g_offsets.Primitive_AssemblyLinearVelocity, vel);
    }

    bool Sdk::set_local_rotation(const Mat3& rot)
    {
        if (g_offsets.Primitive_Rotation == 0 || !g_memory.can_write()) return false;
        uintptr_t prim = 0;
        { std::lock_guard<std::mutex> lock(mutex_); prim = snap_.local.root_primitive; }
        if (!MemoryManager::is_valid_ptr(prim))
            return false;
        return g_memory.write<Mat3>(prim + g_offsets.Primitive_Rotation, rot);
    }

    bool Sdk::set_local_noclip(bool enabled)
    {
        if (!g_memory.can_write() || g_offsets.Primitive_Flags == 0)
            return false;

        if (enabled)
        {
            std::vector<uintptr_t> prims;
            { std::lock_guard<std::mutex> lock(mutex_); prims = snap_.local.char_primitives; }
            noclip_was_active_ = true;
            for (uintptr_t prim : prims)
            {
                if (!MemoryManager::is_valid_ptr(prim))
                    continue;
                const uint8_t flags = g_memory.read<uint8_t>(prim + g_offsets.Primitive_Flags);
                if (original_flags_.find(prim) == original_flags_.end())
                    original_flags_[prim] = flags;
                const uint8_t cleared = static_cast<uint8_t>(flags & ~static_cast<uint8_t>(g_offsets.PrimitiveFlags_CanCollide));
                if (cleared != flags)
                    g_memory.write<uint8_t>(prim + g_offsets.Primitive_Flags, cleared);
            }
            return true;
        }
        else if (noclip_was_active_)
        {
            noclip_was_active_ = false;
            for (const auto& [prim, orig] : original_flags_)
            {
                if (MemoryManager::is_valid_ptr(prim))
                    g_memory.write<uint8_t>(prim + g_offsets.Primitive_Flags, orig);
            }
            original_flags_.clear();
            return true;
        }
        return false;
    }

    bool Sdk::apply_fullbright(bool enabled, float brightness, float exposure, bool no_shadows)
    {
        if (!g_memory.can_write()) return false;
        uintptr_t lighting = 0;
        { std::lock_guard<std::mutex> lock(mutex_); lighting = snap_.lighting; }
        if (!MemoryManager::is_valid_ptr(lighting))
            return false;

        if (enabled)
        {
            fullbright_was_active_ = true;
            const Color3 white{ 1.f, 1.f, 1.f };
            g_memory.write<float>(lighting + g_offsets.Lighting_Brightness, brightness);
            g_memory.write<float>(lighting + g_offsets.Lighting_ExposureCompensation, exposure);
            g_memory.write<Color3>(lighting + g_offsets.Lighting_Ambient, white);
            g_memory.write<Color3>(lighting + g_offsets.Lighting_OutdoorAmbient, white);
            if (no_shadows && g_offsets.Lighting_GlobalShadows != 0)
                g_memory.write<uint8_t>(lighting + g_offsets.Lighting_GlobalShadows, 0);
            return true;
        }
        else if (fullbright_was_active_)
        {
            fullbright_was_active_ = false;
            if (backup_.captured && backup_.lighting_ptr == lighting)
            {
                g_memory.write<float>(lighting + g_offsets.Lighting_Brightness, backup_.brightness);
                g_memory.write<float>(lighting + g_offsets.Lighting_ExposureCompensation, backup_.exposure);
                g_memory.write<uint8_t>(lighting + g_offsets.Lighting_GlobalShadows, backup_.global_shadows);
                g_memory.write<Color3>(lighting + g_offsets.Lighting_Ambient, backup_.ambient);
                g_memory.write<Color3>(lighting + g_offsets.Lighting_OutdoorAmbient, backup_.outdoor);
            }
            return true;
        }
        return false;
    }

    bool Sdk::apply_no_fog(bool enabled)
    {
        if (!g_memory.can_write()) return false;
        uintptr_t lighting = 0, atmosphere = 0;
        { std::lock_guard<std::mutex> lock(mutex_); lighting = snap_.lighting; atmosphere = snap_.atmosphere; }
        if (!MemoryManager::is_valid_ptr(lighting))
            return false;

        if (enabled)
        {
            no_fog_was_active_ = true;
            g_memory.write<float>(lighting + g_offsets.Lighting_FogStart, 100000.f);
            g_memory.write<float>(lighting + g_offsets.Lighting_FogEnd, 100000.f);
            if (MemoryManager::is_valid_ptr(atmosphere))
            {
                g_memory.write<float>(atmosphere + g_offsets.Atmosphere_Density, 0.f);
                g_memory.write<float>(atmosphere + g_offsets.Atmosphere_Haze, 0.f);
                g_memory.write<float>(atmosphere + g_offsets.Atmosphere_Glare, 0.f);
                g_memory.write<float>(atmosphere + g_offsets.Atmosphere_Offset, 0.f);
            }
            return true;
        }
        else if (no_fog_was_active_)
        {
            no_fog_was_active_ = false;
            if (backup_.captured && backup_.lighting_ptr == lighting)
            {
                g_memory.write<float>(lighting + g_offsets.Lighting_FogStart, backup_.fog_start);
                g_memory.write<float>(lighting + g_offsets.Lighting_FogEnd, backup_.fog_end);
                if (MemoryManager::is_valid_ptr(atmosphere) && backup_.atmo_ptr == atmosphere)
                {
                    g_memory.write<float>(atmosphere + g_offsets.Atmosphere_Density, backup_.atmo_density);
                    g_memory.write<float>(atmosphere + g_offsets.Atmosphere_Haze, backup_.atmo_haze);
                    g_memory.write<float>(atmosphere + g_offsets.Atmosphere_Glare, backup_.atmo_glare);
                    g_memory.write<float>(atmosphere + g_offsets.Atmosphere_Offset, backup_.atmo_offset);
                }
            }
            return true;
        }
        return false;
    }

    bool Sdk::apply_postfx_disable(bool no_blur, bool no_dof, bool no_bloom, bool no_cc, bool no_sunrays)
    {
        if (!g_memory.can_write()) return false;
        if (!no_blur && !no_dof && !no_bloom && !no_cc && !no_sunrays)
            return true;

        bool valid = false;
        std::vector<uintptr_t> blur, dof, bloom, cc, sun;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            valid = snap_.valid;
            if (no_blur) blur = snap_.blur_effects;
            if (no_dof) dof = snap_.dof_effects;
            if (no_bloom) bloom = snap_.bloom_effects;
            if (no_cc) cc = snap_.color_correction_effects;
            if (no_sunrays) sun = snap_.sunrays_effects;
        }
        if (!valid)
            return false;

        auto toggle_list = [](const std::vector<uintptr_t>& list, uintptr_t off, bool disable) {
            if (off == 0) return;
            for (uintptr_t fx : list)
            {
                if (MemoryManager::is_valid_ptr(fx))
                    g_memory.write<uint8_t>(fx + off, disable ? 0 : 1);
            }
        };

        if (no_blur) toggle_list(blur, g_offsets.BlurEffect_Enabled, true);
        if (no_dof) toggle_list(dof, g_offsets.DepthOfFieldEffect_Enabled, true);
        if (no_bloom) toggle_list(bloom, g_offsets.BloomEffect_Enabled, true);
        if (no_cc) toggle_list(cc, g_offsets.ColorCorrectionEffect_Enabled, true);
        if (no_sunrays) toggle_list(sun, g_offsets.SunRaysEffect_Enabled, true);
        return true;
    }

    bool Sdk::apply_custom_lighting(bool enabled, const Color3& ambient, const Color3& outdoor, const Color3& fog_color, float lat, int star_count)
    {
        if (!g_memory.can_write()) return false;
        uintptr_t lighting = 0, sky = 0;
        { std::lock_guard<std::mutex> lock(mutex_); lighting = snap_.lighting; sky = snap_.sky; }
        if (!MemoryManager::is_valid_ptr(lighting))
            return false;

        if (enabled)
        {
            custom_light_was_active_ = true;
            g_memory.write<Color3>(lighting + g_offsets.Lighting_Ambient, ambient);
            g_memory.write<Color3>(lighting + g_offsets.Lighting_OutdoorAmbient, outdoor);
            g_memory.write<Color3>(lighting + g_offsets.Lighting_FogColor, fog_color);
            g_memory.write<float>(lighting + g_offsets.Lighting_GeographicLatitude, lat);
            if (MemoryManager::is_valid_ptr(sky) && g_offsets.Sky_StarCount != 0)
                g_memory.write<int32_t>(sky + g_offsets.Sky_StarCount, star_count);
            return true;
        }
        else if (custom_light_was_active_)
        {
            custom_light_was_active_ = false;
            if (backup_.captured && backup_.lighting_ptr == lighting)
            {
                g_memory.write<Color3>(lighting + g_offsets.Lighting_Ambient, backup_.ambient);
                g_memory.write<Color3>(lighting + g_offsets.Lighting_OutdoorAmbient, backup_.outdoor);
                g_memory.write<Color3>(lighting + g_offsets.Lighting_FogColor, backup_.fog_color);
                g_memory.write<float>(lighting + g_offsets.Lighting_GeographicLatitude, backup_.geo_lat);
                if (MemoryManager::is_valid_ptr(sky) && backup_.sky_ptr == sky)
                    g_memory.write<int32_t>(sky + g_offsets.Sky_StarCount, backup_.star_count);
            }
            return true;
        }
        return false;
    }
}
