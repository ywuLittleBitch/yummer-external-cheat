#include "dumper.hpp"
#include "memory.hpp"
#include "offsets.hpp"
#include "sdk.hpp"

#include <Windows.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <deque>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#pragma comment(lib, "version.lib")

namespace rbx
{
    namespace
    {
        // Region / scan ceilings keep a corrupted length from turning the dump into a hang.
        constexpr size_t kMaxRegionRead = 128ull * 1024 * 1024;
        constexpr size_t kMaxModuleRead = 64ull * 1024 * 1024;

        constexpr size_t kMaxInstances = 20000;
        constexpr size_t kMaxPropertiesPerClass = 4096;

        // Reflection metadata layout, verified live against RobloxPlayerBeta (Dec 2026):
        // ClassDescriptor: +0x08 class name string, +0x40 property vector {begin,count,cap}
        // made of 0x10-byte {MemberDescriptor*, tag} entries, +0x1B8 superclass descriptor.
        // MemberDescriptor: +0x08 member name string.
        // These describe the reflection tables, not instance fields; instance member
        // offsets are not exposed here (no offset field exists in MemberDescriptor).
        constexpr uintptr_t kDescriptorPropertyVector = 0x40;
        constexpr uintptr_t kDescriptorSuperclass = 0x1B8;
        constexpr uintptr_t kDescriptorInstanceSize = 0x18; // high 32 bits
        constexpr size_t kMemberEntryStride = 0x10;
        constexpr uintptr_t kMemberName = 0x08;
        constexpr size_t kMaxInheritanceDepth = 32;
        constexpr size_t kMaxAnchorScan = 0x20000;
        constexpr size_t kMaxAnchorSeeds = 64;

        OffsetDumpResult g_last{};

        bool is_printable_name(const std::string& s)
        {
            if (s.empty() || s.size() > 64)
                return false;
            for (char c : s)
            {
                const unsigned char u = static_cast<unsigned char>(c);
                if (u < 0x20 || u > 0x7E)
                    return false;
            }
            return true;
        }

        std::string stamp_now()
        {
            const std::time_t t = std::time(nullptr);
            std::tm tm{};
            localtime_s(&tm, &t);
            char buf[32];
            std::snprintf(buf, sizeof(buf), "%02d:%02d %02d/%02d/%04d",
                tm.tm_hour, tm.tm_min, tm.tm_mday, tm.tm_mon + 1, tm.tm_year + 1900);
            return buf;
        }

        std::string exe_file_version()
        {
            const std::string path = g_memory.process_path();
            if (path.empty())
                return {};

            const int wide_len = ::MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, nullptr, 0);
            std::wstring wide(wide_len > 0 ? static_cast<size_t>(wide_len) : 0, L'\0');
            if (wide_len <= 1)
                return {};
            ::MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, wide.data(), wide_len);

