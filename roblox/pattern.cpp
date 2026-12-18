#include "pattern.hpp"
#include <cctype>
#include <cstring>

namespace rbx
{
    namespace
    {
        int hex_digit(char c)
        {
            if (c >= '0' && c <= '9') return c - '0';
            if (c >= 'a' && c <= 'f') return c - 'a' + 10;
            if (c >= 'A' && c <= 'F') return c - 'A' + 10;
            return -1;
        }
    }

    std::vector<PatternByte> parse_pattern(std::string_view text)
    {
        std::vector<PatternByte> out;
        size_t i = 0;
        while (i < text.size())
        {
            while (i < text.size() && std::isspace(static_cast<unsigned char>(text[i])))
                ++i;
            if (i >= text.size())
                break;

            const size_t start = i;
            while (i < text.size() && !std::isspace(static_cast<unsigned char>(text[i])))
                ++i;
            const std::string_view token = text.substr(start, i - start);

            if (token == "?" || token == "??")
            {
                out.push_back({ 0, true });
                continue;
            }

            unsigned value = 0;
            int digits = 0;
            bool bad = false;
            for (char c : token)
            {
                const int d = hex_digit(c);
                if (d < 0)
                {
                    bad = true;
                    break;
                }
                value = (value << 4) | static_cast<unsigned>(d);
                ++digits;
            }
            if (bad || digits <= 0 || digits > 2)
            {
                out.push_back({ 0, true });
                continue;
            }
            out.push_back({ static_cast<uint8_t>(value), false });
        }
        return out;
    }

    uintptr_t scan_pattern(const uint8_t* buffer, size_t size, uintptr_t base_va,
                           const std::vector<PatternByte>& pattern)
    {
        if (!buffer || pattern.empty() || size < pattern.size())
            return 0;

        const size_t last = size - pattern.size();
        for (size_t i = 0; i <= last; ++i)
        {
            size_t j = 0;
            for (; j < pattern.size(); ++j)
            {
                if (!pattern[j].wildcard && buffer[i + j] != pattern[j].value)
                    break;
            }
            if (j == pattern.size())
                return base_va + i;
        }
        return 0;
    }

    uintptr_t resolve_rip(uintptr_t instruction_va, const uint8_t* code,
                          size_t disp_offset, size_t instruction_length)
    {
        if (!code)
            return 0;
        int32_t disp = 0;
        std::memcpy(&disp, code + disp_offset, sizeof(disp));
        return instruction_va + instruction_length + static_cast<intptr_t>(disp);
    }
}
