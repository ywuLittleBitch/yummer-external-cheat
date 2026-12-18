# Yummer External Overlay

External Win32 + DirectX 11 overlay for Roblox, written in C++20 with Dear ImGui.  
This repository is packaged as an open-source study/reference build: source code, project files, and a prebuilt Release binary are included so anyone can inspect how it works and rebuild it.

> For implementation details (memory model, snapshot pipeline, offsets, rendering, combat/world features), see [`docs/README_TECNICO.md`](docs/README_TECNICO.md).

## What is in this repository

- `bin/` — prebuilt `yummer_external.exe`, `offsets.json`, and `assets/` (font + model).
- `framework/` — UI, drawing, widgets, theme, and ESP preview.
- `roblox/` — process attach, memory read/write, offsets, SDK/data model, features, worker thread.
- `thirdparty/` — vendored Dear ImGui, FreeType, and stb headers/libs used by the build.
- `docs/` — technical README, legacy usage notes, design notes, build notes.
- `framework.sln` + project files — Visual Studio 2022 solution.

## Download and run (prebuilt)

1. Download the repository as a ZIP (`Code -> Download ZIP`) or grab a release ZIP, then extract it to any folder.
2. Start Roblox (`RobloxPlayerBeta.exe`) and join a game.
3. Run `bin/yummer_external.exe` **as Administrator**.
   - Administrator is required for write features (fly, noclip, walkspeed/jumppower, gravity, lighting, etc.).
   - Without admin it still runs in read-only mode (ESP/radar/visual reads work when memory reads are allowed).
4. The overlay attaches to Roblox automatically and reads `offsets.json` from the working directory. Keep `bin/offsets.json` next to the `.exe` (or run the exe from `bin/`).

## Default controls

| Key / Input | Action |
|---|---|
| `Insert` | Toggle menu |
| `End` | Panic / close overlay |
| Mouse Right (hold) | Aimbot (when enabled) |
| Mouse X1 (hold) | Triggerbot (when enabled) |
| `F` | Fly toggle |
| `T` | Forward teleport |

(Configurable in the menu; panic/menu keys are stored in `UISave.txt`.)

## Build from source

Requirements:
- Windows 10/11 x64
- Visual Studio 2022 (Desktop development with C++ workload)
- Windows 10/11 SDK

Steps:
1. Open `framework.sln` in Visual Studio 2022.
2. Select configuration `Release | x64`.
3. Build (`Build -> Build Solution` / `Ctrl+Shift+B`).
4. Output: `bin/yummer_external.exe` (the project also copies to the example Release folder depending on local layout).

Notes:
- The project links against the vendored libraries under `thirdparty/freetype/win64` and `thirdparty/freetype/win32` as configured in the `.vcxproj`.
- No DLL injection. The overlay is external and uses `OpenProcess` + `ReadProcessMemory` / `WriteProcessMemory`.

## Offsets (`offsets.json`)

The overlay loads offsets from `offsets.json` (`offsets.load_from_json("offsets.json")`).  
The included `offsets.json` is for a specific Roblox build (`version-dd5930ab197f4590` in the file). **Roblox updates break offsets** — when the game updates, you must refresh them.

Ways to refresh:
- Use the Offsets tab in the menu to reload a new `offsets.json` or run the auto-detect routine (re-finds VisualEngine/DataModel anchors, repoints resolvable pointers, writes a dumped json; the curated file is not overwritten blindly).
- Regenerate with the project’s dumper/tools (`tools/build_offsets.ps1` / `roblox/dumper.*`) or your own CE/ReClass workflow, then replace `offsets.json`.

If pointers are wrong, reads become invalid/zero and features will not behave correctly. Validate against the live process before trusting a build.

## Configuration files

- `offsets.json` — runtime offsets (must match the running Roblox version).
- `UISave.txt` — UI/theme/config state saved by the menu (created next to the exe at runtime).

## Repository layout

```text
.
├─ bin/                  # prebuilt executable + offsets + assets
├─ docs/                 # technical and legacy notes
├─ framework/            # GUI, draw, widgets, theme, preview
├─ roblox/               # memory/sdk/offsets/features/worker
├─ thirdparty/           # Dear ImGui, FreeType, stb
├─ tools/                # offset build helper script
├─ framework.sln
├─ LICENSE
├─ README.md
└─ THIRD_PARTY_NOTICES.md
```

## Legal / safety

This code is provided for educational and reverse-engineering study.  
It is an external memory read/write overlay: it opens a game process handle and reads/writes memory. Use only on targets and environments you own or are explicitly authorized to test. You are responsible for compliance with platform terms, local law, and any applicable rules.