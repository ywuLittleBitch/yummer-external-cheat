// Yummer^^ External Overlay & Control Panel (DirectX 11 + Win32)

#include "../../framework/headers/includes.h"
#include "../../framework/data/fonts.h"
#include "../../roblox/features.hpp"
#include "../../roblox/memory.hpp"
#include "../../roblox/offsets.hpp"
#include "../../framework/preview/esp_model.h"
#include "../../framework/background/background.h"
#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx11.h"
#include "imgui_freetype.h"
#include <tchar.h>
#include <d3d11.h>
#include <dwmapi.h>
#include <wincodec.h>
#include <chrono>
#include <algorithm>
#include <commdlg.h>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "windowscodecs.lib")

// Data
ID3D11Device*            g_pd3dDevice = nullptr;
ID3D11DeviceContext*     g_pd3dDeviceContext = nullptr;
IDXGISwapChain*          g_pSwapChain = nullptr;
bool                     g_SwapChainOccluded = false;
UINT                     g_ResizeWidth = 0, g_ResizeHeight = 0;
ID3D11RenderTargetView*  g_mainRenderTargetView = nullptr;

// Seletor de arquivo do fundo: roda numa thread propria para o overlay
// continuar desenhando enquanto o dialogo modal esta aberto.
static std::atomic<bool>  g_bg_pick_busy{ false };
static std::atomic<bool>  g_bg_pick_ready{ false };
static std::mutex         g_bg_pick_mutex;
static char               g_bg_pick_result[MAX_PATH] = {};

// Forward declarations of helper functions
bool CreateDeviceD3D(HWND hWnd);
void CleanupDeviceD3D();
void CreateRenderTarget();
void CleanupRenderTarget();
void WarmFonts(float splash_name_font_key);
void SyncOverlayBounds(HWND hWnd);
LRESULT WINAPI WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

static ID3D11ShaderResourceView* g_splash_srv = nullptr;
static int g_splash_w = 0;
static int g_splash_h = 0;
static bool LoadTextureFromFileWIC(const wchar_t* filename, ID3D11ShaderResourceView** out_srv, int* out_w, int* out_h)
{
    if (!g_pd3dDevice || !filename || !out_srv) return false;
    *out_srv = nullptr; if (out_w) *out_w = 0; if (out_h) *out_h = 0;
    IWICImagingFactory* factory = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
    if (FAILED(hr) || !factory) return false;
    IWICBitmapDecoder* decoder = nullptr;
    hr = factory->CreateDecoderFromFilename(filename, nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad, &decoder);
    if (FAILED(hr) || !decoder) { factory->Release(); return false; }
    IWICBitmapFrameDecode* frame = nullptr;
    hr = decoder->GetFrame(0, &frame);
    if (FAILED(hr) || !frame) { decoder->Release(); factory->Release(); return false; }
    IWICFormatConverter* converter = nullptr;
    hr = factory->CreateFormatConverter(&converter);
    if (FAILED(hr) || !converter) { frame->Release(); decoder->Release(); factory->Release(); return false; }
    hr = converter->Initialize(frame, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom);
    if (FAILED(hr)) { converter->Release(); frame->Release(); decoder->Release(); factory->Release(); return false; }
    UINT w = 0, h = 0; frame->GetSize(&w, &h);
    if (!w || !h) { converter->Release(); frame->Release(); decoder->Release(); factory->Release(); return false; }
    std::vector<unsigned char> pixels((size_t)w * (size_t)h * 4);
    hr = converter->CopyPixels(nullptr, w * 4, (UINT)pixels.size(), pixels.data());
    converter->Release(); frame->Release(); decoder->Release(); factory->Release();
    if (FAILED(hr)) return false;
    D3D11_TEXTURE2D_DESC desc = {};
    desc.Width = w; desc.Height = h; desc.MipLevels = 1; desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM; desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_DEFAULT; desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA sub = {}; sub.pSysMem = pixels.data(); sub.SysMemPitch = w * 4;
    ID3D11Texture2D* tex = nullptr;
    hr = g_pd3dDevice->CreateTexture2D(&desc, &sub, &tex);
    if (FAILED(hr) || !tex) return false;
    D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
    srvDesc.Format = desc.Format; srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D; srvDesc.Texture2D.MipLevels = 1;
    hr = g_pd3dDevice->CreateShaderResourceView(tex, &srvDesc, out_srv);
    tex->Release();
    if (FAILED(hr) || !*out_srv) return false;
    if (out_w) *out_w = (int)w; if (out_h) *out_h = (int)h;
    return true;
}

