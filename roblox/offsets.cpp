#include "offsets.hpp"
#include "memory.hpp"
#include <fstream>
#include <sstream>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <cmath>

namespace rbx
{
    namespace
    {
        // Compile-time default for Lighting.ClockTime (0xB0) on 0.750.0.30937. The live
        // member dump omits the key, which leaves the offset 0 and disables the timezone
        // feature; this restores it on load when the dump carries no value for it.
        constexpr uintptr_t kDefaultClockTime = 176;

        struct OffsetEntry
        {
            const char* key;
            uintptr_t Offsets::* member;
        };

        const std::vector<OffsetEntry>& get_offset_table()
        {
            static const std::vector<OffsetEntry> table = {
                { "VisualEngine.Pointer", &Offsets::VisualEngine_Pointer },
                { "VisualEngine.Dimensions", &Offsets::VisualEngine_Dimensions },
                { "VisualEngine.FakeDataModel", &Offsets::VisualEngine_FakeDataModel },
                { "VisualEngine.RenderView", &Offsets::VisualEngine_RenderView },
                { "VisualEngine.ViewMatrix", &Offsets::VisualEngine_ViewMatrix },
                { "FakeDataModel.Pointer", &Offsets::FakeDataModel_Pointer },
                { "FakeDataModel.RealDataModel", &Offsets::FakeDataModel_RealDataModel },
                { "DataModel.CreatorId", &Offsets::DataModel_CreatorId },
                { "DataModel.GameId", &Offsets::DataModel_GameId },
                { "DataModel.GameLoaded", &Offsets::DataModel_GameLoaded },
                { "DataModel.JobId", &Offsets::DataModel_JobId },
                { "DataModel.PlaceId", &Offsets::DataModel_PlaceId },
                { "DataModel.PlaceVersion", &Offsets::DataModel_PlaceVersion },
                { "DataModel.PrimitiveCount", &Offsets::DataModel_PrimitiveCount },
                { "DataModel.ScriptContext", &Offsets::DataModel_ScriptContext },
                { "DataModel.ServerIP", &Offsets::DataModel_ServerIP },
                { "DataModel.Workspace", &Offsets::DataModel_Workspace },
                { "Instance.ChildrenStart", &Offsets::Instance_ChildrenStart },
                { "Instance.ChildrenEnd", &Offsets::Instance_ChildrenEnd },
                { "Instance.ClassBase", &Offsets::Instance_ClassBase },
                { "Instance.ClassDescriptor", &Offsets::Instance_ClassDescriptor },
                { "Instance.ClassName", &Offsets::Instance_ClassName },
                { "Instance.Name", &Offsets::Instance_Name },
                { "Instance.NameContainer", &Offsets::Instance_NameContainer },
                { "Instance.Parent", &Offsets::Instance_Parent },
                { "Instance.This", &Offsets::Instance_This },
                { "Misc.StringLength", &Offsets::Misc_StringLength },
                { "Misc.Value", &Offsets::Misc_Value },
                { "Workspace.CurrentCamera", &Offsets::Workspace_CurrentCamera },
                { "Workspace.DistributedGameTime", &Offsets::Workspace_DistributedGameTime },
                { "Workspace.ReadOnlyGravity", &Offsets::Workspace_ReadOnlyGravity },
                { "Workspace.World", &Offsets::Workspace_World },
                { "World.AirProperties", &Offsets::World_AirProperties },
                { "World.FallenPartsDestroyHeight", &Offsets::World_FallenPartsDestroyHeight },
                { "World.Gravity", &Offsets::World_Gravity },
                { "World.Primitives", &Offsets::World_Primitives },
                { "World.worldStepsPerSec", &Offsets::World_worldStepsPerSec },
                { "Camera.CameraSubject", &Offsets::Camera_CameraSubject },
                { "Camera.CameraType", &Offsets::Camera_CameraType },
                { "Camera.CFrame", &Offsets::Camera_CFrame },
                { "Camera.FieldOfView", &Offsets::Camera_FieldOfView },
                { "Camera.Focus", &Offsets::Camera_Focus },
                { "Camera.HeadLocked", &Offsets::Camera_HeadLocked },
                { "Camera.ImagePlaneDepth", &Offsets::Camera_ImagePlaneDepth },
                { "Camera.NearPlaneZ", &Offsets::Camera_NearPlaneZ },
                { "Camera.Position", &Offsets::Camera_Position },
                { "Camera.Rotation", &Offsets::Camera_Rotation },
                { "Camera.ViewStretch", &Offsets::Camera_ViewStretch },
                { "Player.AccountAge", &Offsets::Player_AccountAge },
                { "Player.CameraMode", &Offsets::Player_CameraMode },
                { "Player.DisplayName", &Offsets::Player_DisplayName },
                { "Player.HealthDisplayDistance", &Offsets::Player_HealthDisplayDistance },
                { "Player.LocalPlayer", &Offsets::Player_LocalPlayer },
                { "Player.LocaleId", &Offsets::Player_LocaleId },
                { "Player.MaxZoomDistance", &Offsets::Player_MaxZoomDistance },
                { "Player.MinZoomDistance", &Offsets::Player_MinZoomDistance },
                { "Player.ModelInstance", &Offsets::Player_ModelInstance },
                { "Player.Mouse", &Offsets::Player_Mouse },
                { "Player.NameDisplayDistance", &Offsets::Player_NameDisplayDistance },
                { "Player.Team", &Offsets::Player_Team },
                { "Player.TeamColor", &Offsets::Player_TeamColor },
                { "Player.UserId", &Offsets::Player_UserId },
                { "Team.BrickColor", &Offsets::Team_BrickColor },
                { "Humanoid.AutoJumpEnabled", &Offsets::Humanoid_AutoJumpEnabled },
                { "Humanoid.AutoRotate", &Offsets::Humanoid_AutoRotate },
                { "Humanoid.CameraOffset", &Offsets::Humanoid_CameraOffset },
                { "Humanoid.DisplayName", &Offsets::Humanoid_DisplayName },
                { "Humanoid.Health", &Offsets::Humanoid_Health },
                { "Humanoid.HipHeight", &Offsets::Humanoid_HipHeight },
                { "Humanoid.HumanoidRootPart", &Offsets::Humanoid_HumanoidRootPart },
                { "Humanoid.HumanoidState", &Offsets::Humanoid_HumanoidState },
                { "Humanoid.HumanoidStateID", &Offsets::Humanoid_HumanoidStateID },
                { "Humanoid.IsWalking", &Offsets::Humanoid_IsWalking },
                { "Humanoid.Jump", &Offsets::Humanoid_Jump },
                { "Humanoid.JumpHeight", &Offsets::Humanoid_JumpHeight },
                { "Humanoid.JumpPower", &Offsets::Humanoid_JumpPower },
                { "Humanoid.MaxHealth", &Offsets::Humanoid_MaxHealth },
                { "Humanoid.MoveDirection", &Offsets::Humanoid_MoveDirection },
                { "Humanoid.PlatformStand", &Offsets::Humanoid_PlatformStand },
                { "Humanoid.RigType", &Offsets::Humanoid_RigType },
                { "Humanoid.SeatPart", &Offsets::Humanoid_SeatPart },
                { "Humanoid.Sit", &Offsets::Humanoid_Sit },
                { "Humanoid.UseJumpPower", &Offsets::Humanoid_UseJumpPower },
                { "Humanoid.Walkspeed", &Offsets::Humanoid_Walkspeed },
                { "Humanoid.WalkspeedCheck", &Offsets::Humanoid_WalkspeedCheck },
                { "BasePart.CastShadow", &Offsets::BasePart_CastShadow },
                { "BasePart.Color3", &Offsets::BasePart_Color3 },
                { "BasePart.Locked", &Offsets::BasePart_Locked },
                { "BasePart.Massless", &Offsets::BasePart_Massless },
                { "BasePart.Primitive", &Offsets::BasePart_Primitive },
                { "BasePart.Reflectance", &Offsets::BasePart_Reflectance },
                { "BasePart.Transparency", &Offsets::BasePart_Transparency },
                { "Primitive.AssemblyAngularVelocity", &Offsets::Primitive_AssemblyAngularVelocity },
                { "Primitive.AssemblyLinearVelocity", &Offsets::Primitive_AssemblyLinearVelocity },
                { "Primitive.Flags", &Offsets::Primitive_Flags },
                { "Primitive.Material", &Offsets::Primitive_Material },
                { "Primitive.Owner", &Offsets::Primitive_Owner },
                { "Primitive.Position", &Offsets::Primitive_Position },
                { "Primitive.Rotation", &Offsets::Primitive_Rotation },
                { "Primitive.Size", &Offsets::Primitive_Size },
                { "PrimitiveFlags.Anchored", &Offsets::PrimitiveFlags_Anchored },
                { "PrimitiveFlags.CanCollide", &Offsets::PrimitiveFlags_CanCollide },
                { "PrimitiveFlags.CanTouch", &Offsets::PrimitiveFlags_CanTouch },
                { "PrimitiveFlags.CanQuery", &Offsets::PrimitiveFlags_CanQuery },
                { "Lighting.Ambient", &Offsets::Lighting_Ambient },
                { "Lighting.Brightness", &Offsets::Lighting_Brightness },
                { "Lighting.ClockTime", &Offsets::Lighting_ClockTime },
                { "Lighting.ColorShift_Bottom", &Offsets::Lighting_ColorShift_Bottom },
                { "Lighting.ColorShift_Top", &Offsets::Lighting_ColorShift_Top },
                { "Lighting.EnvironmentDiffuseScale", &Offsets::Lighting_EnvironmentDiffuseScale },
                { "Lighting.EnvironmentSpecularScale", &Offsets::Lighting_EnvironmentSpecularScale },
                { "Lighting.ExposureCompensation", &Offsets::Lighting_ExposureCompensation },
                { "Lighting.FogColor", &Offsets::Lighting_FogColor },
                { "Lighting.FogEnd", &Offsets::Lighting_FogEnd },
                { "Lighting.FogStart", &Offsets::Lighting_FogStart },
                { "Lighting.GeographicLatitude", &Offsets::Lighting_GeographicLatitude },
                { "Lighting.GlobalShadows", &Offsets::Lighting_GlobalShadows },
                { "Lighting.OutdoorAmbient", &Offsets::Lighting_OutdoorAmbient },
                { "Lighting.Sky", &Offsets::Lighting_Sky },
                { "Atmosphere.Color", &Offsets::Atmosphere_Color },
                { "Atmosphere.Decay", &Offsets::Atmosphere_Decay },
                { "Atmosphere.Density", &Offsets::Atmosphere_Density },
                { "Atmosphere.Glare", &Offsets::Atmosphere_Glare },
                { "Atmosphere.Haze", &Offsets::Atmosphere_Haze },
                { "Atmosphere.Offset", &Offsets::Atmosphere_Offset },
                { "Atmosphere.StartDistance", &Offsets::Atmosphere_StartDistance },
                { "BloomEffect.Enabled", &Offsets::BloomEffect_Enabled },
                { "BloomEffect.Intensity", &Offsets::BloomEffect_Intensity },
                { "BloomEffect.Size", &Offsets::BloomEffect_Size },
                { "BloomEffect.Threshold", &Offsets::BloomEffect_Threshold },
                { "BlurEffect.Enabled", &Offsets::BlurEffect_Enabled },
                { "BlurEffect.Size", &Offsets::BlurEffect_Size },
                { "ColorCorrectionEffect.Enabled", &Offsets::ColorCorrectionEffect_Enabled },
                { "ColorCorrectionEffect.TintColor", &Offsets::ColorCorrectionEffect_TintColor },
                { "ColorCorrectionEffect.Brightness", &Offsets::ColorCorrectionEffect_Brightness },
                { "ColorCorrectionEffect.Contrast", &Offsets::ColorCorrectionEffect_Contrast },
                { "DepthOfFieldEffect.Enabled", &Offsets::DepthOfFieldEffect_Enabled },
                { "SunRaysEffect.Enabled", &Offsets::SunRaysEffect_Enabled },
                { "Sky.MoonAngularSize", &Offsets::Sky_MoonAngularSize },
                { "Sky.StarCount", &Offsets::Sky_StarCount },
                { "Sky.SunAngularSize", &Offsets::Sky_SunAngularSize },
                { "Sky.CelestialBodiesShown", &Offsets::Sky_CelestialBodiesShown },
                { "Sky.SkyboxOrientation", &Offsets::Sky_SkyboxOrientation },
                { "Terrain.WaterColor", &Offsets::Terrain_WaterColor },
                { "Terrain.WaterReflectance", &Offsets::Terrain_WaterReflectance },
                { "Terrain.WaterTransparency", &Offsets::Terrain_WaterTransparency },
                { "Terrain.WaterWaveSize", &Offsets::Terrain_WaterWaveSize },
                { "Terrain.WaterWaveSpeed", &Offsets::Terrain_WaterWaveSpeed },
                { "TaskScheduler.Pointer", &Offsets::TaskScheduler_Pointer },
                { "TaskScheduler.MaxFPS", &Offsets::TaskScheduler_MaxFPS },
                { "MouseService.MousePosition", &Offsets::MouseService_MousePosition },
                { "Model.PrimaryPart", &Offsets::Model_PrimaryPart },
                { "Model.Scale", &Offsets::Model_Scale },
            };
            return table;
        }

