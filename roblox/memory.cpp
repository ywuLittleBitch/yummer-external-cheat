#include "memory.hpp"
#include "offsets.hpp"
#include <TlHelp32.h>
#include <algorithm>
#include <cstring>

namespace rbx
{
    namespace
    {
        std::string wide_to_utf8(const wchar_t* wstr)
        {
            if (!wstr || !wstr[0])
                return {};
            const int needed = ::WideCharToMultiByte(CP_UTF8, 0, wstr, -1, nullptr, 0, nullptr, nullptr);
            if (needed <= 1)
                return {};
            std::string out(static_cast<size_t>(needed - 1), '\0');
            ::WideCharToMultiByte(CP_UTF8, 0, wstr, -1, out.data(), needed, nullptr, nullptr);
            return out;
        }

        struct EnumWinCtx
        {
            DWORD pid = 0;
            HWND best = nullptr;
        };

        BOOL CALLBACK enum_windows_cb(HWND hwnd, LPARAM lparam)
        {
            auto* ctx = reinterpret_cast<EnumWinCtx*>(lparam);
            DWORD win_pid = 0;
            ::GetWindowThreadProcessId(hwnd, &win_pid);
            if (win_pid != ctx->pid)
                return TRUE;

            if (!::IsWindowVisible(hwnd))
                return TRUE;

            RECT rc{};
            if (!::GetClientRect(hwnd, &rc))
                return TRUE;
            if ((rc.right - rc.left) < 100 || (rc.bottom - rc.top) < 100)
                return TRUE;

            wchar_t title[128]{};
            ::GetWindowTextW(hwnd, title, 128);
            if (wcsstr(title, L"Roblox") != nullptr)
            {
                ctx->best = hwnd;
                return FALSE;
            }
            if (!ctx->best)
                ctx->best = hwnd;
            return TRUE;
        }
    }

    MemoryManager::~MemoryManager()
    {
        detach();
    }

    bool MemoryManager::find_process(DWORD& out_pid, std::string& out_name) const
    {
        static constexpr const wchar_t* candidates[] = {
            L"RobloxPlayerBeta.exe",
            L"RobloxPlayer.exe",
            L"Windows10Universal.exe"
        };

        HANDLE snap = ::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snap == INVALID_HANDLE_VALUE)
            return false;

        PROCESSENTRY32W entry{};
        entry.dwSize = sizeof(entry);

        bool found = false;
        if (::Process32FirstW(snap, &entry))
        {
            do
            {
                for (const wchar_t* cand : candidates)
                {
                    if (_wcsicmp(entry.szExeFile, cand) == 0)
                    {
                        out_pid = entry.th32ProcessID;
                        out_name = wide_to_utf8(entry.szExeFile);
                        found = true;
                        break;
                    }
                }
                if (found)
                    break;
            } while (::Process32NextW(snap, &entry));
        }