// Splash art: the loaded texture spins in place as a quad, aspect preserved.
// The source has transparent corners, so only the round art is visible while rotating.
static void DrawRotatingSplash(ImDrawList* fg, const ImVec2& center, float side, float angle_rad)
{
    if (!fg || !g_splash_srv || g_splash_w <= 0 || g_splash_h <= 0)
        return;

    const float aspect = (float)g_splash_w / (float)g_splash_h;
    const float w = (aspect >= 1.0f) ? side : side * aspect;
    const float h = (aspect >= 1.0f) ? side / aspect : side;
    const float hw = w * 0.5f;
    const float hh = h * 0.5f;
    const float c = std::cos(angle_rad);
    const float s = std::sin(angle_rad);
    const auto corner = [&](float x, float y)
    {
        return ImVec2(center.x + x * c - y * s, center.y + x * s + y * c);
    };

    fg->AddImageQuad((ImTextureID)g_splash_srv,
        corner(-hw, -hh), corner(hw, -hh), corner(hw, hh), corner(-hw, hh),
        ImVec2(0.0f, 0.0f), ImVec2(1.0f, 0.0f), ImVec2(1.0f, 1.0f), ImVec2(0.0f, 1.0f),
        IM_COL32(255, 255, 255, 255));
}

// Plain-text diagnostic log next to the executable: a silent exit is a bug,
// every failure path writes a line here before it bails.
static void hub_log(const char* fmt, ...)
{
    FILE* fp = nullptr;
    if (fopen_s(&fp, "yummer_log.txt", "a") != 0 || !fp)
        return;

    SYSTEMTIME st{};
    ::GetLocalTime(&st);
    std::fprintf(fp, "[%04d-%02d-%02d %02d:%02d:%02d] ", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    va_list args;
    va_start(args, fmt);
    std::vfprintf(fp, fmt, args);
    va_end(args);
    std::fprintf(fp, "\n");
    std::fclose(fp);
}

static LONG WINAPI hub_unhandled_exception(EXCEPTION_POINTERS* ep)
{
    if (ep && ep->ExceptionRecord)
    {
        hub_log("FATAL: unhandled exception 0x%08lX at %p",
            ep->ExceptionRecord->ExceptionCode,
            ep->ExceptionRecord->ExceptionAddress);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

// Main code
int main(int, char**)
{
    ImGui_ImplWin32_EnableDpiAwareness();
    {
        wchar_t exe_path[MAX_PATH];
        if (::GetModuleFileNameW(nullptr, exe_path, MAX_PATH))
        {
            wchar_t* last_sep = wcsrchr(exe_path, L'\\');
            if (last_sep) { *last_sep = L'\0'; ::SetCurrentDirectoryW(exe_path); }
        }
    }

    ::SetUnhandledExceptionFilter(hub_unhandled_exception);
    const HRESULT com_hr = ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    hub_log("=== yummer hub starting ===");

    // Load optional external offsets.json override next to executable; otherwise keep built-in version-a6be0dc9d0dd480e
    rbx::g_offsets.recompute_stats();
    const bool offsets_loaded = rbx::g_offsets.load_from_json("offsets.json");
    hub_log("offsets.json: %s (%d offsets)", offsets_loaded ? "loaded" : "not found / fallback to built-in", rbx::g_offsets.loaded_count);
    hub_log("config: %s", rbx::g_features.load_config("lumin_roblox.cfg") ? "loaded" : "defaults");
    rbx::g_features.refresh_profiles();

    const int screen_w = ::GetSystemMetrics(SM_CXSCREEN);
    const int screen_h = ::GetSystemMetrics(SM_CYSCREEN);

    // Splash footprint: the spinning art is 30% of the monitor's short side and the
    // author name is 18% of that footprint. font->get() bakes glyphs at
    // size * (stored_dpi / 100) inside fonts.cpp, so divide the DPI factor out
    // to land on the exact pixel size on screen.
    const float splash_side_px = (float)(std::min)(screen_w, screen_h) * 0.30f;
    const float splash_name_px = (std::max)(24.0f, splash_side_px * 0.18f);
    const float splash_dpi_scale = (float)(std::max)(1, var->gui.stored_dpi) / 100.0f;
    const float splash_name_font_key = splash_name_px / splash_dpi_scale;

    HICON hAppIcon = (HICON)::LoadImageW(GetModuleHandle(nullptr), MAKEINTRESOURCEW(101), IMAGE_ICON, 0, 0, LR_DEFAULTSIZE | LR_SHARED);
    if (!hAppIcon)
    {
        // Fallback: load from file next to exe/assets
        hAppIcon = (HICON)::LoadImageW(nullptr, L"assets\\avatar.ico", IMAGE_ICON, 0, 0, LR_LOADFROMFILE | LR_DEFAULTSIZE);
        if (!hAppIcon)
            hAppIcon = (HICON)::LoadImageW(nullptr, L"avatar.ico", IMAGE_ICON, 0, 0, LR_LOADFROMFILE | LR_DEFAULTSIZE);
    }
    WNDCLASSEXW wc = { sizeof(wc), CS_CLASSDC, WndProc, 0L, 0L, GetModuleHandle(nullptr), hAppIcon, nullptr, nullptr, nullptr, L"YummerOverlayClass", nullptr };
    wc.hIconSm = hAppIcon;
    ::RegisterClassExW(&wc);

    HWND hwnd = ::CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TOOLWINDOW,
        wc.lpszClassName,
        L"Yummer Overlay",
        WS_POPUP,
        0, 0, screen_w, screen_h,
        nullptr, nullptr, wc.hInstance, nullptr);

    if (hAppIcon)
    {
        ::SendMessageW(hwnd, WM_SETICON, ICON_BIG, (LPARAM)hAppIcon);
        ::SendMessageW(hwnd, WM_SETICON, ICON_SMALL, (LPARAM)hAppIcon);
    }

    ::SetLayeredWindowAttributes(hwnd, RGB(0, 0, 0), 255, LWA_ALPHA);
    MARGINS margins = { -1 };
    ::DwmExtendFrameIntoClientArea(hwnd, &margins);

    if (!CreateDeviceD3D(hwnd))
    {
        hub_log("FATAL: D3D11 device / swap chain creation failed (hwnd=%p)", static_cast<void*>(hwnd));
        ::MessageBoxW(nullptr,
            L"Falha ao criar o dispositivo Direct3D 11.\nVerifique se o driver de vídeo está atualizado e se há outra instância do hub aberta.\n\nDetalhes em yummer_log.txt.",
            L"Yummer^^ Hub", MB_OK | MB_ICONERROR);
        CleanupDeviceD3D();
        ::UnregisterClassW(wc.lpszClassName, wc.hInstance);
        return 1;
    }
    hub_log("overlay window created (%dx%d)", screen_w, screen_h);

    ::ShowWindow(hwnd, SW_SHOWDEFAULT);
    ::UpdateWindow(hwnd);

    // Apply initial streamproof affinity & stealth flags immediately
    rbx::g_features.apply_window_stealth(hwnd);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO(); (void)io;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.IniFilename = nullptr;

    ImGui::StyleColorsDark();
    theme->apply(var->gui.theme_index);

    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX11_Init(g_pd3dDevice, g_pd3dDeviceContext);
    WarmFonts(splash_name_font_key);
    font->update();

    const auto start_tp = std::chrono::steady_clock::now();
    auto prev_tp = start_tp;

    bool done = false;
    const auto splash_start = std::chrono::steady_clock::now();
    const float splash_duration = 4.0f;
    while (!done)
    {
        MSG msg;
        while (::PeekMessage(&msg, nullptr, 0U, 0U, PM_REMOVE))
        {
            ::TranslateMessage(&msg);
            ::DispatchMessage(&msg);
            if (msg.message == WM_QUIT)
                done = true;
        }
        if (done || rbx::g_features.panic_triggered)
            break;

        if (g_SwapChainOccluded && g_pSwapChain->Present(0, DXGI_PRESENT_TEST) == DXGI_STATUS_OCCLUDED)
        {
            ::Sleep(10);
            continue;
        }
        g_SwapChainOccluded = false;

        SyncOverlayBounds(hwnd);

        if (g_ResizeWidth != 0 && g_ResizeHeight != 0)
        {
            CleanupRenderTarget();
            const HRESULT rhr = g_pSwapChain->ResizeBuffers(0, g_ResizeWidth, g_ResizeHeight, DXGI_FORMAT_UNKNOWN, 0);
            g_ResizeWidth = g_ResizeHeight = 0;
            if (SUCCEEDED(rhr))
                CreateRenderTarget();
            else
                hub_log("WARN: ResizeBuffers failed (0x%08lX)", rhr);
        }

        const auto now_tp = std::chrono::steady_clock::now();
        const float dt = std::chrono::duration<float>(now_tp - prev_tp).count();
        const float total_time = std::chrono::duration<float>(now_tp - start_tp).count();
        prev_tp = now_tp;

        rbx::g_features.tick(dt > 0.f ? dt : 0.001f, total_time, hwnd);

        static bool last_attached = false;
        static bool last_menu_open = true;
        const bool attached_now = rbx::g_memory.is_attached();
        if (attached_now != last_attached)
        {
            hub_log("roblox: %s", rbx::g_memory.status_text().c_str());
            last_attached = attached_now;
        }
        if (rbx::g_cfg.menu_open != last_menu_open)
        {
            hub_log("menu %s", rbx::g_cfg.menu_open ? "opened" : "closed");
            last_menu_open = rbx::g_cfg.menu_open;
        }

        font->update();

        // Seletor de arquivo do fundo numa thread propria: GetOpenFileNameA e modal
        // e, preso no loop de render, congelava o overlay inteiro enquanto o
        // dialogo estava aberto (o hub "sumia" atras da janela do seletor).
        if (rbx::g_cfg.bg_img_pick_requested && !g_bg_pick_busy.load())
        {
            rbx::g_cfg.bg_img_pick_requested = false;
            g_bg_pick_busy = true;
            g_bg_pick_ready = false;

            const HWND owner = hwnd;
            std::thread([owner]()
                {
                    OPENFILENAMEA ofn = {};
                    char szFile[MAX_PATH] = "";
                    ofn.lStructSize = sizeof(ofn);
                    ofn.hwndOwner = owner;
                    ofn.lpstrFile = szFile;
                    ofn.nMaxFile = sizeof(szFile);
                    ofn.lpstrFilter = "Imagens (*.png;*.jpg;*.jpeg;*.gif;*.bmp)\0*.png;*.jpg;*.jpeg;*.gif;*.bmp\0Todos (*.*)\0*.*\0";
                    ofn.nFilterIndex = 1;
                    ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;

                    const bool ok = GetOpenFileNameA(&ofn) != FALSE;
                    {
                        std::lock_guard<std::mutex> lock(g_bg_pick_mutex);
                        if (ok)
                            strncpy_s(g_bg_pick_result, szFile, _TRUNCATE);
                        else
                            g_bg_pick_result[0] = '\0';
                    }
                    g_bg_pick_ready = true;
                    g_bg_pick_busy = false;
                }).detach();
        }

        if (g_bg_pick_ready.exchange(false))
        {
            std::lock_guard<std::mutex> lock(g_bg_pick_mutex);
            if (g_bg_pick_result[0] != '\0')
            {
                strncpy_s(rbx::g_cfg.bg_img_path, sizeof(rbx::g_cfg.bg_img_path), g_bg_pick_result, _TRUNCATE);
                rbx::g_cfg.bg_img_enabled = true;
                hub_log("fundo: %s", rbx::g_cfg.bg_img_path);
            }
        }

        // Fundo personalizado: o modulo cuida do decode (todos os frames do GIF),
        // do timing e do reload quando o arquivo muda. So roda com o hub aberto:
        // fechado, o wallpaper nao e desenhado e o Map por frame seria desperdicio.
        if (rbx::g_cfg.menu_open)
        {
            bg_image::set_source(rbx::g_cfg.bg_img_enabled ? rbx::g_cfg.bg_img_path : nullptr);
            bg_image::update(dt, rbx::g_cfg.bg_img_speed);
        }

        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        const float splash_elapsed = std::chrono::duration<float>(std::chrono::steady_clock::now() - splash_start).count();
        const bool splash_active = (splash_elapsed < splash_duration);

        // Render ESP, 2D Radar, Aimbot FOV, Crosshair, and Watermark
        if (!splash_active)
            rbx::g_features.render_overlay(ImGui::GetBackgroundDrawList());

        // Splash / loading screen: only the spinning art, the author name and the load bar.
        if (splash_active)
        {
            ImDrawList* fg = ImGui::GetForegroundDrawList();
            const ImVec2 center(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f);
            const float progress = std::clamp(splash_elapsed / splash_duration, 0.0f, 1.0f);
            // One full turn per second for the whole load, independent of its length.
            const float angle = splash_elapsed * 6.28318530717958647692f;

            // Footprint = 30% of the monitor's short side.
            const float side = (std::max)(1.0f, (std::min)(io.DisplaySize.x, io.DisplaySize.y) * 0.30f);
            const float aspect = (g_splash_w > 0 && g_splash_h > 0) ? (float)g_splash_w / (float)g_splash_h : 1.0f;
            const float img_h = (aspect >= 1.0f) ? side / aspect : side;

            const char* title = "ywuLittleBitch";
            ImFont* name_font = font->get(inter_semibold, splash_name_font_key);
            const float name_px = side * 0.18f;
            const ImVec2 name_dim = name_font
                ? name_font->CalcTextSizeA(name_px, FLT_MAX, 0.0f, title)
                : ImGui::CalcTextSize(title);

            const float gap_img_name = side * 0.055f;
            const float gap_name_bar = side * 0.05f;
            const float bar_w = side;
            const float bar_h = (std::max)(8.0f, side * 0.04f);
            const float stack_h = img_h + gap_img_name + name_dim.y + gap_name_bar + bar_h;
            const float top = center.y - stack_h * 0.5f;

            if (g_splash_srv)
                DrawRotatingSplash(fg, ImVec2(center.x, top + img_h * 0.5f), side, angle);

            // Author name, large, sitting directly above the bar.
            const float name_y = top + img_h + gap_img_name;
            const ImU32 name_col = IM_COL32(240, 240, 245, 255);
            if (name_font)
                fg->AddText(name_font, name_px, ImVec2(center.x - name_dim.x * 0.5f, name_y), name_col, title);
            else
                fg->AddText(ImVec2(center.x - name_dim.x * 0.5f, name_y), name_col, title);

            // Loading bar, white fill over a dark track.
            const float bar_y = name_y + name_dim.y + gap_name_bar;
            const ImVec2 b0(center.x - bar_w * 0.5f, bar_y);
            const ImVec2 b1(center.x + bar_w * 0.5f, bar_y + bar_h);
            const float bar_rounding = bar_h * 0.5f;
            fg->AddRectFilled(b0, b1, IM_COL32(55, 55, 60, 255), bar_rounding);
            const float fill_w = bar_w * progress;
            if (fill_w > 1.0f)
                fg->AddRectFilled(b0, ImVec2(b0.x + fill_w, b1.y), IM_COL32(255, 255, 255, 255), bar_rounding);
        }

        // Render Lumin Control Panel when menu is toggled open
        if (!splash_active && rbx::g_cfg.menu_open)
        {
            gui->render();
            esp_model::draw_window();
        }

        ImGui::Render();
        if (g_mainRenderTargetView)
        {
            const float clear_color_with_alpha[4] = { 0.f, 0.f, 0.f, 0.f };
            g_pd3dDeviceContext->OMSetRenderTargets(1, &g_mainRenderTargetView, nullptr);
            g_pd3dDeviceContext->ClearRenderTargetView(g_mainRenderTargetView, clear_color_with_alpha);
            ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        }

        HRESULT hr = g_pSwapChain->Present(rbx::g_cfg.vsync ? 1 : 0, 0);
        g_SwapChainOccluded = (hr == DXGI_STATUS_OCCLUDED);
    }

    hub_log("=== yummer hub exiting (%s) ===", rbx::g_features.panic_triggered ? "panic key" : "window closed");

    rbx::g_features.stop_lock_thread_();

    // Restore lighting/noclip gracefully on exit if attached
    rbx::g_sdk.set_local_noclip(false);
    rbx::g_sdk.apply_fullbright(false, 2.f, 0.f, false);
    rbx::g_sdk.apply_no_fog(false);

    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();

    CleanupDeviceD3D();
    ::DestroyWindow(hwnd);
    ::UnregisterClassW(wc.lpszClassName, wc.hInstance);
    if (SUCCEEDED(com_hr))
        ::CoUninitialize();

    return 0;
}

void SyncOverlayBounds(HWND hWnd)
{
    if (!hWnd || ::IsIconic(hWnd))
        return;

    int target_x = 0;
    int target_y = 0;
    int target_w = ::GetSystemMetrics(SM_CXSCREEN);
    int target_h = ::GetSystemMetrics(SM_CYSCREEN);

    RECT rbx_rc{};
    if (rbx::g_cfg.match_roblox_window && rbx::g_memory.is_attached() && rbx::g_memory.get_roblox_client_rect(rbx_rc))
    {
        target_x = rbx_rc.left;
        target_y = rbx_rc.top;
        target_w = rbx_rc.right - rbx_rc.left;
        target_h = rbx_rc.bottom - rbx_rc.top;
    }

    if (target_w <= 0 || target_h <= 0)
        return;

    RECT cur_rc{};
    ::GetWindowRect(hWnd, &cur_rc);
    const int cur_w = cur_rc.right - cur_rc.left;
    const int cur_h = cur_rc.bottom - cur_rc.top;
    if (cur_rc.left != target_x || cur_rc.top != target_y || cur_w != target_w || cur_h != target_h)
    {
        ::SetWindowPos(hWnd, HWND_TOPMOST, target_x, target_y, target_w, target_h, SWP_NOACTIVATE);
    }
}

bool CreateDeviceD3D(HWND hWnd)
{
    DXGI_SWAP_CHAIN_DESC sd;
    ZeroMemory(&sd, sizeof(sd));
    sd.BufferCount = 2;
    sd.BufferDesc.Width = 0;
    sd.BufferDesc.Height = 0;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferDesc.RefreshRate.Numerator = 60;
    sd.BufferDesc.RefreshRate.Denominator = 1;
    sd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hWnd;
    sd.SampleDesc.Count = 1;
    sd.SampleDesc.Quality = 0;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    UINT createDeviceFlags = 0;
    D3D_FEATURE_LEVEL featureLevel;
    const D3D_FEATURE_LEVEL featureLevelArray[2] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0, };
    HRESULT res = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, createDeviceFlags, featureLevelArray, 2, 7, &sd, &g_pSwapChain, &g_pd3dDevice, &featureLevel, &g_pd3dDeviceContext);
    if (res == DXGI_ERROR_UNSUPPORTED)
        res = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, createDeviceFlags, featureLevelArray, 2, 7, &sd, &g_pSwapChain, &g_pd3dDevice, &featureLevel, &g_pd3dDeviceContext);
    if (res != S_OK)
        return false;

    CreateRenderTarget();
    bg_image::init(g_pd3dDevice, g_pd3dDeviceContext);
    avatar_image::init(g_pd3dDevice, g_pd3dDeviceContext);
    // Load profile avatar (bundled next to exe/assets)
    if (!avatar_image::load("icon.jpg")) {
        if (!avatar_image::load("assets\\icon.jpg")) {
            if (!avatar_image::load("assets\\avatar.jpg")) {
                avatar_image::load("avatar.jpg");
            }
        }
    }

    // Splash screen image
    if (!LoadTextureFromFileWIC(L"splash.jpg", &g_splash_srv, &g_splash_w, &g_splash_h)) {
        if (!LoadTextureFromFileWIC(L"assets\\splash.jpg", &g_splash_srv, &g_splash_w, &g_splash_h)) {
            if (!LoadTextureFromFileWIC(L"assets\\splash.png", &g_splash_srv, &g_splash_w, &g_splash_h)) {
                LoadTextureFromFileWIC(L"splash.png", &g_splash_srv, &g_splash_w, &g_splash_h);
            }
        }
    }
    return true;
}

