// language: C++, file: framework/audit/audit.cpp, target: Windows x64
// B2 stealth audit. Cada check mede um canal que um scanner externo usa para achar
// um overlay: janela, modulos, threads, regiao RWX, debugger, drivers de anti-cheat,
// assinatura do exe e handles abertos. Nada aqui escreve no processo do Roblox.
#include "audit.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <psapi.h>
#include <tlhelp32.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cwctype>
#include <future>
#include <mutex>
#include <string>
#include <vector>

#pragma comment(lib, "psapi.lib")

#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif

namespace audit
{
    namespace
    {
        // ------------------------------------------------------------------ helpers
        std::string narrow(const std::wstring& w)
        {
            if (w.empty())
                return {};
            const int n = ::WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
            if (n <= 1)
                return {};
            std::string s(static_cast<size_t>(n), '\0');
            ::WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, s.data(), n, nullptr, nullptr);
            s.pop_back();
            return s;
        }

        std::string hex(uintptr_t v)
        {
            char buf[32];
            std::snprintf(buf, sizeof(buf), "0x%llX", static_cast<unsigned long long>(v));
            return buf;
        }

        std::wstring lower(std::wstring s)
        {
            std::transform(s.begin(), s.end(), s.begin(),
                [](wchar_t c) { return static_cast<wchar_t>(::towlower(c)); });
            return s;
        }

        bool contains_ci(const std::wstring& haystack, const wchar_t* needle)
        {
            return lower(haystack).find(lower(needle)) != std::wstring::npos;
        }

        struct ModuleRange
        {
            uintptr_t base = 0;
            size_t    size = 0;
            std::wstring path;
        };

        std::vector<ModuleRange> own_modules()
        {
            std::vector<ModuleRange> out;
            HMODULE mods[1024]{};
            DWORD needed = 0;
            if (!::EnumProcessModules(::GetCurrentProcess(), mods, sizeof(mods), &needed))
                return out;

            const size_t count = std::min<size_t>(needed / sizeof(HMODULE), 1024);
            out.reserve(count);
            for (size_t i = 0; i < count; ++i)
            {
                MODULEINFO mi{};
                wchar_t path[MAX_PATH]{};
                if (!::GetModuleInformation(::GetCurrentProcess(), mods[i], &mi, sizeof(mi)))
                    continue;
                ::GetModuleFileNameExW(::GetCurrentProcess(), mods[i], path, MAX_PATH);
                out.push_back({ reinterpret_cast<uintptr_t>(mi.lpBaseOfDll), mi.SizeOfImage, std::wstring(path) });
            }
            return out;
        }

        // PE security directory != 0 => o arquivo carrega uma assinatura Authenticode.
        // Nao valida a cadeia (isso exigiria WinVerifyTrust, que faz rede/servico);
        // responde a pergunta que importa pro scanner: "tem assinatura ou e binario solto".
        bool file_has_signature(const std::wstring& path)
        {
            if (path.empty())
                return false;
            HANDLE f = ::CreateFileW(path.c_str(), GENERIC_READ,
                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (f == INVALID_HANDLE_VALUE)
                return false;

            bool signed_pe = false;
            IMAGE_DOS_HEADER dos{};
            DWORD read = 0;
            if (::ReadFile(f, &dos, sizeof(dos), &read, nullptr) && dos.e_magic == IMAGE_DOS_SIGNATURE)
            {
                LARGE_INTEGER off{};
                off.QuadPart = dos.e_lfanew;
                if (::SetFilePointerEx(f, off, nullptr, FILE_BEGIN))
                {
                    IMAGE_NT_HEADERS64 nt{};
                    if (::ReadFile(f, &nt, sizeof(nt), &read, nullptr) && nt.Signature == IMAGE_NT_SIGNATURE)
                    {
                        const IMAGE_DATA_DIRECTORY& dir =
                            nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_SECURITY];
                        signed_pe = dir.VirtualAddress != 0 && dir.Size != 0;
                    }
                }
            }
            ::CloseHandle(f);
            return signed_pe;
        }

        const wchar_t* const k_anticheat_drivers[] = {
            L"easyanticheat", L"eac", L"bedaisy", L"beservice", L"battleye",
            L"vgk", L"vgc", L"vanguard", L"faceit", L"mhyprot", L"robloxplayerbeta"
        };

