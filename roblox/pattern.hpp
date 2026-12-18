#pragma once
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace rbx
{
    struct PatternByte
    {
        uint8_t value = 0;
        bool wildcard = true;
    };

    // Parses "48 8B 05 ?? ?? ?? ??" (spaces optional, "?" or "??" = wildcard).
    // Malformed tokens become wildcards instead of failing the whole pattern.
    std::vector<PatternByte> parse_pattern(std::string_view text);

    // Returns the absolute address of the first match, or 0. buffer is local memory
    // that was copied from the target, base_va is where buffer[0] came from.
    uintptr_t scan_pattern(const uint8_t* buffer, size_t size, uintptr_t base_va,
                           const std::vector<PatternByte>& pattern);

    // RIP-relative operand: disp32 lives at code[disp_offset], instruction ends at
    // instruction_va + instruction_length.
    uintptr_t resolve_rip(uintptr_t instruction_va, const uint8_t* code,
                          size_t disp_offset, size_t instruction_length);
}