        const std::vector<OffsetEntry>& get_alias_table()
        {
            static const std::vector<OffsetEntry> aliases = {
                { "Humanoid.Health_XML", &Offsets::Humanoid_Health },
                { "Humanoid.WalkSpeed", &Offsets::Humanoid_Walkspeed },
                { "Player.CameraMaxZoomDistance", &Offsets::Player_MaxZoomDistance },
                { "Player.CameraMinZoomDistance", &Offsets::Player_MinZoomDistance },
                { "Model.ScaleFactor", &Offsets::Model_Scale },
            };
            return aliases;
        }

        bool is_structural_constant(const char* key)
        {
            static const char* const constants[] = {
                "Instance.ClassBase",
                "Instance.This",
                "Misc.StringLength",
                "Misc.Value",
                "PrimitiveFlags.Anchored",
                "PrimitiveFlags.CanCollide",
                "PrimitiveFlags.CanTouch",
                "PrimitiveFlags.CanQuery",
            };
            for (const char* c : constants)
            {
                if (std::strcmp(key, c) == 0)
                    return true;
            }
            return false;
        }

        std::unordered_map<std::string, std::string> parse_flat_json_pairs(const std::string& content)
        {
            std::unordered_map<std::string, std::string> kv;
            size_t i = 0;
            const size_t n = content.size();

            auto skip_ws = [&]() {
                while (i < n && std::isspace(static_cast<unsigned char>(content[i])))
                    ++i;
            };

            auto read_string = [&](std::string& out) -> bool {
                skip_ws();
                if (i >= n || content[i] != '"')
                    return false;
                ++i;
                out.clear();
                while (i < n)
                {
                    const char c = content[i++];
                    if (c == '\\' && i < n)
                    {
                        out.push_back(content[i++]);
                        continue;
                    }
                    if (c == '"')
                        return true;
                    out.push_back(c);
                }
                return false;
            };

            while (i < n)
            {
                if (content[i] != '"')
                {
                    ++i;
                    continue;
                }
                std::string key;
                if (!read_string(key))
                    break;
                skip_ws();
                if (i >= n || content[i] != ':')
                    continue;
                ++i;
                skip_ws();
                if (i < n && content[i] == '"')
                {
                    std::string val;
                    if (read_string(val))
                        kv[key] = val;
                }
                else if (i < n && (std::isdigit(static_cast<unsigned char>(content[i])) || content[i] == '-'))
                {
                    const size_t start = i;
                    while (i < n && (std::isalnum(static_cast<unsigned char>(content[i])) || content[i] == 'x' || content[i] == 'X'))
                        ++i;
                    kv[key] = content.substr(start, i - start);
                }
            }
            return kv;
        }