        struct RawResult
        {
            std::vector<Check> checks;
        };

        // ---------------------------------------------------------------- 1. debugger
        Check check_debugger()
        {
            bool present = ::IsDebuggerPresent() != FALSE;
            BOOL remote = FALSE;
            ::CheckRemoteDebuggerPresent(::GetCurrentProcess(), &remote);

            // NtQueryInformationProcess(ProcessDebugPort=7): devolve -1 quando ha depurador.
            uintptr_t debug_port = 0;
            using fn_t = LONG(NTAPI*)(HANDLE, ULONG, PVOID, ULONG, PULONG);
            if (HMODULE ntdll = ::GetModuleHandleW(L"ntdll.dll"))
            {
                auto fn = reinterpret_cast<fn_t>(
                    reinterpret_cast<void*>(::GetProcAddress(ntdll, "NtQueryInformationProcess")));
                if (fn)
                {
                    ULONG ret = 0;
                    if (fn(::GetCurrentProcess(), 7, &debug_port, sizeof(debug_port), &ret) == 0)
                        present = present || debug_port != 0;
                }
            }

            Check c{ "Debugger", "", Level::ok };
            if (present || remote)
            {
                c.level = Level::bad;
                c.detail = "Debugger presente (IsDebuggerPresent/ProcessDebugPort). Qualquer anticheat com check de PEB marca o processo na hora.";
            }
            else
            {
                c.detail = "Sem depurador: PEB.BeingDebugged=0, ProcessDebugPort=0, CheckRemoteDebuggerPresent=FALSE.";
            }
            return c;
        }

        // -------------------------------------------------------------- 2. janela
        struct WindowHit
        {
            std::wstring title;
            std::wstring cls;
            DWORD affinity = 0;
            bool topmost = false;
            bool layered = false;
            bool valid = false;
        };

