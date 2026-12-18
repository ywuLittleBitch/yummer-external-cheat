# Dual-source offset bridge (Roblox build 70bb79661b974de9)

Two dumps of the SAME version cover two different layers. The project needs both.

- `offsets.h` (function-level RVAs / engine functions)
- `roblox_offsets_version_70bb79661b974de9.json` (member-field offsets, class.member)

## Layer 1 — member fields (JSON)

Offsets the cheat reads/writes for every instance. Examples:
- `Instance.Name/Parent/Children/ChildrenEnd/ClassDescriptor`
- `BasePart.Position/Size/PrimitiveFlags/Anchored/Transparency/CanCollide`
- `Humanoid.Health/MaxHealth/WalkSpeed/JumpPower/HipHeight/RigType/...`
- `Camera.CFrame/FOV/Viewport`, `Player.DisplayName/UserId/...`
- `DataModel.PlaceId/GameId/Workspace`, `MouseService.Sensitivity`, `Lighting.ClockTime/FogEnd/Brightness`

These are applied at runtime by `rbx::Offsets::load_member_json(...)` and resolved by `fn::*_resolve(ptr)` (returns the field address). Never hardcode an offset that exists in the JSON.

## Layer 2 — function RVAs (offsets.h)

Engine functions that the cheat CALLS (RPC, mover, input). The JSON does not have them; `offsets.h` does.

- `rbx::offsets::fire_proximity_prompt`
- `rbx::offsets::fire_touch_transmitter` (and end-fire)
- `rbx::offsets::fire_click_detector`
- mover/physics vtable calls, etc.

## How it is wired

- `roblox/offsets.hpp` — `fn::*_resolve()` per field (JSON first, hardcoded fallback). `clock_time_resolve` handles the split source/destination case.
- `roblox/offsets.hpp` / loader — `g_offsets.load_member_json(path)` loads the external JSON (auto-loads `roblox_offsets_version_<version>.json` when present).
- `roblox/features.hpp/.cpp` — reads/writes go through `fn::*_resolve()`. Bit/flag fields (Anchored/CanCollide/TouchInterest, primitive flags) use a single byte RMW to avoid overlapping bitfields.

## Add a new field

1. Add the `field_<name>` member and JSON key read in `offsets.hpp`.
2. Add `inline uintptr_t fn_<name>_resolve(uintptr_t base) { ... }`.
3. Use it in `features.cpp` instead of a literal.

## Using the two files you downloaded

Place them at the paths referenced by the build (or update the paths) and rebuild. Rebuild after editing; offsets take effect on the next attach. The curated `offsets.json` is not overwritten by reload/export.