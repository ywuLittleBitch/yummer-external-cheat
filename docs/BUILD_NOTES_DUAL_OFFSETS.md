Dual-source offset bridge — Roblox 70bb79661b974de9
---------------------------------------------------

You have two dumps of the SAME version. They are not redundant; they cover two different
layers, and the cheat needs both.

  offsets.h                          -> function-level RVAs (engine functions)
  roblox_offsets_version_70bb79661b974de9.json  -> member-field offsets (class.member)

Layer 1 — member fields (the json)
----------------------------------
These are the offsets the cheat already reads/writes for data: Humanoid.WalkSpeed,
Primitive.Position, Camera.FieldOfView, Lighting.Brightness, Players, Workspace, etc.
Loading the 70bb json upgrades every existing feature (ESP, aimbot, movement, world,
camera) to the 70bb member layout instead of the stale built-in version-a6be defaults.

In the Offsets tab: "Load member json" -> point it at
roblox_offsetes_version_70bb79661b974de9.json. Status shows how many keys landed.

Layer 2 — function RVAs (offsets.h)
-----------------------------------
These are raw engine function RVAs. The cheat exposes them under rbx::fn::*:
get_property, set_fflag, get_fflag, push_instance, luau_execute, fire_server,
invoke_server, report_touch, fire_mouse_click, fire_proximity_prompt,
get_luastate_for_instance, shared_string_data, ktable, opcode_lookup_table.

In the Offsets tab: "Load offsets.h (function RVAs)" -> point it at offsets.h.
Status shows how many entries populated.

Use both together: member json for reading/writing instance data (what the features
already do), fn:: RVAs for calling engine behavior (fire a remote, toggle an fflag,
read a property by name, push an instance). Resolve an RVA with
rbx::fn::invoke_fn<Signature>(rbx::fn::get_property) and add the module base
(already done inside invoke_fn). Confirm the calling convention/signature against the
target build before calling — these are raw RVAs, not verified prototypes.

Timezone / ClockTime fix
------------------------
The 70bb member dump does NOT contain Lighting.ClockTime, so Lighting_ClockTime stayed
0 and set_clock_time() silently returned false — that's why "timezone" did nothing.

Fix (already in sdk.cpp): set_clock_time() now tries the dumped member offset first;
if it is 0 it falls back to a live resolve — scanning the Lighting instance for a
finite float in (0, 24) that isn't a pointer and isn't one of the already-known
Lighting fields, cached per Lighting pointer. The Offsets tab and the Time section
show the resolved offset ("0x..." or "live-resolve").

If the live resolve still can't find it, set the value manually once you know it:
g_offsets.set_member_override("Lighting.ClockTime", 0xB0);   // example value

Files touched
-------------
roblox/offsets.hpp   - rbx::fn RVA table + bridge members (source_json, source_header)
roblox/offsets.cpp   - fn::load_from_header parsing, resolve_clock_time(), set_member_override
roblox/sdk.cpp       - set_clock_time() member-primary + live-resolve fallback
framework/gui.cpp    - Offsets tab dual-load UI + ClockTime offset readout in Time section

Build notes
-----------
- No .vcxproj change needed: all code lives in files already compiled by the project.
- Build Release | x64, run lumin_ui_demo.exe as Administrator for write features.
- The member json is never overwritten by reload/export (curated offsets.json is safe).
- Rebuild after editing; offsets take effect on next attach.