        uintptr_t parse_uintptr(const std::string& s)
        {
            if (s.empty())
                return 0;
            return static_cast<uintptr_t>(std::strtoull(s.c_str(), nullptr, 0));
        }
    }

    void Offsets::recompute_stats()
    {
        int nz = 0;
        int z = 0;
        for (const auto& e : get_offset_table())
        {
            if (this->*(e.member) != 0)
                ++nz;
            else
                ++z;
        }
        loaded_count = nz;
        zero_count = z;
    }

    bool Offsets::set_by_key(const std::string& key, uintptr_t value)
    {
        for (const auto& e : get_offset_table())
        {
            if (key == e.key)
            {
                this->*(e.member) = value;
                return true;
            }
        }
        return false;
    }

    std::vector<std::string> Offsets::key_names() const
    {
        std::vector<std::string> keys;
        keys.reserve(get_offset_table().size());
        for (const auto& e : get_offset_table())
            keys.emplace_back(e.key);
        return keys;
    }

    bool Offsets::load_from_json(const std::string& path)    {
        std::ifstream file(path);
        if (!file.is_open())
        {
            last_load_status = "File not found: " + path;
            recompute_stats();
            return false;
        }

        std::ostringstream ss;
        ss << file.rdbuf();
        const auto kv = parse_flat_json_pairs(ss.str());
        if (kv.empty())
        {
            last_load_status = "Invalid JSON: " + path;
            return false;
        }

        if (auto it = kv.find("game"); it != kv.end()) game = it->second;
        if (auto it = kv.find("version"); it != kv.end()) version = it->second;
        if (auto it = kv.find("updated_at"); it != kv.end()) updated_at = it->second;

        // Não zera chaves ausentes: o JSON 70bb é parcial (não traz Lighting/Camera/Player
        // fields etc.). Zerar matava features que têm default conhecido no hpp. Em vez disso,
        // só sobrescreve o que o JSON traz; chaves ausentes mantêm o default do struct.
        // Se um offset de outra build estiver errado, o efeito é leitura inválida (o código
        // já valida ponteiros/tamanhos); se zerar, a feature morre silenciosamente.
        int updated = 0;
        for (const auto& e : get_offset_table())
        {
            if (auto it = kv.find(e.key); it != kv.end())
            {
                this->*(e.member) = parse_uintptr(it->second);
                ++updated;
            }
        }
        for (const auto& alias : get_alias_table())
        {
            if (this->*(alias.member) == 0)
            {
                if (auto it = kv.find(alias.key); it != kv.end())
                {
                    this->*(alias.member) = parse_uintptr(it->second);
                    ++updated;
                }
            }
        }

        // The 70bb member dump omits Lighting.ClockTime and the cheat's own dumper writes
        // "0" when it cannot resolve it. Either way the offset comes back 0 and the
        // timezone feature silently no-ops, so restore the compiled default for the build.
        if (Lighting_ClockTime == 0)
            Lighting_ClockTime = kDefaultClockTime;

        recompute_stats();
        last_load_status = "Loaded " + std::to_string(updated) + " keys (" + version + ")";
        return updated > 0;
    }