        BOOL CALLBACK enum_proc(HWND hwnd, LPARAM param)
        {
            auto* hit = reinterpret_cast<WindowHit*>(param);
            DWORD pid = 0;
            ::GetWindowThreadProcessId(hwnd, &pid);
            if (pid != ::GetCurrentProcessId() || !::IsWindowVisible(hwnd))
                return TRUE;

            wchar_t title[256]{};
            wchar_t cls[256]{};
            ::GetWindowTextW(hwnd, title, 256);
            ::GetClassNameW(hwnd, cls, 256);

            DWORD affinity = 0;
            if (!::GetWindowDisplayAffinity(hwnd, &affinity))
                affinity = 0;

            const LONG_PTR ex = ::GetWindowLongPtrW(hwnd, GWL_EXSTYLE);

            hit->title = title;
            hit->cls = cls;
            hit->affinity = affinity;
            hit->topmost = (::GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
            hit->layered = (ex & WS_EX_LAYERED) != 0;
            hit->valid = true;
            return FALSE; // o primeiro top-level visivel nosso e o overlay
        }

        Check check_window()
        {
            WindowHit hit{};
            ::EnumWindows(&enum_proc, reinterpret_cast<LPARAM>(&hit));

            Check c{ "Overlay window", "", Level::ok };
            if (!hit.valid)
            {
                c.level = Level::warn;
                c.detail = "Nenhuma janela top-level visivel do nosso PID. Confirmar se o overlay esta no monitor certo.";
                return c;
            }

            const bool hidden_from_capture = hit.affinity == WDA_EXCLUDEFROMCAPTURE;
            const std::wstring both = hit.title + L" " + hit.cls;
            const bool loud_name = contains_ci(both, L"cheat") || contains_ci(both, L"hack") ||
                contains_ci(both, L"aimbot") || contains_ci(both, L"exploit") ||
                contains_ci(both, L"esp") || contains_ci(both, L"lumin");

            char buf[256];
            std::snprintf(buf, sizeof(buf), "title=\"%s\" class=\"%s\" affinity=%s%s%s",
                narrow(hit.title).c_str(), narrow(hit.cls).c_str(),
                hit.affinity == WDA_EXCLUDEFROMCAPTURE ? "EXCLUDEFROMCAPTURE" :
                    (hit.affinity == WDA_MONITOR ? "MONITOR" : "NONE"),
                hit.topmost ? " topmost" : "",
                hit.layered ? " layered" : "");
            c.detail = buf;

            if (loud_name)
            {
                c.level = Level::bad;
                c.detail += "  -> nome carrega palavra de cheat (gancho de OCR/overlay-list).";
            }
            else if (!hidden_from_capture)
            {
                c.level = Level::warn;
                c.detail += "  -> janela aparece em OBS/Discord/Teams com streamproof desligado.";
            }
            return c;
        }

        // ------------------------------------------------------------- 3. modulos
        Check check_modules(const std::vector<ModuleRange>& mods, bool deep)
        {
            wchar_t sys[MAX_PATH]{};
            ::GetSystemDirectoryW(sys, MAX_PATH);
            const std::wstring system_dir = lower(sys);

            wchar_t exe[MAX_PATH]{};
            ::GetModuleFileNameW(nullptr, exe, MAX_PATH);
            const std::wstring exe_path = lower(exe);
            const std::wstring exe_dir = exe_path.substr(0, exe_path.find_last_of(L"\\/"));

            std::vector<std::wstring> foreign;
            std::vector<std::wstring> unsigned_mods;
            for (const auto& m : mods)
            {
                if (m.path.empty())
                    continue;
                const std::wstring lp = lower(m.path);
                const bool in_system = lp.find(system_dir) == 0;
                const bool is_ours = lp == exe_path ||
                    (lp.size() > 4 && lp.compare(lp.size() - 4, 4, L".exe") == 0 && lp.find(exe_dir) == 0);
                if (!in_system && !is_ours)
                    foreign.push_back(m.path);
                if (deep && !is_ours && !in_system && !file_has_signature(m.path))
                    unsigned_mods.push_back(m.path);
            }

            Check c{ "Loaded modules", "", Level::ok };
            char buf[512];
            std::snprintf(buf, sizeof(buf), "%zu modulos. Fora de System32 (alem do nosso exe): %zu.",
                mods.size(), foreign.size());
            c.detail = buf;

            if (!foreign.empty())
            {
                c.level = Level::warn;
                c.detail += " " + narrow(foreign.front());
                if (foreign.size() > 1)
                    c.detail += " (+" + std::to_string(foreign.size() - 1) + ")";
                c.detail += " - antivirus/scanner costuma carregar DLL no alvo; nao e injecao nossa.";
            }
            if (!unsigned_mods.empty())
            {
                c.level = Level::bad;
                c.detail += " Sem assinatura Authenticode: " + narrow(unsigned_mods.front());
            }
            return c;
        }

        // ------------------------------------------------------------- 4. threads
        Check check_threads(const std::vector<ModuleRange>& mods)
        {
            using fn_t = LONG(NTAPI*)(HANDLE, ULONG, PVOID, ULONG, PULONG);
            fn_t query_thread = nullptr;
            if (HMODULE ntdll = ::GetModuleHandleW(L"ntdll.dll"))
                query_thread = reinterpret_cast<fn_t>(
                    reinterpret_cast<void*>(::GetProcAddress(ntdll, "NtQueryInformationThread")));

            const DWORD pid = ::GetCurrentProcessId();
            HANDLE snap = ::CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
            if (snap == INVALID_HANDLE_VALUE)
                return { "Threads", "Falha no snapshot de threads.", Level::warn };

            THREADENTRY32 te{};
            te.dwSize = sizeof(te);
            int total = 0;
            int outside = 0;
            uintptr_t sample = 0;

            if (::Thread32First(snap, &te))
            {
                do
                {
                    if (te.th32OwnerProcessID != pid)
                        continue;
                    ++total;
                    HANDLE h = ::OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, te.th32ThreadID);
                    if (!h)
                        continue;
                    uintptr_t start = 0;
                    ULONG ret = 0;
                    if (query_thread && query_thread(h, 9 /*ThreadQuerySetWin32StartAddress*/,
                        &start, sizeof(start), &ret) == 0 && start)
                    {
                        bool inside = false;
                        for (const auto& m : mods)
                        {
                            if (start >= m.base && start < m.base + m.size)
                            {
                                inside = true;
                                break;
                            }
                        }
                        if (!inside)
                        {
                            ++outside;
                            if (!sample)
                                sample = start;
                        }
                    }
                    ::CloseHandle(h);
                } while (::Thread32Next(snap, &te));
            }
            ::CloseHandle(snap);

            Check c{ "Thread start addresses", "", Level::ok };
            char buf[256];
            std::snprintf(buf, sizeof(buf), "%d threads, %d com inicio fora de modulo.", total, outside);
            c.detail = buf;
            if (outside > 0)
            {
                c.level = Level::warn;
                c.detail += " Amostra " + hex(sample) +
                    " (shellcode de loader aparece assim; o D3D/ImGui normalmente nao).";
            }
            return c;
        }