void CleanupDeviceD3D()
{
    CleanupRenderTarget();
    if (g_splash_srv) { g_splash_srv->Release(); g_splash_srv = nullptr; }
    avatar_image::shutdown();
    bg_image::shutdown();
    if (g_pSwapChain) { g_pSwapChain->Release(); g_pSwapChain = nullptr; }
    if (g_pd3dDeviceContext) { g_pd3dDeviceContext->Release(); g_pd3dDeviceContext = nullptr; }
    if (g_pd3dDevice) { g_pd3dDevice->Release(); g_pd3dDevice = nullptr; }
}

void CreateRenderTarget()
{
    if (!g_pSwapChain || !g_pd3dDevice)
        return;
    ID3D11Texture2D* pBackBuffer = nullptr;
    if (SUCCEEDED(g_pSwapChain->GetBuffer(0, IID_PPV_ARGS(&pBackBuffer))) && pBackBuffer)
    {
        g_pd3dDevice->CreateRenderTargetView(pBackBuffer, nullptr, &g_mainRenderTargetView);
        pBackBuffer->Release();
    }
}

void CleanupRenderTarget()
{
    if (g_mainRenderTargetView) { g_mainRenderTargetView->Release(); g_mainRenderTargetView = nullptr; }
}

void WarmFonts(float splash_name_font_key)
{
    font->get(inter_medium, 10);
    font->get(inter_medium, 11);
    font->get(inter_semibold, 10);
    font->get(inter_semibold, 11);
    font->get(inter_semibold, 12);
    font->get(inter_semibold, 13);
    font->get(inter_semibold, 16);
    font->get(inter_semibold, 18);
    font->get(inter_semibold, 40);
    font->get(icon_font, 14);
    font->get(icon_font, 15);
    font->get_file(icon_font_path(), 10.5f, true);
    font->get_file(icon_font_path(), 13.5f, true);
    font->get_file("C:\\Windows\\Fonts\\segmdl2.ttf", 11.f, true);
    // Dedicated bake for the big author name on the splash so it is not an
    // upscaled 40px glyph run.
    font->get(inter_semibold, splash_name_font_key);
}

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

LRESULT WINAPI WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam))
        return true;

    switch (msg)
    {
    case WM_SIZE:
        if (wParam == SIZE_MINIMIZED)
            return 0;
        g_ResizeWidth = (UINT)LOWORD(lParam);
        g_ResizeHeight = (UINT)HIWORD(lParam);
        return 0;
    case WM_SYSCOMMAND:
        if ((wParam & 0xfff0) == SC_KEYMENU)
            return 0;
        break;
    case WM_DESTROY:
        ::PostQuitMessage(0);
        return 0;
    }
    return ::DefWindowProcW(hWnd, msg, wParam, lParam);
}