    bool Offsets::save_to_json(const std::string& path) const
    {
        std::ofstream file(path);
        if (!file.is_open())
            return false;

        file << "{\n";
        file << "  \"game\": \"" << game << "\",\n";
        file << "  \"version\": \"" << version << "\",\n";
        file << "  \"updated_at\": \"" << updated_at << "\",\n";
        file << "  \"offsets\": {\n";
        const auto& table = get_offset_table();
        for (size_t idx = 0; idx < table.size(); ++idx)
        {
            const auto& e = table[idx];
            file << "    \"" << e.key << "\": \"" << (this->*(e.member)) << "\"";
            if (idx + 1 < table.size())
                file << ",";
            file << "\n";
        }
        file << "  }\n}\n";
        return true;
    }

    // ---------------------------------------------------------------------------
    // rbx::fn — function-level RVA parsing from offsets.h
    // ---------------------------------------------------------------------------
    namespace
    {
        // Matches: inline const uintptr_t name = resolve(0xADDR);
        bool parse_rva_line(const std::string& line, std::string& out_name, uintptr_t& out_rva)
        {
            const char* key = "inline const uintptr_t ";
            const size_t klen = std::strlen(key);
            size_t i = 0;
            while (i + klen <= line.size())
            {
                if (std::strncmp(line.c_str() + i, key, klen) == 0)
                    break;
                ++i;
            }
            if (i + klen > line.size())
                return false;
            i += klen;

            // read name until '='
            while (i < line.size() && std::isspace(static_cast<unsigned char>(line[i])))
                ++i;
            size_t name_start = i;
            while (i < line.size() && line[i] != '=')
                ++i;
            if (i >= line.size())
                return false;
            out_name = line.substr(name_start, i - name_start);
            // trim trailing space
            while (!out_name.empty() && std::isspace(static_cast<unsigned char>(out_name.back())))
                out_name.pop_back();
            if (out_name.empty())
                return false;
            ++i; // skip '='
            while (i < line.size() && std::isspace(static_cast<unsigned char>(line[i])))
                ++i;
            const char* resolve = "resolve(";
            if (std::strncmp(line.c_str() + i, resolve, std::strlen(resolve)) != 0)
                return false;
            i += std::strlen(resolve);
            // expect 0x...
            while (i < line.size() && std::isspace(static_cast<unsigned char>(line[i])))
                ++i;
            size_t hex_start = i;
            while (i < line.size() && (std::isalnum(static_cast<unsigned char>(line[i])) || line[i] == 'x' || line[i] == 'X'))
                ++i;
            if (i == hex_start)
                return false;
            out_rva = static_cast<uintptr_t>(std::strtoull(line.substr(hex_start, i - hex_start).c_str(), nullptr, 0));
            return true;
        }
    }

