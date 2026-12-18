# Technical README — Yummer External Overlay

This document describes how the overlay actually works: architecture, memory access, offsets, snapshot pipeline, math, ESP/radar/aimbot, world/movement features, and known limits. It is written to match the source in this repository.

## 1. Overview

- Type: **external overlay** (separate process, no DLL injection into the game).
- Target: Roblox (`RobloxPlayerBeta.exe`, Windows x64).
- Language/runtime: C++20, Win32, DirectX 11, Dear ImGui.
- Entry point: `framework/main.cpp` (`WinMain`).

What "external" means here:
- The program opens the Roblox process with `OpenProcess`.
- It reads game memory with `ReadProcessMemory` / `NtReadVirtualMemory` and writes with `WriteProcessMemory`.
- It renders its own transparent topmost window over the desktop and draws on top of the game window.

## 2. Build and runtime layout

### Solution / project
- Solution: `framework.sln`
- Main project: `thirdparty/imgui/examples/example_win32_directx11/example_win32_directx11.vcxproj`
- Output (Release|x64): `bin/yummer_external.exe` (as configured by the project)

### Dependencies (vendored)
- Dear ImGui (docking branch source in `thirdparty/imgui`) — UI + Win32/DX11 backends.
- FreeType (`thirdparty/freetype`) — font rasterization.
- stb (`thirdparty/stb`) — image support used by the UI/assets.

### Runtime files
- `offsets.json` — offset table loaded at startup (`rbx::g_offsets.load_from_json("offsets.json")`).
- `UISave.txt` — UI/config state saved by the menu.
- `assets/` — fonts/model resources used by the overlay.

## 3. High-level architecture

```text
WinMain (framework/main.cpp)
  ├─ create transparent DX11 window (overlay)
  ├─ ImGui init (Win32 + DX11), load fonts/assets
  ├─ rbx::g_offsets.load_from_json("offsets.json")
  ├─ rbx::start_worker()  -> background thread (roblox/features.cpp)
  └─ main loop:
       ├─ pump Win32 messages / handle resize
       ├─ handle panic key
       ├─ ImGui NewFrame
       ├─ draw ESP/radar/HUD from rbx::g_snap (roblox/esp.cpp)
       ├─ draw menu (c_gui::render) when visible
       └─ Present
```

The render thread reads a shared snapshot (`rbx::g_snap`) produced by the worker thread. The worker attaches to Roblox, resolves pointers, reads player/world state, and applies enabled features.

## 4. Memory layer (`roblox/memory.*`)

Core type: `rbx::Memory`.

### Attach
- `attach(const wchar_t* proc)` scans processes with `CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS)` and matches `RobloxPlayerBeta.exe`.
- Opens handle with: `PROCESS_VM_READ | PROCESS_VM_WRITE | PROCESS_VM_OPERATION | PROCESS_QUERY_INFORMATION | SYNCHRONIZE`.
- Reads PEB (`NtQueryInformationProcess`) to get the main image base (`base`).

### Read / write primitives
- `read<T>(addr)` -> `ReadProcessMemory`.
- `write<T>(addr, value)` -> `WriteProcessMemory`.
- `read_bytes/read_raw` for buffers/strings/structs.
- Overlapped/paged read (`read_bytes_overlapped`) splits large reads into page chunks (0x1000) for stability.
- `read<T, N>(addr)` reads `N` values in one RPM call (used for bulk offsets).
- `rpm_batch(entries)` issues one `NtReadVirtualMemory` per entry (grouped by the worker into a contiguous visual-engine slice when possible).
- `is_valid_addr` rejects null, kernel-range, and non-canonical user addresses.

### Roblox string layout
`read_roblox_string(addr)` handles Roblox's inline/heap string representation:
- length at `+0x10`
- capacity at `+0x18`
- if capacity >= 16, data pointer is at `+0x00`; otherwise bytes are inline at `+0x00`.

## 5. Offsets and pointer resolution (`roblox/offsets.*`)