        // ------------------------------------------------------------ 5. RWX pages
        Check check_rwx()
        {
            HANDLE proc = ::GetCurrentProcess();
            uintptr_t addr = 0;
            MEMORY_BASIC_INFORMATION mbi{};
            size_t rwx_bytes = 0;
            int regions = 0;

            while (::VirtualQueryEx(proc, reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi)) == sizeof(mbi))
            {
                const DWORD prot = mbi.Protect & 0xFF;
                const bool exec = prot == PAGE_EXECUTE_READWRITE || prot == PAGE_EXECUTE_WRITECOPY;
                if (mbi.State == MEM_COMMIT && mbi.Type == MEM_PRIVATE && exec)
                {
                    ++regions;
                    rwx_bytes += mbi.RegionSize;
                }
                const uintptr_t next = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
                if (next <= addr)
                    break;
                addr = next;
            }

            Check c{ "Private RWX", "", Level::ok };
            char buf[256];
            std::snprintf(buf, sizeof(buf), "%d regioes RWX privadas, %.1f KB.", regions, rwx_bytes / 1024.0);
            c.detail = buf;
            if (regions > 0)
            {
                c.level = Level::warn;
                c.detail += " RWX privado e o primeiro filtro de scanner de shellcode; JIT de driver grafico costuma cair aqui tambem.";
            }
            return c;
        }

        // ------------------------------------------------------------- 6. drivers
        Check check_drivers()
        {
            LPVOID bases[1024]{};
            DWORD needed = 0;
            if (!::EnumDeviceDrivers(bases, sizeof(bases), &needed))
                return { "Kernel drivers", "EnumDeviceDrivers falhou.", Level::warn };

            const size_t count = std::min<size_t>(needed / sizeof(LPVOID), 1024);
            std::vector<std::wstring> hits;
            for (size_t i = 0; i < count; ++i)
            {
                wchar_t name[MAX_PATH]{};
                if (!::GetDeviceDriverBaseNameW(bases[i], name, MAX_PATH))
                    continue;
                for (const wchar_t* needle : k_anticheat_drivers)
                {
                    if (contains_ci(name, needle))
                    {
                        hits.push_back(name);
                        break;
                    }
                }
            }

            Check c{ "Anti-cheat drivers", "", Level::info };
            char buf[256];
            std::snprintf(buf, sizeof(buf), "%zu drivers carregados, %zu casam com anti-cheat.", count, hits.size());
            c.detail = buf;
            if (!hits.empty())
            {
                c.level = Level::warn;
                c.detail += " " + narrow(hits.front());
                for (size_t i = 1; i < hits.size() && i < 4; ++i)
                    c.detail += ", " + narrow(hits[i]);
                c.detail += ". Driver em ring0 le EPROCESS e handles; contra esse nivel so vale nao abrir handle.";
            }
            else
            {
                c.detail += " Nenhum kernel anti-cheat ativo por nome conhecido.";
            }
            return c;
        }

        // ------------------------------------------------- 7. exe path & assinatura
        Check check_exe(bool deep)
        {
            wchar_t exe[MAX_PATH]{};
            ::GetModuleFileNameW(nullptr, exe, MAX_PATH);
            const std::wstring path(exe);
            const std::wstring lp = lower(path);

            const bool on_desktop = lp.find(L"\\desktop\\") != std::wstring::npos;
            const bool on_temp = lp.find(L"\\temp\\") != std::wstring::npos;
            const bool on_downloads = lp.find(L"\\downloads\\") != std::wstring::npos;

            Check c{ "Binary path", narrow(path), Level::ok };
            if (on_desktop || on_temp || on_downloads)
            {
                c.level = Level::warn;
                c.detail += on_temp ? "  -> em \\Temp\\ (heuristica de dropper)."
                                    : "  -> em pasta de usuario (Desktop/Downloads).";
            }
            if (deep && !file_has_signature(path))
            {
                c.level = Level::bad;
                c.detail += "  Sem assinatura Authenticode - SmartScreen/EDR reclamam na primeira execucao.";
            }
            return c;
        }

        // ------------------------------------------------- 8. handle para o Roblox
        struct RobloxProc
        {
            DWORD pid = 0;
            bool running = false;
            bool query_ok = false;
            bool write_ok = false;
            std::wstring path;
        };

        RobloxProc find_roblox()
        {
            RobloxProc rp{};
            HANDLE snap = ::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
            if (snap == INVALID_HANDLE_VALUE)
                return rp;

            PROCESSENTRY32W pe{};
            pe.dwSize = sizeof(pe);
            if (::Process32FirstW(snap, &pe))
            {
                do
                {
                    if (lower(pe.szExeFile) == L"robloxplayerbeta.exe")
                    {
                        rp.pid = pe.th32ProcessID;
                        rp.running = true;
                        break;
                    }
                } while (::Process32NextW(snap, &pe));
            }
            ::CloseHandle(snap);

            if (!rp.running)
                return rp;

            HANDLE h = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ, FALSE, rp.pid);
            if (h)
            {
                rp.query_ok = true;
                wchar_t img[MAX_PATH]{};
                DWORD size = MAX_PATH;
                if (::QueryFullProcessImageNameW(h, 0, img, &size))
                    rp.path = img;
                ::CloseHandle(h);
            }

            // Sonda nao destrutiva: abrir com escrita e fechar na hora responde se o
            // Hyperion esta bloqueando open-handle de VM_WRITE nesta build.
            HANDLE w = ::OpenProcess(PROCESS_VM_WRITE | PROCESS_VM_OPERATION, FALSE, rp.pid);
            if (w)
            {
                rp.write_ok = true;
                ::CloseHandle(w);
            }
            return rp;
        }

        Check check_roblox(const RobloxProc& rp)
        {
            Check c{ "Roblox handle", "", Level::info };
            if (!rp.running)
            {
                c.level = Level::info;
                c.detail = "RobloxPlayerBeta.exe nao esta rodando; nada a medir.";
                return c;
            }

            char buf[512];
            std::snprintf(buf, sizeof(buf), "pid=%lu | OpenProcess(QUERY|VM_READ)=%s | OpenProcess(VM_WRITE|VM_OPERATION)=%s",
                static_cast<unsigned long>(rp.pid),
                rp.query_ok ? "concedido" : "negado",
                rp.write_ok ? "concedido" : "negado");
            c.detail = buf;

            if (!rp.query_ok)
            {
                c.level = Level::warn;
                c.detail += " Nem leitura de imagem liberada - processo protegido nesta build.";
            }
            else if (rp.write_ok)
            {
                c.level = Level::info;
                c.detail += " Escrita liberada = handle externo classico. Hyperion atual nao bloqueia open, so verifica integridade de modulo.";
            }
            return c;
        }

        // ------------------------------------------------------- 9. deep: handles
        struct HandleSummary
        {
            bool ok = false;
            unsigned total = 0;
            unsigned process_handles = 0;
            DWORD roblox_pid = 0;
            unsigned roblox_handles = 0;
            unsigned vm_write_handles = 0;
        };

        // Layout de SYSTEM_HANDLE_TABLE_ENTRY_INFO_EX (SystemExtendedHandleInformation = 64).
        // Diferente do classico (16): Object e UniqueProcessId/HandleValue sao ULONG_PTR.
        struct SystemHandleEntry
        {
            PVOID     Object;
            ULONG_PTR UniqueProcessId;
            ULONG_PTR HandleValue;
            ULONG     GrantedAccess;
            USHORT    CreatorBackTraceIndex;
            USHORT    ObjectTypeIndex;
            ULONG     HandleAttributes;
            ULONG     Reserved;
        };

        struct SystemHandleInfo
        {
            ULONG_PTR NumberOfHandles;
            ULONG_PTR Reserved;
            SystemHandleEntry Handles[1];
        };

        HandleSummary deep_handles(DWORD roblox_pid)
        {
            HandleSummary out{};
            using fn_t = LONG(NTAPI*)(ULONG, PVOID, ULONG, PULONG);
            HMODULE ntdll = ::GetModuleHandleW(L"ntdll.dll");
            if (!ntdll)
                return out;
            auto query = reinterpret_cast<fn_t>(
                reinterpret_cast<void*>(::GetProcAddress(ntdll, "NtQueryInformationProcess")));
            if (!query)
                return out;

            std::vector<unsigned char> buffer(32u * 1024u * 1024u);
            ULONG ret = 0;
            // SystemExtendedHandleInformation = 64: entrada com ObjectTypeIndex de 8 bits
            // e HandleValue de 16; estavel em x64 desde o Win8.
            LONG status = query(64, buffer.data(),
                static_cast<ULONG>(buffer.size()), &ret);
            if (status < 0)
                return out;

            auto* info = reinterpret_cast<SystemHandleInfo*>(buffer.data());
            const DWORD self = ::GetCurrentProcessId();
            out.ok = true;

            for (ULONG_PTR i = 0; i < info->NumberOfHandles && i < 65536; ++i)
            {
                const SystemHandleEntry& e = info->Handles[i];
                if (e.UniqueProcessId != static_cast<ULONG_PTR>(self))
                    continue;
                ++out.total;

                HANDLE dup = nullptr;
                if (!::DuplicateHandle(::GetCurrentProcess(), reinterpret_cast<HANDLE>(e.HandleValue),
                    ::GetCurrentProcess(), &dup, 0, FALSE, DUPLICATE_SAME_ACCESS))
                    continue;

                const DWORD pid = ::GetProcessId(dup);
                if (pid != 0)
                {
                    ++out.process_handles;
                    if (pid == roblox_pid)
                        ++out.roblox_handles;
                    if (e.GrantedAccess & (PROCESS_VM_WRITE | PROCESS_VM_OPERATION))
                        ++out.vm_write_handles;
                }
                ::CloseHandle(dup);
            }
            out.roblox_pid = roblox_pid;
            return out;
        }

        std::mutex g_mutex;
        std::future<Report> g_future;
        bool g_running = false;
        Report g_report;

        Report build_report(bool deep)
        {
            const ULONGLONG t0 = ::GetTickCount64();
            Report rep{};
            rep.ran = true;
            rep.deep_ran = deep;

            const auto mods = own_modules();
            const RobloxProc rp = find_roblox();

            auto push = [&](Check c) { rep.checks.push_back(std::move(c)); };

            push(check_debugger());
            push(check_window());
            push(check_modules(mods, deep));
            push(check_threads(mods));
            push(check_rwx());
            push(check_drivers());
            push(check_exe(deep));
            push(check_roblox(rp));

            if (deep)
            {
                const HandleSummary hs = deep_handles(rp.pid);
                Check c{ "Handle table", "", Level::ok };
                if (!hs.ok)
                {
                    c.level = Level::warn;
                    c.detail = "NtQueryInformationProcess(SystemExtendedHandleInformation) falhou.";
                }
                else
                {
                    char buf[384];
                    std::snprintf(buf, sizeof(buf),
                        "%u handles no total, %u de processo, %u dominam VM_WRITE/VM_OPERATION, %u apontam pro Roblox.",
                        hs.total, hs.process_handles, hs.vm_write_handles, hs.roblox_handles);
                    c.detail = buf;
                    if (hs.roblox_handles > 1)
                    {
                        c.level = Level::warn;
                        c.detail += " Mais de um handle pro cliente: fechar os extras reduz a superficie.";
                    }
                }
                push(std::move(c));
            }

            int score = 0;
            for (const auto& c : rep.checks)
            {
                if (c.level == Level::bad)  score += 30;
                if (c.level == Level::warn) score += 10;
            }
            rep.score = std::min(100, score);
            rep.verdict = rep.score == 0 ? "LIMPO"
                : (rep.score <= 30 ? "ATENCAO" : "EXPOSTO");
            rep.seconds = static_cast<double>(::GetTickCount64() - t0) / 1000.0;
            rep.stamp = static_cast<double>(::GetTickCount64()) / 1000.0;
            return rep;
        }
    }

    void run(bool deep)
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (g_running)
            return;
        g_running = true;
        g_future = std::async(std::launch::async, [deep]() { return build_report(deep); });
    }

    void tick()
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (!g_running)
            return;
        if (g_future.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready)
            return;
        g_report = g_future.get();
        g_running = false;
    }

    bool busy()
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        return g_running;
    }

    const Report& report()
    {
        return g_report;
    }
}
