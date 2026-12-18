#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <cstdint>
#include <string>
#include <vector>
#include <mutex>

namespace rbx
{
    class MemoryManager
    {
    public:
        struct MemRegion
        {
            uintptr_t address = 0;
            size_t size = 0;
            uintptr_t allocation_base = 0;
            DWORD protection = 0;
            bool writable = false;
        };

        ~MemoryManager();

        bool attach();
        void detach();
        bool refresh_process_status();

        bool is_attached() const { return handle_ != nullptr; }
        bool can_read() const { return readable_; }
        bool can_write() const { return writable_; }
        DWORD pid() const { return pid_; }
        uintptr_t base_address() const { return base_address_; }
        HWND roblox_hwnd() const { return roblox_hwnd_; }
        std::string process_name() const { return process_name_; }
        std::string process_path() const;
        std::string status_text() const;

        // Snapshot of committed, readable memory regions (for signature / heuristic scans).
        std::vector<MemRegion> readable_regions() const;

        bool get_roblox_client_rect(RECT& out_rect) const;
        bool is_roblox_foreground() const;

        static bool is_valid_ptr(uintptr_t addr)
        {
            return addr > 0x10000ULL && addr < 0x00007FFFFFFFFFFFULL;
        }

        bool read_bytes(uintptr_t addr, void* out_buf, size_t size) const;
        bool write_bytes(uintptr_t addr, const void* buf, size_t size) const;

        template <typename T>
        T read(uintptr_t addr) const
        {
            T val{};
            if (is_valid_ptr(addr))
                read_bytes(addr, &val, sizeof(T));
            return val;
        }

        template <typename T>
        bool try_read(uintptr_t addr, T& out_val) const
        {
            if (!is_valid_ptr(addr))
                return false;
            return read_bytes(addr, &out_val, sizeof(T));
        }

        template <typename T>
        bool write(uintptr_t addr, const T& val) const
        {
            if (!is_valid_ptr(addr) || !writable_)
                return false;
            return write_bytes(addr, &val, sizeof(T));
        }

        std::string read_rbx_string(uintptr_t str_struct_addr) const;
        std::string read_direct_string(uintptr_t ptr, size_t max_len = 128) const;

    private:
        bool find_process(DWORD& out_pid, std::string& out_name) const;
        uintptr_t find_module_base(DWORD pid, const std::string& mod_name) const;
        HWND find_window_for_pid(DWORD pid) const;

        HANDLE handle_ = nullptr;
        DWORD pid_ = 0;
        uintptr_t base_address_ = 0;
        HWND roblox_hwnd_ = nullptr;
        std::string process_name_;
        bool readable_ = false;
        bool writable_ = false;
        std::string status_ = "Disconnected (waiting for RobloxPlayerBeta.exe)";
        mutable std::mutex mutex_;
    };

    inline MemoryManager g_memory;
}