`rbx::Offsets` is a single global (`g_offsets`) containing:
- fixed RVAs (VisualEngine pointer, fake DataModel pointer, print, etc.)
- member offsets (Instance children, Humanoid health/walkspeed, BasePart position/primitive, Camera CFrame/FOV, Player, etc.)
- runtime-resolved anchors (DataModel, VisualEngine, Player, Character)

### Loading
`load_from_json("offsets.json")` parses the JSON manually (no external JSON dependency) and maps keys into the offset struct. Missing keys keep built-in defaults. The `offsets.json` also carries the target version string.

### Runtime validation / fixup
- `validate_runtime_pointers()` probes candidate DataModel addresses by reading `PlaceId` and checking plausible ranges.
- `probe_pointer_member()` repoints pointer-like members by value (Workspace.CurrentCamera, Player.ModelInstance, Humanoid.HumanoidRootPart, BasePart.Primitive, Primitive.Owner, etc.).
- `validate_member_offsets()` / `auto_fix_member_offsets()` scan for class descriptor/Name-like patterns to confirm/correct field positions.
- `runtime_fixup_after_attach()` and `runtime_fixup_visual_engine()` re-find anchors when the process/address space changes.
- Auto-detect can scan the process for VisualEngine/DataModel anchors and write a dumped json (without overwriting the curated `offsets.json` blindly).

### Important limit
Member offsets are build-specific. A wrong offset produces wrong/zero reads. The code defends with validity checks, but correctness depends on matching the running Roblox version.

## 6. SDK / data model (`roblox/sdk.*`, `roblox/features.cpp`)

### DataModel / VisualEngine resolution
- `get_datamodel(mem)` reads fake DataModel pointer (`base + fake_datamodel`) and resolves real DataModel (`+ real_datamodel`).
- `get_visualengine(mem)` reads `base + visualengine`.
- `refresh_data_model()` waits for PlaceId and a non-empty player list before treating the DataModel as valid.

### Instance traversal
- Instances expose name/class through descriptor pointers (`name_offset` / `class_descriptor`).
- Children are read from `children_offset` -> `[start, end)` vector of instance pointers.
- `get_children()` walks the container; `find_child_by_name()` / `find_child_by_class()` locate instances.

### Player / character reads
`read_player_fast()` reads, per player:
- team / team color
- character model
- Humanoid (health/max, rig type, root part, walk speed, jump power, hip height, states)
- Head/HumanoidRootPart parts
- body parts (R6/R15 name sets) and per-part position/size/rotation
- tool name, display name, user id

The worker keeps per-player state (`PlayerExtra`) for smoothing, blink/teleport handling, and part caching.

## 7. Worker / snapshot model (`roblox/features.cpp`)

`start_worker()` spawns a detached thread that:
1. Attaches/re-attaches to Roblox.
2. Resolves DataModel/VisualEngine/LocalPlayer.
3. Reads frame globals (view matrix, viewport, camera CFrame/FOV, gravity, lighting).
4. Reads players, builds ESP/radar target data.
5. Applies enabled combat/world/movement writes.
6. Publishes `WorldSnapshot` to `g_snap` under `g_snap_mtx`.

The main/render thread never walks game memory directly; it renders from `g_snap`.

### Snapshot (`WorldSnapshot`)
Contains:
- attach status, process base, player counts
- local team / camera position / local character head & root position
- view matrix + dimensions + FOV
- `players` vector (`PlayerSnap`) with box, head, health, name, distance, world position, bones, 3D box data, flags
- radar list, debug text

`PlayerSnap` carries both 2D projected data and 3D data (bone world positions, OBB corners/axes) so ESP can draw boxes/skeleton/health/tracers without extra reads.

## 8. Math and projection (`roblox/math.hpp`, `roblox/esp.cpp`)

### Types
`Vec2/Vec3/Vec4`, `Matrix4` (4x4), plus helpers for clamp/Lerp.

