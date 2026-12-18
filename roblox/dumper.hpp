#pragma once
#include <cstdint>
#include <string>

namespace rbx
{
    struct OffsetDumpResult
    {
        bool ok = false;
        bool visual_engine_found = false;
        bool data_model_found = false;
        int keys_updated = 0;
        int anchor_updates = 0;
        int ambiguous_anchors = 0;
        int keys_total = 0;
        int classes_seen = 0;
        int properties_seen = 0;
        uintptr_t visual_engine = 0;
        uintptr_t data_model = 0;
        std::string status;
    };

    // Re-discovers pointers and member offsets from the attached Roblox process and
    // applies them to g_offsets. When persist_to_file is set it also writes
    // offsets.dumped.json (never overwrites the curated offsets.json).
    OffsetDumpResult dump_offsets_from_memory(bool persist_to_file);

    OffsetDumpResult last_offset_dump();
}