    bool fn::load_from_header(const std::string& header_path)
    {
        std::ifstream file(header_path);
        if (!file.is_open())
            return false;

        std::ostringstream ss;
        ss << file.rdbuf();
        const std::string content = ss.str();

        int loaded = 0;
        size_t pos = 0;
        const size_t n = content.size();
        while (pos < n)
        {
            size_t line_start = pos;
            size_t line_end = content.find('\n', pos);
            if (line_end == std::string::npos)
                line_end = n;
            std::string line = content.substr(line_start, line_end - line_end == n ? n - line_start : line_end - line_start);
            pos = (line_end == n) ? n : line_end + 1;

            std::string name;
            uintptr_t rva = 0;
            if (!parse_rva_line(line, name, rva) || rva == 0)
                continue;

            if (name == "push_instance")              { fn::push_instance = rva; ++loaded; }
            else if (name == "get_property")          { fn::get_property = rva; ++loaded; }
            else if (name == "set_fflag")             { fn::set_fflag = rva; ++loaded; }
            else if (name == "get_fflag")             { fn::get_fflag = rva; ++loaded; }
            else if (name == "luau_execute")          { fn::luau_execute = rva; ++loaded; }
            else if (name == "fire_server")           { fn::fire_server = rva; ++loaded; }
            else if (name == "invoke_server")         { fn::invoke_server = rva; ++loaded; }
            else if (name == "report_touch")          { fn::report_touch = rva; ++loaded; }
            else if (name == "fire_mouse_click")      { fn::fire_mouse_click = rva; ++loaded; }
            else if (name == "fire_proximity_prompt") { fn::fire_proximity_prompt = rva; ++loaded; }
            else if (name == "get_luastate_for_instance") { fn::get_luastate_for_instance = rva; ++loaded; }
            else if (name == "shared_string_data")    { fn::shared_string_data = rva; ++loaded; }
            else if (name == "ktable")                { fn::ktable = rva; ++loaded; }
            else if (name == "opcode_lookup_table")   { fn::opcode_lookup_table = rva; ++loaded; }
        }
        return loaded > 0;
    }

