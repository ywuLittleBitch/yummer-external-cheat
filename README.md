# Yummer External Overlay

External Roblox overlay written in C++20 (Win32 + DirectX 11 + Dear ImGui). It reads Roblox process memory from outside the game process and draws an overlay (ESP, aim assist, HUD/radar, and other toggles). No DLL injection.

![pfp of external](1e30e7e9c6e740e9ab66382583080c30.gif)


## Quick start (use the prebuilt EXE)

1. Download this repository as ZIP (Code -> Download ZIP) and extract it.
2. Open the extracted folder (the one that contains `yummer_external.exe` and `framework.sln`).
3. Double-click `yummer_external.exe`.
4. Start Roblox and join a game. The overlay attaches automatically when the Roblox process is found.

Important: keep `offsets.json` in the same folder as `yummer_external.exe` (the repo already ships it there). The program reads offsets from the current working directory first, then from `bin/`.

Default state: every feature toggle starts disabled. Enable only what you want from the in-app menu (Insert toggles the menu).

## Folder layout

- `yummer_external.exe` - prebuilt Release x64 binary (ready to run).
- `offsets.json` - Roblox offsets/config loaded at startup (keep next to the exe).
- `build_release.bat` - one-click Release|x64 build script (uses MSBuild/VS 2022).
- `bin/` - copy of the shipped exe + offsets.
- `framework/` - overlay/app framework code (entry, render loop, fonts, UI, theme, widgets).
- `roblox/` - game-facing code (memory read, offsets, entity/player/world, features, math).
- `thirdparty/` - vendored third-party code (Dear ImGui, stb, nlohmann/json, etc.).
- `docs/` - technical notes and legacy usage doc.
- `framework.sln` - Visual Studio 2022 solution.

## Build from source (optional)

You do NOT need to build to use the overlay. Building is only for people who want to change the code.

Requirements:
- Windows 10/11 x64
- Visual Studio 2022 (Desktop development with C++) with the Windows 10/11 SDK
- MSBuild (installed with Visual Studio)

Option A (easiest): double-click `build_release.bat`.

Option B (Visual Studio): open `framework.sln`, select **Release | x64** (not Debug, not Win32), then Build -> Build Solution.

Option C (command line, Developer Command Prompt):
```bat
msbuild framework.sln /p:Configuration=Release /p:Platform=x64 /m
```

The built binary is written to `thirdparty\imgui\examples\example_win32_directx11\Release\yummer_external.exe` (the project output name is `yummer_external.exe`). Copy it next to `offsets.json` (repo root) to run it.

## Offsets / configuration

- Offsets live in `offsets.json` (root, next to the exe). `bin/offsets.json` is a copy.
- Update offsets when Roblox updates. If the overlay attaches but reads nothing, the offsets are likely stale for your Roblox build.
- Runtime logs are written to `yummer_log.txt` in the working directory (gitignored).

## Notes / troubleshooting

- Run as a normal user first. Only elevate if your environment requires it.
- If nothing shows up: confirm Roblox is running, confirm `offsets.json` is next to the exe, and check `yummer_log.txt`.
- If you built it yourself and it "does nothing": make sure you built **Release | x64** and you are running the `yummer_external.exe` that sits next to `offsets.json` (not a stale Debug build).
- Antivirus/SmartScreen may flag external memory readers. That is expected for this class of tool; build from source if you want to audit it.

## Security and legality

This project reads memory of another process. Use it only on systems and games you own or are explicitly authorized to test. You are responsible for complying with the game's terms and local law.

## License / third party

See `LICENSE` and `THIRD_PARTY_NOTICES.md`. Vendored dependencies keep their original licenses under `thirdparty/`.