### World-to-screen
`world_to_screen(pos, screen, matrix, out)`:
- multiplies world position by view matrix
- rejects points behind camera (`w < 0.001`)
- perspective divide (`inv_w = 1/w`)
- maps NDC to screen pixels using viewport size

This is the core transform used for ESP boxes, skeleton, nametags, tracers, and radar projection.

## 9. ESP / radar / visuals (`roblox/esp.cpp`)

ESP runs in the render loop and consumes `g_snap`.

### Player visuals
- Box styles: 2D full, corner, 3D OBB.
- Filled box / outline / rounding / thickness.
- Skeleton from bone world positions.
- Head circle.
- Health bar + health text.
- Name, display name, user id, team, distance, tool, velocity, flags.
- Snaplines/tracers.
- Chams-style/preview model support is handled by preview/model code (`framework/preview/*`).

### Radar
- Builds a local-space top-down projection from camera/player positions.
- Supports circle/rect style, rotation with camera, FOV cone, names, dot styling.

### HUD / watermark
- Draws status/fps/player count and debug information from snapshot fields.

## 10. Combat features (`roblox/aimbot.*`, `roblox/features.cpp`)

### Aimbot
- Selects target from snapshot candidates (FOV, visibility/team/alive checks, priority/sticky behavior as configured).
- Computes aim angle toward target part (head/chest/nearest etc.).
- Smoothing + prediction.
- Methods include mouse/input path and memory camera write path (depending on config/build behavior).

### Triggerbot
- Checks crosshair/target condition and fires through input path when enabled.

### Safety/behavior gates
Features are gated by config flags, keybind state, attach state, valid local/player data, and team/alive checks.

## 11. World / movement / camera features (`roblox/features.cpp`, `roblox/camera_tools.h`)

Implemented as memory writes/read-write loops against resolved instances:
- Camera: FOV, zoom limits, camera mode, offsets.
- Movement: walk speed, jump power, hip height, infinite jump, fly (velocity/position/CFrame modes), noclip, spinbot, click teleport, forward teleport.
- World/lighting: fullbright, ambient/outdoor ambient, fog, clock time, sky ids, gravity.
- Character state helpers: platform stand, seat/floor state handling for fly/noclip stability.

All writes go through `Memory::write<T>` after pointer resolution and basic validity checks.

## 12. Config / UI

- UI is built with Dear ImGui (`framework/gui.cpp`, widgets/helpers).
- Theme/colors/settings are stored in framework settings structures.
- Config persists to `UISave.txt`.
- Offsets persist/load separately via `offsets.json`.

## 13. Safety, limits, and failure modes

- **Version dependent:** offsets must match the running Roblox build. Wrong offsets = broken reads/features.
- **Access dependent:** protected targets / missing admin rights can block handle access or writes.
- **External only:** no injection, no driver, no kernel component in this repository.
- **No silent correctness:** snapshot validity depends on successful attach + DataModel/VisualEngine resolution + valid offsets.
- **Use responsibly:** only on environments you own or are explicitly authorized to test.

## 14. Key source map

| Area | Files |
|---|---|
| Entry / overlay loop | `framework/main.cpp` |
| UI / menu | `framework/gui.cpp`, `framework/widgets/*`, `framework/settings/*` |
| Drawing / ESP rendering | `roblox/esp.cpp`, `roblox/esp.hpp` |
| Memory primitives | `roblox/memory.cpp`, `roblox/memory.hpp` |
| Offsets / JSON / runtime fixup | `roblox/offsets.cpp`, `roblox/offsets.hpp`, `offsets.json` |
| Roblox SDK / data model | `roblox/sdk.cpp`, `roblox/sdk.hpp` |
| Worker / features / snapshot | `roblox/features.cpp` |
| Math / projection | `roblox/math.hpp` |
| Camera tools | `roblox/camera_tools.h` |
| Aimbot | `roblox/aimbot.cpp`, `roblox/aimbot.hpp` |
| Dumper / tools | `roblox/dumper.cpp`, `roblox/dumper.hpp`, `tools/build_offsets.ps1` |