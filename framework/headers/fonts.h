#pragma once
#include "includes.h"
#include <filesystem>
#include <system_error>
#include <windows.h>

inline constexpr const char* flaticon_uicons_regular_rounded_path = "..\\..\\..\\..\\..\\framework\\data\\uicons\\uicons-regular-rounded.ttf";

// Resolve the icon font across the layouts we actually ship/run:
//  - portable:   assets\uicons-regular-rounded.ttf           (next to the exe)
//  - repo root:  framework\data\uicons\uicons-regular-rounded.ttf
//  - source:     ..\..\..\..\..\framework\data\uicons\uicons-regular-rounded.ttf
inline std::string icon_font_path()
{
    auto exists = [](const std::filesystem::path& p) -> bool {
        std::error_code ec;
        return !p.empty() && std::filesystem::exists(p, ec) && !ec;
    };

    const std::filesystem::path portable = std::filesystem::path("assets") / "uicons-regular-rounded.ttf";
    if (exists(portable)) return portable.string();

    const std::filesystem::path repo = std::filesystem::path("framework") / "data" / "uicons" / "uicons-regular-rounded.ttf";
    if (exists(repo)) return repo.string();

    // Resolve relative to the executable directory (stable even if CWD is odd).
    std::wstring exeBuf(MAX_PATH, L'\0');
    const DWORD len = ::GetModuleFileNameW(nullptr, exeBuf.data(), static_cast<DWORD>(exeBuf.size()));
    if (len > 0 && len < exeBuf.size())
    {
        exeBuf.resize(len);
        const std::filesystem::path exeDir = std::filesystem::path(exeBuf).parent_path();
        const std::filesystem::path besideAssets = exeDir / "assets" / "uicons-regular-rounded.ttf";
        if (exists(besideAssets)) return besideAssets.string();
        const std::filesystem::path besideRepo = exeDir / "framework" / "data" / "uicons" / "uicons-regular-rounded.ttf";
        if (exists(besideRepo)) return besideRepo.string();
    }

    // Source-tree fallback (original layout).
    const std::filesystem::path fallback = std::filesystem::path(flaticon_uicons_regular_rounded_path);
    if (exists(fallback)) return fallback.string();

    // Last resort: return the repo-relative path so the caller can log a clear miss.
    return repo.string();
}

class c_font
{
public:
    void update();

    ImFont* get(const std::vector<unsigned char>& font_data, float size);
    ImFont* get_file(const std::string& file_path, float size, bool private_glyphs = false);

private:
    struct font_data
    {
        std::vector<unsigned char> data;
        std::string file_path;
        const void* source;
        float size;
        ImFont* font;
        bool file;
        bool private_glyphs;
    };

    void add(const std::vector<unsigned char>& font_data, float size);
    void add_file(const std::string& file_path, float size, bool private_glyphs);

    std::vector<font_data> data;
};

inline std::unique_ptr<c_font> font = std::make_unique<c_font>();