    int fn::loaded_count()
    {
        int n = 0;
        if (push_instance) ++n; if (get_property) ++n; if (set_fflag) ++n; if (get_fflag) ++n;
        if (luau_execute) ++n; if (fire_server) ++n; if (invoke_server) ++n; if (report_touch) ++n;
        if (fire_mouse_click) ++n; if (fire_proximity_prompt) ++n;
        if (get_luastate_for_instance) ++n; if (shared_string_data) ++n; if (ktable) ++n; if (opcode_lookup_table) ++n;
        return n;
    }

    bool Offsets::load_function_header(const std::string& header_path)
    {
        const bool ok = fn::load_from_header(header_path);
        if (ok) source_header = header_path;
        return ok;
    }

    bool Offsets::set_member_override(const std::string& key, uintptr_t value)
    {
        return set_by_key(key, value);
    }

    // Lighting.ClockTime lives in this layout; used as the fallback slot and the
    // load-time default below.
    uintptr_t Offsets::resolve_clock_time(uintptr_t lighting_ptr)
    {
        if (Lighting_ClockTime != 0)
            return Lighting_ClockTime;
        if (resolved_clock_time_ptr_ == lighting_ptr && resolved_clock_time_ != 0)
            return resolved_clock_time_;
        if (!MemoryManager::is_valid_ptr(lighting_ptr))
            return 0;

        // Build an exclusion set from every Lighting member we actually know. Color3
        // members (Ambient / ColorShift_* / FogColor / OutdoorAmbient) span 12 bytes, so
        // expand each to cover r/g/b — any component lands in (0,24) and otherwise looks
        // like an hour. This is exactly the false positive that made the old scanner
        // latch onto Ambient.green and write there instead of ClockTime.
        std::unordered_set<uintptr_t> known;
        auto add_field  = [&](uintptr_t v) { if (v != 0) known.insert(v); };
        auto add_color3 = [&](uintptr_t v) { if (v != 0) { known.insert(v); known.insert(v + 4); known.insert(v + 8); } };
        add_color3(Lighting_Ambient);
        add_color3(Lighting_ColorShift_Bottom);
        add_color3(Lighting_ColorShift_Top);
        add_color3(Lighting_FogColor);
        add_color3(Lighting_OutdoorAmbient);
        add_field(Lighting_Brightness);
        add_field(Lighting_ClockTime);
        add_field(Lighting_EnvironmentDiffuseScale);
        add_field(Lighting_EnvironmentSpecularScale);
        add_field(Lighting_ExposureCompensation);
        add_field(Lighting_FogEnd);
        add_field(Lighting_FogStart);
        add_field(Lighting_GeographicLatitude);
        add_field(Lighting_GlobalShadows);
        add_field(Lighting_Sky);

        // A real hour (0..24) reads back as a normal float. Pointers and bool bytes
        // reinterpret as subnormals (~1e-38..1e-45), so a magnitude floor rejects them
        // without the is_valid_ptr() test that used to reject every legitimate hour too.
        auto reads_as_hour = [&](uintptr_t off, float lo, float hi) -> bool {
            float v = 0.f;
            if (!g_memory.try_read<float>(lighting_ptr + off, v))
                return false;
            if (!std::isfinite(v))
                return false;
            return v >= lo && v < hi;
        };

        // Preferred slot: 8 bytes below Ambient where ClockTime sits in this layout (0xB0).
        // Allow exactly 0 here so midnight (ClockTime == 0) still resolves.
        const uintptr_t prefer = (Lighting_Ambient > 8) ? (Lighting_Ambient - 8) : kDefaultClockTime;
        uintptr_t best = 0;
        if (!known.count(prefer) && reads_as_hour(prefer, 0.0f, 24.0f))
            best = prefer;

        // Fallback: any plausible hour float not claimed by a known member. Floor at 0.05
        // so denormal pointer/bool bytes can never win the scan.
        if (best == 0)
        {
            for (uintptr_t off = 0x00; off <= 0x180; off += 4)
            {
                if (known.count(off))
                    continue;
                if (reads_as_hour(off, 0.05f, 24.0f)) { best = off; break; }
            }
        }

        resolved_clock_time_ptr_ = lighting_ptr;
        resolved_clock_time_ = best;
        return best;
    }
}
