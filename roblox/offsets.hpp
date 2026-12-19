#pragma once
#include <cstdint>
#include <string>
#include <vector>
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace rbx
{
    struct Offsets
    {
        std::string game = "roblox";
        std::string version = "version-dd5930ab197f4590"; // live-revalidated base; many fields still 70bb796-carried
        std::string updated_at = "15:01 01/12/2026";

        // VisualEngine
        uintptr_t VisualEngine_Pointer = 0x8E87778; // updated from offsets_version-43c2aca1168645f1.json // live revalidated dd5930ab197f4590 (RVA slot -> VisualEngine)
        uintptr_t VisualEngine_Dimensions = 2832;
        uintptr_t VisualEngine_FakeDataModel = 0xAF0; // updated from offsets_version-43c2aca1168645f1.json // live-confirmed chain dd5930ab197f4590
        uintptr_t VisualEngine_RenderView = 0x800; // 70bb796-carried // FILL: revalidate on dd5930ab197f4590
        uintptr_t VisualEngine_ViewMatrix = 0x830; // updated from offsets_version-43c2aca1168645f1.json // live revalidated dd5930ab197f4590 (identity matrix at bind)

        // FakeDataModel / DataModel
        uintptr_t FakeDataModel_Pointer = 0x940D470; // updated from offsets_version-43c2aca1168645f1.json // live revalidated dd5930ab197f4590
        uintptr_t FakeDataModel_RealDataModel = 504; // 0x1F8 70bb796 ref // FILL: NOT valid on dd5930ab197f4590 (live read was integer/string, not DM ptr)
        uintptr_t DataModel_CreatorId = 408; // 0x198 (dump 70bb796)
        uintptr_t DataModel_GameId = 416;    // 0x1A0 (dump 70bb796)
        uintptr_t DataModel_GameLoaded = 1464;
        uintptr_t DataModel_JobId = 264;
        uintptr_t DataModel_PlaceId = 424;   // 0x1A8 (dump 70bb796)
        // PATCH: 70bb79661b974de9 reports 0x1C4 (452); hub build a6be0dc9 used 0x1BC (444).
        // Keep 0x1BC as conservative default; loader may override from offsets.json per build.
        uintptr_t DataModel_PlaceVersion = 444;
        uintptr_t DataModel_PlaceVersion_Dump70 = 452; // 0x1C4 (reference only)
        uintptr_t DataModel_PrimitiveCount = 0x460; // updated from offsets_version-43c2aca1168645f1.json
        uintptr_t DataModel_ScriptContext = 0x450; // updated from offsets_version-43c2aca1168645f1.json
        uintptr_t DataModel_ServerIP = 0x6A8; // updated from offsets_version-43c2aca1168645f1.json
        uintptr_t DataModel_Workspace = 360;

        // Instance
        uintptr_t Instance_ChildrenStart = 0x70; // 70bb796-carried // FILL: revalidate on dd5930ab197f4590 (live child walk not completed)
        uintptr_t Instance_ChildrenEnd = 0x78; // 70bb796-carried // FILL: revalidate on dd5930ab197f4590
        uintptr_t Instance_ClassDescriptor = 0x10; // 70bb796-carried
        uintptr_t Instance_ClassName = 0x10; // ClassDescriptor::Name string (dump/common layout; used as fallback in read)
        uintptr_t Instance_Name = 0xA8; // live revalidated dd5930ab197f4590 (Workspace name confirmed)
        uintptr_t Instance_NameContainer = 0; // FILL: legacy alias; Instance_Name(+0xA8) is the live field
        uintptr_t Instance_This = 0; // FILL: not anchored on dd5930ab197f4590
        uintptr_t Instance_Parent = 0x48; // updated from offsets_version-43c2aca1168645f1.json // 70bb796-carried // FILL: NOT confirmed (pointed to ContentProvider from Workspace on dd5930ab197f4590)
        uintptr_t Instance_Primitive = 0x148; // 70bb796-carried
        uintptr_t Instance_ClassBase = 0x1400; // 70bb796-carried
        uintptr_t Instance_AttributeContainer = 0x38; // 70bb796-carried

        uintptr_t Workspace_CurrentCamera = 0x4D0; // 1232 dump v-43c2aca1168645f1
        uintptr_t Workspace_DistributedGameTime = 1224;
        uintptr_t Workspace_ReadOnlyGravity = 2552;
        uintptr_t Workspace_World = 1032;
        uintptr_t World_AirProperties = 552;
        uintptr_t World_FallenPartsDestroyHeight = 516;
        uintptr_t World_Gravity = 528;
        uintptr_t World_Primitives = 664;
        uintptr_t World_worldStepsPerSec = 2160;

        // Camera
        uintptr_t Camera_CameraSubject = 0xB0; // 176 (External.CameraSubject, dump v-43c2aca1168645f1)
        uintptr_t Camera_CameraType = 288;      // hub build; dump 70bb796 reports 0x120
        // Camera (dump 70bb79661b974de9). CFrame = rot 3x3 row-major @ 0xC0 + pos @ 0xE4 (48 bytes).
        // Aim por camera escreve CFrame inteiro (rot+pos) para nao piscar posicao.
        uintptr_t Camera_CFrame = 192;           // 0xC0 (rot base; alias de Camera_Rotation)  /* was 192; dump v-43c2aca1168645f1=176 */
        uintptr_t Camera_Rotation = 192;         // 0xC0
        uintptr_t Camera_Position = 228;         // 0xE4
        uintptr_t Camera_Focus = 240;            // 0xF0 (dump 70bb796) - CFrame focus point
        uintptr_t Camera_HeadLocked = 332;       // 0x14C (dump 70bb796)
        uintptr_t Camera_NearPlaneZ = 312;       // 0x138 (dump 70bb796)
        uintptr_t Camera_MaxAxisFieldOfView = 0; // FILL: not anchored on dd5930ab197f4590; some builds store max-axis FOV here

        // Misc string/value layout (used by memory.cpp/string reads)
        uintptr_t Misc_StringLength = 0x10; // FILL: common Roblox string length offset; not re-anchored this session
        uintptr_t Misc_Value = 0; // FILL: not anchored on dd5930ab197f4590
        uintptr_t Camera_MinAxisFieldOfView = 0; // FILL
        uintptr_t Camera_ViewportSize = 708;    // 0x2C4
        uintptr_t Camera_FieldOfView = 296;
        uintptr_t Camera_ImagePlaneDepth = 724;
        uintptr_t Camera_ViewStretch = 328;      // 0x148 (dump 70bb796)

        // Player & Team
        uintptr_t Player_AccountAge = 900;
        uintptr_t Player_CameraMode = 920;
        uintptr_t Player_DisplayName = 288;
        uintptr_t Player_HealthDisplayDistance = 960;
        uintptr_t Player_LocalPlayer = 280;
        uintptr_t Player_LocaleId = 0;
        uintptr_t Player_MaxZoomDistance = 0x3A0; // 928 dump v-43c2aca1168645f1
        uintptr_t Player_MinZoomDistance = 0x3A4; // 932 dump v-43c2aca1168645f1
        uintptr_t Player_ModelInstance = 704;
        uintptr_t Player_Mouse = 4912;
        uintptr_t Player_NameDisplayDistance = 976;
        uintptr_t Player_Team = 768;
        uintptr_t Player_TeamColor = 984;
        uintptr_t Player_UserId = 184;
        uintptr_t Team_BrickColor = 160;

        // Humanoid
        uintptr_t Humanoid_AutoJumpEnabled = 460;
        uintptr_t Humanoid_AutoRotate = 461;
        uintptr_t Humanoid_CameraOffset = 272;
        uintptr_t Humanoid_DisplayName = 160;
        uintptr_t Humanoid_Health = 388;
        uintptr_t Humanoid_HipHeight = 0;
        uintptr_t Humanoid_HumanoidRootPart = 1120;
        uintptr_t Humanoid_HumanoidState = 2216;
        uintptr_t Humanoid_HumanoidStateID = 32;
        uintptr_t Humanoid_IsWalking = 2622;
        uintptr_t Humanoid_Jump = 468;
        uintptr_t Humanoid_JumpHeight = 408;
        uintptr_t Humanoid_JumpPower = 412;
        uintptr_t Humanoid_MaxHealth = 416;
        uintptr_t Humanoid_MoveDirection = 308;
        uintptr_t Humanoid_PlatformStand = 469;
        uintptr_t Humanoid_RigType = 440;
        uintptr_t Humanoid_SeatPart = 240;
        uintptr_t Humanoid_Sit = 470;
        uintptr_t Humanoid_UseJumpPower = 473;
        uintptr_t Humanoid_Walkspeed = 456;
        uintptr_t Humanoid_WalkspeedCheck = 924;

        // BasePart & Primitive
        uintptr_t BasePart_CastShadow = 288;
        uintptr_t BasePart_Color3 = 284;
        uintptr_t BasePart_Locked = 289;
        uintptr_t BasePart_Massless = 290;
        uintptr_t BasePart_Primitive = 376;
        uintptr_t BasePart_Reflectance = 244;
        uintptr_t BasePart_Transparency = 280;

        uintptr_t Primitive_AssemblyAngularVelocity = 236;
        uintptr_t Primitive_AssemblyLinearVelocity = 224;
        uintptr_t Primitive_Flags = 446;
        uintptr_t Primitive_Material = 598;
        uintptr_t Primitive_Owner = 544;
        uintptr_t Primitive_Position = 212;
        uintptr_t Primitive_Rotation = 176;
        uintptr_t Primitive_Size = 452;

        uintptr_t PrimitiveFlags_Anchored = 2;
        uintptr_t PrimitiveFlags_CanCollide = 8;
        uintptr_t PrimitiveFlags_CanTouch = 16;
        uintptr_t PrimitiveFlags_CanQuery = 32;

        // Lighting & Atmosphere & PostEffects & Sky
        uintptr_t Lighting_Ambient = 184;
        uintptr_t Lighting_Brightness = 256;
        uintptr_t Lighting_ClockTime = 176;
        uintptr_t Lighting_ColorShift_Bottom = 196;
        uintptr_t Lighting_ColorShift_Top = 208;
        uintptr_t Lighting_EnvironmentDiffuseScale = 260;
        uintptr_t Lighting_EnvironmentSpecularScale = 264;
        uintptr_t Lighting_ExposureCompensation = 268;
        uintptr_t Lighting_FogColor = 0xFC; // updated from offsets_version-43c2aca1168645f1.json
        uintptr_t Lighting_FogEnd = 276;
        uintptr_t Lighting_FogStart = 280;
        uintptr_t Lighting_GeographicLatitude = 284;
        uintptr_t Lighting_GlobalShadows = 0x148; // updated from offsets_version-43c2aca1168645f1.json
        uintptr_t Lighting_OutdoorAmbient = 0x108; // updated from offsets_version-43c2aca1168645f1.json
        uintptr_t Lighting_Sky = 440;

        uintptr_t Atmosphere_Color = 160;
        uintptr_t Atmosphere_Decay = 172;
        uintptr_t Atmosphere_Density = 184;
        uintptr_t Atmosphere_Glare = 188;
        uintptr_t Atmosphere_Haze = 192;
        uintptr_t Atmosphere_Offset = 196;
        uintptr_t Atmosphere_StartDistance = 0;

        uintptr_t BloomEffect_Enabled = 152;
        uintptr_t BloomEffect_Intensity = 160;
        uintptr_t BloomEffect_Size = 164;
        uintptr_t BloomEffect_Threshold = 168;

        uintptr_t BlurEffect_Enabled = 152;
        uintptr_t BlurEffect_Size = 160;

        uintptr_t ColorCorrectionEffect_Enabled = 152;
        uintptr_t ColorCorrectionEffect_TintColor = 208;
        uintptr_t ColorCorrectionEffect_Brightness = 220;
        uintptr_t ColorCorrectionEffect_Contrast = 228;

        uintptr_t DepthOfFieldEffect_Enabled = 152;
        uintptr_t SunRaysEffect_Enabled = 152;

        uintptr_t Sky_MoonAngularSize = 556;
        uintptr_t Sky_StarCount = 560;
        uintptr_t Sky_SunAngularSize = 548;
        uintptr_t Sky_CelestialBodiesShown = 0;
        uintptr_t Sky_SkyboxOrientation = 0;

        // Terrain (workspace.Terrain)
        uintptr_t Terrain_WaterColor = 0;
        uintptr_t Terrain_WaterReflectance = 0;
        uintptr_t Terrain_WaterTransparency = 0;
        uintptr_t Terrain_WaterWaveSize = 0;
        uintptr_t Terrain_WaterWaveSpeed = 0;

        // TaskScheduler & MouseService
        uintptr_t TaskScheduler_Pointer = 154786024;
        uintptr_t TaskScheduler_MaxFPS = 4096;
        uintptr_t MouseService_MousePosition = 188;

        // Model & Tool
        uintptr_t Model_PrimaryPart = 584;
        uintptr_t Model_Scale = 308;

        int loaded_count = 0;
        int zero_count = 0;
        std::string last_load_status = "Built-in version-a6be0dc9d0dd480e";

        // ---- Dual-source offset bridge ----
        // source_json  : member-field offsets (class.member -> offset), e.g. the 70bb79661b974de9 dump.
        // source_header: function-level RVAs from offsets.h (same version), e.g. get_property, set_fflag.
        std::string source_json;
        std::string source_header;

        // Parse function-level RVAs from an offsets.h header (lines like:
        //   inline const uintptr_t name = resolve(0x1234567);
        // into rbx::fn::*. Raw RVAs: add module base before calling; caller supplies the signature.
        bool load_function_header(const std::string& header_path);

        // Returns the Lighting.ClockTime member offset if known (nonzero), else 0.
        // When 0 the timezone/clock-time feature falls back to a live resolve (see offsets.cpp).
        uintptr_t clock_time_offset() const { return Lighting_ClockTime; }

        // Force a member offset at runtime, e.g. "Lighting.ClockTime" once its value is known.
        bool set_member_override(const std::string& key, uintptr_t value);

        // Live-resolve Lighting.ClockTime when the dump did not include it.
        // Scans the Lighting instance for a finite float in (0, 24) that is not a pointer
        // and not one of the already-known Lighting fields; caches per Lighting pointer.
        uintptr_t resolve_clock_time(uintptr_t lighting_ptr);

    private:
        uintptr_t resolved_clock_time_ = 0;
        uintptr_t resolved_clock_time_ptr_ = 0;

    public:

        void recompute_stats();
        bool load_from_json(const std::string& path);
        bool save_to_json(const std::string& path) const;
        // Writes one offset by its JSON key ("Humanoid.Health"); returns false for unknown keys.
        bool set_by_key(const std::string& key, uintptr_t value);
        // Every key the offset table knows, for validation against live reflection.
        std::vector<std::string> key_names() const;
    };

    inline Offsets g_offsets;

    // ---------------------------------------------------------------------------
    // rbx::fn ÃƒÂ¢Ã¢â€šÂ¬Ã¢â‚¬Â function-level RVAs parsed from offsets.h (same version as the json).
    // These are raw RVAs. Resolve with invoke_fn<Signature>(rbx::fn::get_property) etc.
    // The operator must confirm the calling convention/signature against the target build.
    // ---------------------------------------------------------------------------
    namespace fn
    {
        inline uintptr_t push_instance = 0;
        inline uintptr_t get_property = 0;
        inline uintptr_t set_fflag = 0;
        inline uintptr_t get_fflag = 0;
        inline uintptr_t luau_execute = 0;
        inline uintptr_t fire_server = 0;
        inline uintptr_t invoke_server = 0;
        inline uintptr_t report_touch = 0;
        inline uintptr_t fire_mouse_click = 0;
        inline uintptr_t fire_proximity_prompt = 0;
        inline uintptr_t get_luastate_for_instance = 0;
        inline uintptr_t shared_string_data = 0;
        inline uintptr_t ktable = 0;
        inline uintptr_t opcode_lookup_table = 0;

        // Parse every "inline const uintptr_t name = resolve(0xADDR);" line from the header.
        bool load_from_header(const std::string& header_path);

        // Resolve an RVA to a callable of the caller-provided signature (base + rva).
        template <typename Fn>
        inline Fn invoke_fn(uintptr_t rva)
        {
            const uintptr_t base = reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
            return reinterpret_cast<Fn>(base + rva);
        }

        // Number of fn:: entries that were populated (nonzero). Diagnostic only.
        int loaded_count();
    }

    inline uintptr_t fn_clock_time_resolve(uintptr_t lighting_ptr)
    {
        return g_offsets.resolve_clock_time(lighting_ptr);
    }
}