            DWORD dummy = 0;
            const DWORD size = ::GetFileVersionInfoSizeW(wide.c_str(), &dummy);
            if (!size)
                return {};
            std::vector<BYTE> info(size);
            if (!::GetFileVersionInfoW(wide.c_str(), 0, size, info.data()))
                return {};
            VS_FIXEDFILEINFO* fixed = nullptr;
            UINT fixed_len = 0;
            if (!::VerQueryValueW(info.data(), L"\\", reinterpret_cast<void**>(&fixed), &fixed_len) ||
                !fixed || fixed_len < sizeof(VS_FIXEDFILEINFO))
                return {};
            char out[64];
            std::snprintf(out, sizeof(out), "%u.%u.%u.%u",
                HIWORD(fixed->dwFileVersionMS), LOWORD(fixed->dwFileVersionMS),
                HIWORD(fixed->dwFileVersionLS), LOWORD(fixed->dwFileVersionLS));
            return out;
        }

        // A world-to-screen matrix has a unit forward row (m[12..14]), a projection
        // scale consistent with the viewport aspect (m[0] * aspect == m[5]), a real
        // translation term (m[15]) and sane right/up rows. Arbitrary float blobs
        // (UI colours, scratch buffers) fail the aspect relation.
        float matrix_score(const float* m, float aspect)
        {
            for (int i = 0; i < 16; ++i)
            {
                if (!std::isfinite(m[i]) || std::fabs(m[i]) > 1e6f)
                    return 0.f;
            }
            const float n0 = std::sqrt(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]);
            const float n1 = std::sqrt(m[4] * m[4] + m[5] * m[5] + m[6] * m[6]);
            const float n3 = std::sqrt(m[12] * m[12] + m[13] * m[13] + m[14] * m[14]);
            if (n3 < 0.9f || n3 > 1.1f)
                return 0.f;
            if (n0 < 0.05f || n0 > 100.f || n1 < 0.05f || n1 > 100.f)
                return 0.f;
            if (std::fabs(m[15]) < 1e-3f || std::fabs(m[15]) > 1e7f)
                return 0.f;
            // Projection scale lives in the row norms: n0 = sy / aspect, n1 = sy.
            if (n1 < 0.2f || n1 > 20.f)
                return 0.f;
            const float ratio = n0 * aspect;
            if (ratio < n1 * 0.6f || ratio > n1 * 1.6f)
                return 0.f;

            int nonzero = 0;
            for (int i = 0; i < 16; ++i)
                if (std::fabs(m[i]) > 1e-6f)
                    ++nonzero;
            if (nonzero < 8)
                return 0.f;

            // The projection's z row must point the same way as the w row (forward).
            const float n2 = std::sqrt(m[8] * m[8] + m[9] * m[9] + m[10] * m[10]);
            if (n2 < 0.1f || n2 > 4.f)
                return 0.f;
            const float dot = m[8] * m[12] + m[9] * m[13] + m[10] * m[14];
            if (dot <= 0.f)
                return 0.f;
            const float cx = m[9] * m[14] - m[10] * m[13];
            const float cy = m[10] * m[12] - m[8] * m[14];
            const float cz = m[8] * m[13] - m[9] * m[12];
            const float cross_len = std::sqrt(cx * cx + cy * cy + cz * cz);
            if (cross_len > 0.05f * n2)
                return 0.f;

            float score = 1.f;
            if (std::fabs(n3 - 1.f) < 1e-3f)
                score += 0.1f;
            if (m[15] < 0.f)
                score += 0.05f;
            return score;
        }

        // The true view matrix's forward row equals the camera's look vector, which is
        // stored somewhere in the Camera object. Decoys fail this cross-object check.
        bool camera_matches_forward(uintptr_t camera, const float* m)
        {
            if (!MemoryManager::is_valid_ptr(camera))
                return true; // no camera available: do not filter
            Vec3 forward{ m[12], m[13], m[14] };
            const float len = forward.length();
            if (len < 1e-3f)
                return false;
            forward = forward / len;

            std::vector<uint8_t> raw(0x2000);
            size_t bytes = raw.size();
            if (!g_memory.read_bytes(camera, raw.data(), bytes))
            {
                bytes = 0x1000;
                if (!g_memory.read_bytes(camera, raw.data(), bytes))
                    return true;
            }

            for (size_t off = 0; off + 12 <= bytes; off += 4)
            {
                float x = 0.f, y = 0.f, z = 0.f;
                std::memcpy(&x, raw.data() + off, 4);
                std::memcpy(&y, raw.data() + off + 4, 4);
                std::memcpy(&z, raw.data() + off + 8, 4);
                const float dx = x - forward.x, dy = y - forward.y, dz = z - forward.z;
                if (dx * dx + dy * dy + dz * dz < 1e-4f)
                    return true;
                const float ex = x + forward.x, ey = y + forward.y, ez = z + forward.z;
                if (ex * ex + ey * ey + ez * ez < 1e-4f)
                    return true;
            }
            return false;
        }

        // A candidate matrix must project some of the scene's real part positions into
        // the viewport; decoys rarely do.
        bool projects_parts(const float* m, float width, float height, const std::vector<Vec3>& parts)
        {
            if (parts.size() < 3)
                return true;
            Mat4 matrix;
            std::memcpy(matrix.m, m, sizeof(matrix.m));
            int on_screen = 0;
            for (const Vec3& position : parts)
            {
                Vec2 out{};
                if (!world_to_screen(position, matrix, width, height, out))
                    continue;
                if (out.x >= 0.f && out.x <= width && out.y >= 0.f && out.y <= height)
                    ++on_screen;
            }
            return on_screen * 4 >= static_cast<int>(parts.size()); // at least 25%
        }

        // Repoints a pointer-valued member when exactly one of several known targets
        // appears exactly once inside the owner (e.g. Player -> its character model).
        void apply_anchor_multi(OffsetDumpResult& result, const char* key, uintptr_t owner,
                                const std::vector<uintptr_t>& targets, uintptr_t current_offset,
                                size_t max_bytes)
        {
            if (!MemoryManager::is_valid_ptr(owner) || targets.empty())
                return;
            std::vector<uint8_t> raw(max_bytes);
            if (!g_memory.read_bytes(owner, raw.data(), raw.size()))
                return;

            uintptr_t found_target = 0;
            uintptr_t found_offset = 0;
            int found_count = 0;
            for (size_t i = 0; i + sizeof(uintptr_t) <= raw.size(); i += sizeof(uintptr_t))
            {
                uintptr_t value = 0;
                std::memcpy(&value, raw.data() + i, sizeof(value));
                if (value == 0)
                    continue;
                bool is_target = false;
                for (uintptr_t target : targets)
                    if (value == target) { is_target = true; break; }
                if (!is_target)
                    continue;
                if (found_target == 0)
                {
                    found_target = value;
                    found_offset = i;
                }
                else if (found_target != value)
                {
                    return; // two different candidate objects: ambiguous
                }
                ++found_count;
            }
            if (found_target == 0)
                return;
            if (found_count > 1)
            {
                ++result.ambiguous_anchors;
                return;
            }
            if (current_offset == found_offset)
                return;
            if (g_offsets.set_by_key(key, found_offset))
                ++result.anchor_updates;
        }

        // Finds Camera.CFrame: an orthonormal 12-float block (basis + eye) whose basis
        // projects real part positions into the viewport.
        uintptr_t find_camera_cframe(uintptr_t camera, const std::vector<Vec3>& parts)
        {
            if (!MemoryManager::is_valid_ptr(camera) || parts.size() < 3)
                return 0;

            const float fov_raw = g_memory.read<float>(camera + g_offsets.Camera_FieldOfView);
            const float fov_deg = (fov_raw > 0.05f && fov_raw < 3.2f) ? fov_raw * 180.f / 3.14159265f
                                : (fov_raw >= 10.f && fov_raw <= 160.f ? fov_raw : 70.f);

            float width = static_cast<float>(::GetSystemMetrics(SM_CXSCREEN));
            float height = static_cast<float>(::GetSystemMetrics(SM_CYSCREEN));
            RECT rc{};
            if (g_memory.get_roblox_client_rect(rc) && (rc.right - rc.left) > 50 && (rc.bottom - rc.top) > 50)
            {
                width = static_cast<float>(rc.right - rc.left);
                height = static_cast<float>(rc.bottom - rc.top);
            }
            if (width <= 10.f || height <= 10.f)
                return 0;

            std::vector<uint8_t> raw(0x2000);
            if (!g_memory.read_bytes(camera, raw.data(), raw.size()))
                return 0;

            uintptr_t best_offset = 0;
            int best_count = 0;
            for (size_t off = 0; off + 48 <= raw.size(); off += 4)
            {
                float cf[12];
                std::memcpy(cf, raw.data() + off, sizeof(cf));
                const Vec3 right{ cf[0], cf[3], cf[6] };
                const Vec3 up{ cf[1], cf[4], cf[7] };
                const Vec3 forward{ -cf[2], -cf[5], -cf[8] };
                const Vec3 eye{ cf[9], cf[10], cf[11] };
                if (std::fabs(right.length() - 1.f) > 0.02f || std::fabs(up.length() - 1.f) > 0.02f ||
                    std::fabs(forward.length() - 1.f) > 0.02f)
                    continue;
                if (std::fabs(right.dot(up)) > 0.02f || std::fabs(right.dot(forward)) > 0.02f ||
                    std::fabs(up.dot(forward)) > 0.02f)
                    continue;
                if (std::fabs(eye.x) > 1e5f || std::fabs(eye.y) > 1e5f || std::fabs(eye.z) > 1e5f)
                    continue;

                const Mat4 matrix = build_view_projection(right, up, forward, eye, fov_deg, width / height);
                int on_screen = 0;
                for (const Vec3& position : parts)
                {
                    Vec2 out{};
                    if (!world_to_screen(position, matrix, width, height, out))
                        continue;
                    if (out.x >= 0.f && out.x <= width && out.y >= 0.f && out.y <= height)
                        ++on_screen;
                }
                if (on_screen > best_count)
                {
                    best_count = on_screen;
                    best_offset = off;
                }
            }
            if (best_count * 2 < static_cast<int>(parts.size())) // at least half must land on screen
                return 0;
            return best_offset;
        }

        struct VisualEngineFix
        {
            bool found = false;
            uintptr_t base_value = 0;
            uintptr_t global_rva = 0;
            uintptr_t view_matrix = 0;
            uintptr_t dimensions = 0;
            uintptr_t fake_data_model = 0;
        };

        // The VisualEngine global and every field inside it are located by content, not
        // by remembered offsets: the viewport size names the object, a perspective
        // matrix signs it, and the FakeDataModel pointer confirms it. A reachable module
        // pointer inside that object becomes the new base, so the SDK only needs offsets
        // relative to whatever base the global holds.
        VisualEngineFix find_visual_engine_fields(uintptr_t fake_data_model, uintptr_t camera,
                                                  const std::vector<Vec3>& part_positions)
        {
            VisualEngineFix fix{};
            const uintptr_t base = g_memory.base_address();
            if (!base || !MemoryManager::is_valid_ptr(fake_data_model))
                return fix;

            float width = 0.f;
            float height = 0.f;
            RECT rc{};
            if (g_memory.get_roblox_client_rect(rc) && (rc.right - rc.left) > 50 && (rc.bottom - rc.top) > 50)
            {
                width = static_cast<float>(rc.right - rc.left);
                height = static_cast<float>(rc.bottom - rc.top);
            }
            else
            {
                width = static_cast<float>(::GetSystemMetrics(SM_CXSCREEN));
                height = static_cast<float>(::GetSystemMetrics(SM_CYSCREEN));
            }
            if (width <= 10.f || height <= 10.f)
                return fix;

            uint8_t needle[8];
            std::memcpy(needle, &width, 4);
            std::memcpy(needle + 4, &height, 4);

            struct Candidate
            {
                uintptr_t matrix = 0;
                uintptr_t dims = 0;
                uintptr_t fake = 0;
                float score = 0.f;
            };
            std::vector<Candidate> candidates;
            std::unordered_set<uintptr_t> seen_matrices;
            constexpr size_t kScanChunk = 1 << 20;
            constexpr size_t kScanLimit = 1ull << 30;
            constexpr size_t kWindow = 0x4000;

            size_t scanned = 0;
            int dims_hits = 0;
            std::vector<uint8_t> chunk(kScanChunk);
            for (const auto& region : g_memory.readable_regions())
            {
                if (!region.writable || region.size < 0x1000 || region.size > kMaxRegionRead)
                    continue;
                scanned += region.size;
                if (scanned > kScanLimit)
                    break;

                for (size_t pos = 0; pos < region.size; pos += kScanChunk)
                {
                    const size_t to_read = std::min(kScanChunk, region.size - pos);
                    if (!g_memory.read_bytes(region.address + pos, chunk.data(), to_read))
                        break;

                    for (size_t i = 0; i + sizeof(needle) <= to_read; i += 4)
                    {
                        if (std::memcmp(chunk.data() + i, needle, sizeof(needle)) != 0)
                            continue;
                        const uintptr_t dims = region.address + pos + i;
                        if (++dims_hits > 4096)
                            break;

                        const uintptr_t region_end = region.address + region.size;
                        const uintptr_t window_lo = dims > kWindow && dims - kWindow > region.address ? dims - kWindow : region.address;
                        const uintptr_t window_hi = std::min(region_end, dims + kWindow);
                        if (window_hi <= window_lo)
                            continue;

                        std::vector<uint8_t> window(static_cast<size_t>(window_hi - window_lo));
                        if (!g_memory.read_bytes(window_lo, window.data(), window.size()))
                            continue;

                        float best = 0.f;
                        uintptr_t best_off = 0;
                        for (size_t off = 0; off + 64 <= window.size(); off += 8)
                        {
                            float m[16];
                            std::memcpy(m, window.data() + off, 64);
                            const float score = matrix_score(m, width / height);
                            if (score > best)
                            {
                                best = score;
                                best_off = off;
                            }
                        }
                        if (best <= 0.f)
                            continue;

                        const uintptr_t matrix = window_lo + best_off;
                        float best_matrix[16];
                        std::memcpy(best_matrix, window.data() + best_off, sizeof(best_matrix));
                        if (!camera_matches_forward(camera, best_matrix))
                            continue;
                        if (!projects_parts(best_matrix, width, height, part_positions))
                            continue;
                        if (!seen_matrices.insert(matrix).second)
                            continue;

                        // FakeDataModel pointer near the matrix confirms it is the same object.
                        // Page-wise reads survive region edges; the window is wide enough for
                        // a restructured object.
                        uintptr_t fake = 0;
                        const uintptr_t fake_lo = matrix > 0x10000 ? matrix - 0x10000 : 0;
                        const uintptr_t fake_hi = matrix + 0x10000;
                        std::vector<uint8_t> page(0x1000);
                        for (uintptr_t addr = fake_lo; addr < fake_hi && !fake; addr += page.size())
                        {
                            if (!g_memory.read_bytes(addr, page.data(), page.size()))
                                continue;
                            for (size_t off = 0; off + sizeof(uintptr_t) <= page.size(); off += sizeof(uintptr_t))
                            {
                                uintptr_t value = 0;
                                std::memcpy(&value, page.data() + off, sizeof(value));
                                if (value == fake_data_model)
                                {
                                    fake = addr + off;
                                    break;
                                }
                            }
                        }
                        candidates.push_back({ matrix, dims, fake, best });
                    }
                }
            }
            if (candidates.empty())
                return fix;

            // Scratch buffers get rewritten every frame; keep only candidates that
            // still look like a matrix on a second read.
            ::Sleep(30);
            std::vector<Candidate> stable;
            for (const Candidate& candidate : candidates)
            {
                uint8_t raw[64];
                float m[16];
                if (!g_memory.read_bytes(candidate.matrix, raw, sizeof(raw)))
                    continue;
                std::memcpy(m, raw, sizeof(m));
                if (matrix_score(m, width / height) > 0.f)
                    stable.push_back(candidate);
            }
            if (stable.empty())
                return fix;

            const Candidate* chosen = nullptr;
            for (const Candidate& candidate : stable)
            {
                if (candidate.fake == 0)
                    continue;
                if (!chosen || candidate.score > chosen->score)
                    chosen = &candidate;
            }
            if (!chosen)
            {
                for (const Candidate& candidate : stable)
                {
                    if (!chosen || candidate.score > chosen->score)
                        chosen = &candidate;
                }
            }

            const uintptr_t lowest_field = chosen->fake != 0 && chosen->fake < chosen->dims ? chosen->fake : chosen->dims;

            uintptr_t matrix_region_lo = 0;
            uintptr_t matrix_region_hi = 0;
            for (const auto& region : g_memory.readable_regions())
            {
                if (chosen->matrix >= region.address && chosen->matrix < region.address + region.size)
                {
                    matrix_region_lo = region.address;
                    matrix_region_hi = region.address + region.size;
                    break;
                }
            }

            uintptr_t best_base = 0;
            uintptr_t best_slot = 0;
            uintptr_t best_base_in_region = 0;
            uintptr_t best_slot_in_region = 0;
            for (const auto& region : g_memory.readable_regions())
            {
                if (!region.writable || region.allocation_base != base)
                    continue;
                if (region.size == 0 || region.size > kMaxModuleRead)
                    continue;
                std::vector<uint8_t> buf(region.size);
                if (!g_memory.read_bytes(region.address, buf.data(), buf.size()))
                    continue;
                for (size_t i = 0; i + sizeof(uintptr_t) <= buf.size(); i += sizeof(uintptr_t))
                {
                    uintptr_t value = 0;
                    std::memcpy(&value, buf.data() + i, sizeof(value));
                    if (value > lowest_field)
                        continue;
                    if (value > best_base)
                    {
                        best_base = value;
                        best_slot = region.address + i;
                    }
                    if (matrix_region_lo != 0 && value >= matrix_region_lo && value < matrix_region_hi &&
                        value > best_base_in_region)
                    {
                        best_base_in_region = value;
                        best_slot_in_region = region.address + i;
                    }
                }
            }
            if (best_base_in_region)
            {
                best_base = best_base_in_region;
                best_slot = best_slot_in_region;
            }
            if (!best_base)
                return fix;

            fix.found = true;
            fix.base_value = best_base;
            fix.global_rva = best_slot - base;
            fix.view_matrix = chosen->matrix - best_base;
            fix.dimensions = chosen->dims - best_base;
            fix.fake_data_model = chosen->fake != 0 ? chosen->fake - best_base : 0;
            return fix;
        }

        // Finds the FakeDataModel global by value-of-target validation: the pointer must
        // lead to a FakeDataModel whose RealDataModel is an Instance of class "DataModel".
        uintptr_t find_fake_datamodel(uintptr_t& out_global)
        {
            out_global = 0;
            const uintptr_t base = g_memory.base_address();
            const uintptr_t real_offset = g_offsets.FakeDataModel_RealDataModel;
            if (!base || real_offset == 0)
                return 0;

            size_t validations = 0;
            for (const auto& region : g_memory.readable_regions())
            {
                if (!region.writable || region.allocation_base != base)
                    continue;
                if (region.size == 0 || region.size > kMaxModuleRead)
                    continue;

                std::vector<uint8_t> buf(region.size);
                if (!g_memory.read_bytes(region.address, buf.data(), buf.size()))
                    continue;

                for (size_t i = 0; i + sizeof(uintptr_t) <= buf.size(); i += sizeof(uintptr_t))
                {
                    uintptr_t candidate = 0;
                    std::memcpy(&candidate, buf.data() + i, sizeof(candidate));
                    if (!MemoryManager::is_valid_ptr(candidate))
                        continue;
                    if (++validations > 2000000)
                        return 0;

                    const uintptr_t data_model = g_memory.read<uintptr_t>(candidate + real_offset);
                    if (!MemoryManager::is_valid_ptr(data_model))
                        continue;
                    if (g_sdk.get_instance_class(data_model) != "DataModel")
                        continue;

                    out_global = region.address + i;
                    return candidate;
                }
            }
            return 0;
        }

        std::vector<std::string> read_own_properties(uintptr_t descriptor)
        {
            std::vector<std::string> names;
            const uintptr_t begin = g_memory.read<uintptr_t>(descriptor + kDescriptorPropertyVector);
            const uintptr_t count = g_memory.read<uintptr_t>(descriptor + kDescriptorPropertyVector + sizeof(uintptr_t));
            if (!MemoryManager::is_valid_ptr(begin) || count == 0 || count > kMaxPropertiesPerClass)
                return names;

            const size_t bytes = static_cast<size_t>(count) * kMemberEntryStride;
            std::vector<uint8_t> raw(bytes);
            if (!g_memory.read_bytes(begin, raw.data(), raw.size()))
                return names;

            names.reserve(static_cast<size_t>(count));
            for (size_t i = 0; i < count; ++i)
            {
                uintptr_t member = 0;
                std::memcpy(&member, raw.data() + i * kMemberEntryStride, sizeof(member));
                if (!MemoryManager::is_valid_ptr(member))
                    continue;
                const uintptr_t name_struct = g_memory.read<uintptr_t>(member + kMemberName);
                const std::string name = g_memory.read_rbx_string(name_struct);
                if (is_printable_name(name))
                    names.push_back(name);
            }
            return names;
        }

        size_t instance_size(uintptr_t instance)
        {
            const uintptr_t descriptor = g_memory.read<uintptr_t>(instance + g_offsets.Instance_ClassDescriptor);
            if (!MemoryManager::is_valid_ptr(descriptor))
                return 0x2000;
            const uint64_t packed = g_memory.read<uint64_t>(descriptor + kDescriptorInstanceSize);
            const uint32_t size = static_cast<uint32_t>(packed >> 32);
            if (size < 0x100 || size > kMaxAnchorScan)
                return 0x2000;
            return size;
        }

        struct PointerHit
        {
            uintptr_t offset = 0;
            int matches = 0;
        };

        // Finds every 8-byte slot holding `target` inside the first `max_bytes` of `object`.
        PointerHit find_pointer_offset(uintptr_t object, uintptr_t target, size_t max_bytes)
        {
            PointerHit hit{};
            constexpr size_t kRead = 0x1000;
            std::vector<uint8_t> buf(kRead);
            for (size_t pos = 0; pos < max_bytes; pos += kRead)
            {
                const size_t to_read = std::min(kRead, max_bytes - pos);
                if (!g_memory.read_bytes(object + pos, buf.data(), to_read))
                    break;
                for (size_t i = 0; i + sizeof(uintptr_t) <= to_read; i += sizeof(uintptr_t))
                {
                    uintptr_t value = 0;
                    std::memcpy(&value, buf.data() + i, sizeof(value));
                    if (value != target)
                        continue;
                    ++hit.matches;
                    if (hit.offset == 0)
                        hit.offset = pos + i;
                }
            }
            return hit;
        }

        // Repoints a pointer-valued member by finding the known target inside its owner.
        // Only a single unambiguous slot is accepted; anything else leaves the table alone.
        void apply_anchor(OffsetDumpResult& result, const char* key, uintptr_t owner,
                          uintptr_t target, uintptr_t current_offset, size_t max_bytes)
        {
            if (!MemoryManager::is_valid_ptr(owner) || !MemoryManager::is_valid_ptr(target))
                return;
            if (current_offset != 0 && g_memory.read<uintptr_t>(owner + current_offset) == target)
                return;

            const PointerHit hit = find_pointer_offset(owner, target, max_bytes);
            if (hit.matches == 0)
                return;
            if (hit.matches > 1)
            {
                ++result.ambiguous_anchors;
                return;
            }
            if (g_offsets.set_by_key(key, hit.offset))
                ++result.anchor_updates;
        }

        // Derives Camera.FieldOfView (radians) from the verified ViewMatrix vertical scale sy.
        uintptr_t find_camera_fov(uintptr_t camera, const Mat4& vm)
        {
            if (!MemoryManager::is_valid_ptr(camera))
                return 0;
            const float sy = std::sqrt(vm.m[4] * vm.m[4] + vm.m[5] * vm.m[5] + vm.m[6] * vm.m[6]);
            if (sy < 0.2f || sy > 20.f)
                return 0;
            const float target_rad = 2.f * std::atan(1.f / sy);
            if (target_rad < 0.1f || target_rad > 3.0f)
                return 0;

            const size_t scan_bytes = std::min<size_t>(instance_size(camera), 0x1000);
            std::vector<uint8_t> raw(scan_bytes);
            if (!g_memory.read_bytes(camera, raw.data(), raw.size()))
                return 0;

            uintptr_t hit = 0;
            int matches = 0;
            for (size_t off = 0x80; off + 4 <= raw.size(); off += 4)
            {
                float v = 0.f;
                std::memcpy(&v, raw.data() + off, sizeof(v));
                if (std::isfinite(v) && std::fabs(v - target_rad) < 0.002f)
                {
                    hit = off;
                    ++matches;
                }
            }
            return matches == 1 ? hit : 0;
        }
    }

    OffsetDumpResult dump_offsets_from_memory(bool persist_to_file)
    {
        OffsetDumpResult result{};

        if (!g_memory.is_attached() && !g_memory.attach())
        {
            result.status = "Roblox not attached: " + g_memory.status_text();
            g_last = result;
            return result;
        }

        const uintptr_t base = g_memory.base_address();
        if (!base)
        {
            result.status = "Module base unavailable";
            g_last = result;
            return result;
        }

        uintptr_t fake_global = 0;
        const uintptr_t fake_data_model = find_fake_datamodel(fake_global);

        uintptr_t data_model = 0;
        if (fake_data_model)
            data_model = g_memory.read<uintptr_t>(fake_data_model + g_offsets.FakeDataModel_RealDataModel);
        result.data_model = data_model;
        result.data_model_found = MemoryManager::is_valid_ptr(data_model) &&
                                  g_sdk.get_instance_class(data_model) == "DataModel";

        const bool fake_global_stale = fake_global &&
            (g_offsets.FakeDataModel_Pointer == 0 ||
             g_memory.read<uintptr_t>(base + g_offsets.FakeDataModel_Pointer) != fake_data_model);
        if (fake_global_stale)
        {
            g_offsets.set_by_key("FakeDataModel.Pointer", fake_global - base);
            ++result.keys_updated;
        }

        size_t keys_checked = 0;
        size_t keys_found = 0;
        uintptr_t camera_instance = 0;
        std::vector<Vec3> part_positions;

        if (result.data_model_found)
        {
            std::unordered_map<uintptr_t, std::string> descriptors;
            std::deque<uintptr_t> queue;
            std::unordered_set<uintptr_t> visited;
            queue.push_back(data_model);

            uintptr_t workspace_instance = 0;
            std::vector<uintptr_t> player_instances;
            std::vector<uintptr_t> humanoid_instances;
            std::vector<uintptr_t> model_instances;
            std::vector<std::pair<uintptr_t, uintptr_t>> part_primitives;

            while (!queue.empty() && visited.size() < kMaxInstances)
            {
                const uintptr_t instance = queue.front();
                queue.pop_front();
                if (!instance || !visited.insert(instance).second)
                    continue;

                std::string class_name;
                const uintptr_t descriptor = g_memory.read<uintptr_t>(instance + g_offsets.Instance_ClassDescriptor);
                if (MemoryManager::is_valid_ptr(descriptor))
                {
                    auto cached = descriptors.find(descriptor);
                    if (cached != descriptors.end())
                    {
                        class_name = cached->second;
                    }
                    else
                    {
                        const uintptr_t name_ptr = g_memory.read<uintptr_t>(descriptor + g_offsets.Instance_ClassName);
                        class_name = g_memory.read_rbx_string(name_ptr);
                        if (is_printable_name(class_name))
                            descriptors.emplace(descriptor, class_name);
                        else
                            class_name.clear();
                    }
                }

                if (class_name == "Workspace" && workspace_instance == 0)
                    workspace_instance = instance;
                else if (class_name == "Camera" && camera_instance == 0)
                    camera_instance = instance;
                else if (class_name == "Player" && player_instances.size() < kMaxAnchorSeeds)
                    player_instances.push_back(instance);
                else if (class_name == "Humanoid" && humanoid_instances.size() < kMaxAnchorSeeds)
                    humanoid_instances.push_back(instance);
                else if (class_name == "Model" && model_instances.size() < 256)
                    model_instances.push_back(instance);
                else if ((class_name == "Part" || class_name == "MeshPart") && part_primitives.size() < kMaxAnchorSeeds)
                {
                    const uintptr_t primitive = g_memory.read<uintptr_t>(instance + g_offsets.BasePart_Primitive);
                    if (MemoryManager::is_valid_ptr(primitive))
                    {
                        part_primitives.emplace_back(instance, primitive);
                        if (part_positions.size() < 128)
                            part_positions.push_back(g_memory.read<Vec3>(primitive + g_offsets.Primitive_Position));
                    }
                }

                for (uintptr_t child : g_sdk.get_children(instance))
                {
                    if (visited.find(child) == visited.end())
                        queue.push_back(child);
                }
            }

            result.classes_seen = static_cast<int>(descriptors.size());

            // class -> every property name reachable through its inheritance chain
            std::unordered_map<std::string, std::unordered_set<std::string>> class_properties;
            std::unordered_map<uintptr_t, std::vector<std::string>> own_cache;
            std::unordered_map<uintptr_t, uintptr_t> super_cache;

            for (const auto& [descriptor, class_name] : descriptors)
            {
                std::unordered_set<std::string> merged;
                uintptr_t current = descriptor;
                for (size_t depth = 0; depth < kMaxInheritanceDepth && MemoryManager::is_valid_ptr(current); ++depth)
                {
                    auto own = own_cache.find(current);
                    if (own == own_cache.end())
                        own = own_cache.emplace(current, read_own_properties(current)).first;
                    merged.insert(own->second.begin(), own->second.end());

                    auto super = super_cache.find(current);
                    if (super == super_cache.end())
                        super = super_cache.emplace(current, g_memory.read<uintptr_t>(current + kDescriptorSuperclass)).first;
                    if (super->second == current)
                        break;
                    current = super->second;
                }
                class_properties[class_name] = std::move(merged);
            }

            for (const std::string& key : g_offsets.key_names())
            {
                const size_t dot = key.find('.');
                if (dot == std::string::npos)
                    continue;
                const std::string class_name = key.substr(0, dot);
                const std::string property_name = key.substr(dot + 1);
                auto it = class_properties.find(class_name);
                if (it == class_properties.end())
                    continue; // not an Instance class (VisualEngine, World, Primitive...)
                ++keys_checked;
                if (it->second.count(property_name))
                    ++keys_found;
            }
            result.properties_seen = static_cast<int>(keys_found);

            // Anchor pass: pointer-valued members whose target object is independently known.
            apply_anchor(result, "DataModel.Workspace", data_model, workspace_instance,
                         g_offsets.DataModel_Workspace, instance_size(data_model));

            if (MemoryManager::is_valid_ptr(workspace_instance))
            {
                apply_anchor(result, "Workspace.CurrentCamera", workspace_instance, camera_instance,
                             g_offsets.Workspace_CurrentCamera, instance_size(workspace_instance));

                // Character models are whatever Models carry a Humanoid; a Player object
                // then points at exactly one of them.
                std::vector<uintptr_t> character_models;
                for (uintptr_t model : model_instances)
                {
                    if (character_models.size() >= kMaxAnchorSeeds)
                        break;
                    if (MemoryManager::is_valid_ptr(g_sdk.find_first_child_of_class(model, "Humanoid")))
                        character_models.push_back(model);
                }
                for (uintptr_t player : player_instances)
                {
                    apply_anchor_multi(result, "Player.ModelInstance", player, character_models,
                                       g_offsets.Player_ModelInstance, instance_size(player));
                }
            }

            for (uintptr_t humanoid : humanoid_instances)
            {
                const uintptr_t character = g_memory.read<uintptr_t>(humanoid + g_offsets.Instance_Parent);
                if (!MemoryManager::is_valid_ptr(character))
                    continue;
                const uintptr_t root_part = g_sdk.find_first_child(character, "HumanoidRootPart");
                if (!MemoryManager::is_valid_ptr(root_part))
                    continue;
                apply_anchor(result, "Humanoid.HumanoidRootPart", humanoid, root_part,
                             g_offsets.Humanoid_HumanoidRootPart, instance_size(humanoid));
                break;
            }

            for (const auto& [part, primitive] : part_primitives)
            {
                apply_anchor(result, "Primitive.Owner", primitive, part,
                             g_offsets.Primitive_Owner, 0x400);
            }

            const uintptr_t camera_cframe = find_camera_cframe(camera_instance, part_positions);
            if (camera_cframe != 0 && camera_cframe != g_offsets.Camera_CFrame &&
                g_offsets.set_by_key("Camera.CFrame", camera_cframe))
                ++result.anchor_updates;
        }

        // VisualEngine comes last: the camera instance is the judge of which matrix is real.
        const VisualEngineFix visual = find_visual_engine_fields(fake_data_model, camera_instance, part_positions);
        result.visual_engine = visual.base_value;
        result.visual_engine_found = visual.found;

        if (visual.found)
        {
            int pointer_updates = 0;
            if (g_offsets.VisualEngine_Pointer != visual.global_rva &&
                g_offsets.set_by_key("VisualEngine.Pointer", visual.global_rva))
                ++pointer_updates;
            if (g_offsets.VisualEngine_ViewMatrix != visual.view_matrix &&
                g_offsets.set_by_key("VisualEngine.ViewMatrix", visual.view_matrix))
                ++pointer_updates;
            if (g_offsets.VisualEngine_Dimensions != visual.dimensions &&
                g_offsets.set_by_key("VisualEngine.Dimensions", visual.dimensions))
                ++pointer_updates;
            if (visual.fake_data_model != 0 &&
                g_offsets.VisualEngine_FakeDataModel != visual.fake_data_model &&
                g_offsets.set_by_key("VisualEngine.FakeDataModel", visual.fake_data_model))
                ++pointer_updates;
            else if (visual.fake_data_model == 0 && g_offsets.VisualEngine_FakeDataModel != 0 &&
                     g_offsets.set_by_key("VisualEngine.FakeDataModel", 0))
                ++pointer_updates; // no verified FakeDataModel slot: let the SDK use FakeDataModel.Pointer

            if (MemoryManager::is_valid_ptr(camera_instance))
            {
                const Mat4 vm = g_memory.read<Mat4>(visual.base_value + visual.view_matrix);
                const uintptr_t fov_off = find_camera_fov(camera_instance, vm);
                if (fov_off != 0 && g_offsets.Camera_FieldOfView != fov_off &&
                    g_offsets.set_by_key("Camera.FieldOfView", fov_off))
                    ++pointer_updates;
            }
            result.keys_updated += pointer_updates;
        }

        g_offsets.recompute_stats();
        result.keys_total = g_offsets.loaded_count + g_offsets.zero_count;

        g_offsets.updated_at = stamp_now();
        const std::string exe_version = exe_file_version();
        if (!exe_version.empty())
            g_offsets.version = exe_version;

        result.ok = result.visual_engine_found || result.data_model_found;

        char summary[512];
        std::snprintf(summary, sizeof(summary),
            "%s | VE %s | DataModel %s | %d pointer keys | %d anchors fixed | %d ambiguous | reflection %zu/%zu | %d classes",
            result.ok ? "dump ok" : "dump empty",
            result.visual_engine_found ? "found" : "missing",
            result.data_model_found ? "found" : "missing",
            result.keys_updated, result.anchor_updates, result.ambiguous_anchors,
            keys_found, keys_checked, result.classes_seen);
        result.status = summary;

        if (persist_to_file)
        {
            const std::string out_path = "offsets.dumped.json";
            if (g_offsets.save_to_json(out_path))
                result.status += " -> saved " + out_path;
            else
                result.status += " -> could not write " + out_path;
        }

        g_last = result;
        return result;
    }

    OffsetDumpResult last_offset_dump()
    {
        return g_last;
    }
}