        ::CloseHandle(snap);
        return found;
    }

    uintptr_t MemoryManager::find_module_base(DWORD pid, const std::string& mod_name) const
    {
        HANDLE snap = ::CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
        if (snap == INVALID_HANDLE_VALUE)
            return 0;

        MODULEENTRY32W me{};
        me.dwSize = sizeof(me);
        uintptr_t base = 0;
        if (::Module32FirstW(snap, &me))
        {
            do
            {
                const std::string cur = wide_to_utf8(me.szModule);
                if (_stricmp(cur.c_str(), mod_name.c_str()) == 0)
                {
                    base = reinterpret_cast<uintptr_t>(me.modBaseAddr);
                    break;
                }
                if (base == 0)
                    base = reinterpret_cast<uintptr_t>(me.modBaseAddr);
            } while (::Module32NextW(snap, &me));
        }

        ::CloseHandle(snap);
        return base;
    }

    HWND MemoryManager::find_window_for_pid(DWORD pid) const
    {
        EnumWinCtx ctx{};
        ctx.pid = pid;
        ::EnumWindows(enum_windows_cb, reinterpret_cast<LPARAM>(&ctx));
        return ctx.best;
    }

    bool MemoryManager::attach()
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (handle_)
        {
            DWORD code = 0;
            if (::GetExitCodeProcess(handle_, &code) && code == STILL_ACTIVE)
            {
                if (!roblox_hwnd_ || !::IsWindow(roblox_hwnd_))
                    roblox_hwnd_ = find_window_for_pid(pid_);
                return true;
            }
            ::CloseHandle(handle_);
            handle_ = nullptr;
        }

        pid_ = 0;
        base_address_ = 0;
        roblox_hwnd_ = nullptr;
        readable_ = false;
        writable_ = false;
        process_name_.clear();

        DWORD found_pid = 0;
        std::string found_name;
        if (!find_process(found_pid, found_name))
        {
            status_ = "Waiting for RobloxPlayerBeta.exe";
            return false;
        }

        HANDLE h = ::OpenProcess(PROCESS_VM_READ | PROCESS_VM_WRITE | PROCESS_VM_OPERATION | PROCESS_QUERY_INFORMATION, FALSE, found_pid);
        bool can_w = true;
        if (!h)
        {
            can_w = false;
            h = ::OpenProcess(PROCESS_VM_READ | PROCESS_QUERY_INFORMATION, FALSE, found_pid);
        }

        if (!h)
        {
            const DWORD err = ::GetLastError();
            status_ = "OpenProcess denied (err " + std::to_string(err) + ")";
            return false;
        }

        const uintptr_t base = find_module_base(found_pid, found_name);
        if (!base)
        {
            const DWORD err = ::GetLastError();
            ::CloseHandle(h);
            status_ = "Module enum failed (err " + std::to_string(err) + ")";
            return false;
        }

        handle_ = h;
        pid_ = found_pid;
        process_name_ = found_name;
        base_address_ = base;
        roblox_hwnd_ = find_window_for_pid(found_pid);
        readable_ = true;
        writable_ = can_w;
        status_ = writable_
            ? ("Attached R/W PID " + std::to_string(pid_))
            : ("Attached Read-Only PID " + std::to_string(pid_));
        return true;
    }

    void MemoryManager::detach()
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (handle_)
        {
            ::CloseHandle(handle_);
            handle_ = nullptr;
        }
        pid_ = 0;
        base_address_ = 0;
        roblox_hwnd_ = nullptr;
        readable_ = false;
        writable_ = false;
        process_name_.clear();
        status_ = "Disconnected";
    }

    bool MemoryManager::refresh_process_status()
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!handle_)
            return false;

        DWORD code = 0;
        if (!::GetExitCodeProcess(handle_, &code) || code != STILL_ACTIVE)
        {
            ::CloseHandle(handle_);
            handle_ = nullptr;
            pid_ = 0;
            base_address_ = 0;
            roblox_hwnd_ = nullptr;
            readable_ = false;
            writable_ = false;
            process_name_.clear();
            status_ = "Roblox closed";
            return false;
        }

        if (!roblox_hwnd_ || !::IsWindow(roblox_hwnd_))
            roblox_hwnd_ = find_window_for_pid(pid_);
        return true;
    }

    std::string MemoryManager::status_text() const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return status_;
    }

    std::string MemoryManager::process_path() const
    {
        if (!handle_)
            return {};
        wchar_t buf[MAX_PATH * 2]{};
        DWORD len = static_cast<DWORD>(sizeof(buf) / sizeof(buf[0]));
        if (!::QueryFullProcessImageNameW(handle_, 0, buf, &len) || len == 0)
            return {};
        return wide_to_utf8(buf);
    }

    std::vector<MemoryManager::MemRegion> MemoryManager::readable_regions() const
    {
        std::vector<MemRegion> regions;
        if (!handle_)
            return regions;

        uintptr_t addr = 0;
        MEMORY_BASIC_INFORMATION mbi{};
        while (::VirtualQueryEx(handle_, reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi)) == sizeof(mbi))
        {
            const uintptr_t region_base = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
            const uintptr_t region_size = static_cast<uintptr_t>(mbi.RegionSize);

            if (mbi.State == MEM_COMMIT && region_size > 0 &&
                !(mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)))
            {
                MemRegion region{};
                region.address = region_base;
                region.size = static_cast<size_t>(region_size);
                region.allocation_base = reinterpret_cast<uintptr_t>(mbi.AllocationBase);
                region.protection = mbi.Protect;
                const DWORD prot = mbi.Protect & 0xFF;
                region.writable = prot == PAGE_READWRITE || prot == PAGE_WRITECOPY ||
                                  prot == PAGE_EXECUTE_READWRITE || prot == PAGE_EXECUTE_WRITECOPY;
                regions.push_back(region);
            }

            const uintptr_t next = region_base + region_size;
            if (next <= addr)
                break;
            addr = next;
            if (regions.size() >= 65536)
                break;
        }
        return regions;
    }

    bool MemoryManager::get_roblox_client_rect(RECT& out_rect) const
    {
        if (!roblox_hwnd_ || !::IsWindow(roblox_hwnd_))
            return false;
        RECT client{};
        if (!::GetClientRect(roblox_hwnd_, &client))
            return false;
        POINT tl{ client.left, client.top };
        POINT br{ client.right, client.bottom };
        if (!::ClientToScreen(roblox_hwnd_, &tl) || !::ClientToScreen(roblox_hwnd_, &br))
            return false;
        out_rect = { tl.x, tl.y, br.x, br.y };
        return (out_rect.right - out_rect.left) > 50 && (out_rect.bottom - out_rect.top) > 50;
    }

    bool MemoryManager::is_roblox_foreground() const
    {
        if (!roblox_hwnd_)
            return false;
        return ::GetForegroundWindow() == roblox_hwnd_;
    }

    bool MemoryManager::read_bytes(uintptr_t addr, void* out_buf, size_t size) const
    {
        if (!handle_ || !is_valid_ptr(addr) || !out_buf || size == 0)
            return false;
        SIZE_T bytes_read = 0;
        return ::ReadProcessMemory(handle_, reinterpret_cast<LPCVOID>(addr), out_buf, size, &bytes_read) && bytes_read == size;
    }

    bool MemoryManager::write_bytes(uintptr_t addr, const void* buf, size_t size) const
    {
        if (!handle_ || !writable_ || !is_valid_ptr(addr) || !buf || size == 0)
            return false;
        SIZE_T bytes_written = 0;
        return ::WriteProcessMemory(handle_, reinterpret_cast<LPVOID>(addr), buf, size, &bytes_written) && bytes_written == size;
    }

    std::string MemoryManager::read_rbx_string(uintptr_t str_struct_addr) const
    {
        if (!is_valid_ptr(str_struct_addr))
            return {};

        const size_t len_offset = g_offsets.Misc_StringLength ? g_offsets.Misc_StringLength : 16;
        uint64_t len = 0;
        if (!try_read<uint64_t>(str_struct_addr + len_offset, len))
            return {};

        if (len == 0 || len > 256)
            return {};

        std::string buf(static_cast<size_t>(len), '\0');
        if (len < 16)
        {
            if (!read_bytes(str_struct_addr, buf.data(), static_cast<size_t>(len)))
                return {};
        }
        else
        {
            const uintptr_t heap_ptr = read<uintptr_t>(str_struct_addr);
            if (!is_valid_ptr(heap_ptr))
                return {};
            if (!read_bytes(heap_ptr, buf.data(), static_cast<size_t>(len)))
                return {};
        }

        const size_t nul = buf.find('\0');
        if (nul != std::string::npos)
            buf.resize(nul);
        return buf;
    }

    std::string MemoryManager::read_direct_string(uintptr_t ptr, size_t max_len) const
    {
        if (!is_valid_ptr(ptr) || max_len == 0)
            return {};
        std::string buf(max_len, '\0');
        SIZE_T bytes_read = 0;
        if (!::ReadProcessMemory(handle_, reinterpret_cast<LPCVOID>(ptr), buf.data(), max_len, &bytes_read) || bytes_read == 0)
            return {};
        buf.resize(static_cast<size_t>(bytes_read));
        const size_t nul = buf.find('\0');
        if (nul != std::string::npos)
            buf.resize(nul);
        return buf;
    }
}
